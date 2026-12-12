# Native X16 wavetable audio

`audio.s` implements the presentation side of the C game's three original
Namco voices. The game still selects every tune, sound effect, waveform,
frequency and volume. The adapter executes native 65C02 code and sends mixed
samples to VERA's PCM FIFO; it does not execute arcade ROM instructions.

The adapter preserves the original 256 four-bit waveform samples, all 16
volume levels, 20-bit phase counters, and frequency modulation. Its initial
output rate is **12,207.03125 Hz, signed 16-bit mono**, using VERA `AUDIO_RATE=32`.
This is a platform resampling choice, **not audio identical to the desktop
48 kHz renderer**. It samples the latest original 96 kHz oscillator tick at
each native output timestamp, without a low-pass filter. High harmonics can
alias and bandwidth is lower than the desktop renderer. VERA also holds each
sample for four DAC ticks. The sample-rate difference does not detune the music.

The exact clock ratio is:

```
96000 / (25000000 / 2048) = 24576 / 3125 = 7 + 2701 / 3125
```

A shared rational remainder advances all three voices by seven or eight
original ticks per sample. Phase and remainder continue across every frame,
including volume-zero voices. No frequency rounding, per-sample multiplication,
floating point, or compiler arithmetic runtime is needed. At frame boundaries,
the mainline prepares both increments and publishes all voices atomically.

Amplitude lookup stores `128 + (wave_sample - 8) * volume` for each waveform,
volume and sample. Three unsigned table results sum into a word, then become
`(sum - 384) * 64`, preserving all source amplitude bits without clipping.
The gain matches the desktop renderer's two-sample sum multiplied by 32,
although the native renderer takes one source sample rather than averaging two.

## Memory and entry contracts

| Resource | Allocation |
|---|---|
| Fixed code | 553 bytes |
| Working RAM | `$0600..$063D`, 62 bytes |
| Zero page | `$70..$79`, 10 bytes |
| Amplitude table | RAM bank 2, `$A000..$AFFF`, 4,096 bytes |
| VERA registers | `$9F3B..$9F3D` PCM; initialization also enables IEN bit 3 |
| Diagnostics | `$063B..$063C` refill count; `$063D` saturating empty-FIFO count |

The build generates `X16WAVE.BIN`, including the two-byte `$A000` load header:

```sh
python3 ports/arcade/pacman/x16/audio_assets.py build/x16/X16WAVE.BIN
```

The generator compiles the canonical C array with an ordinary C compiler,
then expands its waveform/volume products. No separate copied waveform source
or executable ROM file is required. Load the file into RAM bank 2 before audio
initialization. `x16_layout.inc` supplies the native bank-1 addresses
`X16_AUDIO_REGISTERS` and `X16_AUDIO_WAVEFORM`; desktop struct offsets must not
be substituted for the compiler's packed layout.

* `x16_audio_init`: caller has interrupts disabled and binary mode selected.
  Clears oscillator state, stops/resets PCM, primes 1,024 silent bytes, starts
  playback, and enables VERA AFLOW. Does not install the IRQ vector or enable
  CPU interrupts.
* `x16_audio_stage`: caller selects RAM bank 1 and binary mode. Call after each
  game frame. Computes pending state while interrupts remain available, then
  briefly disables them to publish complete step and table-pointer sets.
* `x16_audio_irq`: caller has saved A/X/Y and invokes this when VERA ISR bit 3
  is set. Returns with RTS. It selects bank 2, synthesizes a bounded batch, and
  restores the interrupted RAM bank. It selects binary arithmetic; the outer
  handler's RTI must restore the interrupted processor flags, including D.

All entries clobber A/X/Y. The IRQ never calls C, KERNAL or a compiler helper.
It never accesses VERA CTRL/address/data ports, so it can interrupt video
uploads and preserve both VERA address cursors. Mainline and IRQ scratch are
separate; publication does not reset phases.

## FIFO service and measured cost

VERA AFLOW is a level signal whenever fewer than 1,024 bytes remain in its
4 KiB FIFO. Writing ISR bit 3 does not acknowledge it. Filling the FIFO to at
least one quarter clears it automatically. A normal service writes 64 mono
samples, or 128 bytes. The initial 512-sample queue represents about 41.94 ms
of buffering; publication and batching add an audio presentation delay.

The native test execution measured **16,649–16,924 cycles per batch**, including
the adapter's RTS but excluding the outer ROM IRQ entry/exit. At 8 MHz the
maximum is **2.116 ms** and the measured sustained audio estimate is **40.4%
of the CPU**. Stage conversion/publication uses at most **1,454 cycles**. The
integration must additionally budget KERNAL IRQ work, rendering and game code.
Long game calls can be interrupted safely; long periods with CPU interrupts
disabled can still exhaust the FIFO. The underrun counter detects an empty
FIFO on entry, rather than every possible underrun between entries.

If an overdue refill finds the FIFO empty, repeated bounded IRQ entries bring
it back above the threshold. The 64-sample batch leaves substantially more
IRQ latency margin than the initially tested 128-sample batch (4.246 ms).
The runtime uses a 5.5 ms VIA timer period: combined audio and KERNAL service
must remain below that period, since longer service can merge timer expirations.

## Verification

```sh
python3 -m venv build/x16-audio-venv
build/x16-audio-venv/bin/pip install py65==1.2.0
build/x16-audio-venv/bin/python ports/arcade/pacman/x16/test_audio.py
```

Seven tests assemble/link `audio.s` and execute its actual native instructions.
**42,624 generated samples** match an independent source-clock model byte for
byte. The model advances the original 20-bit oscillator one 96 kHz tick at a
time and mixes signed products directly; it does not reuse the adapter's
scaled phase, precomputed increments, biased table or byte mixing.

Coverage includes every waveform/volume/voice position, frequency boundaries,
high bits ignored in presented registers, random modulation streams, phase
continuity, interrupts throughout staging, bank restoration, untouched compiler
zero page and VERA addresses, FIFO recovery, decimal mode, and code-size limits.
py65 is a test dependency only, absent from the released game. These focused
tests establish synthesis and ownership contracts; the integrated X16 emulator
run must establish complete IRQ latency, audible output and display behavior.

The hardware interface follows the official
[VERA programmer's reference](https://github.com/X16Community/x16-docs/blob/master/X16%20Reference%20-%2009%20-%20VERA%20Programmer%27s%20Reference.md#pcm-audio)
and [sound programming reference](https://github.com/X16Community/x16-docs/blob/master/X16%20Reference%20-%2011%20-%20Sound%20Programming.md).
