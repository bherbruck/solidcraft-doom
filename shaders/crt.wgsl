// CRT look for the Doom screen (WGSL).
//
// Copyright (C) 2026 Tangency Labs
// GPL-2.0-or-later; see COPYING.
//
// Not wired into plugin.json yet: the host's screen-shader support is still being built. This
// file targets the shape planned for it:
//
//   fn screen(px: ScPixel) -> vec4<f32>     the entry point, called once per output pixel
//   sc_frame(uv) -> vec4<f32>               samples the live frame, uv (0,0) top left
//   sc.time: f32, sc.resolution: vec2<f32>  seconds running, output size in pixels
//   settings.<name>: f32                    the named settings the manifest declares
//
// The assumed pieces are px.uv and the `settings.` prefix. If the host names them differently,
// only `screen()` at the bottom needs to change. Everything above it is plain functions that
// take their inputs as arguments.
//
// Manifest settings (planned, shaders@0.2 style), 0 turns each part off:
//   scanline_strength  default 0.45  range 0..1     darkening between the frame's rows
//   curvature          default 0.12  range 0..0.3   barrel bend of the tube face
//   bloom              default 0.30  range 0..1     phosphor glow around bright areas
//   flicker            default 0.025 range 0..0.1   brightness wobble
//   vignette           default 0.45  range 0..1     darker corners

// The Doom frame is 320x200; the scanlines follow its rows.
const CRT_SOURCE_SIZE: vec2<f32> = vec2<f32>(320.0, 200.0);
// Fixed parts of the look (could become settings later).
const CRT_SCANLINE_SHARPNESS: f32 = 2.0;
const CRT_MASK_STRENGTH: f32 = 0.18;
const CRT_BLOOM_RADIUS: f32 = 1.6;
const CRT_CORNER_RADIUS: f32 = 0.03;
const CRT_BRIGHTNESS: f32 = 1.25;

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
fn crt_glow(uv: vec2<f32>) -> vec3<f32> {
    let px = CRT_BLOOM_RADIUS / CRT_SOURCE_SIZE;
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
fn crt(uv_in: vec2<f32>, time: f32, resolution: vec2<f32>,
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
        let g = crt_glow(uv);
        col = col + g * g * bloom * 1.5;
    }

    // Scanlines: each source row is a bright band with darker gaps; bright rows bloom wider.
    if (scanline_strength > 0.0) {
        let row = fract(uv.y * CRT_SOURCE_SIZE.y) - 0.5;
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

// Host entry point (see the header for the assumed names).
fn screen(px: ScPixel) -> vec4<f32> {
    return crt(px.uv, sc.time, sc.resolution,
               settings.scanline_strength, settings.curvature, settings.bloom,
               settings.flicker, settings.vignette);
}
