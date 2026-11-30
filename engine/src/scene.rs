// Scene model: nodes (URDF-style links), joints, meshes, camera, picking.
use glam::{EulerRot, Mat4, Quat, Vec3};
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};

#[derive(Clone, Serialize, Deserialize, Debug)]
pub struct Joint {
    pub kind: String, // fixed | revolute | continuous | prismatic
    pub axis: [f32; 3],
    pub lower: f32,
    pub upper: f32,
    pub value: f32,
}
impl Default for Joint {
    fn default() -> Self {
        Joint { kind: "fixed".into(), axis: [0.0, 0.0, 1.0], lower: -3.14159, upper: 3.14159, value: 0.0 }
    }
}

#[derive(Clone, Serialize, Deserialize, Debug)]
pub struct Node {
    pub id: u32,
    pub name: String,
    pub parent: Option<u32>,
    pub geom: String, // box | cylinder | sphere | mesh
    pub mesh: Option<usize>,
    pub pos: [f32; 3],
    pub rot: [f32; 3], // roll, pitch, yaw (radians)
    pub scale: [f32; 3],
    pub gpos: [f32; 3], // visual offset inside the link frame
    pub grot: [f32; 3],
    pub color: [f32; 3],
    pub rough: f32,
    pub metal: f32,
    pub mass: f32,
    pub joint: Joint,
}

#[derive(Clone, Debug, Default)]
pub struct MeshData {
    pub name: String,
    pub pos: Vec<[f32; 3]>,
    pub nrm: Vec<[f32; 3]>,
    pub idx: Vec<u32>,
    pub bmin: [f32; 3],
    pub bmax: [f32; 3],
}

impl MeshData {
    pub fn finish(mut self) -> Self {
        if self.nrm.len() != self.pos.len() {
            self.compute_flat();
        }
        let mut mn = [f32::MAX; 3];
        let mut mx = [f32::MIN; 3];
        for p in &self.pos {
            for k in 0..3 {
                mn[k] = mn[k].min(p[k]);
                mx[k] = mx[k].max(p[k]);
            }
        }
        if self.pos.is_empty() {
            mn = [0.0; 3];
            mx = [0.0; 3];
        }
        self.bmin = mn;
        self.bmax = mx;
        self
    }
    /// Unweld vertices and give each triangle its face normal (CAD-style flat shading).
    pub fn compute_flat(&mut self) {
        let mut p = Vec::with_capacity(self.idx.len());
        let mut n = Vec::with_capacity(self.idx.len());
        let mut idx = Vec::with_capacity(self.idx.len());
        for t in self.idx.chunks_exact(3) {
            let (a, b, c) = (self.pos[t[0] as usize], self.pos[t[1] as usize], self.pos[t[2] as usize]);
            let nv = (Vec3::from(b) - Vec3::from(a)).cross(Vec3::from(c) - Vec3::from(a)).normalize_or_zero();
            for v in [a, b, c] {
                idx.push(p.len() as u32);
                p.push(v);
                n.push(nv.to_array());
            }
        }
        self.pos = p;
        self.nrm = n;
        self.idx = idx;
    }
    pub fn triangles(&self) -> usize {
        self.idx.len() / 3
    }
}

pub fn unit_box() -> MeshData {
    let mut m = MeshData { name: "box".into(), ..Default::default() };
    let faces: [([f32; 3], [f32; 3], [f32; 3]); 6] = [
        ([1.0, 0.0, 0.0], [0.0, 1.0, 0.0], [0.0, 0.0, 1.0]),
        ([-1.0, 0.0, 0.0], [0.0, 0.0, 1.0], [0.0, 1.0, 0.0]),
        ([0.0, 1.0, 0.0], [0.0, 0.0, 1.0], [1.0, 0.0, 0.0]),
        ([0.0, -1.0, 0.0], [1.0, 0.0, 0.0], [0.0, 0.0, 1.0]),
        ([0.0, 0.0, 1.0], [1.0, 0.0, 0.0], [0.0, 1.0, 0.0]),
        ([0.0, 0.0, -1.0], [0.0, 1.0, 0.0], [1.0, 0.0, 0.0]),
    ];
    for (n, u, v) in faces {
        let (n3, u3, v3) = (Vec3::from(n), Vec3::from(u), Vec3::from(v));
        let b = m.pos.len() as u32;
        for (su, sv) in [(-1.0, -1.0), (1.0, -1.0), (1.0, 1.0), (-1.0, 1.0)] {
            m.pos.push((n3 * 0.5 + u3 * 0.5 * su + v3 * 0.5 * sv).to_array());
            m.nrm.push(n);
        }
        m.idx.extend([b, b + 1, b + 2, b, b + 2, b + 3]);
    }
    m.finish()
}

pub fn unit_sphere() -> MeshData {
    let (seg, rings) = (32u32, 16u32);
    let mut m = MeshData { name: "sphere".into(), ..Default::default() };
    for r in 0..=rings {
        let th = std::f32::consts::PI * r as f32 / rings as f32;
        for s in 0..=seg {
            let ph = std::f32::consts::TAU * s as f32 / seg as f32;
            let n = Vec3::new(th.sin() * ph.cos(), th.sin() * ph.sin(), th.cos());
            m.pos.push((n * 0.5).to_array());
            m.nrm.push(n.to_array());
        }
    }
    for r in 0..rings {
        for s in 0..seg {
            let a = r * (seg + 1) + s;
            let b = a + seg + 1;
            m.idx.extend([a, a + 1, b, a + 1, b + 1, b]);
        }
    }
    m.finish()
}

pub fn unit_cylinder() -> MeshData {
    let seg = 40u32;
    let mut m = MeshData { name: "cylinder".into(), ..Default::default() };
    for s in 0..=seg {
        let a = std::f32::consts::TAU * s as f32 / seg as f32;
        let (c, sn) = (a.cos(), a.sin());
        m.pos.push([0.5 * c, 0.5 * sn, -0.5]);
        m.nrm.push([c, sn, 0.0]);
        m.pos.push([0.5 * c, 0.5 * sn, 0.5]);
        m.nrm.push([c, sn, 0.0]);
    }
    for s in 0..seg {
        let i = s * 2;
        m.idx.extend([i, i + 2, i + 1, i + 1, i + 2, i + 3]);
    }
    for (z, nz) in [(0.5f32, 1.0f32), (-0.5, -1.0)] {
        let c0 = m.pos.len() as u32;
        m.pos.push([0.0, 0.0, z]);
        m.nrm.push([0.0, 0.0, nz]);
        for s in 0..=seg {
            let a = std::f32::consts::TAU * s as f32 / seg as f32;
            m.pos.push([0.5 * a.cos(), 0.5 * a.sin(), z]);
            m.nrm.push([0.0, 0.0, nz]);
        }
        for s in 0..seg {
            if nz > 0.0 {
                m.idx.extend([c0, c0 + 1 + s, c0 + 2 + s]);
            } else {
                m.idx.extend([c0, c0 + 2 + s, c0 + 1 + s]);
            }
        }
    }
    m.finish()
}

pub fn rpy_quat(r: [f32; 3]) -> Quat {
    Quat::from_euler(EulerRot::ZYX, r[2], r[1], r[0])
}

impl Node {
    pub fn new(id: u32, name: &str, geom: &str) -> Node {
        Node {
            id,
            name: name.into(),
            parent: None,
            geom: geom.into(),
            mesh: None,
            pos: [0.0; 3],
            rot: [0.0; 3],
            scale: [1.0; 3],
            gpos: [0.0; 3],
            grot: [0.0; 3],
            color: [0.62, 0.70, 0.86],
            rough: 0.45,
            metal: 0.1,
            mass: 1.0,
            joint: Joint::default(),
        }
    }
    pub fn local(&self) -> Mat4 {
        let mut m = Mat4::from_rotation_translation(rpy_quat(self.rot), Vec3::from(self.pos));
        let v = self.joint.value;
        let axis = Vec3::from(self.joint.axis).normalize_or(Vec3::Z);
        match self.joint.kind.as_str() {
            "revolute" | "continuous" => m *= Mat4::from_axis_angle(axis, v),
            "prismatic" => m *= Mat4::from_translation(axis * v),
            _ => {}
        }
        m
    }
    pub fn geom_local(&self) -> Mat4 {
        Mat4::from_rotation_translation(rpy_quat(self.grot), Vec3::from(self.gpos)) * Mat4::from_scale(Vec3::from(self.scale))
    }
}

pub struct Scene {
    pub nodes: Vec<Node>,
    pub meshes: Vec<MeshData>, // 0 box, 1 cylinder, 2 sphere, then imported
    pub next_id: u32,
    pub selected: Option<u32>,
    pub dirty_meshes: Vec<usize>,
    pub project_path: Option<String>,
}

impl Scene {
    pub fn new() -> Scene {
        Scene {
            nodes: vec![],
            meshes: vec![unit_box(), unit_cylinder(), unit_sphere()],
            next_id: 1,
            selected: None,
            dirty_meshes: vec![0, 1, 2],
            project_path: None,
        }
    }
    pub fn clear(&mut self) {
        self.nodes.clear();
        self.meshes.truncate(3);
        self.selected = None;
        self.next_id = 1;
    }
    pub fn get(&self, id: u32) -> Option<&Node> {
        self.nodes.iter().find(|n| n.id == id)
    }
    pub fn get_mut(&mut self, id: u32) -> Option<&mut Node> {
        self.nodes.iter_mut().find(|n| n.id == id)
    }
    pub fn add_mesh(&mut self, m: MeshData) -> usize {
        self.meshes.push(m);
        self.dirty_meshes.push(self.meshes.len() - 1);
        self.meshes.len() - 1
    }
    pub fn add_node(&mut self, mut n: Node) -> u32 {
        n.id = self.next_id;
        self.next_id += 1;
        if n.geom != "mesh" {
            n.mesh = Some(match n.geom.as_str() {
                "cylinder" => 1,
                "sphere" => 2,
                _ => 0,
            });
        }
        let id = n.id;
        self.nodes.push(n);
        id
    }
    pub fn unique_name(&self, base: &str) -> String {
        if !self.nodes.iter().any(|n| n.name == base) {
            return base.into();
        }
        (2..).map(|i| format!("{base}_{i}")).find(|c| !self.nodes.iter().any(|n| &n.name == c)).unwrap()
    }
    pub fn delete(&mut self, id: u32) {
        let mut kill = vec![id];
        let mut i = 0;
        while i < kill.len() {
            let cur = kill[i];
            kill.extend(self.nodes.iter().filter(|n| n.parent == Some(cur)).map(|n| n.id));
            i += 1;
        }
        self.nodes.retain(|n| !kill.contains(&n.id));
        if self.selected.map_or(false, |s| kill.contains(&s)) {
            self.selected = None;
        }
    }
    pub fn world(&self, id: u32) -> Mat4 {
        let mut chain = vec![];
        let mut cur = Some(id);
        while let Some(c) = cur {
            match self.get(c) {
                Some(n) => {
                    chain.push(n);
                    cur = n.parent;
                    if chain.len() > 256 {
                        break;
                    }
                }
                None => break,
            }
        }
        chain.iter().rev().fold(Mat4::IDENTITY, |acc, n| acc * n.local())
    }
    pub fn geom_world(&self, id: u32) -> Mat4 {
        self.world(id) * self.get(id).map(|n| n.geom_local()).unwrap_or(Mat4::IDENTITY)
    }
    pub fn bounds(&self) -> Option<(Vec3, Vec3)> {
        let (mut mn, mut mx) = (Vec3::splat(f32::MAX), Vec3::splat(f32::MIN));
        let mut any = false;
        for n in &self.nodes {
            let Some(mi) = n.mesh else { continue };
            let m = &self.meshes[mi];
            let w = self.geom_world(n.id);
            for c in 0..8 {
                let p = Vec3::new(
                    if c & 1 == 0 { m.bmin[0] } else { m.bmax[0] },
                    if c & 2 == 0 { m.bmin[1] } else { m.bmax[1] },
                    if c & 4 == 0 { m.bmin[2] } else { m.bmax[2] },
                );
                let q = w.transform_point3(p);
                mn = mn.min(q);
                mx = mx.max(q);
                any = true;
            }
        }
        any.then_some((mn, mx))
    }
    /// Closest node hit by a world-space ray (slab test in each node's local box).
    pub fn pick(&self, o: Vec3, d: Vec3) -> Option<u32> {
        let mut best: Option<(f32, u32)> = None;
        for n in &self.nodes {
            let Some(mi) = n.mesh else { continue };
            let m = &self.meshes[mi];
            let inv = self.geom_world(n.id).inverse();
            let (lo, ld) = (inv.transform_point3(o), inv.transform_vector3(d));
            let (mut t0, mut t1) = (0.0f32, f32::MAX);
            let mut ok = true;
            for k in 0..3 {
                if ld[k].abs() < 1e-9 {
                    if lo[k] < m.bmin[k] || lo[k] > m.bmax[k] {
                        ok = false;
                        break;
                    }
                } else {
                    let (a, b) = ((m.bmin[k] - lo[k]) / ld[k], (m.bmax[k] - lo[k]) / ld[k]);
                    t0 = t0.max(a.min(b));
                    t1 = t1.min(a.max(b));
                }
            }
            if ok && t0 <= t1 && best.map_or(true, |(bt, _)| t0 < bt) {
                best = Some((t0, n.id));
            }
        }
        best.map(|b| b.1)
    }
    pub fn to_json(&self) -> Value {
        let nodes: Vec<Value> = self
            .nodes
            .iter()
            .map(|n| {
                let deg = |a: [f32; 3]| [a[0].to_degrees(), a[1].to_degrees(), a[2].to_degrees()];
                json!({
                    "id": n.id, "name": n.name, "parent": n.parent, "geom": n.geom,
                    "pos": n.pos, "rot": deg(n.rot), "scale": n.scale, "color": n.color,
                    "rough": n.rough, "metal": n.metal, "mass": n.mass,
                    "joint": n.joint,
                    "tris": n.mesh.map(|m| self.meshes[m].triangles()).unwrap_or(0),
                })
            })
            .collect();
        json!({ "t": "scene", "nodes": nodes, "selected": self.selected, "project": self.project_path })
    }
}

pub struct Camera {
    pub target: Vec3,
    pub dist: f32,
    pub yaw: f32,
    pub pitch: f32,
}
impl Camera {
    pub fn new() -> Camera {
        Camera { target: Vec3::new(0.0, 0.0, 0.4), dist: 4.5, yaw: -0.8, pitch: 0.5 }
    }
    pub fn eye(&self) -> Vec3 {
        self.target
            + self.dist * Vec3::new(self.pitch.cos() * self.yaw.cos(), self.pitch.cos() * self.yaw.sin(), self.pitch.sin())
    }
    pub fn view_proj(&self, aspect: f32) -> Mat4 {
        let view = look_at_rh(self.eye(), self.target, Vec3::Z);
        let proj = perspective_rh(45f32.to_radians(), aspect.max(0.01), (self.dist * 0.02).max(0.01), self.dist * 200.0 + 100.0);
        proj * view
    }
    pub fn orbit(&mut self, dx: f32, dy: f32) {
        self.yaw -= dx * 0.008;
        self.pitch = (self.pitch + dy * 0.008).clamp(-1.5, 1.5);
    }
    pub fn pan(&mut self, dx: f32, dy: f32) {
        let fwd = (self.target - self.eye()).normalize();
        let right = fwd.cross(Vec3::Z).normalize_or_zero();
        let up = right.cross(fwd);
        let s = self.dist * 0.0016;
        self.target += (-right * dx + up * dy) * s;
    }
    pub fn zoom(&mut self, ticks: f32) {
        self.dist = (self.dist * (1.0 - ticks * 0.1)).clamp(0.05, 2000.0);
    }
    pub fn preset(&mut self, name: &str) {
        let (y, p) = match name {
            "front" => (-std::f32::consts::FRAC_PI_2, 0.0),
            "right" => (0.0, 0.0),
            "top" => (-std::f32::consts::FRAC_PI_2, 1.5),
            _ => (-0.8, 0.5),
        };
        self.yaw = y;
        self.pitch = p;
    }
    pub fn frame(&mut self, b: Option<(Vec3, Vec3)>) {
        if let Some((mn, mx)) = b {
            self.target = (mn + mx) * 0.5;
            self.dist = ((mx - mn).length() * 1.1).max(0.5);
        }
    }
    pub fn ray(&self, aspect: f32, nx: f32, ny: f32) -> (Vec3, Vec3) {
        let inv = self.view_proj(aspect).inverse();
        let a = inv.project_point3(Vec3::new(nx, ny, 0.0));
        let b = inv.project_point3(Vec3::new(nx, ny, 1.0));
        (a, (b - a).normalize())
    }
}

fn look_at_rh(eye: Vec3, center: Vec3, up: Vec3) -> Mat4 {
    let f = (center - eye).normalize();
    let s = f.cross(up).normalize();
    let u = s.cross(f);
    Mat4::from_cols(
        glam::Vec4::new(s.x, u.x, -f.x, 0.0),
        glam::Vec4::new(s.y, u.y, -f.y, 0.0),
        glam::Vec4::new(s.z, u.z, -f.z, 0.0),
        glam::Vec4::new(-s.dot(eye), -u.dot(eye), f.dot(eye), 1.0),
    )
}

/// Right-handed perspective with 0..1 depth (wgpu/D3D convention).
fn perspective_rh(fovy: f32, aspect: f32, near: f32, far: f32) -> Mat4 {
    let f = 1.0 / (fovy * 0.5).tan();
    Mat4::from_cols(
        glam::Vec4::new(f / aspect, 0.0, 0.0, 0.0),
        glam::Vec4::new(0.0, f, 0.0, 0.0),
        glam::Vec4::new(0.0, 0.0, far / (near - far), -1.0),
        glam::Vec4::new(0.0, 0.0, near * far / (near - far), 0.0),
    )
}
