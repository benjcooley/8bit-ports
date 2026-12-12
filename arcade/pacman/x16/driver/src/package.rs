//! Build one ordinary BASIC/RUN PRG from the linked native game and its assets.
//! The bootstrap stages this archive in high RAM before replacing the loaded
//! program, and the compact artwork expands directly into VERA during startup.

use super::lz;
use std::{collections::BTreeMap, fs, path::Path};

const LOAD_ORIGIN: usize = 0x0801;
const IO_ORIGIN: usize = 0x9f00;
const LOAD_CAPACITY: usize = IO_ORIGIN - LOAD_ORIGIN;
const BOOTSTRAP_LIMIT: usize = 0x0400;
const BANK_SIZE: usize = 8192;
const ARCHIVE_FIRST_BANK: usize = 4;

struct Record {
    file: &'static str,
    operation: u8,
    bank: u8,
    destination: u16,
    raw: Vec<u8>,
    compressed: Vec<u8>,
    archive_offset: usize,
}

fn read_image(path: &Path) -> Result<(u16, Vec<u8>), String> {
    let bytes = fs::read(path).map_err(|error| format!("{}: {error}", path.display()))?;
    if bytes.len() < 2 {
        return Err(format!("{}: missing load-address header", path.display()));
    }
    Ok((
        u16::from_le_bytes([bytes[0], bytes[1]]),
        bytes[2..].to_vec(),
    ))
}

fn symbols(text: &str) -> Result<BTreeMap<String, usize>, String> {
    let mut result = BTreeMap::new();
    for line in text.lines() {
        let fields: Vec<_> = line.split_whitespace().collect();
        if fields.len() != 3 || fields[0] != "al" {
            continue;
        }
        let address = usize::from_str_radix(fields[1], 16)
            .map_err(|_| format!("invalid linker label address: {line}"))?;
        let name = fields[2].trim_start_matches('.').to_string();
        if let Some(previous) = result.insert(name.clone(), address) {
            if previous != address {
                return Err(format!("conflicting linker label: {name}"));
            }
        }
    }
    Ok(result)
}

fn symbol(labels: &BTreeMap<String, usize>, name: &str) -> Result<usize, String> {
    labels
        .get(name)
        .copied()
        .ok_or_else(|| format!("missing linker label: {name}"))
}

fn check_record(operation: u8, bank: u8, destination: u16, length: usize) -> Result<(), String> {
    if length == 0 || length > u16::MAX as usize {
        return Err("archive records require 1..65535 decoded bytes".into());
    }
    let address = destination as usize;
    let end = address + length;
    let valid = match operation {
        0 => match bank {
            1 => {
                (address == LOAD_ORIGIN && end <= IO_ORIGIN) || (address >= 0xa000 && end <= 0xc000)
            }
            2 => address == 0xa000 && length == 4096,
            _ => false,
        },
        1 => bank == 3 && address == 0xa000 && length == BANK_SIZE,
        2 => bank == 3 && address == 0xa000 && length == 512,
        _ => false,
    };
    if !valid {
        return Err(format!(
            "invalid archive destination: operation={operation}, bank={bank}, address=${destination:04X}, bytes={length}"
        ));
    }
    Ok(())
}

fn check_layout(bootstrap_bytes: usize, load_bytes: usize) -> Result<(), String> {
    if bootstrap_bytes == 0 || bootstrap_bytes >= BOOTSTRAP_LIMIT {
        return Err(format!(
            "bootstrap needs {bootstrap_bytes} bytes; it must fit below $0800 in fewer than 1024 bytes"
        ));
    }
    if load_bytes == 0 || load_bytes > LOAD_CAPACITY {
        return Err(format!(
            "single PRG needs {load_bytes} load bytes; $0801..$9EFF holds {LOAD_CAPACITY}"
        ));
    }
    Ok(())
}

fn append_record(archive: &mut Vec<u8>, record: &mut Record) -> Result<(), String> {
    check_record(
        record.operation,
        record.bank,
        record.destination,
        record.raw.len(),
    )?;
    record.compressed = lz::compress(&record.raw);
    let decoded = lz::decompress(&record.compressed, record.raw.len())
        .map_err(|error| format!("{} compression verification: {error}", record.file))?;
    if decoded != record.raw {
        return Err(format!("{} compression roundtrip mismatch", record.file));
    }
    record.archive_offset = archive.len();
    archive.extend_from_slice(&[record.operation, record.bank]);
    archive.extend_from_slice(&record.destination.to_le_bytes());
    archive.extend_from_slice(&(record.raw.len() as u16).to_le_bytes());
    archive.extend_from_slice(&record.compressed);
    Ok(())
}

/// Write `single/PACMAN.PRG` and its build metadata; return the file byte count,
/// including the two-byte load-address header. Intermediate files stay outside
/// the distribution directory, whose only generated artifact is PACMAN.PRG.
pub fn build(output: &Path, target: &Path) -> Result<usize, String> {
    let single = output.join("single");
    fs::create_dir_all(&single).map_err(|error| error.to_string())?;
    for stale in [output.join("single.json"), single.join("PACMAN.PRG")] {
        if stale.exists() {
            fs::remove_file(stale).map_err(|error| error.to_string())?;
        }
    }
    let native_labels = symbols(
        &fs::read_to_string(output.join("pacman.lbl")).map_err(|error| error.to_string())?,
    )?;
    let entry = symbol(&native_labels, "x16_preloaded_entry")?;
    let constants_origin = symbol(&native_labels, "__RODATA_RUN__")?;
    let specs = [
        ("PACMAN.PRG", 0, 1, 0x0801, None),
        ("X16CORE.BIN", 0, 1, constants_origin, None),
        ("X16ART.BIN", 1, 3, 0xa000, Some(0xa000)),
        ("X16PAL.BIN", 2, 3, 0xa000, Some(0xfa00)),
        ("X16WAVE.BIN", 0, 2, 0xa000, Some(0xa000)),
    ];
    let mut records = Vec::new();
    let mut archive = Vec::new();
    for (file, operation, bank, destination, file_origin) in specs {
        let (header, raw) = read_image(&output.join(file))?;
        if header as usize != file_origin.unwrap_or(destination) {
            return Err(format!("{file}: unexpected load address ${header:04X}"));
        }
        let mut record = Record {
            file,
            operation,
            bank,
            destination: u16::try_from(destination).map_err(|_| "destination exceeds 16 bits")?,
            raw,
            compressed: Vec::new(),
            archive_offset: 0,
        };
        append_record(&mut archive, &mut record)?;
        records.push(record);
    }
    if !(LOAD_ORIGIN..LOAD_ORIGIN + records[0].raw.len()).contains(&entry) {
        return Err("preloaded entry lies outside the linked native program".into());
    }
    archive.push(0xff);
    if archive.len() >= LOAD_CAPACITY {
        return Err("compressed archive leaves no room for the BASIC bootstrap".into());
    }
    fs::write(output.join("packed.bin"), &archive).map_err(|error| error.to_string())?;
    fs::write(
        output.join("packed_layout.inc"),
        format!("; Generated from the linked native game.\nX16_PRELOADED_ENTRY = ${entry:04X}\n"),
    )
    .map_err(|error| error.to_string())?;
    fs::write(
        output.join("package_payload.s"),
        ".segment \"PACKED\"\n.incbin \"packed.bin\"\n",
    )
    .map_err(|error| error.to_string())?;
    fs::write(
        output.join("single.cfg"),
        "MEMORY {\n\
         HEADER: start=$0000, size=2, file=%O;\n\
         FILE: start=$0801, size=$96FF, file=%O;\n\
         LOW: start=$0400, size=$0400, type=rw, file=\"\";\n\
         }\nSEGMENTS {\n\
         LOADADDR: load=HEADER, type=ro;\n\
         BASIC: load=FILE, type=ro, define=yes;\n\
         LOADER: load=FILE, type=ro, define=yes;\n\
         BOOTSTRAP: load=FILE, run=LOW, type=rw, define=yes;\n\
         PACKED: load=FILE, type=ro, define=yes;\n}\n",
    )
    .map_err(|error| error.to_string())?;

    let path = |name: &str| output.join(name).to_string_lossy().into_owned();
    let include = output.to_string_lossy().into_owned();
    for module in ["unpack", "unpack_lz", "unpack_video"] {
        super::run(
            "ca65",
            &[
                &target.join(format!("{module}.s")).to_string_lossy(),
                "-I",
                &include,
                "-o",
                &path(&format!("{module}.o")),
            ],
        )?;
    }
    super::run(
        "ca65",
        &[
            &path("package_payload.s"),
            "-I",
            &include,
            "-o",
            &path("package_payload.o"),
        ],
    )?;
    super::run(
        "ld65",
        &[
            "-C",
            &path("single.cfg"),
            "-o",
            &path("single-image.prg"),
            "-m",
            &path("single.map"),
            "-Ln",
            &path("single.lbl"),
            &path("unpack.o"),
            &path("unpack_lz.o"),
            &path("unpack_video.o"),
            &path("package_payload.o"),
        ],
    )?;
    let packed_labels = symbols(
        &fs::read_to_string(output.join("single.lbl")).map_err(|error| error.to_string())?,
    )?;
    let bootstrap_bytes = symbol(&packed_labels, "__BOOTSTRAP_SIZE__")?;
    let loader_bytes = symbol(&packed_labels, "__LOADER_SIZE__")?;
    let basic_bytes = symbol(&packed_labels, "__BASIC_SIZE__")?;
    let (origin, packed_program) = read_image(&output.join("single-image.prg"))?;
    check_layout(bootstrap_bytes, packed_program.len())?;
    if origin as usize != LOAD_ORIGIN
        || symbol(&packed_labels, "__BOOTSTRAP_RUN__")? != 0x0400
        || symbol(&packed_labels, "__PACKED_SIZE__")? != archive.len()
        || basic_bytes + loader_bytes + bootstrap_bytes + archive.len() != packed_program.len()
    {
        return Err("unexpected standalone linker layout".into());
    }
    let archive_load = symbol(&packed_labels, "__PACKED_LOAD__")?;
    if archive_load < LOAD_ORIGIN
        || archive_load + archive.len() != LOAD_ORIGIN + packed_program.len()
        || packed_program[archive_load - LOAD_ORIGIN..] != archive
    {
        return Err("linked archive content or extent mismatch".into());
    }

    let raw_bytes: usize = records.iter().map(|record| record.raw.len()).sum();
    let compressed_bytes: usize = records.iter().map(|record| record.compressed.len()).sum();
    let record_json = records.iter().map(|record| format!(
        "    {{\"file\":\"{}\",\"operation\":{},\"bank\":{},\"destination\":{},\"raw_bytes\":{},\"compressed_bytes\":{},\"archive_offset\":{},\"compressed_offset\":{}}}",
        record.file, record.operation, record.bank, record.destination, record.raw.len(),
        record.compressed.len(), record.archive_offset, record.archive_offset + 6,
    )).collect::<Vec<_>>().join(",\n");
    let load_bytes = packed_program.len();
    let file_bytes = load_bytes + 2;
    let archive_banks = archive.len().div_ceil(BANK_SIZE);
    let metadata = format!(
        "{{\n  \"format\": \"x16-native-single-prg\",\n  \"program\": \"single/PACMAN.PRG\",\n  \"codec\": \"lz4-block-known-output-length\",\n  \"load_origin\": {LOAD_ORIGIN},\n  \"load_end_exclusive\": {},\n  \"preloaded_entry\": {entry},\n  \"native_program_bytes\": {},\n  \"raw_payload_bytes\": {raw_bytes},\n  \"compressed_payload_bytes\": {compressed_bytes},\n  \"archive_bytes\": {},\n  \"basic_bytes\": {basic_bytes},\n  \"loader_bytes\": {loader_bytes},\n  \"bootstrap_bytes\": {bootstrap_bytes},\n  \"load_bytes\": {load_bytes},\n  \"file_bytes\": {file_bytes},\n  \"load_headroom\": {},\n  \"scratch_staging_bank\": 3,\n  \"archive_first_bank\": {ARCHIVE_FIRST_BANK},\n  \"archive_last_bank\": {},\n  \"archive_bank_count\": {archive_banks},\n  \"records\": [\n{record_json}\n  ]\n}}\n",
        LOAD_ORIGIN + load_bytes, records[0].raw.len(), archive.len(),
        LOAD_CAPACITY - load_bytes, ARCHIVE_FIRST_BANK + archive_banks - 1,
    );
    fs::rename(output.join("single-image.prg"), single.join("PACMAN.PRG"))
        .map_err(|error| error.to_string())?;
    fs::write(output.join("single.json"), metadata).map_err(|error| error.to_string())?;
    Ok(file_bytes)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_linker_labels_and_rejects_conflicts() {
        let labels = symbols("al 001234 .entry\nal 000400 .__BOOTSTRAP_RUN__\n").unwrap();
        assert_eq!(symbol(&labels, "entry").unwrap(), 0x1234);
        assert!(symbol(&labels, "absent").is_err());
        assert!(symbols("al XYZ .entry").is_err());
        assert!(symbols("al 001234 .entry\nal 001235 .entry\n").is_err());
    }

    #[test]
    fn enforces_native_memory_and_record_boundaries() {
        assert!(check_layout(1023, LOAD_CAPACITY).is_ok());
        for (bootstrap, load) in [(0, 1), (1024, 1), (1, 0), (1, LOAD_CAPACITY + 1)] {
            assert!(check_layout(bootstrap, load).is_err());
        }
        for (operation, bank, destination, length) in [
            (0, 1, 0x0801, LOAD_CAPACITY),
            (0, 1, 0xab10, 5113),
            (0, 2, 0xa000, 4096),
            (1, 3, 0xa000, 8192),
            (2, 3, 0xa000, 512),
        ] {
            assert!(check_record(operation, bank, destination, length).is_ok());
        }
        for (operation, bank, destination, length) in [
            (0, 1, 0x0801, LOAD_CAPACITY + 1),
            (0, 1, 0xbfff, 2),
            (0, 1, 0xa000, 0),
            (0, 1, 0xa000, 65536),
            (0, 4, 0xa000, 4096),
            (1, 3, 0xa000, 8191),
            (2, 3, 0xa000, 513),
            (3, 1, 0xa000, 1),
        ] {
            assert!(check_record(operation, bank, destination, length).is_err());
        }
    }

    #[test]
    fn record_directory_has_exact_lengths_offsets_and_roundtrips() {
        let mut archive = Vec::new();
        for (file, bank, length) in [("constant", 1, 32), ("wave", 2, 4096)] {
            let mut record = Record {
                file,
                operation: 0,
                bank,
                destination: 0xa000,
                raw: vec![0x3c; length],
                compressed: Vec::new(),
                archive_offset: 0,
            };
            let previous = archive.len();
            append_record(&mut archive, &mut record).unwrap();
            assert_eq!(record.archive_offset, previous);
            assert_eq!(&archive[previous..previous + 4], &[0, bank, 0, 0xa0]);
            assert_eq!(
                u16::from_le_bytes([archive[previous + 4], archive[previous + 5]]) as usize,
                length
            );
            assert_eq!(
                lz::decompress(&archive[previous + 6..], length).unwrap(),
                record.raw
            );
        }
    }
}
