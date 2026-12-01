
// ---- SolidCraft host (shaders@0.2) ----
struct ScHost {
    // The view's size in pixels (a tint: the window's; a screen: its picture's).
    size: vec2<f32>,
    // Seconds, for an animated shader; 0 otherwise. Comes back to 0 each hour. A screen's: the
    // seconds it has run, whether or not the shader is animated.
    time: f32,
    // Pixels per point (the display's scale).
    scale: f32,
    // The camera's right, up and forward axes in world space (Z up), right and up scaled to the
    // view's half width and half height at distance 1.
    right: vec4<f32>,
    up: vec4<f32>,
    forward: vec4<f32>,
    // The theme's colours, linear (not the sRGB numbers of a colour picker), alpha 1: the view's
    // background at its top and bottom, the accent, and text.
    top: vec4<f32>,
    bottom: vec4<f32>,
    accent: vec4<f32>,
    text: vec4<f32>,
    // 1 for a dark theme, 0 for a light one.
    dark: f32,
    // The step of a shader's `state` this frame: 0 on the first and after a reset.
    frame: f32,
    // The `state` grid's size in texels; 0 for a shader without one.
    state_size: vec2<f32>,
    // The values of the shader's settings, in the order its manifest lists them; 0 past the last.
    settings: vec4<f32>,
}

struct ScPixel {
    // 0..1 across the view, from its top left.
    uv: vec2<f32>,
    // In pixels from the view's top left.
    position: vec2<f32>,
    // The direction this pixel looks along, in world space, unit length.
    ray: vec3<f32>,
}

@group(0) @binding(0) var<uniform> sc: ScHost;
@group(0) @binding(1) var sc_clamp: sampler;
@group(0) @binding(2) var sc_repeat: sampler;

struct ScScreen {
    // 0..1 across the picture, from its top left.
    uv: vec2<f32>,
    // In the picture's pixels from its top left; sc.size is the picture's size.
    position: vec2<f32>,
    // The live frame's size in pixels: 1 x 1 (and transparent) for a screen its shader draws alone.
    frame_size: vec2<f32>,
}

// The plugin's latest frame, linear, straight alpha.
@group(0) @binding(7) var sc_frame_texture: texture_2d<f32>;

// The frame at uv (0..1 from its top left), filtered between its pixels; transparent black
// outside it.
fn sc_frame(uv: vec2<f32>) -> vec4<f32> {
    let inside = all(uv >= vec2<f32>(0.0)) && all(uv <= vec2<f32>(1.0));
    return select(vec4<f32>(0.0), textureSampleLevel(sc_frame_texture, sc_clamp, uv, 0.0), inside);
}

// The frame's pixel p (0, 0 top left) as it is; transparent black outside it.
fn sc_frame_texel(p: vec2<i32>) -> vec4<f32> {
    let size = vec2<i32>(textureDimensions(sc_frame_texture));
    let q = clamp(p, vec2<i32>(0), size - vec2<i32>(1));
    return select(vec4<f32>(0.0), textureLoad(sc_frame_texture, q, 0), all(p == q));
}

struct ScVarying {
    @builtin(position) clip: vec4<f32>,
    @location(0) uv: vec2<f32>,
}

@vertex
fn sc_vertex(@builtin(vertex_index) index: u32) -> ScVarying {
    let ndc = vec2<f32>(f32((index << 1u) & 2u) * 2.0 - 1.0, f32(index & 2u) * 2.0 - 1.0);
    var out: ScVarying;
    out.clip = vec4<f32>(ndc, 0.0, 1.0);
    out.uv = vec2<f32>(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    return out;
}

// The target is sRGB: the colour is stored as the shader returns it, linear and straight.
@fragment
fn sc_fragment(v: ScVarying) -> @location(0) vec4<f32> {
    let frame_size = vec2<f32>(textureDimensions(sc_frame_texture));
    return clamp(screen(ScScreen(v.uv, v.uv * sc.size, frame_size)), vec4<f32>(0.0), vec4<f32>(1.0));
}
