//! Proof obligations on the actual game, and opt-in queue guard execution.
//! Comment instrumentation is deliberately test-only: ordinary C ignores it.
#[path = "../../../../../../compiler/tests/support/mod.rs"]
mod support;

use eightbit_c::c99::{self, ir::Inst};
use std::collections::HashMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::atomic::{AtomicUsize, Ordering};
use support::{Cpu, MemoryAccess};

const GAME: &str = include_str!("../../../pacman_arcade.c");
const WRAPPER: &str = include_str!("fixtures/arcade_contracts.c");
const ROOTS: &[&str] = &[
    "contract_indices",
    "contract_queue_observe",
    "contract_values",
    "contract_boundaries",
    "arcade_queue_init",
    "arcade_queue_push",
    "arcade_queue_pop",
];
static NEXT: AtomicUsize = AtomicUsize::new(0);

fn directory(name: &str) -> PathBuf {
    let path = Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("../../../../../compiler/target")
        .join(format!(
            "arcade-contracts-{}-{}-{name}",
            std::process::id(),
            NEXT.fetch_add(1, Ordering::Relaxed)
        ));
    fs::create_dir_all(&path).unwrap();
    path
}
fn compile(source: &str, optimized: bool, debug: bool, roots: &[String]) -> c99::ir::Program {
    let defines = if debug {
        vec![("ARCADE_DEBUG_CONTRACTS".into(), "1".into())]
    } else {
        vec![]
    };
    c99::compile_with_options(source, &defines, Some(roots), optimized, false).unwrap()
}
fn guards(program: &c99::ir::Program) -> usize {
    program
        .functions
        .iter()
        .flat_map(|f| &f.instructions)
        .filter(|i| matches!(i, Inst::Guard { .. } | Inst::Trap { .. }))
        .count()
}

#[test]
fn every_exported_game_root_proves_with_and_without_optimization() {
    assert!(!GAME.contains("/*@ assume("));
    assert_eq!(GAME.matches("/*@ prove(").count(), 9);
    assert_eq!(GAME.matches("/*@ assert(").count(), 2);
    for optimized in [false, true] {
        let release = compile(GAME, optimized, false, &[]);
        assert_eq!(guards(&release), 0);
        let debug = compile(GAME, optimized, true, &[]);
        assert_eq!(guards(&debug), 2, "only the two queue checks need guards");
    }
}

#[test]
fn weakened_real_game_bounds_fail_their_proof_obligations() {
    for (before, after, root) in [
        ("i < 32u; ++i", "i < 33u; ++i", "arcade_queue_init"),
        (
            "& 0x1fffu",
            "& 0x3fffu",
            "arcade_frightened_random_direction",
        ),
        (
            "index >= ARCADE_MESSAGE_COUNT",
            "index > ARCADE_MESSAGE_COUNT",
            "arcade_message",
        ),
        (
            "if (envelope >= 5u)",
            "if (envelope >= 6u)",
            "arcade_sound_envelope",
        ),
    ] {
        assert_eq!(GAME.matches(before).count(), 1);
        let mutated = GAME.replacen(before, after, 1);
        for optimized in [false, true] {
            let error = c99::compile(&mutated, &[], &[root.into()], optimized).unwrap_err();
            assert!(
                error.contains("prove contract") || error.contains("provably false"),
                "{root}: {error}"
            );
        }
    }
}

struct Native {
    cpu: Cpu,
    symbols: HashMap<String, u16>,
    game: std::ops::Range<usize>,
    directory: PathBuf,
}
impl Native {
    fn new(debug: bool) -> Self {
        let source = format!("{GAME}\n{WRAPPER}");
        let roots = ROOTS.iter().map(|s| s.to_string()).collect::<Vec<_>>();
        let program = compile(&source, true, debug, &roots);
        let game_size = program
            .objects
            .iter()
            .find(|o| o.name == "arcade_game")
            .unwrap()
            .data
            .len();
        let assembly = c99::backend::emit(&program).unwrap();
        let directory = directory(if debug { "debug" } else { "release" });
        let binary = directory.join("game.bin");
        c99::link::build(&assembly, &binary, &program.roots).unwrap();
        let manifest = fs::read_to_string(binary.with_extension("json")).unwrap();
        let origin: usize = manifest
            .lines()
            .find_map(|line| {
                line.trim()
                    .strip_prefix("\"rom_origin\": ")
                    .map(|n| n.trim_end_matches(',').parse().unwrap())
            })
            .unwrap();
        let symbols: HashMap<String, u16> = fs::read_to_string(binary.with_extension("lbl"))
            .unwrap()
            .lines()
            .filter_map(|line| {
                let fields: Vec<_> = line.split_whitespace().collect();
                (fields.len() == 3 && fields[0] == "al").then(|| {
                    (
                        fields[2].trim_start_matches('.').into(),
                        u16::from_str_radix(fields[1], 16).unwrap(),
                    )
                })
            })
            .collect();
        let mut cpu = Cpu::new(&fs::read(&binary).unwrap(), origin as u16);
        cpu.allow_user_memory(0x200, origin - 0x200).unwrap();
        cpu.memory[0x200..origin].fill(0);
        cpu.clear_zero_page_bss(&symbols);
        let data = fs::read(binary.with_extension("data.bin")).unwrap();
        cpu.memory[0x200..0x200 + data.len()].copy_from_slice(&data);
        let start = symbols["arcade_game"] as usize;
        Self {
            cpu,
            symbols,
            game: start..start + game_size,
            directory,
        }
    }
    fn input(&mut self, a: u8, b: u8) {
        let at = self.symbols["contract_input"] as usize;
        self.cpu.memory[at..at + 2].copy_from_slice(&[a, b]);
    }
    fn call(&mut self, name: &str, arguments: &[u8]) -> Result<(), String> {
        for (i, &value) in arguments.iter().enumerate() {
            self.cpu.memory[self.symbols[&format!("{name}__arg{i}")] as usize] = value;
        }
        self.cpu.call(self.symbols[name], &[]).map(|_| ())
    }
    fn output(&self) -> &[u8] {
        let at = self.symbols["contract_output"] as usize;
        &self.cpu.memory[at..at + 8]
    }
    fn result(&self, name: &str) -> u8 {
        self.cpu.memory[self.symbols[&format!("{name}__result")] as usize]
    }
}

#[test]
fn queue_guards_reject_every_bad_byte_before_reading_or_writing_a_slot() {
    let mut native = Native::new(true);
    let mut seen_sites = Vec::new();
    for name in ["arcade_queue_push", "arcade_queue_pop"] {
        for index in 32u8..=255 {
            native.call("arcade_queue_init", &[]).unwrap();
            native.input(index, 0);
            native.call("contract_indices", &[]).unwrap();
            let before = native.cpu.memory[native.game.clone()].to_vec();
            native.cpu.trace_user_memory(true);
            let args: &[u8] = if name.ends_with("push") {
                &[7, 0xa5]
            } else {
                &[]
            };
            let error = native.call(name, args).unwrap_err();
            assert!(
                error.contains("unsupported opcode $00"),
                "{name}({index}): {error}"
            );
            assert_eq!(&native.cpu.memory[native.game.clone()], &before);
            let observations: Vec<_> = native
                .cpu
                .memory_accesses()
                .iter()
                .filter(|event| {
                    let address = match event {
                        MemoryAccess::Read { address, .. }
                        | MemoryAccess::Write { address, .. } => *address,
                    };
                    native.game.contains(&(address as usize))
                })
                .collect();
            assert!(!observations.is_empty());
            let MemoryAccess::Read {
                address: index_address,
                value,
            } = observations[0]
            else {
                panic!("guard must precede writes: {observations:?}");
            };
            assert_eq!(*value, index);
            assert!(observations.iter().all(|event| matches!(event,
                MemoryAccess::Read { address, value } if address == index_address && *value == index
            )), "only the index may be read: {observations:?}");
            let at = native.symbols["__eb_contract_site"] as usize;
            let site = u16::from_le_bytes(native.cpu.memory[at..at + 2].try_into().unwrap());
            assert_ne!(site, 0);
            if index == 32 {
                seen_sites.push(site);
            } else {
                assert_eq!(site, *seen_sites.last().unwrap());
            }
            native.cpu.trace_user_memory(false);
        }
    }
    assert_ne!(seen_sites[0], seen_sites[1]);
}

#[test]
fn all_ring_positions_and_command_bytes_keep_original_queue_semantics() {
    let mut release = Native::new(false);
    let mut debug = Native::new(true);
    for index in 0u8..32 {
        for command in 0u8..=255 {
            let parameter = command ^ 0xa5;
            for native in [&mut release, &mut debug] {
                native.call("arcade_queue_init", &[]).unwrap();
                native.input(index, 0);
                native.call("contract_indices", &[]).unwrap();
                native
                    .call("arcade_queue_push", &[command, parameter])
                    .unwrap();
                native.call("arcade_queue_pop", &[]).unwrap();
                assert_eq!(native.result("arcade_queue_pop"), u8::from(command < 128));
                native.call("contract_queue_observe", &[]).unwrap();
                let next = (index + 1) & 31;
                let output = native.output();
                assert_eq!(
                    &output[..2],
                    &[next, if command < 128 { next } else { index }]
                );
                if command < 128 {
                    assert_eq!(&output[2..6], &[command, parameter, 255, 255]);
                } else {
                    assert_eq!(&output[4..6], &[command, parameter]);
                }
            }
            assert_eq!(
                &release.cpu.memory[release.game.clone()],
                &debug.cpu.memory[debug.game.clone()]
            );
        }
    }
}

// These predicates use only pure unsigned byte/word values and constants; their
// truth is identical under C16 and host integer promotions. We instrument both
// prove and assert so host tests check the actual source annotations, too.
fn instrument(source: &str) -> String {
    let mut output = String::new();
    let mut rest = source;
    while let Some(begin) = rest.find("/*@") {
        output.push_str(&rest[..begin]);
        let tail = &rest[begin + 3..];
        let end = tail.find("@*/").unwrap();
        for directive in tail[..end]
            .split(';')
            .map(str::trim)
            .filter(|s| !s.is_empty())
        {
            let predicate = directive
                .strip_prefix("prove(")
                .or_else(|| directive.strip_prefix("assert("))
                .unwrap()
                .strip_suffix(')')
                .unwrap();
            output.push_str(&format!("assert(({predicate}));"));
        }
        rest = &tail[end + 3..];
    }
    output.push_str(rest);
    output
}
fn host_compilers() -> Vec<String> {
    let mut result = vec!["clang".into()];
    for candidate in ["gcc", "gcc-16", "gcc-15", "gcc-14", "gcc-13"] {
        if let Ok(output) = Command::new(candidate).arg("--version").output() {
            if output.status.success()
                && !String::from_utf8_lossy(&output.stdout)
                    .to_lowercase()
                    .contains("clang")
            {
                result.push(candidate.into());
                break;
            }
        }
    }
    assert_eq!(result.len(), 2, "both Clang and genuine GCC are required");
    result
}
#[test]
fn ordinary_and_checked_hosts_match_native_for_every_word_and_boundary_byte() {
    let mut native = Native::new(true);
    let mut expected = Vec::new();
    for word in 0u32..65536 {
        let lo = word as u8;
        let hi = (word >> 8) as u8;
        native.input(lo, hi);
        native.call("contract_values", &[]).unwrap();
        let output = native.output();
        let index = (word.wrapping_mul(5).wrapping_add(1) & 8191) as u16;
        assert_eq!(&output[1..3], &index.to_le_bytes());
        let mut volume = hi;
        let value = if lo == 0 {
            volume
        } else if lo >= 5 {
            0x45u8.wrapping_add(lo)
        } else {
            let mask = if lo == 1 { 0 } else { (1u8 << (lo - 1)) - 1 };
            if (lo ^ hi) & mask != 0 {
                volume
            } else if volume & 15 == 0 {
                0
            } else {
                volume = (volume & 15) - 1;
                volume
            }
        };
        assert_eq!(&output[3..5], &[value, volume]);
        expected.extend_from_slice(output);
    }
    for byte in 0u8..=255 {
        native.input(byte, 0);
        native.call("contract_boundaries", &[]).unwrap();
        assert_eq!(
            &native.output()[..3],
            &[0, byte.max(16), u8::from(byte == 255)]
        );
        expected.extend_from_slice(native.output());
    }
    let main = r#"
#include <stdio.h>
int main(int argc, char **argv) {
    uint32_t word;
    uint16_t byte;
    uint8_t i;
#if CONTRACT_HOST_CHECKED
    if (argc > 1) {
        arcade_queue_init();
        if (argv[1][0] == 'p') {
            arcade_game.queue.write_index = 32u;
            arcade_queue_push(7u, 0xa5u);
        } else {
            arcade_game.queue.read_index = 255u;
            (void)arcade_queue_pop();
        }
        return 3;
    }
#else
    (void)argc;
    (void)argv;
#endif
    for (word = 0u; word < 65536u; ++word) {
        contract_input[0] = (uint8_t)word;
        contract_input[1] = (uint8_t)(word >> 8);
        contract_values();
        for (i = 0u; i < 8u; ++i) putchar(contract_output[i]);
    }
    for (byte = 0u; byte < 256u; ++byte) {
        contract_input[0] = (uint8_t)byte;
        contract_boundaries();
        for (i = 0u; i < 8u; ++i) putchar(contract_output[i]);
    }
    return 0;
}
"#;
    let include = Path::new(env!("CARGO_MANIFEST_DIR")).join("../../../../../compiler/include");
    for checked in [false, true] {
        let game = if checked {
            instrument(GAME)
        } else {
            GAME.into()
        };
        let source = native.directory.join(format!("host-{checked}.c"));
        fs::write(
            &source,
            format!(
                "#include <assert.h>\n#define ARCADE_DEBUG_CONTRACTS 1\n#define CONTRACT_HOST_CHECKED {}\n{game}\n{WRAPPER}\n{main}", u8::from(checked)
            ),
        )
        .unwrap();
        for compiler in host_compilers() {
            let binary = native.directory.join(format!("host-{checked}-{compiler}"));
            let build = Command::new(&compiler)
                .args([
                    "-std=c99",
                    "-O2",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-pedantic",
                ])
                .arg("-I")
                .arg(&include)
                .arg(&source)
                .arg("-o")
                .arg(&binary)
                .output()
                .unwrap();
            assert!(
                build.status.success(),
                "{compiler}: {}",
                String::from_utf8_lossy(&build.stderr)
            );
            let run = Command::new(&binary).output().unwrap();
            assert!(
                run.status.success(),
                "{compiler}: {}",
                String::from_utf8_lossy(&run.stderr)
            );
            assert_eq!(run.stdout, expected, "{compiler}, checked={checked}");
            if checked {
                for mode in ["push", "read"] {
                    let failure = Command::new(&binary).arg(mode).output().unwrap();
                    assert!(!failure.status.success());
                    assert!(String::from_utf8_lossy(&failure.stderr).contains("index < 32u"));
                }
            }
        }
    }
}
