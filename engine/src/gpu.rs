// Minimal-load wgpu (DX12/Vulkan) renderer: adapter selection, instanced meshes, grid, procedural background.
use crate::scene::Scene;
use bytemuck::{Pod, Zeroable};
use std::collections::HashMap;
use std::sync::Arc;
use winit::window::Window;

#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
struct Vert {
    p: [f32; 3],
    n: [f32; 3],
}
#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
struct Inst {
    m: [[f32; 4]; 4],
    color: [f32; 4],
    mat: [f32; 4],
}
#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
struct LineV {
    p: [f32; 3],
    c: [f32; 4],
}
#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
struct Globals {
    vp: [[f32; 4]; 4],
    cam: [f32; 4],
    light: [f32; 4],
    misc: [f32; 4],
}

struct GpuMesh {
    vb: wgpu::Buffer,
    ib: wgpu::Buffer,
    n: u32,
}

pub struct AdapterPick {
    pub name: String,
    pub backend: String,
    pub kind: String,
    pub list: Vec<String>,
}

pub struct Renderer {
    pub surface: wgpu::Surface<'static>,
    pub device: wgpu::Device,
    pub queue: wgpu::Queue,
    pub config: wgpu::SurfaceConfiguration,
    pub info: AdapterPick,
    pub msaa: u32,
    mesh_pipe: wgpu::RenderPipeline,
    line_pipe: wgpu::RenderPipeline,
    bg_pipe: wgpu::RenderPipeline,
    bgl: wgpu::BindGroup,
    ubuf: wgpu::Buffer,
    inst_buf: wgpu::Buffer,
    inst_cap: u64,
    grid: wgpu::Buffer,
    grid_n: u32,
    meshes: HashMap<usize, GpuMesh>,
    depth: wgpu::TextureView,
    color_ms: Option<wgpu::TextureView>,
    shader: wgpu::ShaderModule,
    layout: wgpu::PipelineLayout,
    pub scale: f32, // render-scale governor (1.0 = native)
}

fn rank(i: &wgpu::AdapterInfo) -> i32 {
    // Prefer discrete NVIDIA (GPU 0 on laptops and desktops), then discrete AMD/other, then integrated.
    let kind = match i.device_type {
        wgpu::DeviceType::DiscreteGpu => 100,
        wgpu::DeviceType::IntegratedGpu => 40,
        wgpu::DeviceType::VirtualGpu => 20,
        _ => 0,
    };
    let vendor = match i.vendor {
        0x10DE => 20,
        0x1002 => 10,
        _ => 0,
    };
    let backend = if i.backend == wgpu::Backend::Dx12 { 5 } else { 0 };
    kind + vendor + backend
}

impl Renderer {
    pub fn new(window: Arc<Window>) -> Renderer {
        let instance = wgpu::Instance::new(wgpu::InstanceDescriptor {
            backends: wgpu::Backends::DX12 | wgpu::Backends::VULKAN,
            ..wgpu::InstanceDescriptor::new_without_display_handle()
        });
        let surface = instance.create_surface(window.clone()).expect("surface");
        let mut adapters = pollster::block_on(instance.enumerate_adapters(wgpu::Backends::DX12 | wgpu::Backends::VULKAN));
        adapters.retain(|a| a.is_surface_supported(&surface) && a.get_info().device_type != wgpu::DeviceType::Cpu);
        adapters.sort_by_key(|a| -rank(&a.get_info()));
        let list = adapters.iter().map(|a| { let i = a.get_info(); format!("{} ({:?})", i.name, i.backend) }).collect();
        let adapter = adapters.into_iter().next().expect("no GPU adapter supports presentation");
        let ai = adapter.get_info();
        let info = AdapterPick { name: ai.name.clone(), backend: format!("{:?}", ai.backend), kind: format!("{:?}", ai.device_type), list };

        let (device, queue) = pollster::block_on(adapter.request_device(&wgpu::DeviceDescriptor {
            label: Some("anishape"),
            required_features: wgpu::Features::empty(),
            required_limits: wgpu::Limits::downlevel_defaults().using_resolution(adapter.limits()),
            ..Default::default()
        }))
        .expect("device");

        let caps = surface.get_capabilities(&adapter);
        let format = caps.formats.iter().copied().find(|f| f.is_srgb()).unwrap_or(caps.formats[0]);
        let size = window.inner_size();
        let config = wgpu::SurfaceConfiguration {
            usage: wgpu::TextureUsages::RENDER_ATTACHMENT,
            format,
            width: size.width.max(1),
            height: size.height.max(1),
            present_mode: wgpu::PresentMode::AutoVsync,
            desired_maximum_frame_latency: 1,
            alpha_mode: caps.alpha_modes[0],
            view_formats: vec![],
            color_space: wgpu::SurfaceColorSpace::Auto,
        };
        surface.configure(&device, &config);

        let shader = device.create_shader_module(wgpu::ShaderModuleDescriptor {
            label: Some("shader"),
            source: wgpu::ShaderSource::Wgsl(include_str!("shader.wgsl").into()),
        });
        let bgl_layout = device.create_bind_group_layout(&wgpu::BindGroupLayoutDescriptor {
            label: None,
            entries: &[wgpu::BindGroupLayoutEntry {
                binding: 0,
                visibility: wgpu::ShaderStages::VERTEX_FRAGMENT,
                ty: wgpu::BindingType::Buffer { ty: wgpu::BufferBindingType::Uniform, has_dynamic_offset: false, min_binding_size: None },
                count: None,
            }],
        });
        let ubuf = device.create_buffer(&wgpu::BufferDescriptor {
            label: None,
            size: std::mem::size_of::<Globals>() as u64,
            usage: wgpu::BufferUsages::UNIFORM | wgpu::BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });
        let bgl = device.create_bind_group(&wgpu::BindGroupDescriptor {
            label: None,
            layout: &bgl_layout,
            entries: &[wgpu::BindGroupEntry { binding: 0, resource: ubuf.as_entire_binding() }],
        });
        let layout = device.create_pipeline_layout(&wgpu::PipelineLayoutDescriptor {
            label: None,
            bind_group_layouts: &[Some(&bgl_layout)],
            immediate_size: 0,
        });

        let inst_cap = 256u64;
        let inst_buf = device.create_buffer(&wgpu::BufferDescriptor {
            label: None,
            size: inst_cap * std::mem::size_of::<Inst>() as u64,
            usage: wgpu::BufferUsages::VERTEX | wgpu::BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });

        // grid + axes (Z-up, XY plane)
        let mut lines: Vec<LineV> = vec![];
        let half = 40i32;
        for i in -half..=half {
            let f = i as f32;
            let major = i % 5 == 0;
            let a = if i == 0 { 0.0 } else if major { 0.22 } else { 0.09 };
            if a > 0.0 {
                let c = [0.55, 0.65, 0.85, a];
                lines.push(LineV { p: [f, -half as f32, 0.0], c });
                lines.push(LineV { p: [f, half as f32, 0.0], c });
                lines.push(LineV { p: [-half as f32, f, 0.0], c });
                lines.push(LineV { p: [half as f32, f, 0.0], c });
            }
        }
        let h = half as f32;
        lines.extend([
            LineV { p: [-h, 0.0, 0.0], c: [0.95, 0.30, 0.35, 0.65] }, LineV { p: [h, 0.0, 0.0], c: [0.95, 0.30, 0.35, 0.65] },
            LineV { p: [0.0, -h, 0.0], c: [0.35, 0.90, 0.45, 0.65] }, LineV { p: [0.0, h, 0.0], c: [0.35, 0.90, 0.45, 0.65] },
            LineV { p: [0.0, 0.0, 0.0], c: [0.35, 0.55, 1.0, 0.9] }, LineV { p: [0.0, 0.0, 2.0], c: [0.35, 0.55, 1.0, 0.9] },
        ]);
        let grid = device.create_buffer(&wgpu::BufferDescriptor {
            label: None,
            size: (lines.len() * std::mem::size_of::<LineV>()) as u64,
            usage: wgpu::BufferUsages::VERTEX | wgpu::BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });
        queue.write_buffer(&grid, 0, bytemuck::cast_slice(&lines));

        let (mesh_pipe, line_pipe, bg_pipe) = build_pipelines(&device, &layout, &shader, format, 4);
        let (depth, color_ms) = make_targets(&device, &config, 4);
        Renderer {
            surface,
            device,
            queue,
            config,
            info,
            msaa: 4,
            mesh_pipe,
            line_pipe,
            bg_pipe,
            bgl,
            ubuf,
            inst_buf,
            inst_cap,
            grid,
            grid_n: lines.len() as u32,
            meshes: HashMap::new(),
            depth,
            color_ms,
            shader,
            layout,
            scale: 1.0,
        }
    }

    pub fn resize(&mut self, w: u32, h: u32) {
        let (w, h) = (w.max(1), h.max(1));
        if (w, h) == (self.config.width, self.config.height) {
            return;
        }
        self.config.width = w;
        self.config.height = h;
        self.surface.configure(&self.device, &self.config);
        self.rebuild_targets();
    }

    fn rebuild_targets(&mut self) {
        let (d, c) = make_targets(&self.device, &self.config, self.msaa);
        self.depth = d;
        self.color_ms = c;
    }

    /// Change MSAA sample count (1, 2 or 4): used by the load governor and settings.
    pub fn set_msaa(&mut self, n: u32) {
        let n = if n >= 4 { 4 } else if n >= 2 { 2 } else { 1 };
        if n == self.msaa {
            return;
        }
        self.msaa = n;
        let (m, l, b) = build_pipelines(&self.device, &self.layout, &self.shader, self.config.format, n);
        self.mesh_pipe = m;
        self.line_pipe = l;
        self.bg_pipe = b;
        self.rebuild_targets();
    }

    fn upload_meshes(&mut self, scene: &mut Scene) {
        for i in scene.dirty_meshes.drain(..) {
            let Some(m) = scene.meshes.get(i) else { continue };
            let v: Vec<Vert> = m.pos.iter().zip(&m.nrm).map(|(p, n)| Vert { p: *p, n: *n }).collect();
            let vb = self.device.create_buffer(&wgpu::BufferDescriptor {
                label: None,
                size: (v.len().max(1) * std::mem::size_of::<Vert>()) as u64,
                usage: wgpu::BufferUsages::VERTEX | wgpu::BufferUsages::COPY_DST,
                mapped_at_creation: false,
            });
            self.queue.write_buffer(&vb, 0, bytemuck::cast_slice(&v));
            let ib = self.device.create_buffer(&wgpu::BufferDescriptor {
                label: None,
                size: (m.idx.len().max(1) * 4) as u64,
                usage: wgpu::BufferUsages::INDEX | wgpu::BufferUsages::COPY_DST,
                mapped_at_creation: false,
            });
            self.queue.write_buffer(&ib, 0, bytemuck::cast_slice(&m.idx));
            self.meshes.insert(i, GpuMesh { vb, ib, n: m.idx.len() as u32 });
        }
        // drop VRAM of meshes removed by Scene::clear
        let live = scene.meshes.len();
        self.meshes.retain(|k, _| *k < live);
    }

    pub fn render(&mut self, scene: &mut Scene, cam: &crate::scene::Camera, time: f32) {
        self.upload_meshes(scene);
        let aspect = self.config.width as f32 / self.config.height as f32;
        let eye = cam.eye();
        let g = Globals {
            vp: cam.view_proj(aspect).to_cols_array_2d(),
            cam: [eye.x, eye.y, eye.z, 1.0],
            light: [0.45, -0.35, 0.85, 0.0],
            misc: [time, aspect, 60.0, 0.0],
        };
        self.queue.write_buffer(&self.ubuf, 0, bytemuck::bytes_of(&g));

        // one instanced draw per mesh
        let mut by_mesh: Vec<(usize, Vec<Inst>)> = vec![];
        for n in &scene.nodes {
            let Some(mi) = n.mesh else { continue };
            let inst = Inst {
                m: scene.geom_world(n.id).to_cols_array_2d(),
                color: [n.color[0], n.color[1], n.color[2], 1.0],
                mat: [n.rough, n.metal, if scene.selected == Some(n.id) { 1.0 } else { 0.0 }, 0.0],
            };
            match by_mesh.iter_mut().find(|(k, _)| *k == mi) {
                Some((_, v)) => v.push(inst),
                None => by_mesh.push((mi, vec![inst])),
            }
        }
        let all: Vec<Inst> = by_mesh.iter().flat_map(|(_, v)| v.iter().copied()).collect();
        if all.len() as u64 > self.inst_cap {
            self.inst_cap = (all.len() as u64).next_power_of_two();
            self.inst_buf = self.device.create_buffer(&wgpu::BufferDescriptor {
                label: None,
                size: self.inst_cap * std::mem::size_of::<Inst>() as u64,
                usage: wgpu::BufferUsages::VERTEX | wgpu::BufferUsages::COPY_DST,
                mapped_at_creation: false,
            });
        }
        if !all.is_empty() {
            self.queue.write_buffer(&self.inst_buf, 0, bytemuck::cast_slice(&all));
        }

        let frame = match self.surface.get_current_texture() {
            wgpu::CurrentSurfaceTexture::Success(f) | wgpu::CurrentSurfaceTexture::Suboptimal(f) => f,
            wgpu::CurrentSurfaceTexture::Outdated | wgpu::CurrentSurfaceTexture::Lost => {
                self.surface.configure(&self.device, &self.config);
                return;
            }
            _ => return,
        };
        let view = frame.texture.create_view(&Default::default());
        let mut enc = self.device.create_command_encoder(&Default::default());
        {
            let (target, resolve) = match &self.color_ms {
                Some(ms) => (ms, Some(&view)),
                None => (&view, None),
            };
            let mut pass = enc.begin_render_pass(&wgpu::RenderPassDescriptor {
                label: None,
                color_attachments: &[Some(wgpu::RenderPassColorAttachment {
                    view: target,
                    depth_slice: None,
                    resolve_target: resolve,
                    ops: wgpu::Operations {
                        load: wgpu::LoadOp::Clear(wgpu::Color::BLACK),
                        store: if self.msaa > 1 { wgpu::StoreOp::Discard } else { wgpu::StoreOp::Store },
                    },
                })],
                depth_stencil_attachment: Some(wgpu::RenderPassDepthStencilAttachment {
                    view: &self.depth,
                    depth_ops: Some(wgpu::Operations { load: wgpu::LoadOp::Clear(1.0), store: wgpu::StoreOp::Discard }),
                    stencil_ops: None,
                }),
                timestamp_writes: None,
                occlusion_query_set: None,
                multiview_mask: None,
            });
            pass.set_bind_group(0, &self.bgl, &[]);
            pass.set_pipeline(&self.bg_pipe);
            pass.draw(0..3, 0..1);
            pass.set_pipeline(&self.line_pipe);
            pass.set_vertex_buffer(0, self.grid.slice(..));
            pass.draw(0..self.grid_n, 0..1);
            pass.set_pipeline(&self.mesh_pipe);
            let mut first = 0u32;
            for (mi, v) in &by_mesh {
                if let Some(gm) = self.meshes.get(mi) {
                    pass.set_vertex_buffer(0, gm.vb.slice(..));
                    pass.set_vertex_buffer(1, self.inst_buf.slice(..));
                    pass.set_index_buffer(gm.ib.slice(..), wgpu::IndexFormat::Uint32);
                    pass.draw_indexed(0..gm.n, 0, first..first + v.len() as u32);
                }
                first += v.len() as u32;
            }
        }
        self.queue.submit(Some(enc.finish()));
        self.queue.present(frame);
    }
}

fn make_targets(device: &wgpu::Device, c: &wgpu::SurfaceConfiguration, msaa: u32) -> (wgpu::TextureView, Option<wgpu::TextureView>) {
    let size = wgpu::Extent3d { width: c.width, height: c.height, depth_or_array_layers: 1 };
    let mk = |format, label| {
        device
            .create_texture(&wgpu::TextureDescriptor {
                label: Some(label),
                size,
                mip_level_count: 1,
                sample_count: msaa,
                dimension: wgpu::TextureDimension::D2,
                format,
                usage: wgpu::TextureUsages::RENDER_ATTACHMENT,
                view_formats: &[],
            })
            .create_view(&Default::default())
    };
    (mk(wgpu::TextureFormat::Depth32Float, "depth"), (msaa > 1).then(|| mk(c.format, "msaa")))
}

fn build_pipelines(
    device: &wgpu::Device,
    layout: &wgpu::PipelineLayout,
    shader: &wgpu::ShaderModule,
    format: wgpu::TextureFormat,
    msaa: u32,
) -> (wgpu::RenderPipeline, wgpu::RenderPipeline, wgpu::RenderPipeline) {
    let ms = wgpu::MultisampleState { count: msaa, mask: !0, alpha_to_coverage_enabled: false };
    let depth = |write: bool, cmp: wgpu::CompareFunction| wgpu::DepthStencilState {
        format: wgpu::TextureFormat::Depth32Float,
        depth_write_enabled: Some(write),
        depth_compare: Some(cmp),
        stencil: Default::default(),
        bias: Default::default(),
    };
    let vert_attrs = wgpu::vertex_attr_array![0 => Float32x3, 1 => Float32x3];
    let inst_attrs = wgpu::vertex_attr_array![2 => Float32x4, 3 => Float32x4, 4 => Float32x4, 5 => Float32x4, 6 => Float32x4, 7 => Float32x4];
    let line_attrs = wgpu::vertex_attr_array![0 => Float32x3, 1 => Float32x4];
    let target = |b| [Some(wgpu::ColorTargetState { format, blend: b, write_mask: wgpu::ColorWrites::ALL })];

    let mesh_bufs = [
        Some(wgpu::VertexBufferLayout { array_stride: 24, step_mode: wgpu::VertexStepMode::Vertex, attributes: &vert_attrs }),
        Some(wgpu::VertexBufferLayout { array_stride: 96, step_mode: wgpu::VertexStepMode::Instance, attributes: &inst_attrs }),
    ];
    let mesh = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
        label: Some("mesh"),
        layout: Some(layout),
        vertex: wgpu::VertexState { module: shader, entry_point: Some("vs_mesh"), compilation_options: Default::default(), buffers: &mesh_bufs },
        fragment: Some(wgpu::FragmentState {
            module: shader,
            entry_point: Some("fs_mesh"),
            compilation_options: Default::default(),
            targets: &target(None),
        }),
        primitive: wgpu::PrimitiveState { cull_mode: None, ..Default::default() },
        depth_stencil: Some(depth(true, wgpu::CompareFunction::Less)),
        multisample: ms,
        multiview_mask: None,
        cache: None,
    });
    let line_bufs = [Some(wgpu::VertexBufferLayout { array_stride: 28, step_mode: wgpu::VertexStepMode::Vertex, attributes: &line_attrs })];
    let line = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
        label: Some("line"),
        layout: Some(layout),
        vertex: wgpu::VertexState { module: shader, entry_point: Some("vs_line"), compilation_options: Default::default(), buffers: &line_bufs },
        fragment: Some(wgpu::FragmentState {
            module: shader,
            entry_point: Some("fs_line"),
            compilation_options: Default::default(),
            targets: &target(Some(wgpu::BlendState::ALPHA_BLENDING)),
        }),
        primitive: wgpu::PrimitiveState { topology: wgpu::PrimitiveTopology::LineList, ..Default::default() },
        depth_stencil: Some(depth(false, wgpu::CompareFunction::LessEqual)),
        multisample: ms,
        multiview_mask: None,
        cache: None,
    });
    let bg = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
        label: Some("bg"),
        layout: Some(layout),
        vertex: wgpu::VertexState { module: shader, entry_point: Some("vs_bg"), compilation_options: Default::default(), buffers: &[] },
        fragment: Some(wgpu::FragmentState {
            module: shader,
            entry_point: Some("fs_bg"),
            compilation_options: Default::default(),
            targets: &target(None),
        }),
        primitive: Default::default(),
        depth_stencil: Some(depth(false, wgpu::CompareFunction::Always)),
        multisample: ms,
        multiview_mask: None,
        cache: None,
    });
    (mesh, line, bg)
}
