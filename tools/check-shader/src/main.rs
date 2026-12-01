//! check-shader FILE.wgsl: parses and validates a SolidCraft screen shader (`"kind": "screen"`)
//! with naga, the way SolidCraft does before drawing it: the plugin's source first, then the host's
//! declarations (`host_screen_prelude.wgsl`, copied from SolidCraft's `craft-plugin` shader.rs).
//! It also refuses what the host refuses: a missing `fn screen`, entry points, resources and
//! functions named `sc_` of the plugin's own.

use std::process::ExitCode;

const PRELUDE: &str = include_str!("host_screen_prelude.wgsl");
const HOST_FUNCTIONS: &[&str] = &["sc_frame", "sc_frame_texel"];
const HOST_GLOBALS: &[&str] = &["sc", "sc_clamp", "sc_repeat", "sc_frame_texture"];

fn check(source: &str) -> Result<(), String> {
    let lines = source.lines().count();
    let full = format!("{source}\n{PRELUDE}");
    let module = naga::front::wgsl::parse_str(&full).map_err(|e| {
        let at = e.location(&full).map(|l| if l.line_number as usize <= lines { format!("line {}: ", l.line_number) } else { "in the host's declarations: ".into() });
        format!("{}{}", at.unwrap_or_default(), e.message())
    })?;
    if !module.functions.iter().any(|(_, f)| f.name.as_deref() == Some("screen")) {
        return Err("needs fn screen(px: ScScreen) -> vec4<f32>".into());
    }
    if let Some(entry) = module.entry_points.iter().find(|e| !matches!(e.name.as_str(), "sc_vertex" | "sc_fragment")) {
        return Err(format!("declares the entry point `{}`; the host supplies them", entry.name));
    }
    for (_, global) in module.global_variables.iter() {
        let name = global.name.as_deref().unwrap_or("?");
        if global.space != naga::AddressSpace::Private && !HOST_GLOBALS.contains(&name) {
            return Err(format!("declares the resource `{name}`; a screen shader reads only what the host binds"));
        }
    }
    for (_, function) in module.functions.iter() {
        let name = function.name.as_deref().unwrap_or("");
        if name.starts_with("sc_") && !HOST_FUNCTIONS.contains(&name) {
            return Err(format!("declares the function `{name}`; names starting sc_ belong to the host"));
        }
    }
    naga::valid::Validator::new(naga::valid::ValidationFlags::all(), naga::valid::Capabilities::empty())
        .validate(&module)
        .map_err(|e| format!("{e:?}"))?;
    Ok(())
}

fn main() -> ExitCode {
    let mut failed = false;
    let paths: Vec<String> = std::env::args().skip(1).collect();
    if paths.is_empty() {
        eprintln!("usage: check-shader FILE.wgsl...");
        return ExitCode::from(2);
    }
    for path in paths {
        match std::fs::read_to_string(&path).map_err(|e| e.to_string()).and_then(|source| check(&source)) {
            Ok(()) => println!("{path}: ok"),
            Err(error) => {
                eprintln!("{path}: {error}");
                failed = true;
            }
        }
    }
    if failed { ExitCode::FAILURE } else { ExitCode::SUCCESS }
}
