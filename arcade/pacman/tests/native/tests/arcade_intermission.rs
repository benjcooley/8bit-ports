//! Continuous level-clear and intermission playback on assembled 6502 instructions.
//! Clang and GCC independently serialize every canonical field and video byte.
#[path = "support/profile6502.rs"]
mod profile6502;
#[path = "../../../../../../compiler/tests/support/mod.rs"]
mod support;

use eightbit_c::c99;
use std::collections::HashMap;
use std::fs;
use std::path::Path;
use std::process::Command;
use support::Cpu;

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

#[test]
#[ignore = "complete intermission replay; run explicitly with --ignored"]
fn intermissions_match_clang_and_gcc_on_native_6502() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../../../../../compiler");
    let directory = root.join(format!("target/arcade-intermission-{}", std::process::id()));
    fs::create_dir_all(&directory).unwrap();
    let fixture = Command::new("python3")
        .arg("-B")
        .arg(Path::new(env!("CARGO_MANIFEST_DIR")).join("../make_intermission_fixture.py"))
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
    let source = fs::read_to_string(directory.join("intermission.c")).unwrap();
    let roots = vec![
        "intermission_action".to_string(),
        "playable_probe".to_string(),
    ];
    let program = c99::compile(&source, &[], &roots, true).unwrap();
    let training = std::env::var("EIGHTBIT_PROFILE").as_deref() == Ok("1");
    let profile = if training {
        eightbit_c::profile::Profile::from_source(&source, "6502", &program).unwrap()
    } else {
        Default::default()
    };
    let outline = training || std::env::var("EIGHTBIT_OUTLINE").as_deref() == Ok("1");
    let mut assembly = c99::backend::emit_with_profile(
        &program,
        c99::backend::EmitOptions {
            outline,
            ..Default::default()
        },
        &profile,
    )
    .unwrap();
    let binary = directory.join("intermission.bin");
    profile6502::mark_entries(&mut assembly);
    c99::link::build(&assembly, &binary, &program.roots).unwrap();
    let manifest = fs::read_to_string(binary.with_extension("json")).unwrap();
    let origin = field(&manifest, "rom_origin");
    let labels = symbols(&binary);
    let mut cpu = Cpu::new(&fs::read(&binary).unwrap(), origin as u16);
    cpu.allow_user_memory(0x200, origin - 0x200).unwrap();
    cpu.memory[0x200..origin].fill(0);
    let initialized = fs::read(directory.join("intermission.data.bin")).unwrap();
    cpu.memory[0x200..0x200 + initialized.len()].copy_from_slice(&initialized);
    let expected = fs::read(directory.join("expected.bin")).unwrap();
    assert_eq!(&expected[..8], b"PMINTR1\0");
    let snapshot_bytes = usize::from(u16::from_le_bytes([expected[8], expected[9]]));
    let output = usize::from(labels["playable_output"]);
    let mut cursor = 10;
    let mut records = 0;
    let mut snapshots = 0;
    let mut frame_cycles = 0u64;
    let mut peak_frame_cycles = 0u64;
    let mut frames = 0u64;
    let mut cinematic_frames = 0u64;
    let mut selected_steps = 0u64;
    let mut cinematic_cycles = 0u64;
    let mut peak_cinematic_cycles = 0u64;
    let mut costs = String::from(
        "record,action,level_before,state_before,scene1_before,scene2_before,scene3_before,cycles,instructions\n",
    );
    while cursor < expected.len() {
        let action = expected[cursor];
        let input = expected[cursor + 1];
        let snapshot = expected[cursor + 2];
        let state_before = expected[cursor + 3];
        let scene1_before = expected[cursor + 4];
        let scene2_before = expected[cursor + 5];
        let scene3_before = expected[cursor + 6];
        let level_before = expected[cursor + 7];
        cursor += 8;
        cpu.memory[usize::from(labels["intermission_action__arg0"])] = action;
        cpu.memory[usize::from(labels["intermission_action__arg1"])] = input;
        let profile = action == 1 && state_before == 32;
        cpu.enable_profile(profile);
        let (_, steps) = cpu
            .call_with_limit(labels["intermission_action"], &[], 2_000_000)
            .unwrap_or_else(|error| {
                panic!(
                    "record {records} action {action}: {error}; {}",
                    directory.display()
                )
            });
        if action == 1 {
            let cycles = cpu.last_cycles();
            frame_cycles += cycles;
            peak_frame_cycles = peak_frame_cycles.max(cycles);
            frames += 1;
            if profile {
                cinematic_frames += 1;
                selected_steps += steps as u64;
                cinematic_cycles += cycles;
                peak_cinematic_cycles = peak_cinematic_cycles.max(cycles);
            }
        }
        costs.push_str(&format!(
            "{records},{action},{level_before},{state_before},{scene1_before},{scene2_before},{scene3_before},{},{steps}\n",
            cpu.last_cycles()
        ));
        if snapshot != 0 {
            cpu.enable_profile(false);
            cpu.call_with_limit(labels["playable_probe"], &[], 500_000)
                .unwrap_or_else(|error| panic!("probe {records}: {error}"));
            let actual = &cpu.memory[output..output + snapshot_bytes];
            let wanted = &expected[cursor..cursor + snapshot_bytes];
            if let Some((offset, (left, right))) = actual
                .iter()
                .zip(wanted)
                .enumerate()
                .find(|(_, (a, b))| a != b)
            {
                panic!("record {records}, canonical offset {offset}: native {left:02x}, host {right:02x}; artifacts {}", directory.display());
            }
            cursor += snapshot_bytes;
            snapshots += 1;
        }
        records += 1;
    }
    assert_eq!(cursor, expected.len());
    assert!(
        frames > 5_000,
        "all original level-table entries plus the high-level clamp"
    );
    println!("{frames} frames, {records} actions, {snapshots} canonical snapshots of {snapshot_bytes} bytes; mean {} / peak {peak_frame_cycles} cycles per frame including queued work", frame_cycles / frames);
    assert_eq!(
        snapshots, records,
        "every action has a complete canonical snapshot"
    );
    assert!(cinematic_frames > 1000);
    println!("{cinematic_frames} frames entered at intermission dispatch: mean {} / peak {peak_cinematic_cycles} cycles", cinematic_cycles / cinematic_frames);
    println!(
        "{} selected frames: {} executed instructions, {} 6502 cycles",
        cinematic_frames, selected_steps, cinematic_cycles
    );
    fs::write(directory.join("cycles.csv"), costs).unwrap();
    profile6502::write_profile(&cpu, &labels, &manifest, &directory, cinematic_cycles);
    println!("Artifacts: {}", directory.display());
}
