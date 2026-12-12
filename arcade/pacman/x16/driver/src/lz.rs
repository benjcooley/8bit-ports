//! Small dependency-free LZ4-style block codec for the native X16 boot image.
//!
//! A token's high nibble is the literal length and its low nibble is the
//! match length minus four. A nibble of 15 is extended with bytes: add each
//! byte, continuing while it is 255. Literal bytes precede a little-endian
//! 16-bit backward distance and the optional match-length extension.
//!
//! Unlike a framed LZ4 file, this format has no header, checksum, or minimum
//! trailing-literal requirement. The boot directory supplies the exact output
//! length, and the last command may end with either literals or a match.
//! Empty input is represented by an empty block. All decoder bytes must be
//! consumed; truncated commands, invalid distances and excess output fail.

use std::collections::HashMap;

const MIN_MATCH: usize = 4;
const MAX_DISTANCE: usize = u16::MAX as usize;
const CHAIN_LIMIT: usize = 96;

fn key(data: &[u8], position: usize) -> u32 {
    u32::from_le_bytes(data[position..position + MIN_MATCH].try_into().unwrap())
}

/// Find the longest prior match, preferring the closest source on ties.
/// Looking at the original bytes also handles overlapping periodic matches:
/// the decoder copies forward, so newly emitted bytes extend the same period.
fn find_match(
    data: &[u8],
    positions: &HashMap<u32, Vec<usize>>,
    position: usize,
) -> (usize, usize) {
    if data.len() - position < MIN_MATCH {
        return (0, 0);
    }
    let chain = &positions[&key(data, position)];
    let end = chain.partition_point(|&previous| previous < position);
    let mut best = (0, 0);
    for &previous in chain[..end].iter().rev().take(CHAIN_LIMIT) {
        let distance = position - previous;
        if distance > MAX_DISTANCE {
            break;
        }
        let mut length = MIN_MATCH;
        while position + length < data.len() && data[previous + length] == data[position + length] {
            length += 1;
        }
        if length > best.0 {
            best = (length, distance);
            if position + length == data.len() {
                break;
            }
        }
    }
    best
}

fn write_extension(output: &mut Vec<u8>, length: usize) {
    if length >= 15 {
        let mut remaining = length - 15;
        while remaining >= 255 {
            output.push(255);
            remaining -= 255;
        }
        output.push(remaining as u8);
    }
}

fn write_command(output: &mut Vec<u8>, literals: &[u8], length: usize, distance: usize) {
    let match_code = length.saturating_sub(MIN_MATCH);
    output.push(((literals.len().min(15) << 4) | match_code.min(15)) as u8);
    write_extension(output, literals.len());
    output.extend_from_slice(literals);
    if length != 0 {
        output.extend_from_slice(&(distance as u16).to_le_bytes());
        write_extension(output, match_code);
    }
}

/// Compress one independently decodable block with a bounded hash-chain search
/// and one-byte lazy matching. Output is deterministic across host platforms.
pub fn compress(data: &[u8]) -> Vec<u8> {
    let mut positions: HashMap<u32, Vec<usize>> = HashMap::new();
    for position in 0..data.len().saturating_sub(MIN_MATCH - 1) {
        positions
            .entry(key(data, position))
            .or_default()
            .push(position);
    }
    let mut output = Vec::new();
    let mut position = 0;
    let mut literal_start = 0;
    while position < data.len() {
        let (length, distance) = find_match(data, &positions, position);
        if length >= MIN_MATCH {
            let (next_length, _) = find_match(data, &positions, position + 1);
            if next_length > length + 1 {
                position += 1;
                continue;
            }
            write_command(
                &mut output,
                &data[literal_start..position],
                length,
                distance,
            );
            position += length;
            literal_start = position;
        } else {
            position += 1;
        }
    }
    if literal_start < data.len() {
        write_command(&mut output, &data[literal_start..], 0, 0);
    }
    output
}

fn read_length(input: &[u8], position: &mut usize, initial: usize) -> Result<usize, String> {
    let mut length = initial;
    if initial == 15 {
        loop {
            let byte = *input.get(*position).ok_or("truncated length extension")?;
            *position += 1;
            length = length.checked_add(byte as usize).ok_or("length overflow")?;
            if byte != 255 {
                break;
            }
        }
    }
    Ok(length)
}

/// Decode a block, checking both compressed-input and declared-output bounds.
pub fn decompress(input: &[u8], expected_length: usize) -> Result<Vec<u8>, String> {
    let mut output = Vec::new();
    let mut position = 0;
    while output.len() < expected_length {
        let token = *input.get(position).ok_or("truncated token")?;
        position += 1;
        let literals = read_length(input, &mut position, (token >> 4) as usize)?;
        if literals > expected_length - output.len() {
            return Err("literal run exceeds output length".into());
        }
        if literals > input.len() - position {
            return Err("truncated literal run".into());
        }
        output
            .try_reserve(literals)
            .map_err(|error| error.to_string())?;
        output.extend_from_slice(&input[position..position + literals]);
        position += literals;
        if output.len() == expected_length {
            break;
        }
        if input.len() - position < 2 {
            return Err("truncated match distance".into());
        }
        let distance = u16::from_le_bytes([input[position], input[position + 1]]) as usize;
        position += 2;
        if distance == 0 || distance > output.len() {
            return Err("match distance precedes output or is zero".into());
        }
        let length = read_length(input, &mut position, (token & 15) as usize)?
            .checked_add(MIN_MATCH)
            .ok_or("match length overflow")?;
        if length > expected_length - output.len() {
            return Err("match exceeds output length".into());
        }
        output
            .try_reserve(length)
            .map_err(|error| error.to_string())?;
        for _ in 0..length {
            output.push(output[output.len() - distance]);
        }
    }
    if position != input.len() {
        return Err("trailing compressed bytes".into());
    }
    Ok(output)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn random_bytes(length: usize, seed: u32) -> Vec<u8> {
        let mut state = seed;
        (0..length)
            .map(|_| {
                state ^= state << 13;
                state ^= state >> 17;
                state ^= state << 5;
                state as u8
            })
            .collect()
    }

    fn roundtrip(data: &[u8]) -> Vec<u8> {
        let packed = compress(data);
        assert_eq!(decompress(&packed, data.len()).unwrap(), data);
        assert_eq!(compress(data), packed);
        packed
    }

    #[test]
    fn random_roundtrips_and_determinism() {
        for length in 0..1024 {
            roundtrip(&random_bytes(length, length as u32 + 1));
        }
        for length in [4096, 8192, 32768, 65535, 65536, 131072] {
            roundtrip(&random_bytes(length, 0x2134_6547));
        }
    }

    #[test]
    fn periodic_overlaps_and_long_extensions() {
        for period in [1, 2, 3, 4, 7, 16, 255, 256] {
            for length in [4, 15, 19, 255, 269, 270, 274, 275, 4096, 65536] {
                let data: Vec<_> = (0..length).map(|i| (i % period) as u8).collect();
                roundtrip(&data);
            }
        }
        assert_eq!(compress(&[]), []);
        assert_eq!(compress(b"aaaaa"), [0x10, b'a', 1, 0]);
        assert_eq!(compress(b"abcdabcd"), [0x40, b'a', b'b', b'c', b'd', 4, 0]);
    }

    #[test]
    fn independent_token_and_overlap_fixtures() {
        assert_eq!(decompress(&[0x40, 1, 2, 3, 4], 4).unwrap(), [1, 2, 3, 4]);
        assert_eq!(decompress(&[0x10, b'A', 1, 0], 5).unwrap(), b"AAAAA");
        assert_eq!(
            decompress(&[0x24, b'a', b'b', 2, 0], 10).unwrap(),
            b"ababababab"
        );
        assert_eq!(
            decompress(&[0x1f, b'Z', 1, 0, 0], 20).unwrap(),
            vec![b'Z'; 20]
        );
        assert_eq!(
            decompress(&[0x1f, b'Z', 1, 0, 255, 0], 275).unwrap(),
            vec![b'Z'; 275]
        );
        for length in [14, 15, 16, 269, 270, 271, 524, 525, 526] {
            let data = random_bytes(length, 0xA37B_145D);
            let mut packed = vec![(length.min(15) << 4) as u8];
            if length >= 15 {
                let extra = length - 15;
                packed.extend(std::iter::repeat_n(255, extra / 255));
                packed.push((extra % 255) as u8);
            }
            packed.extend_from_slice(&data);
            assert_eq!(decompress(&packed, length).unwrap(), data);
            assert_eq!(compress(&data), packed);
        }
    }

    #[test]
    fn maximum_distance_and_window_rollover() {
        // A manually constructed match exactly 65535 bytes back is valid.
        let data = random_bytes(MAX_DISTANCE, 0x18A5_9321);
        let mut packed = vec![0xf0];
        write_extension(&mut packed, data.len());
        packed.extend_from_slice(&data);
        packed.extend_from_slice(&[0xff, 0xff]);
        let mut expected = data;
        expected.extend_from_within(..4);
        assert_eq!(decompress(&packed, expected.len()).unwrap(), expected);
        // Repetitions beyond the window must use literals or a nearer match.
        let mut distant = random_bytes(65536, 0x10AC_E127);
        distant.extend_from_within(..4096);
        roundtrip(&distant);
    }

    #[test]
    fn malformed_and_truncated_blocks_are_rejected() {
        let cases: &[(&[u8], usize)] = &[
            (&[], 1),
            (&[0], 1),
            (&[0], 0),
            (&[0x10], 1),
            (&[0xf0], 15),
            (&[0xf0, 255], 270),
            (&[0x10, b'a'], 2),
            (&[0x10, b'a', 0], 2),
            (&[0x10, b'a', 0, 0], 5),
            (&[0x10, b'a', 2, 0], 5),
            (&[0x10, b'a', 1, 0], 4),
            (&[0x1f, b'a', 1, 0], 20),
            (&[0x1f, b'a', 1, 0, 255], 300),
            (&[0x20, b'a', b'b'], 1),
            (&[0x10, b'a', 0], 1),
            (&[0x10, b'a', 1, 0, 0], 5),
            (&[0], usize::MAX),
        ];
        for &(input, length) in cases {
            assert!(
                decompress(input, length).is_err(),
                "accepted {input:?} -> {length}"
            );
        }
        for seed in 1..4096 {
            let input = random_bytes(seed as usize % 32, seed);
            if let Ok(output) = decompress(&input, seed as usize % 257) {
                roundtrip(&output);
            }
        }
    }
}
