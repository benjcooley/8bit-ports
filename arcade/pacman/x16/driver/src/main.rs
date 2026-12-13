//! Native X16 target driver for the unchanged single-file arcade game.
//! The compiler owns C layout/code generation; ca65/ld65 only assemble/link it.
use eightbit_c::c99::{self, ir::Inst};
use std::{collections::BTreeMap, fs, path::Path, process::Command};

mod lz;
mod package;

fn run(tool: &str, args: &[&str]) -> Result<String, String> {
    let result = Command::new(tool)
        .args(args)
        .output()
        .map_err(|e| e.to_string())?;
    if !result.status.success() {
        return Err(format!(
            "{tool}: {}{}",
            String::from_utf8_lossy(&result.stdout),
            String::from_utf8_lossy(&result.stderr)
        ));
    }
    Ok(String::from_utf8_lossy(&result.stdout).into_owned())
}

/// Ask the C frontend about its actual packed target layout, never host offsetof.
fn layout(source: &str) -> Result<String, String> {
    let fields = [
        ("ARCADE_FLIP_SCREEN", "flip_screen"),
        ("X16_AUDIO_REGISTERS", "audio.presented_registers"),
        ("X16_AUDIO_WAVEFORM", "audio.presented_waveform"),
        ("X16_GAME_MODE", "game_mode"),
        ("X16_GAME_STATE", "game_state"),
        ("X16_GAME_CREDITS", "credits"),
        ("X16_RUNTIME_FAULT", "runtime_fault"),
        ("X16_GAME_INPUT0", "input0"),
        ("X16_GAME_INPUT1", "input1"),
        // Let native tests drive both collision paths through the linked
        // target layout, including overlapping ghosts with different states.
        ("X16_FRIGHTENED", "frightened"),
        ("X16_GHOST_FRIGHTENED", "ghost_frightened"),
        ("X16_GHOST_INACTIVE", "ghost_inactive"),
        ("X16_SELECTED", "selected"),
        ("X16_LETHAL", "lethal"),
        ("X16_COMBO", "combo"),
    ];
    let mut probe = format!("{source}\n#include <stddef.h>\n");
    let mut roots = Vec::new();
    for (name, field) in fields {
        probe += &format!("uint16_t {name}(void) {{ return offsetof(arcade_game_t, {field}); }}\n");
        roots.push(name.to_string());
    }
    let program = c99::compile(&probe, &[], &roots, true)?;
    let mut output =
        String::from("; Generated from cc8b's C layout; do not edit.\n.import arcade_game\n");
    for function in program.functions {
        let constants: BTreeMap<_, _> = function
            .instructions
            .iter()
            .filter_map(|i| match i {
                Inst::Const { dst, value } => Some((*dst, *value)),
                _ => None,
            })
            .collect();
        let offset = function
            .instructions
            .iter()
            .find_map(|i| match i {
                Inst::Return(Some(value)) => constants.get(value),
                _ => None,
            })
            .ok_or_else(|| format!("layout did not fold: {}", function.name))?;
        output += &format!(
            "{} = arcade_game + {offset}\n.ifdef X16_EXPORT_LAYOUT\n.export {}\n.endif\n",
            function.name, function.name
        );
    }
    Ok(output)
}

fn build() -> Result<(), String> {
    // Resolve the adapter and core relative to this crate, independent of cwd.
    let target = Path::new(env!("CARGO_MANIFEST_DIR")).parent().unwrap();
    let mut no_profile = false;
    let mut invincible = false;
    let mut package_only = false;
    let mut directory = None;
    for arg in std::env::args().skip(1) {
        match arg.as_str() {
            "--no-profile" => no_profile = true,
            "--invincible" => invincible = true,
            "--package-only" => package_only = true,
            _ if directory.is_none() && !arg.starts_with('-') => directory = Some(arg),
            _ => return Err("usage: arcade_x16 [--no-profile] [--invincible] [--package-only] [build-directory]".into()),
        }
    }
    if package_only && (directory.is_none() || invincible) {
        return Err(
            "--package-only needs an existing build directory and cannot change its game rules"
                .into(),
        );
    }
    let output = directory.map_or_else(
        || {
            let base = target.join("../../../../build/arcade-x16");
            if invincible {
                base.join("practice")
            } else {
                base
            }
        },
        Into::into,
    );
    fs::create_dir_all(&output).map_err(|e| e.to_string())?;
    let output = output.canonicalize().map_err(|e| e.to_string())?;
    if package_only {
        let bytes = package::build(&output, target)?;
        println!(
            "Self-contained PRG: {bytes} bytes, {}",
            output.join("single/PACMAN.PRG").display()
        );
        return Ok(());
    }
    // No stale success manifest should survive a failed build.
    let manifest = output.join("pacman.json");
    if manifest.exists() {
        fs::remove_file(&manifest).map_err(|e| e.to_string())?;
    }
    let source =
        fs::read_to_string(target.join("../pacman_arcade.c")).map_err(|e| e.to_string())?;
    let roots = ["arcade_boot", "arcade_start_one_player", "arcade_frame"].map(String::from);
    let mut defines = Vec::new();
    if invincible {
        defines.push(("ARCADE_INVINCIBLE".into(), "1".into()));
    }
    let program = c99::compile(&source, &defines, &roots, true)?;
    // Keep the size build when the core has no guidance for this CPU.
    let profile = if no_profile {
        None
    } else {
        eightbit_c::profile::Profile::discover(&source, "6502", &program)?
    };
    if let Some(profile) = &profile {
        println!("6502 profile: {}", profile.summary());
    }
    let assembly = c99::backend::emit_with_profile(
        &program,
        c99::backend::EmitOptions {
            outline: true,
            ..Default::default()
        },
        &profile.unwrap_or_default(),
    )?;
    fs::write(output.join("core.s"), assembly).map_err(|e| e.to_string())?;
    fs::write(output.join("x16_layout.inc"), layout(&source)?).map_err(|e| e.to_string())?;
    let path = |name: &str| output.join(name).to_string_lossy().into_owned();
    run("ca65", &[&path("core.s"), "-o", &path("core.o")])?;
    let info = run("od65", &["--dump-segments", &path("core.o")])?;
    let mut sizes = BTreeMap::new();
    let mut name = String::new();
    for line in info.lines().map(str::trim) {
        if let Some(value) = line.strip_prefix("Name:") {
            name = value.trim().trim_matches('"').to_string();
        }
        if let Some(value) = line.strip_prefix("Size:") {
            sizes.insert(
                name.clone(),
                value.trim().parse::<usize>().map_err(|e| e.to_string())?,
            );
        }
    }
    let bss = *sizes.get("BSS").ok_or("missing BSS")?;
    let rodata = *sizes.get("RODATA").ok_or("missing RODATA")?;
    if sizes.get("DATA") != Some(&0) {
        return Err("X16 startup currently requires zero-initialized mutable game data".into());
    }
    if sizes["ZEROPAGE"] > 21 || bss + rodata > 8192 {
        return Err("core exceeds allocated X16 state/scratch regions".into());
    }
    let data_origin = (0xa000 + bss + 3) & !3;
    let quoted = path("core-constants.bin")
        .replace('\\', "\\\\")
        .replace('"', "\\\"");
    let config = format!(
        r#"MEMORY {{
 HEADER: start=$0000,size=2,file=%O;
 MAIN: start=$0801,size=$96FF,file=%O;
 ZP: start=$0040,size=21,type=rw,file="";
 STATE: start=$A000,size=${bss:04X},type=rw,file="";
 CONSTANTS: start=${data_origin:04X},size=${:04X},file="{quoted}";
}}
SEGMENTS {{
 LOADADDR: load=HEADER,type=ro;
 BASIC: load=MAIN,type=ro;
 STARTUP: load=MAIN,type=ro;
 CODE: load=MAIN,type=ro,define=yes;
 ZEROPAGE: load=ZP,type=zp,define=yes;
 BSS: load=STATE,type=bss,define=yes;
 DATA: load=STATE,type=rw,optional=yes;
 RODATA: load=CONSTANTS,type=ro,define=yes;
}}
"#,
        0xc000 - data_origin
    );
    fs::write(output.join("pacman.cfg"), config).map_err(|e| e.to_string())?;
    for module in ["startup", "video", "audio"] {
        run(
            "ca65",
            &[
                &target.join(format!("{module}.s")).to_string_lossy(),
                "-I",
                &output.to_string_lossy(),
                "-o",
                &path(&format!("{module}.o")),
            ],
        )?;
    }
    run(
        "ld65",
        &[
            "-C",
            &path("pacman.cfg"),
            "-o",
            &path("PACMAN.PRG"),
            "-m",
            &path("pacman.map"),
            "-Ln",
            &path("pacman.lbl"),
            &path("startup.o"),
            &path("core.o"),
            &path("video.o"),
            &path("audio.o"),
        ],
    )?;
    let mut constants = (data_origin as u16).to_le_bytes().to_vec();
    constants.extend(fs::read(output.join("core-constants.bin")).map_err(|e| e.to_string())?);
    let total_rodata = constants.len() - 2;
    if total_rodata < rodata || data_origin + total_rodata > 0xc000 {
        return Err("unexpected initialized core image extent".into());
    }
    fs::write(output.join("X16CORE.BIN"), constants).map_err(|e| e.to_string())?;
    let prg = fs::metadata(output.join("PACMAN.PRG"))
        .map_err(|e| e.to_string())?
        .len() as usize;
    let fixed = prg - 2;
    let report = format!("{{\n  \"target\": \"commander-x16\",\n  \"fixed_origin\": 2049,\n  \"fixed_bytes\": {fixed},\n  \"fixed_free\": {},\n  \"core_code_bytes\": {},\n  \"adapter_bytes\": {},\n  \"bss_origin\": 40960,\n  \"bss_bytes\": {bss},\n  \"rodata_origin\": {data_origin},\n  \"rodata_bytes\": {total_rodata},\n  \"core_rodata_bytes\": {rodata},\n  \"bank1_free\": {}\n}}\n", 0x96ff - fixed, sizes["CODE"], fixed - sizes["CODE"], 0xc000 - data_origin - total_rodata);
    fs::write(&manifest, &report).map_err(|e| e.to_string())?;
    print!("{report}");
    let single_bytes = package::build(&output, target)?;
    println!(
        "Self-contained PRG: {single_bytes} bytes, {}",
        output.join("single/PACMAN.PRG").display()
    );
    Ok(())
}

fn main() {
    if let Err(error) = build() {
        eprintln!("arcade-x16: {error}");
        std::process::exit(1);
    }
}
