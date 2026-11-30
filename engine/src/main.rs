// Anishape engine: native GPU viewport + scene server for the React Native UI.
// The UI talks to this process over a localhost WebSocket (ws://127.0.0.1:9477).
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

mod gpu;
mod io;
mod scene;

use scene::{Camera, Joint, Node, Scene};
use serde_json::{json, Value};
use std::net::TcpListener;
use std::path::PathBuf;
use std::sync::mpsc::{channel, Sender};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};
use winit::application::ApplicationHandler;
use winit::dpi::{PhysicalPosition, PhysicalSize};
use winit::event::{ElementState, MouseButton, MouseScrollDelta, WindowEvent};
use winit::event_loop::{ActiveEventLoop, ControlFlow, EventLoop, EventLoopProxy};
use winit::keyboard::{Key, NamedKey};
use winit::platform::windows::WindowAttributesExtWindows;
use winit::window::{Window, WindowId};

use windows::core::BOOL;
use windows::Win32::Foundation::{HWND, LPARAM, POINT};
use windows::Win32::Graphics::Dwm::DwmSetWindowAttribute;
use windows::Win32::Graphics::Gdi::ClientToScreen;
use windows::Win32::UI::HiDpi::GetDpiForWindow;
use windows::Win32::UI::WindowsAndMessaging::*;

// Hybrid-laptop hint: makes NVIDIA Optimus / AMD PowerXpress pick the dedicated GPU for this process.
#[unsafe(no_mangle)]
pub static NvOptimusEnablement: u32 = 1;
#[unsafe(no_mangle)]
pub static AmdPowerXpressRequestHighPerformance: i32 = 1;

const PORT: u16 = 9477;
const VERSION: &str = env!("CARGO_PKG_VERSION");

enum Ev {
    Msg(Value),
    Client(bool),
    Dialog { kind: String, fmt: String, path: Option<PathBuf> },
}

type Clients = Arc<Mutex<Vec<Sender<String>>>>;

// ---------- WebSocket server ----------
fn serve(proxy: EventLoopProxy<Ev>, clients: Clients) {
    let Ok(listener) = TcpListener::bind(("127.0.0.1", PORT)) else {
        eprintln!("port {PORT} busy: another Anishape engine is running");
        std::process::exit(2);
    };
    for stream in listener.incoming().flatten() {
        let (proxy, clients) = (proxy.clone(), clients.clone());
        std::thread::spawn(move || {
            let _ = stream.set_nodelay(true);
            // Browsers always send an http(s) Origin; refuse them so web pages cannot drive the engine.
            let cb = |req: &tungstenite::handshake::server::Request, resp: tungstenite::handshake::server::Response| {
                let origin = req.headers().get("origin").and_then(|o| o.to_str().ok()).unwrap_or("").to_string();
                // React Native for Windows sends its own host as Origin; native scripts send none.
                let bad = !origin.is_empty() && origin != format!("http://127.0.0.1:{PORT}");
                if bad {
                    Err(tungstenite::http::Response::builder().status(403).body(None).unwrap())
                } else {
                    Ok(resp)
                }
            };
            let Ok(mut ws) = tungstenite::accept_hdr(stream, cb) else { return };
            let _ = ws.get_mut().set_read_timeout(Some(Duration::from_millis(25)));
            let (tx, rx) = channel::<String>();
            clients.lock().unwrap().push(tx);
            let _ = proxy.send_event(Ev::Client(true));
            loop {
                match ws.read() {
                    Ok(tungstenite::Message::Text(t)) => {
                        if t.len() < 8_000_000 {
                            if let Ok(v) = serde_json::from_str::<Value>(t.as_str()) {
                                let _ = proxy.send_event(Ev::Msg(v));
                            }
                        }
                    }
                    Ok(tungstenite::Message::Close(_)) => break,
                    Ok(_) => {}
                    Err(tungstenite::Error::Io(e)) if matches!(e.kind(), std::io::ErrorKind::WouldBlock | std::io::ErrorKind::TimedOut) => {}
                    Err(_) => break,
                }
                while let Ok(s) = rx.try_recv() {
                    if ws.send(tungstenite::Message::text(s)).is_err() {
                        let _ = proxy.send_event(Ev::Client(false));
                        return;
                    }
                }
            }
            let _ = proxy.send_event(Ev::Client(false));
        });
    }
}

// ---------- system info ----------
fn cuda_info() -> Value {
    let r = std::panic::catch_unwind(|| -> Result<Value, String> {
        use cudarc::driver::{result, sys};
        result::init().map_err(|e| format!("{e:?}"))?;
        let n = result::device::get_count().map_err(|e| format!("{e:?}"))?;
        if n == 0 {
            return Ok(json!({"available": false, "reason": "no CUDA device"}));
        }
        let dev = result::device::get(0).map_err(|e| format!("{e:?}"))?;
        let name = result::device::get_name(dev).map_err(|e| format!("{e:?}"))?;
        let mem = unsafe { result::device::total_mem(dev) }.map_err(|e| format!("{e:?}"))?;
        let attr = |a| unsafe { result::device::get_attribute(dev, a) }.unwrap_or(0);
        let major = attr(sys::CUdevice_attribute::CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR);
        let minor = attr(sys::CUdevice_attribute::CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR);
        let sms = attr(sys::CUdevice_attribute::CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT);
        Ok(json!({"available": true, "devices": n, "name": name, "vram_mb": mem / 1048576, "sm": format!("{major}.{minor}"), "multiprocessors": sms}))
    });
    match r {
        Ok(Ok(v)) => v,
        Ok(Err(e)) => json!({"available": false, "reason": e}),
        Err(_) => json!({"available": false, "reason": "CUDA driver (nvcuda.dll) not found"}),
    }
}

fn working_set_mb() -> u32 {
    use windows::Win32::System::ProcessStatus::{GetProcessMemoryInfo, PROCESS_MEMORY_COUNTERS};
    use windows::Win32::System::Threading::GetCurrentProcess;
    let mut c = PROCESS_MEMORY_COUNTERS::default();
    unsafe {
        if GetProcessMemoryInfo(GetCurrentProcess(), &mut c, std::mem::size_of::<PROCESS_MEMORY_COUNTERS>() as u32).is_ok() {
            return (c.WorkingSetSize / 1048576) as u32;
        }
    }
    0
}

/// Windows "Graphics settings" preference = High performance, so hybrid laptops use the dedicated GPU.
fn prefer_dedicated_gpu() {
    use std::os::windows::process::CommandExt;
    if let Ok(exe) = std::env::current_exe() {
        std::thread::spawn(move || {
            let _ = std::process::Command::new("reg")
                .args(["add", r"HKCU\Software\Microsoft\DirectX\UserGpuPreferences", "/v", &exe.display().to_string(), "/t", "REG_SZ", "/d", "GpuPreference=2;", "/f"])
                .creation_flags(0x0800_0000)
                .output();
        });
    }
}

// ---------- parent window discovery ----------
struct Find {
    pid: u32,
    found: isize,
}
unsafe extern "system" fn enum_cb(h: HWND, l: LPARAM) -> BOOL {
    unsafe {
        let f = &mut *(l.0 as *mut Find);
        let mut pid = 0u32;
        GetWindowThreadProcessId(h, Some(&mut pid));
        if pid == f.pid && IsWindowVisible(h).as_bool() {
            let mut t = [0u16; 64];
            let n = GetWindowTextW(h, &mut t) as usize;
            if String::from_utf16_lossy(&t[..n]) == "Anishape" {
                f.found = h.0 as isize;
                return BOOL(0);
            }
        }
        BOOL(1)
    }
}
fn find_parent(pid: u32) -> Option<isize> {
    let mut f = Find { pid, found: 0 };
    unsafe {
        let _ = EnumWindows(Some(enum_cb), LPARAM(&mut f as *mut _ as isize));
    }
    (f.found != 0).then_some(f.found)
}

// ---------- app ----------
struct App {
    proxy: EventLoopProxy<Ev>,
    clients: Clients,
    window: Option<Arc<Window>>,
    r: Option<gpu::Renderer>,
    scene: Scene,
    cam: Camera,
    parent_pid: u32,
    parent: isize,
    rect: Option<[f32; 4]>, // viewport in DIP relative to parent client area
    placed: Option<(i32, i32, u32, u32)>,
    shown: bool,
    dirty: bool,
    start: Instant,
    last_frame: Instant,
    last_input: Instant,
    last_poll: Instant,
    last_stats: Instant,
    frames: u32,
    fps: f32,
    low_fps_s: u32,
    high_fps_s: u32,
    fps_cap: f32,
    vfx: bool,
    sim: bool,
    last_joint_push: Instant,
    cursor: (f32, f32),
    down: Option<(MouseButton, (f32, f32))>,
    dragged: bool,
    shift: bool,
    cuda: Value,
    ever_connected: bool,
    clients_n: i32,
    idle_since: Option<Instant>,
}

impl App {
    fn send(&self, v: Value) {
        let s = v.to_string();
        self.clients.lock().unwrap().retain(|c| c.send(s.clone()).is_ok());
    }
    fn push_scene(&mut self) {
        self.send(self.scene.to_json());
        self.dirty = true;
    }
    fn toast(&self, ok: bool, msg: String) {
        self.send(json!({"t": "toast", "ok": ok, "msg": msg}));
    }
    fn hello(&self) {
        let (gpu, adapters) = match &self.r {
            Some(r) => (json!({"name": r.info.name, "backend": r.info.backend, "kind": r.info.kind}), json!(r.info.list)),
            None => (json!(null), json!([])),
        };
        self.send(json!({"t": "hello", "version": VERSION, "gpu": gpu, "adapters": adapters, "cuda": self.cuda, "api": format!("ws://127.0.0.1:{PORT}")}));
        self.send(self.scene.to_json());
    }

    fn poll_parent(&mut self, el: &ActiveEventLoop) {
        if self.last_poll.elapsed() < Duration::from_millis(33) {
            return;
        }
        self.last_poll = Instant::now();
        if self.parent == 0 && self.parent_pid != 0 {
            match find_parent(self.parent_pid) {
                Some(h) => self.parent = h,
                None => return,
            }
        }
        if self.parent != 0 && unsafe { !IsWindow(Some(HWND(self.parent as *mut _))).as_bool() } {
            el.exit();
            return;
        }
        if self.window.is_none() {
            let mut a = Window::default_attributes()
                .with_title("Anishape Viewport")
                .with_decorations(false)
                .with_visible(false)
                .with_skip_taskbar(true)
                .with_inner_size(PhysicalSize::new(640, 480));
            if self.parent != 0 {
                a = a.with_owner_window(self.parent);
            } else {
                a = a.with_window_level(winit::window::WindowLevel::AlwaysOnTop); // dev mode only
            }
            let w = Arc::new(el.create_window(a).expect("window"));
            let hwnd = {
                use raw_window_handle::{HasWindowHandle, RawWindowHandle};
                match w.window_handle().map(|h| h.as_raw()) {
                    Ok(RawWindowHandle::Win32(h)) => h.hwnd.get(),
                    _ => 0,
                }
            };
            unsafe {
                let pref: i32 = 2; // DWMWCP_ROUND
                let _ = DwmSetWindowAttribute(HWND(hwnd as *mut _), windows::Win32::Graphics::Dwm::DWMWINDOWATTRIBUTE(33), &pref as *const _ as *const _, 4);
            }
            self.r = Some(gpu::Renderer::new(w.clone()));
            self.window = Some(w);
            self.hello();
        }
        self.place();
    }

    fn place(&mut self) {
        let (Some(w), Some(rc)) = (&self.window, self.rect) else { return };
        let p = HWND(self.parent as *mut _);
        // parent == 0 is dev mode (no React Native host): place the viewport at a fixed screen spot
        let (mut pt, mut scale, mut minimized) = (POINT { x: 120, y: 120 }, 1.0f32, false);
        if self.parent != 0 {
            pt = POINT::default();
            unsafe {
                minimized = IsIconic(p).as_bool();
                scale = GetDpiForWindow(p) as f32 / 96.0;
                let _ = ClientToScreen(p, &mut pt);
            }
        }
        let target = (pt.x + (rc[0] * scale).round() as i32, pt.y + (rc[1] * scale).round() as i32, (rc[2] * scale).round().max(1.0) as u32, (rc[3] * scale).round().max(1.0) as u32);
        if self.placed != Some(target) {
            w.set_outer_position(PhysicalPosition::new(target.0, target.1));
            let _ = w.request_inner_size(PhysicalSize::new(target.2, target.3));
            self.placed = Some(target);
            self.dirty = true;
        }
        let want = !minimized && rc[2] > 8.0 && rc[3] > 8.0;
        if want != self.shown {
            w.set_visible(want);
            self.shown = want;
            self.dirty = true;
        }
    }

    fn open_dialog(&self, kind: &str, fmt: &str) {
        let (proxy, kind, fmt) = (self.proxy.clone(), kind.to_string(), fmt.to_string());
        std::thread::spawn(move || {
            let d = rfd::FileDialog::new();
            let path = match kind.as_str() {
                "import" => d
                    .add_filter("All supported", &["anishape", "urdf", "stl", "obj", "glb", "gltf", "dae", "usda"])
                    .add_filter("URDF", &["urdf"])
                    .add_filter("Mesh (STL/OBJ/glTF/DAE/USDA)", &["stl", "obj", "glb", "gltf", "dae", "usda"])
                    .pick_file(),
                "open" => d.add_filter("Anishape project", &["anishape"]).pick_file(),
                _ => d.set_file_name(format!("untitled.{fmt}")).add_filter(fmt.to_uppercase(), &[fmt.as_str()]).save_file(),
            };
            let _ = proxy.send_event(Ev::Dialog { kind, fmt, path });
        });
    }

    fn handle(&mut self, v: Value) {
        let t = v["t"].as_str().unwrap_or("").to_string();
        let id = v["id"].as_u64().map(|x| x as u32);
        match t.as_str() {
            "viewport" => {
                let g = |k: &str| v[k].as_f64().unwrap_or(0.0) as f32;
                self.rect = Some([g("x"), g("y"), g("w"), g("h")]);
                self.place();
            }
            "add" => {
                let kind = v["kind"].as_str().unwrap_or("box");
                let base = match kind {
                    "cylinder" => "Cylinder",
                    "sphere" => "Sphere",
                    "empty" => "Frame",
                    _ => "Box",
                };
                let mut n = Node::new(0, &self.scene.unique_name(base), kind);
                n.parent = v["parent"].as_u64().map(|x| x as u32).filter(|p| self.scene.get(*p).is_some());
                if n.parent.is_some() {
                    n.pos = [0.0, 0.0, 0.5];
                    n.joint.kind = "revolute".into();
                    n.joint.axis = [0.0, 1.0, 0.0];
                } else {
                    n.pos = [0.0, 0.0, 0.5];
                }
                let nid = self.scene.add_node(n);
                self.scene.selected = Some(nid);
                self.push_scene();
            }
            "select" => {
                self.scene.selected = id.filter(|i| self.scene.get(*i).is_some());
                self.push_scene();
            }
            "delete" => {
                if let Some(i) = id.or(self.scene.selected) {
                    self.scene.delete(i);
                    self.push_scene();
                }
            }
            "duplicate" => {
                if let Some(src) = id.or(self.scene.selected).and_then(|i| self.scene.get(i)).cloned() {
                    let mut n = src;
                    n.name = self.scene.unique_name(&n.name);
                    n.pos[0] += 0.3;
                    let nid = self.scene.add_node(n);
                    self.scene.selected = Some(nid);
                    self.push_scene();
                }
            }
            "update" => {
                if let Some(i) = id {
                    self.update_node(i, &v);
                    self.push_scene();
                }
            }
            "joints" => {
                // external API: {"t":"joints","values":{"link1":0.5}}  (radians / metres, clamped to limits)
                if let Some(o) = v["values"].as_object() {
                    for n in self.scene.nodes.iter_mut() {
                        if let Some(x) = o.get(&n.name).and_then(|x| x.as_f64()) {
                            set_joint(&mut n.joint, x as f32);
                        }
                    }
                    self.dirty = true;
                }
            }
            "joint" => {
                if let (Some(i), Some(x)) = (id, v["value"].as_f64()) {
                    if let Some(n) = self.scene.get_mut(i) {
                        set_joint(&mut n.joint, x as f32);
                    }
                    self.dirty = true;
                }
            }
            "camera" => {
                match v["preset"].as_str().unwrap_or("iso") {
                    "frame" => self.cam.frame(self.scene.bounds()),
                    p => self.cam.preset(p),
                }
                self.dirty = true;
            }
            "sim" => {
                self.sim = v["on"].as_bool().unwrap_or(false);
                self.dirty = true;
            }
            "settings" => {
                if let Some(c) = v["fps_cap"].as_f64() {
                    self.fps_cap = (c as f32).clamp(15.0, 1000.0);
                }
                if let Some(b) = v["vfx"].as_bool() {
                    self.vfx = b;
                }
                if let (Some(m), Some(r)) = (v["msaa"].as_u64(), self.r.as_mut()) {
                    r.set_msaa(m as u32);
                }
                self.dirty = true;
            }
            "new" => {
                self.scene.clear();
                self.scene.project_path = None;
                self.push_scene();
            }
            "import" | "open" | "export" | "save" | "saveas" => {
                let fmt = v["fmt"].as_str().unwrap_or("anishape").to_string();
                if t == "save" {
                    if let Some(p) = self.scene.project_path.clone() {
                        let r = io::save_project(&mut self.scene, &PathBuf::from(p));
                        self.report(r);
                        self.push_scene();
                        return;
                    }
                }
                let save = t == "save" || t == "saveas";
                self.open_dialog(if save { "export" } else { &t }, if save { "anishape" } else { &fmt });
            }
            _ => {}
        }
    }

    fn report(&self, r: Result<String, String>) {
        match r {
            Ok(m) => self.toast(true, m),
            Err(e) => self.toast(false, e),
        }
    }

    fn update_node(&mut self, i: u32, v: &Value) {
        let arr = |k: &str| -> Option<[f32; 3]> {
            let a = v.get(k)?.as_array()?;
            Some([a.first()?.as_f64()? as f32, a.get(1)?.as_f64()? as f32, a.get(2)?.as_f64()? as f32])
        };
        let new_parent = v.get("parent").map(|p| p.as_u64().map(|x| x as u32));
        if let Some(np) = new_parent {
            // refuse cycles
            let mut c = np;
            while let Some(cur) = c {
                if cur == i {
                    return;
                }
                c = self.scene.get(cur).and_then(|n| n.parent);
            }
        }
        let Some(n) = self.scene.get_mut(i) else { return };
        if let Some(s) = v["name"].as_str() {
            if !s.trim().is_empty() {
                n.name = s.trim().to_string();
            }
        }
        if let Some(a) = arr("pos") {
            n.pos = a;
        }
        if let Some(a) = arr("rot") {
            n.rot = [a[0].to_radians(), a[1].to_radians(), a[2].to_radians()];
        }
        if let Some(a) = arr("scale") {
            n.scale = [a[0].max(1e-4), a[1].max(1e-4), a[2].max(1e-4)];
        }
        if let Some(a) = arr("color") {
            n.color = a;
        }
        if let Some(x) = v["rough"].as_f64() {
            n.rough = x as f32;
        }
        if let Some(x) = v["metal"].as_f64() {
            n.metal = x as f32;
        }
        if let Some(x) = v["mass"].as_f64() {
            n.mass = (x as f32).max(0.0);
        }
        if let Some(np) = new_parent {
            n.parent = np;
        }
        if let Some(j) = v.get("joint") {
            if let Ok(nj) = serde_json::from_value::<Joint>(j.clone()) {
                if matches!(nj.kind.as_str(), "fixed" | "revolute" | "continuous" | "prismatic") {
                    n.joint = nj;
                }
            }
        }
    }

    fn render(&mut self) {
        let t = self.start.elapsed().as_secs_f32();
        if self.sim {
            let mut vals = vec![];
            for (k, n) in self.scene.nodes.iter_mut().enumerate() {
                let j = &mut n.joint;
                let ph = t * 0.9 + k as f32 * 0.7;
                match j.kind.as_str() {
                    "revolute" | "prismatic" => j.value = (j.lower + j.upper) * 0.5 + (j.upper - j.lower) * 0.5 * ph.sin(),
                    "continuous" => j.value = t * 0.8,
                    _ => continue,
                }
                vals.push(json!([n.id, j.value]));
            }
            if self.last_joint_push.elapsed() > Duration::from_millis(100) {
                self.last_joint_push = Instant::now();
                self.send(json!({"t": "joint_values", "values": vals}));
            }
        }
        if let Some(r) = self.r.as_mut() {
            r.render(&mut self.scene, &self.cam, t);
        }
        self.frames += 1;
        self.last_frame = Instant::now();
        self.dirty = false;
        if self.last_stats.elapsed() >= Duration::from_millis(1000) {
            let dt = self.last_stats.elapsed().as_secs_f32();
            self.fps = self.frames as f32 / dt;
            self.last_stats = Instant::now();
            let active = self.last_input.elapsed() < Duration::from_millis(1500) || self.sim;
            // load governor: keep >= 60 fps under load by shedding MSAA, restore it when there is headroom
            if let Some(r) = self.r.as_mut() {
                if active && self.fps < 55.0 && self.frames > 5 {
                    self.low_fps_s += 1;
                    self.high_fps_s = 0;
                    if self.low_fps_s >= 2 && r.msaa > 1 {
                        r.set_msaa(r.msaa / 2);
                        self.low_fps_s = 0;
                    }
                } else if active && self.fps > 110.0 {
                    self.high_fps_s += 1;
                    if self.high_fps_s >= 8 && r.msaa < 4 {
                        r.set_msaa(r.msaa * 2);
                        self.high_fps_s = 0;
                    }
                } else {
                    self.low_fps_s = 0;
                }
            }
            self.frames = 0;
            self.send(json!({"t": "stats", "fps": (self.fps * 10.0).round() / 10.0, "msaa": self.r.as_ref().map(|r| r.msaa), "ram_mb": working_set_mb(), "active": active}));
        }
    }
}

fn set_joint(j: &mut Joint, x: f32) {
    j.value = match j.kind.as_str() {
        "revolute" | "prismatic" => x.clamp(j.lower, j.upper),
        "continuous" => x,
        _ => 0.0,
    };
}

impl ApplicationHandler<Ev> for App {
    fn resumed(&mut self, el: &ActiveEventLoop) {
        el.set_control_flow(ControlFlow::WaitUntil(Instant::now() + Duration::from_millis(50)));
    }

    fn user_event(&mut self, _el: &ActiveEventLoop, ev: Ev) {
        match ev {
            Ev::Msg(v) => self.handle(v),
            Ev::Client(up) => {
                self.clients_n += if up { 1 } else { -1 };
                if up {
                    self.ever_connected = true;
                    self.idle_since = None;
                    self.hello();
                } else if self.clients_n <= 0 {
                    self.idle_since = Some(Instant::now());
                }
            }
            Ev::Dialog { kind, fmt, path } => {
                let Some(p) = path else { return };
                let r = match kind.as_str() {
                    "import" | "open" => io::import(&mut self.scene, &p).map(|m| {
                        if !self.scene.nodes.is_empty() {
                            self.cam.frame(self.scene.bounds());
                        }
                        m
                    }),
                    _ => {
                        let mut p = p;
                        if p.extension().is_none() {
                            p.set_extension(&fmt);
                        }
                        match fmt.as_str() {
                            "anishape" => io::save_project(&mut self.scene, &p),
                            "urdf" => io::export_urdf(&self.scene, &p),
                            _ => io::export_mesh(&self.scene, &p),
                        }
                    }
                };
                self.report(r);
                self.push_scene();
            }
        }
    }

    fn window_event(&mut self, el: &ActiveEventLoop, _id: WindowId, ev: WindowEvent) {
        match ev {
            WindowEvent::CloseRequested => el.exit(),
            WindowEvent::Resized(s) => {
                if let Some(r) = self.r.as_mut() {
                    r.resize(s.width, s.height);
                }
                self.dirty = true;
            }
            WindowEvent::RedrawRequested => self.render(),
            WindowEvent::ModifiersChanged(m) => self.shift = m.state().shift_key(),
            WindowEvent::CursorMoved { position, .. } => {
                let p = (position.x as f32, position.y as f32);
                let (dx, dy) = (p.0 - self.cursor.0, p.1 - self.cursor.1);
                self.cursor = p;
                if let Some((b, start)) = self.down {
                    if (p.0 - start.0).abs() + (p.1 - start.1).abs() > 4.0 {
                        self.dragged = true;
                    }
                    if self.dragged {
                        match b {
                            MouseButton::Left if !self.shift => self.cam.orbit(dx, dy),
                            _ => self.cam.pan(dx, dy),
                        }
                        self.last_input = Instant::now();
                        self.dirty = true;
                    }
                }
            }
            WindowEvent::MouseInput { state, button, .. } => {
                self.last_input = Instant::now();
                match state {
                    ElementState::Pressed => {
                        self.down = Some((button, self.cursor));
                        self.dragged = false;
                    }
                    ElementState::Released => {
                        if let (Some((MouseButton::Left, _)), false, Some(r)) = (self.down, self.dragged, self.r.as_ref()) {
                            let (w, h) = (r.config.width as f32, r.config.height as f32);
                            let (o, d) = self.cam.ray(w / h, 2.0 * self.cursor.0 / w - 1.0, 1.0 - 2.0 * self.cursor.1 / h);
                            self.scene.selected = self.scene.pick(o, d);
                            self.push_scene();
                        }
                        self.down = None;
                    }
                }
            }
            WindowEvent::MouseWheel { delta, .. } => {
                let y = match delta {
                    MouseScrollDelta::LineDelta(_, y) => y,
                    MouseScrollDelta::PixelDelta(p) => p.y as f32 / 40.0,
                };
                self.cam.zoom(y);
                self.last_input = Instant::now();
                self.dirty = true;
            }
            WindowEvent::KeyboardInput { event, .. } if event.state == ElementState::Pressed => {
                self.last_input = Instant::now();
                match &event.logical_key {
                    Key::Named(NamedKey::Delete) => self.handle(json!({"t": "delete"})),
                    Key::Named(NamedKey::Home) => self.handle(json!({"t": "camera", "preset": "iso"})),
                    Key::Character(c) => match c.as_str() {
                        "f" | "F" => self.handle(json!({"t": "camera", "preset": "frame"})),
                        "1" => self.handle(json!({"t": "camera", "preset": "front"})),
                        "3" => self.handle(json!({"t": "camera", "preset": "right"})),
                        "7" => self.handle(json!({"t": "camera", "preset": "top"})),
                        _ => {}
                    },
                    _ => {}
                }
            }
            _ => {}
        }
    }

    fn about_to_wait(&mut self, el: &ActiveEventLoop) {
        self.poll_parent(el);
        if let Some(t) = self.idle_since {
            if self.ever_connected && t.elapsed() > Duration::from_secs(5) {
                el.exit();
                return;
            }
        }
        let now = Instant::now();
        let mut next = now + Duration::from_millis(33);
        if let Some(w) = &self.window {
            if self.shown {
                let active = self.last_input.elapsed() < Duration::from_millis(1500) || self.sim;
                let period = if active { 1.0 / self.fps_cap } else if self.vfx { 1.0 / 24.0 } else { f32::MAX };
                let min_gap = Duration::from_secs_f32(1.0 / self.fps_cap);
                let due = self.last_frame + Duration::from_secs_f32(period.min(1.0));
                let ready = self.last_frame + min_gap;
                if (self.dirty && now >= ready) || (period < 1.0 && now >= due) {
                    w.request_redraw();
                }
                let wake = if self.dirty { ready } else { due };
                if wake > now && wake < next {
                    next = wake;
                }
            }
        }
        el.set_control_flow(ControlFlow::WaitUntil(next));
    }
}

fn main() {
    let mut parent_pid = 0u32;
    let args: Vec<String> = std::env::args().collect();
    if let Some(i) = args.iter().position(|a| a == "--parent-pid") {
        parent_pid = args.get(i + 1).and_then(|s| s.parse().ok()).unwrap_or(0);
    }
    prefer_dedicated_gpu();
    let el = EventLoop::<Ev>::with_user_event().build().expect("event loop");
    let clients: Clients = Arc::new(Mutex::new(vec![]));
    let (proxy, c2) = (el.create_proxy(), clients.clone());
    std::thread::spawn(move || serve(proxy, c2));
    let now = Instant::now();
    let mut app = App {
        proxy: el.create_proxy(),
        clients,
        window: None,
        r: None,
        scene: Scene::new(),
        cam: Camera::new(),
        parent_pid,
        parent: 0,
        rect: None,
        placed: None,
        shown: false,
        dirty: true,
        start: now,
        last_frame: now,
        last_input: now - Duration::from_secs(10),
        last_poll: now - Duration::from_secs(1),
        last_stats: now,
        frames: 0,
        fps: 0.0,
        low_fps_s: 0,
        high_fps_s: 0,
        fps_cap: 120.0,
        vfx: true,
        sim: false,
        last_joint_push: now,
        cursor: (0.0, 0.0),
        down: None,
        dragged: false,
        shift: false,
        cuda: cuda_info(),
        ever_connected: false,
        clients_n: 0,
        idle_since: None,
    };
    // starter scene: a small two-link arm so the first launch is not empty
    let base = app.scene.add_node({
        let mut n = Node::new(0, "base", "cylinder");
        n.scale = [0.6, 0.6, 0.2];
        n.pos = [0.0, 0.0, 0.1];
        n.color = [0.35, 0.40, 0.55];
        n
    });
    let l1 = app.scene.add_node({
        let mut n = Node::new(0, "link1", "box");
        n.parent = Some(base);
        n.scale = [0.14, 0.14, 0.7];
        n.gpos = [0.0, 0.0, 0.35];
        n.pos = [0.0, 0.0, 0.1];
        n.joint = Joint { kind: "revolute".into(), axis: [0.0, 0.0, 1.0], ..Default::default() };
        n.color = [0.30, 0.65, 0.95];
        n
    });
    app.scene.add_node({
        let mut n = Node::new(0, "link2", "box");
        n.parent = Some(l1);
        n.scale = [0.12, 0.12, 0.55];
        n.gpos = [0.0, 0.0, 0.275];
        n.pos = [0.0, 0.0, 0.7];
        n.joint = Joint { kind: "revolute".into(), axis: [0.0, 1.0, 0.0], lower: -2.0, upper: 2.0, value: 0.5 };
        n.color = [0.95, 0.55, 0.30];
        n
    });
    let _ = el.run_app(&mut app);
}
