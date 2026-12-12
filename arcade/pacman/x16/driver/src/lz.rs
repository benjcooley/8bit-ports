//! Byte-interleaved LZ for native 65C02 bootstrap blocks. Bit fields are
//! read MSB first. A fresh control byte is inserted only when the first of
//! its eight bits is requested. Literals and full distance bytes remain raw.
//!
//! 0: one literal byte. 1: two-bit selector, distance minus one (5, 8, 11 or
//! 16 bits), then an interleaved gamma code for length minus one. Whole low
//! bytes of distances use raw bytes, and so does the high byte for 16 bits.
//! The header supplies the exact decoded count. Each block starts byte aligned.

const WIDTH: [usize; 4] = [5, 8, 11, 16];
const MAX: usize = u16::MAX as usize;

fn tag(distance: usize) -> usize {
    match distance {
        1..=32 => 0,
        33..=256 => 1,
        257..=2048 => 2,
        _ => 3,
    }
}

#[derive(Default)]
struct Writer {
    bytes: Vec<u8>,
    slot: usize,
    mask: u8,
}

impl Writer {
    fn bit(&mut self, bit: bool) {
        if self.mask == 0 {
            self.slot = self.bytes.len();
            self.bytes.push(0);
            self.mask = 0x80;
        }
        if bit {
            self.bytes[self.slot] |= self.mask;
        }
        self.mask >>= 1;
    }

    fn bits(&mut self, value: usize, width: usize) {
        for i in (0..width).rev() {
            self.bit(value & (1 << i) != 0);
        }
    }

    fn reference(&mut self, distance: usize, length: usize) {
        self.bit(true);
        self.bits(tag(distance), 2);
        let delta = distance - 1;
        match tag(distance) {
            0 => self.bits(delta, 5),
            1 => self.bytes.push(delta as u8),
            2 => {
                self.bits(delta >> 8, 3);
                self.bytes.push(delta as u8);
            }
            _ => self.bytes.extend_from_slice(&(delta as u16).to_be_bytes()),
        }
        let code = length - 1;
        for shift in (0..code.ilog2()).rev() {
            self.bit(false);
            self.bit(code & (1 << shift) != 0);
        }
        self.bit(true);
    }
}

/// Number the prefixes of each suffix in lexical order. The first table
/// describes single bytes, the next pairs, then groups of 4, 8, ... . The
/// last one totally orders all suffixes. Zero denotes the end of the input.
fn prefix_ranks(data: &[u8]) -> Vec<Vec<usize>> {
    let mut ranks = vec![data.iter().map(|&b| usize::from(b) + 1).collect::<Vec<_>>()];
    let mut order: Vec<_> = (0..data.len()).collect();
    let mut width = 1;
    while width < data.len() {
        let prev = ranks.last().unwrap();
        let key = |&i: &usize| (prev[i], prev.get(i + width).copied().unwrap_or(0));
        order.sort_unstable_by_key(key);
        let mut next = vec![0; data.len()];
        let mut rank = 1;
        next[order[0]] = rank;
        for pair in order.windows(2) {
            rank += usize::from(key(&pair[0]) != key(&pair[1]));
            next[pair[1]] = rank;
        }
        ranks.push(next);
        width *= 2;
    }
    ranks
}

/// Compare up to a word's worth of bytes using power-of-two blocks. No
/// hash collisions or quadratic byte scanning, even on a long run of zeros.
fn match_length(ranks: &[Vec<usize>], i: usize, source: usize) -> usize {
    let limit = (ranks[0].len() - i).min(MAX);
    let mut len = 0;
    for (power, rank) in ranks.iter().enumerate().rev() {
        let size = 1 << power;
        if len + size <= limit && rank[i + len] == rank[source + len] {
            len += size;
        }
    }
    len
}

/// One longest match per distance price. In lexical order, some longest
/// match is always an immediate neighbor, since equal prefixes are adjacent.
fn matches(data: &[u8]) -> Vec<[(usize, usize); 4]> {
    use std::collections::BTreeSet;
    let ranks = prefix_ranks(data);
    let order = ranks.last().unwrap();
    let mut result = vec![[(0, 0); 4]; data.len()];
    for (tag, window) in [32, 256, 2048, MAX].into_iter().enumerate() {
        let mut active = BTreeSet::new();
        for (i, &rank) in order.iter().enumerate() {
            let key = (rank, i);
            let left = active.range(..key).next_back();
            let right = active.range(key..).next();
            for &(_, source) in left.into_iter().chain(right) {
                let len = match_length(&ranks, i, source);
                if len > result[i][tag].1 {
                    result[i][tag] = (i - source, len);
                }
            }
            active.insert(key);
            if i >= window {
                active.remove(&(order[i - window], i - window));
            }
        }
    }
    result
}

/// Minimize the entire stream's bit count, including control bits, raw
/// bytes, and length codes. Control padding is needed only at block end.
pub fn compress(data: &[u8]) -> Vec<u8> {
    let n = data.len();
    let matches = matches(data);
    let mut cost = vec![0usize; n + 1];
    let mut choices = vec![(0, 1); n];
    for i in (0..n).rev() {
        cost[i] = 9 + cost[i + 1];
        let mut longest = 1;
        for (distance, len) in matches[i] {
            // A wider offset can only help if it reaches farther. Within
            // each equal-price length bucket, try only its longest match.
            // Removing one byte never raises suffix cost: shorten the first
            // match, or replace a length-2 match by one <=9-bit literal.
            let mut size = len;
            while size > longest {
                let power = (size - 1).ilog2() as usize;
                let bits = 4 + WIDTH[tag(distance)] + 2 * power + cost[i + size];
                if bits < cost[i] {
                    cost[i] = bits;
                    choices[i] = (distance, size);
                }
                size = 1 << power;
            }
            longest = longest.max(len);
        }
    }
    let mut out = Writer::default();
    let mut i = 0;
    while i < n {
        let (distance, len) = choices[i];
        if distance == 0 {
            out.bit(false);
            out.bytes.push(data[i]);
        } else {
            out.reference(distance, len);
        }
        i += len;
    }
    debug_assert_eq!(out.bytes.len(), cost[0].div_ceil(8));
    out.bytes
}

struct Reader<'a> {
    src: &'a [u8],
    control: u8,
    mask: u8,
}

impl Reader<'_> {
    fn byte(&mut self) -> Result<usize, String> {
        let (x, rest) = self.src.split_first().ok_or("truncated block")?;
        self.src = rest;
        Ok(usize::from(*x))
    }
    fn bit(&mut self) -> Result<usize, String> {
        if self.mask == 0 {
            self.control = self.byte()? as u8;
            self.mask = 0x80;
        }
        let b = usize::from(self.control & self.mask != 0);
        self.mask >>= 1;
        Ok(b)
    }
    fn bits(&mut self, n: usize) -> Result<usize, String> {
        let mut v = 0;
        for _ in 0..n {
            v = (v << 1) | self.bit()?;
        }
        Ok(v)
    }
}

pub fn decompress(input: &[u8], expected_length: usize) -> Result<Vec<u8>, String> {
    let mut r = Reader {
        src: input,
        control: 0,
        mask: 0,
    };
    let mut out = Vec::new();
    while out.len() < expected_length {
        if r.bit()? == 0 {
            out.push(r.byte()? as u8);
            continue;
        }
        let distance = 1 + match r.bits(2)? {
            0 => r.bits(5)?,
            1 => r.byte()?,
            2 => r.bits(3)? * 256 + r.byte()?,
            _ => r.byte()? * 256 + r.byte()?,
        };
        if distance > MAX || distance > out.len() {
            return Err("invalid backward distance".into());
        }
        let mut length = 1;
        while r.bit()? == 0 {
            length = 2 * length + r.bit()?;
            if length >= MAX {
                return Err("match length overflow".into());
            }
        }
        length += 1;
        if length > expected_length - out.len() {
            return Err("match exceeds output length".into());
        }
        for _ in 0..length {
            out.push(out[out.len() - distance]);
        }
    }
    if !r.src.is_empty() {
        return Err("trailing compressed bytes".into());
    }
    Ok(out)
}

#[cfg(test)]
mod optimal_tests;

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
    fn periodic_overlaps_and_long_matches() {
        for period in [1, 2, 3, 4, 7, 16, 255, 256] {
            for length in [2, 3, 4, 5, 7, 8, 9, 255, 256, 257, 4096, 65536] {
                let data: Vec<_> = (0..length).map(|i| (i % period) as u8).collect();
                roundtrip(&data);
            }
        }
        assert_eq!(compress(&[]), []);
        assert_eq!(compress(b"AAA"), [0x40, b'A', 0x40]);
        assert_eq!(compress(b"abab"), [0x20, b'a', b'b', 0x60]);
    }

    #[test]
    fn independent_token_and_overlap_fixtures() {
        // A single literal followed by a distance-one reference. Exercise
        // each selector, including valid non-minimal distance encodings.
        for packed in [
            &[0x40, b'A', 0x40][..],
            &[0x58, b'A', 0],
            &[0x61, b'A', 0],
            &[0x78, b'A', 0, 0],
        ] {
            assert_eq!(decompress(packed, 3).unwrap(), b"AAA");
        }
        assert_eq!(decompress(&[0x40, b'A', 4], 6).unwrap(), b"AAAAAA");
        for length in [7, 8, 9, 15, 16, 17, 127, 128, 129] {
            let data: Vec<u8> = (0..length).collect();
            let mut packed = Vec::new();
            for chunk in data.chunks(8) {
                packed.push(0);
                packed.extend_from_slice(chunk);
            }
            assert_eq!(decompress(&packed, data.len()).unwrap(), data);
            assert_eq!(compress(&data), packed);
        }
    }

    #[test]
    fn maximum_distance_and_window_rollover() {
        // 65535 literal bytes leave just the match flag in the last
        // control byte. Selector 11 and the gamma terminator follow.
        let mut data = random_bytes(65535, 0x18A5_9321);
        let mut packed = Vec::new();
        for chunk in data.chunks(8) {
            packed.push(u8::from(chunk.len() == 7));
            packed.extend_from_slice(chunk);
        }
        packed.extend_from_slice(&[0xe0, 0xff, 0xfe]);
        data.extend_from_within(..2);
        assert_eq!(decompress(&packed, data.len()).unwrap(), data);
        // The encoded distance is one less than the actual distance,
        // so 0xffff would wrap a native 16-bit distance to zero.
        *packed.last_mut().unwrap() = 0xff;
        assert!(decompress(&packed, data.len()).is_err());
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
            (&[0x80], 2),
            (&[0x40, b'A'], 3),
            (&[0x40, b'A', 0], 3),
            (&[0x40, b'A', 0x40], 2),
            (&[0x40, b'A', 0x40], 4),
            (&[0x40, b'A', 0x40, 0], 3),
            (&[0x58, b'A', 1], 3),
            (&[0x61, b'A'], 3),
            (&[0x78, b'A', 0], 3),
            // An unterminated gamma code grows beyond a 16-bit word.
            (&[0x40, b'A', 0, 0, 0, 0, 0], 65535),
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
