//! Headless host for the Doom screen component (world `screen-plugin`).
//!
//! Instantiates doom.wasm with only `log` and `source`, calls `start`, then ticks at 35 Hz of
//! virtual time with a scripted set of keys, writing frames as PNG and reporting fuel per call
//! and peak linear memory.
//!
//! Usage: doom-harness <doom.wasm> <out-dir> [--wad FILE] [--ticks N]

use wasmtime::Result;

macro_rules! bail {
    ($($t:tt)*) => { return Err(wasmtime::Error::msg(format!($($t)*))) };
}
use std::path::PathBuf;
use wasmtime::component::{Component, HasSelf, Linker};
use wasmtime::{Config, Engine, ResourceLimiter, Store};

wasmtime::component::bindgen!({
    path: "../wit",
    world: "screen-plugin",
});

use craft::plugin::types::PluginError;
use exports::craft::plugin::screen_provider::{FileInfo, Input};

struct Host {
    wad: Option<Vec<u8>>,
    peak_memory: usize,
    log_lines: usize,
}

impl craft::plugin::types::Host for Host {}

impl craft::plugin::log::Host for Host {
    fn log(&mut self, level: craft::plugin::log::Level, message: String) {
        self.log_lines += 1;
        println!("[{level:?}] {message}");
    }
}

impl craft::plugin::source::Host for Host {
    fn read(&mut self, path: String, offset: u64, len: u32) -> Result<Vec<u8>, PluginError> {
        if !path.is_empty() {
            return Err(PluginError::PermissionDenied("only the picked file".into()));
        }
        if len > 1 << 20 {
            return Err(PluginError::LimitExceeded("read over 1 MiB".into()));
        }
        let wad = self.wad.as_ref().ok_or(PluginError::PermissionDenied("no file".into()))?;
        let start = (offset as usize).min(wad.len());
        let end = (start + len as usize).min(wad.len());
        Ok(wad[start..end].to_vec())
    }
    fn size(&mut self, path: String) -> Result<Option<u64>, PluginError> {
        Ok(if path.is_empty() { self.wad.as_ref().map(|w| w.len() as u64) } else { None })
    }
    fn resolve(&mut self, path: String) -> Result<Option<String>, PluginError> {
        Ok(if path.is_empty() { Some(path) } else { None })
    }
}

impl ResourceLimiter for Host {
    fn memory_growing(&mut self, _current: usize, desired: usize, _max: Option<usize>) -> Result<bool> {
        if desired > 256 << 20 {
            return Ok(false);
        }
        self.peak_memory = self.peak_memory.max(desired);
        Ok(true)
    }
    fn table_growing(&mut self, _c: usize, _d: usize, _m: Option<usize>) -> Result<bool> {
        Ok(true)
    }
}

fn write_png(path: &PathBuf, w: u32, h: u32, rgba: &[u8]) -> Result<()> {
    let file = std::fs::File::create(path)?;
    let mut enc = png::Encoder::new(std::io::BufWriter::new(file), w, h);
    enc.set_color(png::ColorType::Rgba);
    enc.set_depth(png::BitDepth::Eight);
    enc.write_header()?.write_image_data(rgba)?;
    Ok(())
}

/// The scripted keys: (tick, input).
fn script() -> Vec<(u64, Input)> {
    let k = |s: &str| s.to_string();
    let mut v = vec![(1, Input::Focus(true))];
    // Title screen: open the menu, New Game, episode 1, default skill.
    for (i, t) in [100u64, 115, 130, 145].iter().enumerate() {
        let code = if i == 0 { "Backquote" } else { "Enter" };
        v.push((*t, Input::KeyDown(k(code))));
        v.push((*t + 2, Input::KeyUp(k(code))));
    }
    // In the level: walk forward with W, turn, fire, open a door with Space.
    v.push((260, Input::KeyDown(k("KeyW"))));
    v.push((330, Input::KeyDown(k("ArrowLeft"))));
    v.push((345, Input::KeyUp(k("ArrowLeft"))));
    v.push((360, Input::KeyDown(k("ControlLeft"))));
    v.push((380, Input::KeyUp(k("ControlLeft"))));
    v.push((400, Input::KeyUp(k("KeyW"))));
    v.push((405, Input::KeyDown(k("Space"))));
    v.push((407, Input::KeyUp(k("Space"))));
    // Menu again (cursor on New Game), Up wraps to Quit Game: shows the "press Escape" message, Doom keeps running.
    v.push((430, Input::KeyDown(k("Backquote"))));
    v.push((432, Input::KeyUp(k("Backquote"))));
    for t in [440u64] {
        v.push((t, Input::KeyDown(k("ArrowUp"))));
        v.push((t + 1, Input::KeyUp(k("ArrowUp"))));
    }
    v.push((460, Input::KeyDown(k("Enter"))));
    v.push((462, Input::KeyUp(k("Enter"))));
    v.push((480, Input::KeyDown(k("Enter"))));
    v.push((482, Input::KeyUp(k("Enter"))));
    v.push((490, Input::Focus(false)));
    v
}

fn main() -> Result<()> {
    let args: Vec<String> = std::env::args().collect();
    if args.len() < 3 {
        bail!("usage: doom-harness <doom.wasm> <out-dir> [--wad FILE] [--ticks N] [--every N]");
    }
    let wasm = PathBuf::from(&args[1]);
    let out = PathBuf::from(&args[2]);
    std::fs::create_dir_all(&out)?;
    let mut wad_path = None;
    let mut ticks = 520u64;
    let mut every = 20u64;
    let mut i = 3;
    while i < args.len() {
        match args[i].as_str() {
            "--wad" => wad_path = Some(PathBuf::from(&args[i + 1])),
            "--ticks" => ticks = args[i + 1].parse()?,
            "--every" => every = args[i + 1].parse()?,
            a => bail!("unknown argument {a}"),
        }
        i += 2;
    }

    let mut config = Config::new();
    config.consume_fuel(true);
    let engine = Engine::new(&config)?;
    let component = Component::from_file(&engine, &wasm)?;
    let mut linker: Linker<Host> = Linker::new(&engine);
    ScreenPlugin::add_to_linker::<_, HasSelf<_>>(&mut linker, |h| h)?;

    let wad = match &wad_path {
        Some(p) => Some(std::fs::read(p)?),
        None => None,
    };
    let file = wad_path.as_ref().map(|p| FileInfo {
        name: p.file_name().unwrap().to_string_lossy().into_owned(),
        size: wad.as_ref().unwrap().len() as u64,
    });
    let mut store = Store::new(&engine, Host { wad, peak_memory: 0, log_lines: 0 });
    store.limiter(|h| h);
    const BUDGET: u64 = 4_000_000_000;
    store.set_fuel(BUDGET)?;

    let t0 = std::time::Instant::now();
    let plugin = ScreenPlugin::instantiate(&mut store, &component, &linker)?;
    let screen = plugin.craft_plugin_screen_provider();
    let inst_fuel = BUDGET - store.get_fuel()?;
    store.set_fuel(BUDGET)?;
    let t_start = std::time::Instant::now();
    screen.call_start(&mut store, file.as_ref())?.map_err(|e| wasmtime::Error::msg(format!("start: {e:?}")))?;
    let start_fuel = BUDGET - store.get_fuel()?;
    let start_ms = t_start.elapsed().as_secs_f64() * 1e3;

    let script = script();
    let mut max_fuel = 0u64;
    let mut sum_fuel = 0u64;
    let mut max_ms = 0f64;
    let mut frames = 0u64;
    let mut last: Option<(u32, u32, Vec<u8>)> = None;
    for t in 1..=ticks {
        let now_ms = t * 1000 / 35;
        let inputs: Vec<Input> =
            script.iter().filter(|(at, _)| *at == t).map(|(_, i)| i.clone()).collect();
        store.set_fuel(BUDGET)?;
        let tt = std::time::Instant::now();
        let frame = screen
            .call_tick(&mut store, now_ms, &inputs)?
            .map_err(|e| wasmtime::Error::msg(format!("tick {t}: {e:?}")))?;
        let ms = tt.elapsed().as_secs_f64() * 1e3;
        let used = BUDGET - store.get_fuel()?;
        max_fuel = max_fuel.max(used);
        sum_fuel += used;
        max_ms = max_ms.max(ms);
        if let Some(f) = frame {
            if f.width != 320 || f.height != 200 || f.rgba.len() != 320 * 200 * 4 {
                bail!("bad frame {}x{} len {}", f.width, f.height, f.rgba.len());
            }
            frames += 1;
            last = Some((f.width, f.height, f.rgba));
        }
        if t % every == 0 {
            if let Some((w, h, px)) = &last {
                write_png(&out.join(format!("tick{t:04}.png")), *w, *h, px)?;
            }
        }
    }
    let total_s = t0.elapsed().as_secs_f64();
    println!("instantiate fuel: {inst_fuel}");
    println!("start fuel: {start_fuel} ({start_ms:.0} ms wall)");
    println!(
        "ticks: {ticks}, frames: {frames}, fuel per tick: max {max_fuel}, mean {}; max tick wall {max_ms:.1} ms",
        sum_fuel / ticks
    );
    println!("peak linear memory: {:.1} MiB", store.data().peak_memory as f64 / (1 << 20) as f64);
    println!("log lines: {}, total wall {total_s:.1} s", store.data().log_lines);
    Ok(())
}
