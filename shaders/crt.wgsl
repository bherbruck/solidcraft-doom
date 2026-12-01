// CRT look for the Doom screen (WGSL), a SolidCraft screen shader (`"kind": "screen"`).
//
// Copyright (C) 2026 Tangency Labs
// GPL-2.0-or-later; see COPYING.
//
// SolidCraft runs `screen()` once per pixel of the picture shown on the face, from the game's
// latest frame. What the host gives it (see SolidCraft's docs/plugin-shaders.md, "Screens"):
//
//   px.uv, px.frame_size      0..1 across the picture from its top left; the frame's size
//   sc_frame(uv)              the frame at uv, linear colour, filtered
//   sc.size, sc.time          the picture's size in pixels (the frame's times "scale"); seconds run
//   sc.settings               the four sliders plugin.json declares, in order:
//     x  scanlines  default 0.45  range 0..1     darkening between the frame's rows
//     y  curvature  default 0.12  range 0..0.3   barrel bend of the tube face
//     z  glow       default 0.30  range 0..1     phosphor glow around bright areas
//     w  vignette   default 0.45  range 0..1     darker corners
//
// 0 turns each part off. The flicker is fixed and faint.

// Fixed parts of the look.
const CRT_SCANLINE_SHARPNESS: f32 = 2.0;
const CRT_MASK_STRENGTH: f32 = 0.18;
const CRT_BLOOM_RADIUS: f32 = 1.6;
const CRT_CORNER_RADIUS: f32 = 0.03;
const CRT_BRIGHTNESS: f32 = 1.25;
const CRT_FLICKER: f32 = 0.02;

// Bends uv outward from the centre like the face of a tube.
fn crt_barrel(uv: vec2<f32>, curvature: f32) -> vec2<f32> {
    let c = uv * 2.0 - 1.0;
    let bent = c * (1.0 + curvature * dot(c, c));
    return (bent / (1.0 + curvature)) * 0.5 + 0.5;
}

// 1 inside the rounded rectangle of the tube, 0 outside, with a soft one-pixel edge.
fn crt_tube_mask(uv: vec2<f32>, corner_radius: f32, resolution: vec2<f32>) -> f32 {
    let edge = 1.5 / max(min(resolution.x, resolution.y), 1.0);
    let q = abs(uv - 0.5) - (vec2<f32>(0.5) - vec2<f32>(corner_radius));
    let d = length(max(q, vec2<f32>(0.0))) + min(max(q.x, q.y), 0.0) - corner_radius;
    return 1.0 - smoothstep(-edge, edge, d);
}

// Blurred picture for the glow: the centre plus 12 taps on two rings.
fn crt_glow(uv: vec2<f32>, source: vec2<f32>) -> vec3<f32> {
    let px = CRT_BLOOM_RADIUS / source;
    var sum = sc_frame(uv).rgb * 0.2;
    var w = 0.2;
    for (var i = 0; i < 6; i = i + 1) {
        let a = f32(i) * 1.0471976; // 60 degrees
        let d = vec2<f32>(cos(a), sin(a));
        sum = sum + sc_frame(uv + d * px).rgb * 0.1;
        sum = sum + sc_frame(uv + d * px * 2.0 + vec2<f32>(-d.y, d.x) * px).rgb * 0.05;
        w = w + 0.15;
    }
    return sum / w;
}

// The whole effect for one output pixel.
fn crt(uv_in: vec2<f32>, time: f32, resolution: vec2<f32>, source: vec2<f32>,
       scanline_strength: f32, curvature: f32, bloom: f32, flicker: f32,
       vignette: f32) -> vec4<f32> {
    let uv = crt_barrel(uv_in, curvature);
    let inside = crt_tube_mask(uv, CRT_CORNER_RADIUS, resolution);
    if (inside <= 0.0) {
        return vec4<f32>(0.0, 0.0, 0.0, 1.0);
    }

    var col = sc_frame(uv).rgb;

    // Phosphor glow: bright areas bleed into their neighbours, mostly in the highlights.
    if (bloom > 0.0) {
        let g = crt_glow(uv, source);
        col = col + g * g * bloom * 1.5;
    }

    // Scanlines: each source row is a bright band with darker gaps; bright rows bloom wider.
    if (scanline_strength > 0.0) {
        let row = fract(uv.y * source.y) - 0.5;
        let luma = dot(col, vec3<f32>(0.299, 0.587, 0.114));
        let width = mix(0.35, 0.6, clamp(luma, 0.0, 1.0));
        let band = exp(-pow(abs(row) / width, CRT_SCANLINE_SHARPNESS) * 2.0);
        col = col * mix(1.0, band, scanline_strength);
    }

    // Aperture grille: alternating R, G, B columns at output resolution.
    if (CRT_MASK_STRENGTH > 0.0) {
        let k = i32(floor(uv_in.x * resolution.x)) % 3;
        var m = vec3<f32>(1.0 - CRT_MASK_STRENGTH);
        if (k == 0) { m.r = 1.0; } else if (k == 1) { m.g = 1.0; } else { m.b = 1.0; }
        col = col * m;
    }

    // Flicker: a slow wobble plus a faint fast shimmer.
    if (flicker > 0.0) {
        let f = sin(time * 7.3) * 0.6 + sin(time * 377.0) * 0.4;
        col = col * (1.0 + f * flicker);
    }

    // Vignette: darker toward the corners of the tube.
    if (vignette > 0.0) {
        let c = uv - 0.5;
        col = col * clamp(1.0 - dot(c, c) * 2.0 * vignette, 0.0, 1.0);
    }

    col = col * CRT_BRIGHTNESS * inside;
    return vec4<f32>(clamp(col, vec3<f32>(0.0), vec3<f32>(1.0)), 1.0);
}

// The host's entry point.
fn screen(px: ScScreen) -> vec4<f32> {
    let s = sc.settings;
    return crt(px.uv, sc.time, sc.size, px.frame_size, s.x, s.y, s.z, CRT_FLICKER, s.w);
}
