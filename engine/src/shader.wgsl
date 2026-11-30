struct Globals {
    view_proj: mat4x4<f32>,
    cam: vec4<f32>,     // xyz camera position
    light: vec4<f32>,   // xyz direction towards light
    misc: vec4<f32>,    // x = time, y = aspect, z = grid fade distance
};
@group(0) @binding(0) var<uniform> g: Globals;

struct MeshIn {
    @location(0) pos: vec3<f32>,
    @location(1) nrm: vec3<f32>,
    @location(2) m0: vec4<f32>,
    @location(3) m1: vec4<f32>,
    @location(4) m2: vec4<f32>,
    @location(5) m3: vec4<f32>,
    @location(6) color: vec4<f32>,
    @location(7) mat: vec4<f32>, // roughness, metallic, selected, emissive
};
struct MeshOut {
    @builtin(position) clip: vec4<f32>,
    @location(0) wp: vec3<f32>,
    @location(1) n: vec3<f32>,
    @location(2) color: vec4<f32>,
    @location(3) mat: vec4<f32>,
};

@vertex
fn vs_mesh(i: MeshIn) -> MeshOut {
    let model = mat4x4<f32>(i.m0, i.m1, i.m2, i.m3);
    let wp = model * vec4<f32>(i.pos, 1.0);
    // exact inverse-transpose for rotation*scale matrices
    let n = i.m0.xyz * i.nrm.x / max(dot(i.m0.xyz, i.m0.xyz), 1e-8)
          + i.m1.xyz * i.nrm.y / max(dot(i.m1.xyz, i.m1.xyz), 1e-8)
          + i.m2.xyz * i.nrm.z / max(dot(i.m2.xyz, i.m2.xyz), 1e-8);
    var o: MeshOut;
    o.clip = g.view_proj * wp;
    o.wp = wp.xyz;
    o.n = n;
    o.color = i.color;
    o.mat = i.mat;
    return o;
}

@fragment
fn fs_mesh(i: MeshOut, @builtin(front_facing) ff: bool) -> @location(0) vec4<f32> {
    var N = normalize(i.n);
    if (!ff) { N = -N; }
    let V = normalize(g.cam.xyz - i.wp);
    let L = normalize(g.light.xyz);
    let H = normalize(L + V);
    let rough = clamp(i.mat.x, 0.05, 1.0);
    let metal = i.mat.y;
    let base = i.color.rgb;
    let ndl = max(dot(N, L), 0.0);
    let spec_pow = mix(160.0, 8.0, rough);
    let spec = pow(max(dot(N, H), 0.0), spec_pow) * (1.0 - rough * 0.7);
    let hemi = mix(vec3<f32>(0.07, 0.08, 0.11), vec3<f32>(0.34, 0.38, 0.48), N.z * 0.5 + 0.5);
    let fres = pow(1.0 - max(dot(N, V), 0.0), 3.0);
    let diffuse_col = base * (1.0 - metal);
    let spec_col = mix(vec3<f32>(0.04), base, metal);
    var c = diffuse_col * (hemi + vec3<f32>(1.0, 0.97, 0.92) * ndl * 0.85)
          + spec_col * spec * 1.2
          + vec3<f32>(0.45, 0.6, 1.0) * fres * 0.18
          + base * i.mat.w;
    if (i.mat.z > 0.5) {
        c = mix(c, vec3<f32>(0.25, 0.85, 1.0), 0.28) + vec3<f32>(0.1, 0.55, 0.8) * fres * 0.9;
    }
    return vec4<f32>(c, 1.0);
}

struct LineIn { @location(0) pos: vec3<f32>, @location(1) color: vec4<f32> };
struct LineOut { @builtin(position) clip: vec4<f32>, @location(0) color: vec4<f32>, @location(1) wp: vec3<f32> };

@vertex
fn vs_line(i: LineIn) -> LineOut {
    var o: LineOut;
    o.clip = g.view_proj * vec4<f32>(i.pos, 1.0);
    o.color = i.color;
    o.wp = i.pos;
    return o;
}

@fragment
fn fs_line(i: LineOut) -> @location(0) vec4<f32> {
    let d = distance(i.wp.xy, g.cam.xy);
    let fade = clamp(1.0 - d / g.misc.z, 0.0, 1.0);
    return vec4<f32>(i.color.rgb, i.color.a * fade);
}

struct BgOut { @builtin(position) clip: vec4<f32>, @location(0) uv: vec2<f32> };

@vertex
fn vs_bg(@builtin(vertex_index) vi: u32) -> BgOut {
    var p = array<vec2<f32>, 3>(vec2<f32>(-1.0, -1.0), vec2<f32>(3.0, -1.0), vec2<f32>(-1.0, 3.0));
    var o: BgOut;
    o.clip = vec4<f32>(p[vi], 0.999, 1.0);
    o.uv = p[vi] * 0.5 + 0.5;
    return o;
}

@fragment
fn fs_bg(i: BgOut) -> @location(0) vec4<f32> {
    let t = g.misc.x;
    let top = vec3<f32>(0.020, 0.028, 0.052);
    let bot = vec3<f32>(0.045, 0.055, 0.090);
    var c = mix(bot, top, i.uv.y);
    // slow drifting aurora blobs: cheap VFX, no texture reads
    let b1 = exp(-8.0 * distance(i.uv, vec2<f32>(0.25 + 0.10 * sin(t * 0.21), 0.30 + 0.08 * cos(t * 0.17))));
    let b2 = exp(-9.0 * distance(i.uv, vec2<f32>(0.78 + 0.09 * cos(t * 0.19), 0.62 + 0.10 * sin(t * 0.23))));
    c += vec3<f32>(0.10, 0.28, 0.45) * b1 * 0.55 + vec3<f32>(0.34, 0.14, 0.52) * b2 * 0.45;
    let v = distance(i.uv, vec2<f32>(0.5)) ;
    c *= 1.0 - v * 0.55;
    return vec4<f32>(c, 1.0);
}
