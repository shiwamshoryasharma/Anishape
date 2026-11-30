// File formats: .anishape, URDF, STL, OBJ, glTF/GLB, DAE (Collada), USDA.
use crate::scene::{rpy_quat, Joint, MeshData, Node, Scene};
use glam::{Mat4, Vec3};
use quick_xml::events::Event;
use quick_xml::Reader;
use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::fmt::Write as _;
use std::path::{Path, PathBuf};

type R<T> = Result<T, String>;
fn e<E: std::fmt::Display>(x: E) -> String {
    x.to_string()
}

/// A parsed mesh plus an optional name and colour.
pub struct Part {
    pub name: String,
    pub mesh: MeshData,
    pub color: Option<[f32; 3]>,
}

// ---------- tiny XML DOM ----------
#[derive(Default, Debug)]
pub struct El {
    pub name: String,
    pub attrs: HashMap<String, String>,
    pub text: String,
    pub kids: Vec<El>,
}
impl El {
    pub fn attr(&self, k: &str) -> Option<&str> {
        self.attrs.get(k).map(|s| s.as_str())
    }
    pub fn kid(&self, n: &str) -> Option<&El> {
        self.kids.iter().find(|k| k.name == n)
    }
    pub fn kids_named<'a>(&'a self, n: &'a str) -> impl Iterator<Item = &'a El> {
        self.kids.iter().filter(move |k| k.name == n)
    }
    pub fn find_all<'a>(&'a self, n: &str, out: &mut Vec<&'a El>) {
        for k in &self.kids {
            if k.name == n {
                out.push(k);
            }
            k.find_all(n, out);
        }
    }
}
pub fn parse_xml(text: &str) -> R<El> {
    let mut rd = Reader::from_str(text);
    let mut stack: Vec<El> = vec![El::default()];
    let mk = |s: &quick_xml::events::BytesStart| {
        let name = s.local_name().as_ref().to_string();
        let mut attrs = HashMap::new();
        for a in s.attributes().flatten() {
            attrs.insert(a.key.local_name().as_ref().to_string(), a.value.to_string());
        }
        El { name, attrs, ..Default::default() }
    };
    loop {
        match rd.read_event().map_err(e)? {
            Event::Start(s) => stack.push(mk(&s)),
            Event::Empty(s) => stack.last_mut().unwrap().kids.push(mk(&s)),
            Event::Text(t) => stack.last_mut().unwrap().text.push_str(&t.xml10_content()),
            Event::End(_) => {
                let done = stack.pop().ok_or("xml underflow")?;
                stack.last_mut().ok_or("xml underflow")?.kids.push(done);
            }
            Event::Eof => break,
            _ => {}
        }
    }
    let mut root = stack.pop().ok_or("empty xml")?;
    if root.kids.len() == 1 { Ok(root.kids.remove(0)) } else { Err("xml needs one root".into()) }
}
fn floats(s: &str) -> Vec<f32> {
    s.split(|c: char| c.is_whitespace() || c == ',' || c == '(' || c == ')' || c == '[' || c == ']').filter(|t| !t.is_empty()).filter_map(|t| t.parse().ok()).collect()
}
fn v3(s: Option<&str>, d: [f32; 3]) -> [f32; 3] {
    match s.map(floats) {
        Some(v) if v.len() >= 3 => [v[0], v[1], v[2]],
        _ => d,
    }
}

// ---------- mesh readers ----------
pub fn read_stl(path: &Path) -> R<MeshData> {
    let b = std::fs::read(path).map_err(e)?;
    let mut m = MeshData { name: stem(path), ..Default::default() };
    let bin = b.len() >= 84 && {
        let n = u32::from_le_bytes([b[80], b[81], b[82], b[83]]) as usize;
        84 + n * 50 == b.len()
    };
    if bin {
        let n = u32::from_le_bytes([b[80], b[81], b[82], b[83]]) as usize;
        for i in 0..n {
            let o = 84 + i * 50 + 12;
            for v in 0..3 {
                let q = o + v * 12;
                let f = |k: usize| f32::from_le_bytes([b[q + k], b[q + k + 1], b[q + k + 2], b[q + k + 3]]);
                m.idx.push(m.pos.len() as u32);
                m.pos.push([f(0), f(4), f(8)]);
            }
        }
    } else {
        for line in String::from_utf8_lossy(&b).lines() {
            let l = line.trim();
            if let Some(r) = l.strip_prefix("vertex") {
                let v = floats(r);
                if v.len() >= 3 {
                    m.idx.push(m.pos.len() as u32);
                    m.pos.push([v[0], v[1], v[2]]);
                }
            }
        }
    }
    if m.pos.is_empty() {
        return Err("STL has no triangles".into());
    }
    m.compute_flat();
    Ok(m.finish())
}

pub fn read_obj(path: &Path) -> R<MeshData> {
    let (models, _) = tobj::load_obj(path, &tobj::LoadOptions { triangulate: true, single_index: true, ..Default::default() }).map_err(e)?;
    let mut m = MeshData { name: stem(path), ..Default::default() };
    let all_nrm = models.iter().all(|o| !o.mesh.normals.is_empty());
    for o in &models {
        let base = m.pos.len() as u32;
        for p in o.mesh.positions.chunks_exact(3) {
            m.pos.push([p[0], p[1], p[2]]);
        }
        if all_nrm {
            for p in o.mesh.normals.chunks_exact(3) {
                m.nrm.push([p[0], p[1], p[2]]);
            }
        }
        m.idx.extend(o.mesh.indices.iter().map(|i| i + base));
    }
    if m.idx.is_empty() {
        return Err("OBJ has no faces".into());
    }
    if !all_nrm {
        m.nrm.clear();
    }
    Ok(m.finish())
}

pub fn read_gltf(path: &Path) -> R<Vec<Part>> {
    let g = gltf::Gltf::open(path).map_err(e)?;
    let bufs = gltf::import_buffers(&g.document, path.parent(), g.blob.clone()).map_err(e)?;
    let z_up = Mat4::from_rotation_x(std::f32::consts::FRAC_PI_2);
    let mut parts = vec![];
    fn walk(n: gltf::Node, parent: Mat4, bufs: &[gltf::buffer::Data], out: &mut Vec<Part>) {
        let w = parent * Mat4::from_cols_array_2d(&n.transform().matrix());
        if let Some(mesh) = n.mesh() {
            for (pi, p) in mesh.primitives().enumerate() {
                if p.mode() != gltf::mesh::Mode::Triangles {
                    continue;
                }
                let r = p.reader(|b| Some(&bufs[b.index()].0[..]));
                let Some(pos) = r.read_positions() else { continue };
                let mut m = MeshData { name: mesh.name().unwrap_or("mesh").into(), ..Default::default() };
                m.pos = pos.map(|v| w.transform_point3(Vec3::from(v)).to_array()).collect();
                if let Some(ns) = r.read_normals() {
                    m.nrm = ns.map(|v| w.transform_vector3(Vec3::from(v)).normalize_or_zero().to_array()).collect();
                }
                m.idx = match r.read_indices() {
                    Some(i) => i.into_u32().collect(),
                    None => (0..m.pos.len() as u32).collect(),
                };
                let c = p.material().pbr_metallic_roughness().base_color_factor();
                let name = format!("{}{}", mesh.name().unwrap_or("mesh"), if pi > 0 { format!("_{pi}") } else { String::new() });
                out.push(Part { name, mesh: m.finish(), color: Some([c[0], c[1], c[2]]) });
            }
        }
        for c in n.children() {
            walk(c, w, bufs, out);
        }
    }
    for s in g.document.scenes() {
        for n in s.nodes() {
            walk(n, z_up, &bufs, &mut parts);
        }
    }
    if parts.is_empty() {
        return Err("glTF has no triangle meshes".into());
    }
    Ok(parts)
}

pub fn read_dae(path: &Path) -> R<MeshData> {
    let root = parse_xml(&std::fs::read_to_string(path).map_err(e)?)?;
    let unit = root.kid("asset").and_then(|a| a.kid("unit")).and_then(|u| u.attr("meter")).and_then(|s| s.parse::<f32>().ok()).unwrap_or(1.0);
    let y_up = root.kid("asset").and_then(|a| a.kid("up_axis")).map_or(true, |u| u.text.trim() != "Z_UP");
    let mut geoms = vec![];
    root.find_all("mesh", &mut geoms);
    let mut out = MeshData { name: stem(path), ..Default::default() };
    for mesh in geoms {
        let mut srcs: HashMap<&str, Vec<f32>> = HashMap::new();
        for s in mesh.kids_named("source") {
            if let (Some(id), Some(fa)) = (s.attr("id"), s.kid("float_array")) {
                srcs.insert(id, floats(&fa.text));
            }
        }
        let vert = mesh.kid("vertices");
        let vid = vert.and_then(|v| v.attr("id"));
        let pos_src = vert.and_then(|v| v.kids_named("input").find(|i| i.attr("semantic") == Some("POSITION"))).and_then(|i| i.attr("source")).map(|s| s.trim_start_matches('#'));
        let Some(pos) = pos_src.and_then(|s| srcs.get(s)) else { continue };
        for prim in mesh.kids.iter().filter(|k| matches!(k.name.as_str(), "triangles" | "polylist" | "polygons")) {
            let inputs: Vec<&El> = prim.kids_named("input").collect();
            let stride = inputs.iter().filter_map(|i| i.attr("offset")?.parse::<usize>().ok()).max().map_or(1, |m| m + 1);
            let voff = inputs
                .iter()
                .find(|i| i.attr("semantic") == Some("VERTEX") && i.attr("source").map(|s| s.trim_start_matches('#')) == vid)
                .and_then(|i| i.attr("offset")?.parse::<usize>().ok())
                .unwrap_or(0);
            let ints = |s: &str| s.split_whitespace().filter_map(|t| t.parse::<usize>().ok()).collect::<Vec<_>>();
            let mut face_lists: Vec<Vec<usize>> = vec![];
            match prim.name.as_str() {
                "triangles" => {
                    let p = ints(&prim.kid("p").map(|p| p.text.clone()).unwrap_or_default());
                    for t in p.chunks_exact(stride * 3) {
                        face_lists.push((0..3).map(|k| t[k * stride + voff]).collect());
                    }
                }
                "polylist" => {
                    let vc = ints(&prim.kid("vcount").map(|p| p.text.clone()).unwrap_or_default());
                    let p = ints(&prim.kid("p").map(|p| p.text.clone()).unwrap_or_default());
                    let mut o = 0;
                    for c in vc {
                        if o + c * stride > p.len() {
                            break;
                        }
                        face_lists.push((0..c).map(|k| p[o + k * stride + voff]).collect());
                        o += c * stride;
                    }
                }
                _ => {
                    for p in prim.kids_named("p") {
                        let p = ints(&p.text);
                        face_lists.push(p.chunks_exact(stride).map(|c| c[voff]).collect());
                    }
                }
            }
            let base = out.pos.len() as u32;
            let nv = pos.len() / 3;
            for c in pos.chunks_exact(3) {
                let p = Vec3::new(c[0], c[1], c[2]) * unit;
                out.pos.push(if y_up { [p.x, -p.z, p.y] } else { p.to_array() });
            }
            for f in face_lists {
                for k in 1..f.len().saturating_sub(1) {
                    for i in [f[0], f[k], f[k + 1]] {
                        if i >= nv {
                            return Err("DAE index out of range".into());
                        }
                        out.idx.push(base + i as u32);
                    }
                }
            }
        }
    }
    if out.idx.is_empty() {
        return Err("DAE has no triangles".into());
    }
    out.nrm.clear();
    out.compute_flat();
    Ok(out.finish())
}

pub fn read_usda(path: &Path) -> R<Vec<Part>> {
    let text = std::fs::read_to_string(path).map_err(|_| "only text USD (.usda) is supported in this alpha; convert .usdc/.usdz with `usdcat`".to_string())?;
    if !text.starts_with("#usda") {
        return Err("not a .usda text file (binary USDC/USDZ is planned)".into());
    }
    let y_up = text.lines().take(20).any(|l| l.contains("upAxis") && l.contains("\"Y\""));
    let mut parts = vec![];
    for blk in text.split("def Mesh ").skip(1) {
        let name = blk.split('"').nth(1).unwrap_or("Mesh").to_string();
        let arr = |key: &str| -> Option<Vec<f32>> {
            let i = blk.find(&format!("{key} = ["))? + key.len() + 4;
            let j = blk[i..].find(']')? + i;
            Some(floats(&blk[i..j]))
        };
        let (Some(pts), Some(counts), Some(idx)) = (arr("points"), arr("faceVertexCounts"), arr("faceVertexIndices")) else { continue };
        let mut m = MeshData { name: name.clone(), ..Default::default() };
        for c in pts.chunks_exact(3) {
            m.pos.push(if y_up { [c[0], -c[2], c[1]] } else { [c[0], c[1], c[2]] });
        }
        let mut o = 0usize;
        for c in counts {
            let c = c as usize;
            if o + c > idx.len() {
                break;
            }
            for k in 1..c.saturating_sub(1) {
                for i in [idx[o], idx[o + k], idx[o + k + 1]] {
                    if (i as usize) >= m.pos.len() {
                        return Err("USD index out of range".into());
                    }
                    m.idx.push(i as u32);
                }
            }
            o += c;
        }
        if !m.idx.is_empty() {
            m.compute_flat();
            parts.push(Part { name, mesh: m.finish(), color: None });
        }
    }
    if parts.is_empty() {
        Err("no Mesh prims found in USD file".into())
    } else {
        Ok(parts)
    }
}

pub fn stem(p: &Path) -> String {
    p.file_stem().map(|s| s.to_string_lossy().to_string()).unwrap_or_else(|| "mesh".into())
}
fn ext(p: &Path) -> String {
    p.extension().map(|s| s.to_string_lossy().to_lowercase()).unwrap_or_default()
}

pub fn read_parts(path: &Path) -> R<Vec<Part>> {
    let one = |m: MeshData| vec![Part { name: m.name.clone(), mesh: m, color: None }];
    match ext(path).as_str() {
        "stl" => read_stl(path).map(one),
        "obj" => read_obj(path).map(one),
        "glb" | "gltf" => read_gltf(path),
        "dae" => read_dae(path).map(one),
        "usda" | "usd" => read_usda(path),
        x => Err(format!("unsupported format .{x}")),
    }
}

fn merge(parts: Vec<Part>) -> MeshData {
    let mut m = MeshData::default();
    for p in parts {
        let b = m.pos.len() as u32;
        if m.name.is_empty() {
            m.name = p.mesh.name.clone();
        }
        m.pos.extend(p.mesh.pos);
        m.nrm.extend(p.mesh.nrm);
        m.idx.extend(p.mesh.idx.iter().map(|i| i + b));
    }
    m.finish()
}

// ---------- import entry point ----------
pub fn import(scene: &mut Scene, path: &Path) -> R<String> {
    match ext(path).as_str() {
        "anishape" => return load_project(scene, path),
        "urdf" => return import_urdf(scene, path),
        "step" | "stp" | "fbx" | "usdc" | "usdz" => {
            return Err(format!(".{} import is planned (needs a CAD/FBX/USD kernel) and is not in this alpha", ext(path)))
        }
        _ => {}
    }
    let parts = read_parts(path)?;
    let n = parts.len();
    for p in parts {
        let tris = p.mesh.triangles();
        let mi = scene.add_mesh(p.mesh);
        let mut node = Node::new(0, &scene.unique_name(&p.name), "mesh");
        node.mesh = Some(mi);
        if let Some(c) = p.color {
            node.color = c;
        }
        let id = scene.add_node(node);
        scene.selected = Some(id);
        let _ = tris;
    }
    Ok(format!("Imported {} ({} mesh{})", stem(path), n, if n == 1 { "" } else { "es" }))
}

// ---------- URDF ----------
fn resolve_mesh(base: &Path, fname: &str) -> Option<PathBuf> {
    let f = fname.strip_prefix("file://").unwrap_or(fname);
    let rel = match f.strip_prefix("package://") {
        Some(r) => r.to_string(),
        None => {
            let p = PathBuf::from(f);
            if p.is_absolute() && p.exists() {
                return Some(p);
            }
            f.to_string()
        }
    };
    let without_pkg = rel.splitn(2, '/').nth(1).unwrap_or(&rel).to_string();
    let mut dir = Some(base);
    for _ in 0..5 {
        let d = dir?;
        for cand in [&rel, &without_pkg] {
            let p = d.join(cand);
            if p.exists() {
                return Some(p);
            }
        }
        dir = d.parent();
    }
    None
}

pub fn import_urdf(scene: &mut Scene, path: &Path) -> R<String> {
    let root = parse_xml(&std::fs::read_to_string(path).map_err(e)?)?;
    if root.name != "robot" {
        return Err("not a URDF (<robot> root missing)".into());
    }
    let base = path.parent().unwrap_or(Path::new("."));
    let mut mats: HashMap<String, [f32; 3]> = HashMap::new();
    for m in root.kids_named("material") {
        if let (Some(n), Some(c)) = (m.attr("name"), m.kid("color")) {
            let v = floats(c.attr("rgba").unwrap_or("0.6 0.7 0.9 1"));
            if v.len() >= 3 {
                mats.insert(n.into(), [v[0], v[1], v[2]]);
            }
        }
    }
    let mut ids: HashMap<String, u32> = HashMap::new();
    let mut warn = 0;
    for l in root.kids_named("link") {
        let lname = l.attr("name").unwrap_or("link").to_string();
        let mut visuals = l.kids_named("visual");
        let mut node = Node::new(0, &scene.unique_name(&lname), "empty");
        if let Some(m) = l.kid("inertial").and_then(|i| i.kid("mass")).and_then(|m| m.attr("value")).and_then(|v| v.parse().ok()) {
            node.mass = m;
        }
        let first = visuals.next();
        if let Some(v) = first {
            apply_visual(scene, &mut node, v, base, &mats, &mut warn);
        }
        let id = scene.add_node(node);
        ids.insert(lname.clone(), id);
        for (k, v) in visuals.enumerate() {
            let mut extra = Node::new(0, &scene.unique_name(&format!("{lname}_visual_{}", k + 2)), "empty");
            apply_visual(scene, &mut extra, v, base, &mats, &mut warn);
            extra.parent = Some(id);
            scene.add_node(extra);
        }
    }
    for j in root.kids_named("joint") {
        let (Some(p), Some(c)) = (j.kid("parent").and_then(|x| x.attr("link")), j.kid("child").and_then(|x| x.attr("link"))) else { continue };
        let (Some(&pid), Some(&cid)) = (ids.get(p), ids.get(c)) else { continue };
        let o = j.kid("origin");
        let lim = j.kid("limit");
        let kind = j.attr("type").unwrap_or("fixed").to_string();
        let n = scene.get_mut(cid).unwrap();
        n.parent = Some(pid);
        n.pos = v3(o.and_then(|o| o.attr("xyz")), [0.0; 3]);
        n.rot = v3(o.and_then(|o| o.attr("rpy")), [0.0; 3]);
        n.joint = Joint {
            kind: if matches!(kind.as_str(), "revolute" | "continuous" | "prismatic") { kind } else { "fixed".into() },
            axis: v3(j.kid("axis").and_then(|a| a.attr("xyz")), [1.0, 0.0, 0.0]),
            lower: lim.and_then(|l| l.attr("lower")?.parse().ok()).unwrap_or(-3.14159),
            upper: lim.and_then(|l| l.attr("upper")?.parse().ok()).unwrap_or(3.14159),
            value: 0.0,
        };
    }
    let name = root.attr("name").unwrap_or("robot");
    Ok(format!("Imported URDF '{name}': {} links{}", ids.len(), if warn > 0 { format!(" ({warn} mesh file(s) not found)") } else { String::new() }))
}

fn apply_visual(scene: &mut Scene, node: &mut Node, v: &El, base: &Path, mats: &HashMap<String, [f32; 3]>, warn: &mut u32) {
    let o = v.kid("origin");
    node.gpos = v3(o.and_then(|o| o.attr("xyz")), [0.0; 3]);
    node.grot = v3(o.and_then(|o| o.attr("rpy")), [0.0; 3]);
    if let Some(m) = v.kid("material") {
        if let Some(c) = m.kid("color") {
            let f = floats(c.attr("rgba").unwrap_or(""));
            if f.len() >= 3 {
                node.color = [f[0], f[1], f[2]];
            }
        } else if let Some(c) = m.attr("name").and_then(|n| mats.get(n)) {
            node.color = *c;
        }
    }
    let Some(g) = v.kid("geometry") else { return };
    if let Some(b) = g.kid("box") {
        node.geom = "box".into();
        node.scale = v3(b.attr("size"), [1.0; 3]);
    } else if let Some(c) = g.kid("cylinder") {
        let r: f32 = c.attr("radius").and_then(|s| s.parse().ok()).unwrap_or(0.5);
        let l: f32 = c.attr("length").and_then(|s| s.parse().ok()).unwrap_or(1.0);
        node.geom = "cylinder".into();
        node.scale = [r * 2.0, r * 2.0, l];
    } else if let Some(s) = g.kid("sphere") {
        let r: f32 = s.attr("radius").and_then(|s| s.parse().ok()).unwrap_or(0.5);
        node.geom = "sphere".into();
        node.scale = [r * 2.0; 3];
    } else if let Some(m) = g.kid("mesh") {
        node.scale = v3(m.attr("scale"), [1.0; 3]);
        match m.attr("filename").and_then(|f| resolve_mesh(base, f)).and_then(|p| read_parts(&p).ok()) {
            Some(parts) => {
                node.mesh = Some(scene.add_mesh(merge(parts)));
                node.geom = "mesh".into();
            }
            None => *warn += 1,
        }
    }
    if node.geom != "mesh" && node.geom != "empty" {
        node.mesh = None; // add_node assigns the primitive mesh
    }
}

pub fn export_urdf(scene: &Scene, path: &Path) -> R<String> {
    if scene.nodes.is_empty() {
        return Err("scene is empty".into());
    }
    let robot = stem(path);
    let dir = path.parent().unwrap_or(Path::new("."));
    let mesh_dir = dir.join(format!("{robot}_meshes"));
    let f3 = |v: [f32; 3]| format!("{} {} {}", v[0], v[1], v[2]);
    let mut s = String::new();
    let _ = writeln!(s, "<?xml version=\"1.0\"?>\n<!-- Generated by Anishape -->\n<robot name=\"{}\">", xml_esc(&robot));
    let roots: Vec<&Node> = scene.nodes.iter().filter(|n| n.parent.is_none()).collect();
    if roots.len() != 1 {
        s.push_str("  <link name=\"world\"/>\n");
    }
    for n in &scene.nodes {
        let name = xml_esc(&n.name);
        let (geom, size) = match n.geom.as_str() {
            "box" => (Some(format!("<box size=\"{}\"/>", f3(n.scale))), n.scale),
            "cylinder" => (Some(format!("<cylinder radius=\"{}\" length=\"{}\"/>", n.scale[0] / 2.0, n.scale[2])), n.scale),
            "sphere" => (Some(format!("<sphere radius=\"{}\"/>", n.scale[0] / 2.0)), n.scale),
            "mesh" => {
                let m = &scene.meshes[n.mesh.ok_or("mesh node without mesh")?];
                std::fs::create_dir_all(&mesh_dir).map_err(e)?;
                let file = format!("{}.stl", sanitize(&n.name));
                std::fs::write(mesh_dir.join(&file), stl_bytes(&[(m.pos.clone(), m.idx.clone())])).map_err(e)?;
                let ext: Vec<f32> = (0..3).map(|k| (m.bmax[k] - m.bmin[k]) * n.scale[k]).collect();
                (Some(format!("<mesh filename=\"{robot}_meshes/{file}\" scale=\"{}\"/>", f3(n.scale))), [ext[0], ext[1], ext[2]])
            }
            _ => (None, [0.1; 3]),
        };
        let m = n.mass.max(1e-6);
        let (ix, iy, iz) = (m / 12.0 * (size[1] * size[1] + size[2] * size[2]), m / 12.0 * (size[0] * size[0] + size[2] * size[2]), m / 12.0 * (size[0] * size[0] + size[1] * size[1]));
        let _ = writeln!(s, "  <link name=\"{name}\">");
        let _ = writeln!(s, "    <inertial><mass value=\"{m}\"/><inertia ixx=\"{ix}\" iyy=\"{iy}\" izz=\"{iz}\" ixy=\"0\" ixz=\"0\" iyz=\"0\"/></inertial>");
        if let Some(g) = geom {
            let org = format!("<origin xyz=\"{}\" rpy=\"{}\"/>", f3(n.gpos), f3(n.grot));
            let _ = writeln!(s, "    <visual>{org}<geometry>{g}</geometry><material name=\"{name}_mat\"><color rgba=\"{} {} {} 1\"/></material></visual>", n.color[0], n.color[1], n.color[2]);
            let _ = writeln!(s, "    <collision>{org}<geometry>{g}</geometry></collision>");
        }
        s.push_str("  </link>\n");
    }
    for n in &scene.nodes {
        let parent = match n.parent {
            Some(p) => scene.get(p).map(|p| p.name.clone()).ok_or("dangling parent")?,
            None if roots.len() != 1 => "world".into(),
            None => continue,
        };
        let k = &n.joint.kind;
        let _ = writeln!(s, "  <joint name=\"{}_joint\" type=\"{k}\">", xml_esc(&n.name));
        let _ = writeln!(s, "    <parent link=\"{}\"/><child link=\"{}\"/>", xml_esc(&parent), xml_esc(&n.name));
        let _ = writeln!(s, "    <origin xyz=\"{}\" rpy=\"{}\"/>", f3(n.pos), f3(n.rot));
        if k != "fixed" {
            let _ = writeln!(s, "    <axis xyz=\"{}\"/>", f3(n.joint.axis));
        }
        if k == "revolute" || k == "prismatic" {
            let _ = writeln!(s, "    <limit lower=\"{}\" upper=\"{}\" effort=\"100\" velocity=\"3\"/>", n.joint.lower, n.joint.upper);
        }
        s.push_str("  </joint>\n");
    }
    s.push_str("</robot>\n");
    std::fs::write(path, s).map_err(e)?;
    Ok(format!("Exported URDF: {}", path.display()))
}

fn xml_esc(s: &str) -> String {
    s.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;").replace('"', "&quot;")
}
fn sanitize(s: &str) -> String {
    s.chars().map(|c| if c.is_ascii_alphanumeric() || c == '_' || c == '-' { c } else { '_' }).collect()
}

// ---------- world-baked mesh exports ----------
struct Baked {
    name: String,
    color: [f32; 3],
    pos: Vec<[f32; 3]>,
    nrm: Vec<[f32; 3]>,
    idx: Vec<u32>,
}
fn baked(scene: &Scene) -> Vec<Baked> {
    scene
        .nodes
        .iter()
        .filter_map(|n| {
            let m = &scene.meshes[n.mesh?];
            let w = scene.geom_world(n.id);
            let nm = w.inverse().transpose();
            Some(Baked {
                name: sanitize(&n.name),
                color: n.color,
                pos: m.pos.iter().map(|p| w.transform_point3(Vec3::from(*p)).to_array()).collect(),
                nrm: m.nrm.iter().map(|p| nm.transform_vector3(Vec3::from(*p)).normalize_or_zero().to_array()).collect(),
                idx: m.idx.clone(),
            })
        })
        .collect()
}

fn stl_bytes(meshes: &[(Vec<[f32; 3]>, Vec<u32>)]) -> Vec<u8> {
    let n: usize = meshes.iter().map(|m| m.1.len() / 3).sum();
    let mut b = vec![0u8; 80];
    b[..20].copy_from_slice(b"Anishape binary STL ");
    b.extend((n as u32).to_le_bytes());
    for (pos, idx) in meshes {
        for t in idx.chunks_exact(3) {
            let (a, bb, c) = (Vec3::from(pos[t[0] as usize]), Vec3::from(pos[t[1] as usize]), Vec3::from(pos[t[2] as usize]));
            let nv = (bb - a).cross(c - a).normalize_or_zero();
            for v in [nv, a, bb, c] {
                for k in 0..3 {
                    b.extend(v[k].to_le_bytes());
                }
            }
            b.extend([0u8, 0]);
        }
    }
    b
}

pub fn export_mesh(scene: &Scene, path: &Path) -> R<String> {
    let b = baked(scene);
    if b.is_empty() {
        return Err("nothing to export".into());
    }
    match ext(path).as_str() {
        "stl" => std::fs::write(path, stl_bytes(&b.iter().map(|m| (m.pos.clone(), m.idx.clone())).collect::<Vec<_>>())).map_err(e)?,
        "obj" => {
            let mut s = String::from("# Anishape OBJ\n");
            let mut off = 1;
            for m in &b {
                let _ = writeln!(s, "o {}", m.name);
                for p in &m.pos {
                    let _ = writeln!(s, "v {} {} {}", p[0], p[1], p[2]);
                }
                for p in &m.nrm {
                    let _ = writeln!(s, "vn {} {} {}", p[0], p[1], p[2]);
                }
                for t in m.idx.chunks_exact(3) {
                    let f = |i: u32| format!("{0}//{0}", i as usize + off);
                    let _ = writeln!(s, "f {} {} {}", f(t[0]), f(t[1]), f(t[2]));
                }
                off += m.pos.len();
            }
            std::fs::write(path, s).map_err(e)?;
        }
        "dae" => {
            let mut s = String::from("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<COLLADA xmlns=\"http://www.collada.org/2005/11/COLLADASchema\" version=\"1.4.1\">\n<asset><unit name=\"meter\" meter=\"1\"/><up_axis>Z_UP</up_axis></asset>\n<library_geometries>\n");
            for m in &b {
                let pos: String = m.pos.iter().map(|p| format!("{} {} {}", p[0], p[1], p[2])).collect::<Vec<_>>().join(" ");
                let p: String = m.idx.iter().map(|i| i.to_string()).collect::<Vec<_>>().join(" ");
                let _ = writeln!(s, "<geometry id=\"{0}-g\" name=\"{0}\"><mesh><source id=\"{0}-pos\"><float_array id=\"{0}-pos-a\" count=\"{1}\">{2}</float_array><technique_common><accessor source=\"#{0}-pos-a\" count=\"{3}\" stride=\"3\"><param name=\"X\" type=\"float\"/><param name=\"Y\" type=\"float\"/><param name=\"Z\" type=\"float\"/></accessor></technique_common></source><vertices id=\"{0}-v\"><input semantic=\"POSITION\" source=\"#{0}-pos\"/></vertices><triangles count=\"{4}\"><input semantic=\"VERTEX\" source=\"#{0}-v\" offset=\"0\"/><p>{5}</p></triangles></mesh></geometry>", m.name, m.pos.len() * 3, pos, m.pos.len(), m.idx.len() / 3, p);
            }
            s.push_str("</library_geometries>\n<library_visual_scenes><visual_scene id=\"scene\">\n");
            for m in &b {
                let _ = writeln!(s, "<node id=\"{0}\" name=\"{0}\"><instance_geometry url=\"#{0}-g\"/></node>", m.name);
            }
            s.push_str("</visual_scene></library_visual_scenes>\n<scene><instance_visual_scene url=\"#scene\"/></scene>\n</COLLADA>\n");
            std::fs::write(path, s).map_err(e)?;
        }
        "usda" => {
            let mut s = String::from("#usda 1.0\n(\n    defaultPrim = \"Anishape\"\n    metersPerUnit = 1\n    upAxis = \"Z\"\n)\n\ndef Xform \"Anishape\"\n{\n");
            for m in &b {
                let pts: Vec<String> = m.pos.iter().map(|p| format!("({}, {}, {})", p[0], p[1], p[2])).collect();
                let cnt = vec!["3"; m.idx.len() / 3].join(", ");
                let idx: Vec<String> = m.idx.iter().map(|i| i.to_string()).collect();
                let _ = write!(s, "    def Mesh \"{}\"\n    {{\n        int[] faceVertexCounts = [{}]\n        int[] faceVertexIndices = [{}]\n        point3f[] points = [{}]\n        color3f[] primvars:displayColor = [({}, {}, {})]\n    }}\n", m.name, cnt, idx.join(", "), pts.join(", "), m.color[0], m.color[1], m.color[2]);
            }
            s.push_str("}\n");
            std::fs::write(path, s).map_err(e)?;
        }
        "glb" => std::fs::write(path, glb_bytes(&b)).map_err(e)?,
        x => return Err(format!("cannot export .{x} in this alpha")),
    }
    Ok(format!("Exported {}", path.display()))
}

fn glb_bytes(meshes: &[Baked]) -> Vec<u8> {
    let mut bin: Vec<u8> = vec![];
    let (mut views, mut accs, mut mshs, mut nodes, mut mats) = (vec![], vec![], vec![], vec![], vec![]);
    for (i, m) in meshes.iter().enumerate() {
        let mut push = |data: &[u8], target: u32| {
            let o = bin.len();
            bin.extend_from_slice(data);
            while bin.len() % 4 != 0 {
                bin.push(0);
            }
            views.push(format!("{{\"buffer\":0,\"byteOffset\":{o},\"byteLength\":{},\"target\":{target}}}", data.len()));
            views.len() - 1
        };
        let flat = |v: &[[f32; 3]]| v.iter().flat_map(|p| p.iter().flat_map(|f| f.to_le_bytes())).collect::<Vec<u8>>();
        let (mn, mx) = m.pos.iter().fold(([f32::MAX; 3], [f32::MIN; 3]), |(mut a, mut b), p| {
            for k in 0..3 {
                a[k] = a[k].min(p[k]);
                b[k] = b[k].max(p[k]);
            }
            (a, b)
        });
        let vp = push(&flat(&m.pos), 34962);
        let vn = push(&flat(&m.nrm), 34962);
        let vi = push(&m.idx.iter().flat_map(|i| i.to_le_bytes()).collect::<Vec<u8>>(), 34963);
        let a0 = accs.len();
        accs.push(format!("{{\"bufferView\":{vp},\"componentType\":5126,\"count\":{},\"type\":\"VEC3\",\"min\":[{},{},{}],\"max\":[{},{},{}]}}", m.pos.len(), mn[0], mn[1], mn[2], mx[0], mx[1], mx[2]));
        accs.push(format!("{{\"bufferView\":{vn},\"componentType\":5126,\"count\":{},\"type\":\"VEC3\"}}", m.nrm.len()));
        accs.push(format!("{{\"bufferView\":{vi},\"componentType\":5125,\"count\":{},\"type\":\"SCALAR\"}}", m.idx.len()));
        mats.push(format!("{{\"name\":\"{}\",\"pbrMetallicRoughness\":{{\"baseColorFactor\":[{},{},{},1],\"metallicFactor\":0.1,\"roughnessFactor\":0.5}}}}", m.name, m.color[0], m.color[1], m.color[2]));
        mshs.push(format!("{{\"name\":\"{}\",\"primitives\":[{{\"attributes\":{{\"POSITION\":{a0},\"NORMAL\":{}}},\"indices\":{},\"material\":{i}}}]}}", m.name, a0 + 1, a0 + 2));
        nodes.push(format!("{{\"name\":\"{}\",\"mesh\":{i}}}", m.name));
    }
    // glTF is Y-up: rotate the Z-up scene by -90 degrees about X on a root node
    let root_children: Vec<String> = (1..=meshes.len()).map(|i| i.to_string()).collect();
    let mut all_nodes = vec![format!("{{\"name\":\"Anishape\",\"rotation\":[-0.70710678,0,0,0.70710678],\"children\":[{}]}}", root_children.join(","))];
    all_nodes.extend(nodes);
    let json = format!(
        "{{\"asset\":{{\"version\":\"2.0\",\"generator\":\"Anishape\"}},\"scene\":0,\"scenes\":[{{\"nodes\":[0]}}],\"nodes\":[{}],\"meshes\":[{}],\"materials\":[{}],\"accessors\":[{}],\"bufferViews\":[{}],\"buffers\":[{{\"byteLength\":{}}}]}}",
        all_nodes.join(","), mshs.join(","), mats.join(","), accs.join(","), views.join(","), bin.len()
    );
    let mut j = json.into_bytes();
    while j.len() % 4 != 0 {
        j.push(b' ');
    }
    let total = 12 + 8 + j.len() + 8 + bin.len();
    let mut out = Vec::with_capacity(total);
    out.extend(b"glTF");
    out.extend(2u32.to_le_bytes());
    out.extend((total as u32).to_le_bytes());
    out.extend((j.len() as u32).to_le_bytes());
    out.extend(b"JSON");
    out.extend(j);
    out.extend((bin.len() as u32).to_le_bytes());
    out.extend(b"BIN\0");
    out.extend(bin);
    out
}

// ---------- .anishape project ----------
#[derive(Serialize, Deserialize)]
struct MeshFile {
    name: String,
    index: usize,
    pos: Vec<f32>,
    nrm: Vec<f32>,
    idx: Vec<u32>,
}
#[derive(Serialize, Deserialize)]
struct Project {
    format: String,
    version: u32,
    app: String,
    nodes: Vec<Node>,
    meshes: Vec<MeshFile>,
}

pub fn save_project(scene: &mut Scene, path: &Path) -> R<String> {
    let meshes = scene
        .meshes
        .iter()
        .enumerate()
        .skip(3)
        .filter(|(i, _)| scene.nodes.iter().any(|n| n.mesh == Some(*i)))
        .map(|(i, m)| MeshFile { name: m.name.clone(), index: i, pos: m.pos.iter().flatten().copied().collect(), nrm: m.nrm.iter().flatten().copied().collect(), idx: m.idx.clone() })
        .collect();
    let p = Project { format: "anishape".into(), version: 1, app: format!("Anishape {}", env!("CARGO_PKG_VERSION")), nodes: scene.nodes.clone(), meshes };
    let f = std::fs::File::create(path).map_err(e)?;
    serde_json::to_writer(std::io::BufWriter::new(f), &p).map_err(e)?;
    scene.project_path = Some(path.display().to_string());
    Ok(format!("Saved {}", path.display()))
}

pub fn load_project(scene: &mut Scene, path: &Path) -> R<String> {
    let f = std::fs::File::open(path).map_err(e)?;
    let p: Project = serde_json::from_reader(std::io::BufReader::new(f)).map_err(e)?;
    if p.format != "anishape" || p.version > 1 {
        return Err("unsupported .anishape version".into());
    }
    scene.clear();
    let want = p.meshes.iter().map(|m| m.index + 1).max().unwrap_or(3).max(3);
    scene.meshes.resize(want, MeshData::default());
    for m in p.meshes {
        let tr = |v: &[f32]| v.chunks_exact(3).map(|c| [c[0], c[1], c[2]]).collect::<Vec<_>>();
        scene.meshes[m.index] = MeshData { name: m.name, pos: tr(&m.pos), nrm: tr(&m.nrm), idx: m.idx, ..Default::default() }.finish();
    }
    scene.dirty_meshes = (0..scene.meshes.len()).collect();
    scene.next_id = p.nodes.iter().map(|n| n.id).max().unwrap_or(0) + 1;
    scene.nodes = p.nodes;
    scene.project_path = Some(path.display().to_string());
    let _ = rpy_quat([0.0; 3]);
    Ok(format!("Opened {}", path.display()))
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn project_and_urdf_roundtrip() {
        let dir = std::env::temp_dir().join("anishape-test");
        std::fs::create_dir_all(&dir).unwrap();
        let mut s = Scene::new();
        let a = s.add_node(Node::new(0, "base", "box"));
        let mut arm = Node::new(0, "arm", "cylinder");
        arm.parent = Some(a);
        arm.pos = [0.0, 0.0, 0.5];
        arm.joint.kind = "revolute".into();
        s.add_node(arm);
        let urdf = dir.join("t.urdf");
        export_urdf(&s, &urdf).unwrap();
        let mut s2 = Scene::new();
        import_urdf(&mut s2, &urdf).unwrap();
        assert_eq!(s2.nodes.len(), 2);
        assert_eq!(s2.nodes[1].joint.kind, "revolute");
        let p = dir.join("t.anishape");
        save_project(&mut s2, &p).unwrap();
        let mut s3 = Scene::new();
        load_project(&mut s3, &p).unwrap();
        assert_eq!(s3.nodes.len(), 2);
        let stl = dir.join("t.stl");
        export_mesh(&s, &stl).unwrap();
        assert!(read_stl(&stl).unwrap().triangles() > 10);
        let glb = dir.join("t.glb");
        export_mesh(&s, &glb).unwrap();
        assert!(!read_gltf(&glb).unwrap().is_empty());
        let usd = dir.join("t.usda");
        export_mesh(&s, &usd).unwrap();
        assert!(!read_usda(&usd).unwrap().is_empty());
        let dae = dir.join("t.dae");
        export_mesh(&s, &dae).unwrap();
        assert!(read_dae(&dae).unwrap().triangles() > 10);
        let obj = dir.join("t.obj");
        export_mesh(&s, &obj).unwrap();
        assert!(read_obj(&obj).unwrap().triangles() > 10);
    }
}
