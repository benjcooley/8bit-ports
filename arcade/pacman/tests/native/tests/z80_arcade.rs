//! Continuous translated-game playback on independently executed Z80 instructions.
//! Clang and GCC independently serialize every canonical field and video byte.
#[path = "../../../../../../compiler/tests/z80_support/mod.rs"]
mod z80_support;

use eightbit_c::{c99, z80};
use std::collections::HashMap;
use std::fs;
use std::path::Path;
use std::process::{Command, Stdio};
use z80_support::Cpu;

fn field(manifest: &str, name: &str) -> usize {
    manifest
        .lines()
        .find_map(|line| {
            line.trim()
                .strip_prefix(&format!("\"{name}\": "))
                .map(|value| value.trim_end_matches(',').parse().unwrap())
        })
        .unwrap()
}

fn symbols(binary: &Path) -> HashMap<String, u16> {
    fs::read_to_string(binary.with_extension("lbl"))
        .unwrap()
        .lines()
        .filter_map(|line| {
            let fields: Vec<_> = line.split_whitespace().collect();
            (fields.len() == 3 && fields[0] == "al").then(|| {
                (
                    fields[2].trim_start_matches('.').to_owned(),
                    u16::from_str_radix(fields[1], 16).unwrap(),
                )
            })
        })
        .collect()
}

/// The target ABI packs these integer-only records with one-byte alignment and
/// little-endian scalars. Host reference programs serialize every named field
/// independently, so host padding is never treated as the expected byte layout.
/// Capture RAM in the test runner: compiling the large diagnostic serializer and
/// its 2.7 KiB buffer alongside the game would exceed this initial target's map.
fn snapshot(cpu: &Cpu, labels: &HashMap<String, u16>) -> Vec<u8> {
    let bytes = |name: &str, length: usize| {
        let at = usize::from(labels[name]);
        &cpu.memory[at..at + length]
    };
    let mut result = bytes("arcade_game", 611).to_vec();
    let sprites = bytes("arcade_sprite_output", 12);
    let pixels = bytes("arcade_sprite_output_pixel", 12);
    for index in 0..6 {
        result.extend_from_slice(&sprites[index * 2..index * 2 + 2]);
        result.extend_from_slice(&pixels[index * 2..index * 2 + 2]);
    }
    result.extend_from_slice(bytes("arcade_video_tiles", 1024));
    result.extend_from_slice(bytes("arcade_video_colors", 1024));
    result
}

fn render_captures(root: &Path, directory: &Path, captures: &[u64]) {
    let renderer = directory.join("capture");
    let built = Command::new("clang")
        .args(["-std=c99", "-O2", "-Wall", "-Wextra", "-Werror"])
        .arg("-I")
        .arg(root.join("include"))
        .arg("-I")
        .arg(Path::new(env!("CARGO_MANIFEST_DIR")).join("../.."))
        .arg(Path::new(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures/z80_capture.c"))
        .arg("-o")
        .arg(&renderer)
        .output()
        .unwrap();
    assert!(
        built.status.success(),
        "{}",
        String::from_utf8_lossy(&built.stderr)
    );
    for frame in captures {
        let input = fs::File::open(directory.join(format!("native-frame-{frame:04}.bin"))).unwrap();
        let output =
            fs::File::create(directory.join(format!("native-frame-{frame:04}.ppm"))).unwrap();
        assert!(Command::new(&renderer)
            .stdin(Stdio::from(input))
            .stdout(Stdio::from(output))
            .status()
            .unwrap()
            .success());
    }
}

#[test]
#[ignore = "continuous full-game replay; run explicitly with --ignored"]
fn playable_arcade_matches_clang_and_gcc_on_native_z80() {
    replay("playable");
}

#[test]
#[ignore = "natural attract, paid one/two-player games; run explicitly with --ignored"]
fn frontend_arcade_matches_clang_and_gcc_on_native_z80() {
    replay("frontend");
}

#[test]
#[ignore = "all intermission dispatches; run explicitly with --ignored"]
fn intermissions_match_clang_and_gcc_on_native_z80() {
    replay("intermission");
}

#[test]
fn multiplication_core_is_comparable_to_the_original_rom_square() {
    // Select Pac-Man $2A12..$2A22 only after verifying all four program banks.
    // The ROM takes A and initializes DE itself; our general product takes A
    // and already zero-extended DE. Both return the complete product in HL.
    let rom = Command::new("python3")
        .current_dir(Path::new(env!("CARGO_MANIFEST_DIR")).join(".."))
        .args(["-B", "-c", "import sys; from verified_reference import verified_program_bytes; sys.stdout.buffer.write(verified_program_bytes()[0x2a12:0x2a23])"])
        .output()
        .expect("run the Pac-Man reference loader");
    assert!(
        rom.status.success(),
        "{}",
        String::from_utf8_lossy(&rom.stderr)
    );
    assert_eq!(rom.stdout.len(), 17);
    let mut original = Cpu::new(&rom.stdout, 0x2a12);
    original.allow_memory(0xd000, 4);
    original.add_code(
        &[0x3a, 0, 0xd0, 0xcd, 0x12, 0x2a, 0x22, 2, 0xd0, 0xc9],
        0xe000,
    );
    // Compile a general widening multiply so the comparison exercises the
    // same helper as ordinary C, with no assumption that its operands match.
    let source =
        "#include <stdint.h>\nuint16_t product(uint8_t a, uint8_t b) { return (uint16_t)a * b; }";
    let program = c99::compile(source, &[], &["product".into()], true).unwrap();
    let assembly = z80::backend::emit(&program).unwrap();
    let directory = Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("../../../../../compiler/target")
        .join(format!("z80-square-{}", std::process::id()));
    fs::create_dir_all(&directory).unwrap();
    let binary = directory.join("product.bin");
    z80::link::build(&assembly, &binary, &program.roots).unwrap();
    let manifest = fs::read_to_string(binary.with_extension("json")).unwrap();
    let origin = field(&manifest, "rom_origin");
    let labels = symbols(&binary);
    let mut native = Cpu::new(&fs::read(&binary).unwrap(), origin as u16);
    native.allow_memory(0xd000, 4);
    let helper = labels["__eb_z80_w2u"];
    native.add_code(
        &[
            0x3a,
            0,
            0xd0,
            0x5f,
            0x16,
            0,
            0xcd,
            helper as u8,
            (helper >> 8) as u8,
            0x22,
            2,
            0xd0,
            0xc9,
        ],
        0xe000,
    );
    let mut original_cycles = 0u64;
    let mut generated_cycles = 0u64;
    for value in 0..=255u16 {
        original.memory[0xd000] = value as u8;
        original.call(0xe000).unwrap();
        native.memory[0xd000] = value as u8;
        native.call(0xe000).unwrap();
        for cpu in [&original, &native] {
            assert_eq!(
                u16::from_le_bytes([cpu.memory[0xd002], cpu.memory[0xd003]]),
                value * value
            );
        }
        original_cycles += original.cycles - 56;
        generated_cycles += native.cycles - 67;
    }
    let bytes = usize::from(labels["__cc8b_code_end"] - helper);
    assert_eq!(bytes, 12);
    assert!(generated_cycles <= original_cycles);
    eprintln!("ROM square core17bytes/{}mean T-states; native general-product core{bytes}bytes/{}mean T-states (caller setup/CALL excluded, RET included)",original_cycles/256,generated_cycles/256);
}

fn replay(kind: &str) {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../../../../../compiler");
    let frontend = kind == "frontend";
    let intermission = kind == "intermission";
    let directory = root.join(format!("target/z80-arcade-{kind}-{}", std::process::id()));
    fs::create_dir_all(&directory).unwrap();
    let fixture = Command::new("python3")
        .arg("-B")
        .arg(Path::new(env!("CARGO_MANIFEST_DIR")).join(format!("../make_{kind}_fixture.py")))
        .arg(&directory)
        .output()
        .unwrap();
    assert!(
        fixture.status.success(),
        "{}{}",
        String::from_utf8_lossy(&fixture.stdout),
        String::from_utf8_lossy(&fixture.stderr)
    );
    print!("{}", String::from_utf8_lossy(&fixture.stdout));
    let source = fs::read_to_string(directory.join(format!("{kind}.c"))).unwrap();
    let entry = format!("{kind}_action");
    let roots = vec![entry.clone()];
    let program = c99::compile(&source, &[], &roots, true).unwrap();
    for (name, length) in [
        ("arcade_game", 611),
        ("arcade_sprite_output", 12),
        ("arcade_sprite_output_pixel", 12),
        ("arcade_video_tiles", 1024),
        ("arcade_video_colors", 1024),
    ] {
        assert_eq!(
            program
                .objects
                .iter()
                .find(|object| object.name == name)
                .unwrap()
                .data
                .len(),
            length,
            "canonical target object layout changed: {name}"
        );
    }
    let training = std::env::var("EIGHTBIT_PROFILE").as_deref() == Ok("1");
    let profile = if training {
        eightbit_c::profile::Profile::from_source(&source, "z80", &program).unwrap()
    } else {
        Default::default()
    };
    let assembly = z80::backend::emit_with_profile(
        &program,
        z80::backend::EmitOptions {
            outline: training || std::env::var("EIGHTBIT_OUTLINE").as_deref() == Ok("1"),
            ..Default::default()
        },
        &profile,
    )
    .unwrap()
    .assembly;
    let binary = directory.join(format!("{kind}.bin"));
    z80::link::build(&assembly, &binary, &program.roots).unwrap();
    let manifest = fs::read_to_string(binary.with_extension("json")).unwrap();
    let origin = field(&manifest, "rom_origin");
    let labels = symbols(&binary);
    let mut cpu = Cpu::new(&fs::read(&binary).unwrap(), origin as u16);
    cpu.allow_memory(0x200, origin - 0x200);
    cpu.memory[0x200..origin].fill(0);
    let initialized = fs::read(binary.with_extension("data.bin")).unwrap();
    cpu.memory[0x200..0x200 + initialized.len()].copy_from_slice(&initialized);
    let expected = fs::read(directory.join("expected.bin")).unwrap();
    let magic = match kind {
        "playable" => b"PMPLAY2\0",
        "frontend" => b"PMFRNT1\0",
        "intermission" => b"PMINTR1\0",
        _ => panic!("unknown fixture"),
    };
    assert_eq!(&expected[..8], magic);
    let snapshot_bytes = usize::from(u16::from_le_bytes([expected[8], expected[9]]));
    assert_eq!(snapshot_bytes, 2683);
    let mut cursor = 10;
    let mut records = 0;
    let mut snapshots = 0;
    let mut frame_cycles = 0u64;
    let mut peak_frame_cycles = 0u64;
    let mut frames = 0u64;
    let mut active_frames = 0u64;
    let mut selected_steps = 0u64;
    let mut active_cycles = 0u64;
    let mut peak_active_cycles = 0u64;
    let mut costs = String::from("record,action,mode_before,state_before,t_states,instructions\n");
    let mut captures = Vec::new();
    while cursor < expected.len() {
        let action = expected[cursor];
        let input = expected[cursor + 1];
        let has_snapshot = expected[cursor + if frontend { 3 } else { 2 }];
        let state_before = expected[cursor + if frontend { 6 } else { 3 }];
        let mode_before = if frontend { expected[cursor + 4] } else { 3 };
        let selected_state = if intermission { 32 } else { 3 };
        let profile = action == 1 && mode_before == 3 && state_before == selected_state;
        cpu.enable_profile(profile);
        cpu.memory[usize::from(labels[&format!("{entry}__arg0")])] = action;
        cpu.memory[usize::from(labels[&format!("{entry}__arg1")])] = input;
        if frontend {
            cpu.memory[usize::from(labels[&format!("{entry}__arg2")])] = expected[cursor + 2];
        }
        cursor += if kind == "playable" { 4 } else { 8 };
        cpu.call_with_limit(labels[&entry], 5_000_000)
            .unwrap_or_else(|error| {
                panic!(
                    "record {records} action {action}: {error}; {}",
                    directory.display()
                )
            });
        if action == 1 {
            let cycles = cpu.cycles;
            frame_cycles += cycles;
            peak_frame_cycles = peak_frame_cycles.max(cycles);
            frames += 1;
            if profile {
                active_frames += 1;
                selected_steps += cpu.steps as u64;
                active_cycles += cycles;
                peak_active_cycles = peak_active_cycles.max(cycles);
            }
        }
        costs.push_str(&format!(
            "{records},{action},{mode_before},{state_before},{},{}\n",
            cpu.cycles, cpu.steps
        ));
        if has_snapshot != 0 {
            let actual = self::snapshot(&cpu, &labels);
            let wanted = &expected[cursor..cursor + snapshot_bytes];
            if let Some((offset, (left, right))) = actual
                .iter()
                .zip(wanted)
                .enumerate()
                .find(|(_, (a, b))| a != b)
            {
                panic!("record {records}, canonical offset {offset}: native {left:02x}, host {right:02x}; artifacts {}", directory.display());
            }
            if kind == "playable"
                && matches!(frames, 129 | 257 | 513)
                && !captures.contains(&frames)
            {
                // Packed arcade_game.flip_screen is canonical byte 604. The
                // renderer consumes only this output, sprite registers and
                // video bytes; it never runs the host game's behavior.
                let mut presentation = vec![actual[604]];
                presentation.extend_from_slice(&actual[611..]);
                fs::write(
                    directory.join(format!("native-frame-{frames:04}.bin")),
                    presentation,
                )
                .unwrap();
                captures.push(frames);
            }
            cursor += snapshot_bytes;
            snapshots += 1;
        }
        records += 1;
    }
    assert_eq!(cursor, expected.len());
    assert!(
        frames
            > if frontend {
                30_000
            } else if intermission {
                5_000
            } else {
                6_000
            }
    );
    if intermission {
        assert_eq!(
            records, snapshots,
            "every cinematic frame has a canonical snapshot"
        );
        assert!(active_frames > 1000);
    }
    println!("{frames} frames, {records} actions, {snapshots} canonical snapshots of {snapshot_bytes} bytes; mean {} / peak {peak_frame_cycles} T-states per frame including queued work", frame_cycles / frames);
    println!("{kind}: {active_frames} profiled active/cinematic frames: mean {} / peak {peak_active_cycles} T-states, including queued work", active_cycles / active_frames);
    println!(
        "{} selected frames: {} executed instructions, {} Z80 T-states",
        active_frames, selected_steps, active_cycles
    );
    fs::write(directory.join("cycles.csv"), costs).unwrap();
    write_profile(&cpu, &labels, &manifest, &directory, active_cycles);
    if kind == "playable" {
        assert_eq!(captures, [129, 257, 513]);
        render_captures(&root, &directory, &captures);
    }
    println!("Artifacts: {}", directory.display());
}

fn write_profile(
    cpu: &Cpu,
    labels: &HashMap<String, u16>,
    manifest: &str,
    directory: &Path,
    expected_cycles: u64,
) {
    let profile = cpu.profile_cycles.as_ref().unwrap();
    assert_eq!(profile.iter().sum::<u64>(), expected_cycles);
    let mut entries: Vec<_> = labels
        .iter()
        .filter_map(|(name, &address)| {
            let helper = name.strip_prefix("__eb_z80_").is_some_and(|suffix| {
                suffix.len() == 3
                    && matches!(suffix.as_bytes()[0], b'm' | b'd' | b'w')
                    && matches!(suffix.as_bytes()[1], b'1' | b'2' | b'4')
                    && matches!(suffix.as_bytes()[2], b's' | b'u')
            });
            // Switch tables are linked in CODE after the routines. Charging
            // their bytes to the final function distorts ROM size comparisons.
            (name.starts_with("__eb_fn_")
                || name.starts_with("__eb_z80_switch_table_")
                || name.starts_with("__eb_z80_outline_")
                || helper
                || name == "__eb_contract_fail")
                .then_some((usize::from(address), name.clone()))
        })
        .collect();
    entries.sort();
    let end = field(manifest, "rom_origin") + field(manifest, "code_bytes");
    let mut rows = Vec::new();
    for (index, (start, name)) in entries.iter().enumerate() {
        let next = entries.get(index + 1).map_or(end, |entry| entry.0);
        let cycles: u64 = profile[*start..next].iter().sum();
        rows.push((
            cycles,
            next - start,
            name.trim_start_matches("__eb_fn_").to_string(),
        ));
    }
    assert_eq!(rows.iter().map(|row| row.0).sum::<u64>(), expected_cycles);
    rows.sort_by(|a, b| b.0.cmp(&a.0).then(a.2.cmp(&b.2)));
    let origin = field(manifest, "rom_origin");
    // This is a candidate list. The offline trainer removes fixture-only
    // symbols and redundant hints using the actual release entry points.
    let weights = rows
        .iter()
        .filter(|(_, _, name)| !name.starts_with("__eb_"))
        .map(|(cycles, _, name)| (name.as_str(), *cycles));
    let yaml = eightbit_c::profile::Profile::train(weights).yaml("z80");
    std::fs::write(directory.join("profile.yaml"), yaml).unwrap();
    let branches = eightbit_c::profile::control::report(
        "z80",
        &cpu.memory,
        cpu.profile_hits.as_ref().unwrap(),
        cpu.profile_taken.as_ref().unwrap(),
        profile,
        origin,
        end,
    );
    std::fs::write(directory.join("branches.yaml"), branches).unwrap();
    let mut report = String::from("function,code_bytes,self_cycles,target\n");
    for (cycles, bytes, name) in rows {
        report.push_str(&format!("{name},{bytes},{cycles},z80\n"));
    }
    fs::write(directory.join("hot-functions.csv"), report).unwrap();
}
