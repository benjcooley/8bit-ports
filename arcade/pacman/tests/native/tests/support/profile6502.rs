//! Collect linked CODE ranges without inserting any executable instructions.
use super::{field, Cpu};
use std::collections::{BTreeSet, HashMap};
use std::fmt::Write;
use std::path::Path;

const PREFIX: &str = "__profile_entry_";

/// Export marker aliases for user functions, shared runtime routines and
/// outlined leaves. ld65 resolves their final addresses, including any
/// zero-page encodings. Switch tables are in RODATA and get no markers.
pub fn mark_entries(assembly: &mut String) {
    let mut entries = BTreeSet::new();
    let mut code = false;
    let mut in_function = false;
    for line in assembly.lines() {
        let line = line.split(';').next().unwrap().trim();
        if line.starts_with(".segment ") {
            code = line == ".segment \"CODE\"";
        } else if code {
            if let Some(label) = line.strip_suffix(':') {
                if label.starts_with("__eb_") {
                    in_function = label.starts_with("__eb_fn_");
                    if in_function || label.starts_with("__eb_outline_") {
                        entries.insert(label);
                    }
                }
            } else if let Some((op, operand)) = line.split_once(char::is_whitespace) {
                // The size pass can turn a function's final JSR into JMP.
                // Internal jumps within a shared helper are local labels.
                let target = operand.trim();
                if (op == "jsr" || (in_function && op == "jmp")) && target.starts_with("__eb_") {
                    entries.insert(target);
                }
            }
        }
    }
    let mut markers = String::new();
    for name in entries {
        writeln!(markers, ".export {PREFIX}{name} := {name}").unwrap();
    }
    assembly.push_str(&markers);
}

pub fn write_profile(
    cpu: &Cpu,
    labels: &HashMap<String, u16>,
    manifest: &str,
    directory: &Path,
    expected_cycles: u64,
) {
    let profile = cpu.profile_cycles.as_ref().unwrap();
    assert_eq!(profile.iter().sum::<u64>(), expected_cycles);
    let origin = field(manifest, "rom_origin");
    let end = origin + field(manifest, "code_bytes");
    let mut entries: Vec<_> = labels
        .iter()
        .filter_map(|(name, &address)| Some((usize::from(address), name.strip_prefix(PREFIX)?)))
        .collect();
    // Tail sharing can give several entries the same PC. Attribute that
    // range once, preferring a named C function to an internal helper.
    entries.sort_unstable_by_key(|&(pc, name)| (pc, !name.starts_with("__eb_fn_"), name));
    entries.dedup_by_key(|entry| entry.0);
    assert_eq!(entries.first().unwrap().0, origin);
    let mut rows = Vec::new();
    for (index, &(start, symbol)) in entries.iter().enumerate() {
        let next = entries.get(index + 1).map_or(end, |entry| entry.0);
        assert!(
            start < next && next <= end,
            "invalid CODE range for {symbol}"
        );
        let cycles: u64 = profile[start..next].iter().sum();
        let name = symbol.strip_prefix("__eb_fn_").unwrap_or(symbol);
        rows.push((cycles, next - start, name));
    }
    assert_eq!(rows.iter().map(|row| row.0).sum::<u64>(), expected_cycles);
    rows.sort_unstable_by(|a, b| b.0.cmp(&a.0).then(a.2.cmp(b.2)));
    // This is a candidate list. The offline trainer removes fixture-only
    // symbols and redundant hints using the actual release entry points.
    let weights = rows
        .iter()
        .filter(|(_, _, name)| !name.starts_with("__eb_"))
        .map(|(cycles, _, name)| (*name, *cycles));
    let yaml = eightbit_c::profile::Profile::train(weights).yaml("6502");
    std::fs::write(directory.join("profile.yaml"), yaml).unwrap();
    let branches = eightbit_c::profile::control::report(
        "6502",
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
        writeln!(report, "{name},{bytes},{cycles},6502").unwrap();
    }
    std::fs::write(directory.join("hot-functions.csv"), report).unwrap();
}
