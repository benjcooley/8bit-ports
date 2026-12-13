"""Optional timing check with the X16 KERNAL and synthetic serial inputs.

Supply an emulator ROM with --rom. Run bank 0 unmodified, including all
I2C and pad loops. Model instantaneous ACKs and no SMC clock stretching.
"""
import argparse
from hashlib import sha256
from pathlib import Path
import tempfile

from test_input import build, timed_cpu, ORIGIN, SMC_READ, PAD_SCAN, NEUTRAL, FIRE

ROOT = Path(__file__).resolve().parents[4]
# These VIA sampling sites are specific to the tested KERNAL revision.
KERNAL_SHA256 = "5657dc5118c768907deeb199643d67da4cbbad60e12e252063528db72faba8b9"
PAD_BITS = (0xe47e, 0xe49e, 0xe4be)
SMC_BIT = 0xf207
VIA_PORT_A = 0x9f01


def bits(values):
    for value in values:
        for bit in range(7, -1, -1):
            yield value >> bit & 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rom", type=Path, default=ROOT / "emulator/rom.bin")
    kernal = parser.parse_args().rom.read_bytes()[:0x4000]
    if sha256(kernal).hexdigest() != KERNAL_SHA256:
        parser.error("KERNAL bank differs. Check the three pad reads and SMC read before timing.")
    with tempfile.TemporaryDirectory() as work:
        image, symbols = build(Path(work))
    cpu = timed_cpu()
    cpu.memory[ORIGIN:ORIGIN + len(image)] = image
    cpu.memory[0xc000:] = kernal
    cpu.memory[0x40:0xf0] = [0xa5] * 176
    cpu.p |= cpu.INTERRUPT

    def poll(*keys, pad=0, second=0):
        cpu.pc = symbols["input_tick"]
        cpu.stPushWord(0x0fff)
        start = cpu.processorCycles
        times = []
        keyboard = bits((*keys, 0))
        controller = bits((pad ^ 255, second ^ 255, 255))
        while cpu.pc != 0x1000:
            assert cpu.processorCycles - start < 30000
            if cpu.pc in (SMC_READ, PAD_SCAN):
                times.append(cpu.processorCycles - start)
            if cpu.pc in PAD_BITS:
                cpu.memory[VIA_PORT_A] = 0x7f | next(controller) << 7
            elif cpu.pc == SMC_BIT:
                cpu.memory[VIA_PORT_A] = 2 | next(keyboard)
            elif cpu.memory[cpu.pc:cpu.pc + 3] == [0xad, 0x01, 0x9f]:
                cpu.memory[VIA_PORT_A] = 2  # SCL high, SDA low to acknowledge
            cpu.step()
        assert cpu.memory[0x40:0xf0] == [0xa5] * 176
        assert cpu.memory[0:2] == [0, 0] and next(controller, None) is None
        assert len(times) == min(len(keys) + 1, 4) + 1
        output = tuple(cpu.memory[symbols[name]] for name in
                       ("buttons", "exit_request", "restart_request", "pause_request"))
        return output, cpu.processorCycles - start, times

    state, idle, phases = poll()
    assert state == NEUTRAL
    state, tap, _ = poll(61, 61 | 128)
    assert state == (FIRE, 0, 0, 0) and poll()[0] == NEUTRAL

    # Bound the keyboard loop by its longest event. Repeated makes take
    # the shorter held-key path, and the fourth read skips the next setup.
    longest = phases[1] - phases[0]
    for code in range(1, 256):
        _, _, times = poll(code)
        longest = max(longest, times[1] - times[0])
    # The longest pad path processes all face buttons and exits the
    # completed chord. Release all keys used below before this sample.
    poll(79 | 128, 89 | 128)
    for _ in range(59):
        assert poll(pad=48)[0] == NEUTRAL
    state, burst, times = poll(79, 89, 207, 217, pad=0xff, second=0xc0)
    assert state == (31, 1, 0, 1)
    bound = phases[0] + 4 * longest + burst - times[-1]
    print(f"Input including KERNAL, idle {idle}, Space tap {tap}, four events + pad {burst}, "
          f"conservative budget {bound} clocks at ${ORIGIN:04x} without clock stretching")


if __name__ == "__main__":
    main()
