// This replay checks compiler parity, separately from original CPU vectors.
// Only the first pass zeroes RAM. The next start relies on galaga_reset.
fn test_session(cpu: &mut Cpu, symbols: &BTreeMap<String, u16>, video: usize, data: &[u8]) {
    let addr = |name: &str| usize::from(symbols[name]);
    let regions = [
        ("galaga_session", 3),
        ("galaga_scroll", 1),
        ("galaga_fanfare", 2),
        ("galaga_honors", 52),
        ("galaga_clock", 5),
        ("galaga_front", FRONT),
        ("galaga_start", START),
        ("galaga_prompt", PROMPT),
        ("galaga_pilot", 4),
        ("galaga_grid", 67),
        ("galaga_wave", 130),
        ("galaga_flights", 240),
        ("galaga_flying", 1),
        ("galaga_previous_flying", 1),
        ("galaga_hits", 103),
        ("galaga_swarm", 5),
        ("galaga_bonus_audit", 2),
        ("video", 2048),
    ];
    let address = |name: &str| if name == "video" { video } else { addr(name) };
    let length = 2 + regions.iter().map(|r| r.1).sum::<usize>();
    let counts = [1801, 1801, 4, 4289, 5570, 7523, 12561];
    assert_eq!(data.len(), counts.iter().sum::<usize>() * length);
    for (name, bytes) in regions {
        let start = address(name);
        cpu.memory()[start..start + bytes].fill(0);
    }
    let mut rest = data;
    for (pass, &count) in counts.iter().enumerate() {
        let (run, next) = rest.split_at(count * length);
        rest = next;
        let mut cycles = 0u64;
        let mut instructions = 0;
        let mut peak = 0;
        let mut peak_frame = 0;
        for (frame, row) in run.chunks_exact(length).enumerate() {
            if pass == 2 && frame == 0 {
                // The last replay starts with both shot slots occupied.
                let mut offset = 2;
                for (name, bytes) in regions {
                    let start = address(name);
                    cpu.memory()[start..start + bytes].copy_from_slice(&row[offset..offset + bytes]);
                    offset += bytes;
                }
                continue;
            } else if frame == 0 {
                cpu.call(symbols["galaga_reset"]);
            } else {
                cpu.word(addr("galaga_frame__arg0"), MESSAGES);
                cpu.memory()[addr("galaga_frame__arg1")] = row[0];
                cpu.memory()[addr("galaga_frame__arg2")] = row[1];
                let entry = symbols["galaga_frame"];
                let (steps, elapsed) = cpu.call(entry);
                if frame > 448 {
                    instructions += steps;
                    cycles += elapsed;
                    if elapsed > peak {
                        peak = elapsed;
                        peak_frame = frame;
                    }
                }
            }
            let mut offset = 2;
            for (name, bytes) in regions {
                let start = address(name);
                let actual = &cpu.memory()[start..start + bytes];
                let expected = &row[offset..offset + bytes];
                if let Some(i) = actual.iter().zip(expected).position(|(a, b)| a != b) {
                    panic!(
                        "run {pass} frame {frame}, {name}[{i}] got {} expected {}",
                        actual[i], expected[i]
                    );
                }
                offset += bytes;
            }
        }
        if pass == 2 {
            println!("Shot contact and reuse match on all three frames");
            continue;
        }
        if pass == 3 {
            println!("Capture, rescue and dual loss match on all 4,288 frames");
            continue;
        }
        if pass == 4 {
            println!("Full attract cycle matches on all 5,569 frames");
            continue;
        }
        if pass == 5 {
            println!("Two seats, parked captive, both results and next credit match on 7,522 frames");
            continue;
        }
        if pass == 6 {
            println!("Stage five, initials and first-place fanfare match on 12,560 frames");
            continue;
        }
        println!("{}P start, 1800 frames match. Active mean {:.1} instructions, {:.1} clocks, peak {} on frame {}",
            pass + 1, instructions as f64 / 1352., cycles as f64 / 1352., peak, peak_frame);
    }
}
