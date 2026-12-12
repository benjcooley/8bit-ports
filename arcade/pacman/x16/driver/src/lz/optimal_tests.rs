//! Independent forward search. Try every source and every match length,
//! including overlaps. No hash chains, longest-match pruning or cost tables.
use super::{compress, decompress};

fn gamma_bits(mut value: usize) -> usize {
    let mut bits = 1;
    while value > 1 {
        bits += 2;
        value /= 2;
    }
    bits
}

fn minimum_bits(data: &[u8]) -> usize {
    let mut best = vec![usize::MAX; data.len() + 1];
    best[0] = 0;
    for at in 0..data.len() {
        best[at + 1] = best[at + 1].min(best[at] + 9);
        for src in at.saturating_sub(65535)..at {
            let offset_bits = match at - src {
                1..=32 => 5,
                33..=256 => 8,
                257..=2048 => 11,
                _ => 16,
            };
            let mut len = 0;
            while len < 65535 && at + len < data.len() && data[at + len] == data[src + len] {
                len += 1;
                if len >= 2 {
                    let bits = best[at] + 3 + offset_bits + gamma_bits(len - 1);
                    best[at + len] = best[at + len].min(bits);
                }
            }
        }
    }
    best[data.len()]
}

// Count actual control bits separately from raw bytes. Comparing only byte
// lengths can hide up to seven wasted bits in the final control byte.
fn used_bits(block: &[u8], decoded_len: usize) -> usize {
    let mut bytes = block.iter().copied();
    let mut left = 0;
    let mut control = 0;
    let mut read = |width: usize| {
        if width == 8 {
            return usize::from(bytes.next().unwrap());
        }
        let mut result = 0;
        for _ in 0..width {
            if left == 0 {
                control = bytes.next().unwrap();
                left = 8;
            }
            left -= 1;
            result = result * 2 + usize::from((control >> left) & 1);
        }
        result
    };
    let mut output = 0;
    while output < decoded_len {
        if read(1) == 0 {
            read(8);
            output += 1;
        } else {
            let width = [5, 8, 11, 16][read(2)];
            read(width % 8);
            for _ in 0..width / 8 {
                read(8);
            }
            let mut code = 1;
            while read(1) == 0 {
                code = code * 2 + read(1);
            }
            output += code + 1;
        }
    }
    assert_eq!(output, decoded_len);
    assert_eq!(bytes.len(), 0);
    block.len() * 8 - left
}

fn check(data: &[u8], bits: usize) {
    let block = compress(data);
    assert_eq!(decompress(&block, data.len()).unwrap(), data);
    assert_eq!(
        used_bits(&block, data.len()),
        bits,
        "{} bytes starting with {:?}",
        data.len(),
        &data[..data.len().min(12)]
    );
}

#[test]
fn every_binary_string_through_twelve_bytes_is_minimal() {
    for len in 0..=12 {
        for bits in 0u16..1 << len {
            let data: Vec<_> = (0..len).map(|i| ((bits >> i) & 1) as u8).collect();
            check(&data, minimum_bits(&data));
        }
    }
}

#[test]
fn distance_tiers_are_inclusive() {
    for distance in [31, 32, 33, 255, 256, 257, 2047, 2048, 2049] {
        // Alternating low and high bytes give a prefix with unique pairs.
        let mut data: Vec<_> = (0..distance)
            .map(|i| {
                if i % 2 == 0 {
                    (i / 256) as u8
                } else {
                    128 + (i / 2 % 128) as u8
                }
            })
            .collect();
        data.extend_from_within(..19);
        check(&data, minimum_bits(&data));
    }
}

#[test]
fn overlapping_matches_cross_gamma_length_boundaries() {
    // After one literal, one distance-one reference suffices. Any split
    // adds at least nine bits to save at most two on the longer half.
    for power in 1..16 {
        let boundary = (1 << power) + 1;
        for len in [boundary - 1, boundary, boundary + 1] {
            check(&vec![0x5a; len + 1], 9 + 3 + 5 + gamma_bits(len - 1));
        }
    }
    check(&vec![0x5a; 65536], 9 + 3 + 5 + gamma_bits(65534));
}
