# Athanor technical notes

Implementation detail, voicing and tuning reference. For usage, see [README.md](README.md).

## Audio and timing

- Audio runs in 128-sample blocks (2.67 ms at 48 kHz) for CPU headroom.
- J3's clock is polled on its own 4 kHz timer, so short clock pulses are still caught.
- To save CPU, the Speed engine is paused while row 1 is on Age or Interval. Its history skips that
  time, so a tape stop engaged within a second or so of switching back to Speed can briefly reach audio
  from before the switch.
- Over HostLink, `cpu.overrun.row1` (with `cpu.overrun.speed`, the Speed engine's part of it),
  `cpu.overrun.row2`, `cpu.overrun.row3` and `cpu.overrun.rest` show where the time went in the last
  block that overran (% of a block).
- B3's CPU meter ignores the first 3 seconds after boot. Red = an overrun in the last 2 s; amber =
  average load above 80%.

## Row 1: Speed (Capicola pitch control)

Voiced like Capicola's factory settings: 0.57× stretch grid, transient snapping at the noon threshold,
642-keyframe grains, a 20 ms fade, and the sinc keyframe shaper at drive 1. The shaper's +6 dB is
trimmed back so the wet signal sits level with the dry.

| Knob | Effect |
|---|---|
| TIME CCW | Tape slow-down: 1× down to a full stop. The level fades away in the last stretch, like a real tape stop. |
| TIME CW | Tape speed-up: 1× up to 2× (an octave up). |
| MIX | Dry/wet blend. |

**Reel inertia.** The knob sets a target speed and the heard speed chases it like a heavy reel. Fast
moves overshoot by about 16%, then settle in roughly 0.3 s. Releasing into the deadband lets the reel
spin back to normal speed before the row hands back to the dry signal. Tune with `kReelHz` (lower =
heavier) and `kReelDamping` (lower = more overshoot) in `src/athanor.cpp`.

## Row 1: Age

| Knob | Tape (CCW) | Vinyl (CW) |
|---|---|---|
| AMOUNT | Saturation, head bump, high-frequency loss, a touch of wow and hiss | Narrower bandwidth (bass and treble roll-off), mono-ing, warmth, off-centre warp, a light crackle floor and hiss |
| MIX | More wow and flutter: slow irregular wow plus capstan flutter, with level wobble and the odd dropout near the top. Pitch swing goes from nothing, to about ±65 cents halfway, to over a semitone at full. | More hiss, crackle and clicks |

**Hiss** (Settings page 3) scales tape and vinyl hiss together: off up to double, noon as designed.
Vinyl crackle and clicks aren't affected. The Speed engine keeps recording in the background, so
switching back to it is instant.

## Row 1: Interval

A delay-line shifter (two crossfading "tape heads" a few milliseconds behind the input, spliced where
the waveforms match), separate from the Speed engine. It has no time grid to drift, so the shifted copy
is always within about 50 ms of the input (typically 10 to 40 ms).

Steps are on a harmonic ladder; each side of the deadband is split into four equal zones:

| Zone | CCW (down) | CW (up) | From a C |
|---|---|---|---|
| just past the deadband | a fourth (×3/4) | a fifth (×3/2) | G |
| | an octave (×1/2) | an octave (×2) | C |
| | an octave and a fourth (×3/8) | an octave and a fifth (×3) | G |
| fully round | two octaves (×1/4) | two octaves (×4) | C |

- Intervals are pure (just intonation), so fifths ring cleanly against the dry note.
- Step changes glide in about 70 ms with a hint of swoop. The zones have a little hysteresis so a knob
  or CV on a border doesn't chatter.
- Single notes, octaves and fifths shift cleanly. Dense chords and full mixes pick up a slight
  chorus-like shimmer, most at two octaves down. Drum hits can occasionally double (a short flam) on
  the up steps.

## Row 2: Drive

- TONE is a tilt EQ on the driven signal; its ring lights outward from noon.
- The analog shapers are anti-aliased (first-order ADAA); the digital ones alias deliberately.
- Distortion digital: bit-crush 12 to 4 bits and sample-rate reduction into a hard clip. Fuzz analog is
  gated with a starved bias so decays break up; fuzz digital is a wavefolder, heavily crushed and
  decimated.

**Loudness matching.** The drive measures the loudness of its input and of the driven signal
continuously (ear-weighted, over about 80 ms) and turns the driven signal down, or up by at most 3 dB,
to match.

- Fast peaks are still squashed, so it still sounds driven, but slower dynamics follow your playing: a
  quiet passage stays quiet, so fuzz sustains less than an unmatched fuzz would.
- At low input levels the two saturation flavours have little to bite on and stay close to clean.

## Row 3: Reverb / delay

| Knob | Detail |
|---|---|
| SPACE CCW | Reverb (Dattorro plate). Turning further sends more signal in and ducks the dry. |
| SPACE CW | Stereo delay with 25% cross-feed whose echoes also feed the plate. |
| FEEDBACK | Reverb mode: decay from a small room up to about 6.5 s (shimmer about 8 s). Delay mode: echo feedback, with reverb decay following more gently. Both behave linearly up to about halfway, then bend smoothly to their maximum so tails never run on for long. |

**Reverb types** (Settings page 3):

- **Plate**: Dattorro plate.
- **Shimmer**: the plate with an octave-up layer at about half the note's level that rings along with
  it. A little of the tail is pitched again for bloom, but octaves don't stack.
- **Room**: shorter and denser; FEEDBACK sets decay from about 0.25 to 3 s.

Switching between plate and room fades the old tail out over 100 ms, then the new reverb starts (the
two never run at once, keeping CPU load steady).

**Tails.** Snapping SPACE to neutral closes the sends but leaves the returns open. Once SPACE is back
at noon, or row 3 is on another effect, a tail rings for up to 8 s, then fades out over 1 s (150 ms if
CPU is over 85%). Turning SPACE up during the fade brings it back. Switching away from Reverb lets the
tails ring out until they have been below -80 dB for a second. FEEDBACK keeps controlling whichever
mode you used last.

**Delay settings** (page 2): delay > reverb, repeat tone (dark about 600 Hz ... bright with low end
cut), stereo (independent / cross-feed / ping-pong) and free time (50 ms to 2.5 s, default 375 ms).

## Row 3: Chorus / tremolo, phaser / flanger

| | Amount | Rate, free | Rate, clocked (cycles per clock pulse) |
|---|---|---|---|
| Chorus (CCW) | Depth and mix (two voices per side, wide stereo) | 0.05 to 3 Hz | 1/8, 1/4, 1/2, 1 |
| Tremolo (CW) | Depth. The shape squares up past halfway, and the top quarter becomes a stereo pan-trem | 0.5 to 14 Hz | 1/2, 1, 1.5, 2, 3, 4, 6, 8 |
| Phaser (CCW) | Sweep width, feedback and mix (6 stages) | 0.05 to 4 Hz | 1/16, 1/8, 1/4, 1/2, 1 |
| Flanger (CW) | Sweep width, feedback and mix | 0.03 to 2 Hz | 1/16, 1/8, 1/4, 1/2 |

When clocked, the LFO also phase-locks to the clock edges, so a trem at 2 per pulse stays on the 8ths.

## Amount knobs

- The deadband runs 10 to 2 o'clock. Each row fades in over the first few degrees past the edge.
- Rings: dim grey deadband with a white dot while neutral; CCW and CW zones tinted in the variant's
  colour from the deadband edge out to the pointer.

## CV

- Depth range: at full depth, ±5 V moves the virtual knob half its travel. Both rings follow the
  modulated position, with a dim pip at the physical knob.
- While holding a button to set depth, the knob's ring shows the depth with a detent at noon.

## Clock

- Rising edge above about 1.5 V. Pulses closer together than about 150 ms are treated as 24 PPQN;
  otherwise 1 per beat. **Clock in** (Settings page 2) forces 1, 2, 4 or 24 PPQN.
- The beat is measured across several pulses. While new measurements stay within 1.5% of the locked
  tempo it only drifts slowly toward their long-term average. Two beats in a row outside that band
  count as a real tempo change: it re-locks and the delay glides to the new time like tape.
- When the clock stops for 2.5 beats (at least a second) the delay falls back to its free time, or to
  MIDI clock if running. Beats longer than 2.5 s are halved until they fit.
- P6's ring blinks white at 12 o'clock on every beat.
- MIDI clock gets the same lock. J3 wins whenever it has a clock; MIDI Start re-aligns the beat; when
  the transport stops the last tempo is held.

## Delay subdivision

| Position | Subdivision | Beats |
|---|---|---|
| 1 (left) | 1/2 | 2 |
| 2 | dotted 1/4 | 1.5 |
| 3 | 1/4 (default) | 1 |
| 4 | dotted 1/8 | 0.75 |
| 5 | 1/4 triplet | 0.667 |
| 6 | 1/8 | 0.5 |
| 7 | 1/8 triplet | 0.333 |
| 8 (right) | 1/16 | 0.25 |

- After a change, the bottom-right ring shows the eight positions as faint ticks for about a second,
  with the current one in white, longest on the left.
- The delay crossfades to the new time; tempo changes still glide like tape.
- Fires when B2 is released, and only for a quick tap. Holding B2 first and tapping B3 does nothing.
- Chorus, tremolo, phaser and flanger rates are not affected.

## Two-button presses

| Buttons | Action |
|---|---|
| B1 + B2 | Bypass all. Fires as the second button goes down. |
| Hold B3, tap B2 | Next delay subdivision. |
| B1 + B3, held half a second | Start / stop recording. Needs the full hold each time, so a stray tap can't start it. |
| B2 + B3, held two seconds | Open the Settings menu. |

## Tuner

- Each ring spans 50 cents flat (left) to 50 cents sharp (right), about 8 cents per LED, blended between
  LEDs so smaller movements show. The needle sits at the end of the ring when more than 50 cents out
  and the whole ring glows when within 3 cents.
- **C octaves**: ring per octave, C1 C2 C3 down the left, C4 C5 C6 down the right. It hears a C up to
  about a tone and a half out. Only the lowest ring that hears something lights, since higher ones
  would just show overtones.
- **Chromatic**: about 30 Hz to 2 kHz (C1 to C7). Top-left ring: note, C at the left to B at the right
  (naturals faint white, sharps faint blue, yours bright). Top-right: flat / sharp. Middle-left: octave
  as that many LEDs (four = octave of middle C and A440). Very bright waveforms above about 2 kHz can
  read an octave low.
- **Guitar**: E A D down the left column, G B E down the right; standard tuning, A = 440 Hz. The low
  strings' overtones sit almost on top of the B and high E notes, pulling a strummed reading by 1 to 2
  cents at worst; pluck a string alone for the last cent.
- The tuner reads down to roughly -65 dB.

## Settings reference

| Setting | Range | Default |
|---|---|---|
| Mono input | Off / On: J1 feeds both channels | Off |
| Kill dry | Off / On: the untouched input is removed, for a send / return. Effects still come out: row 1's shifted signal, and anything tape / vinyl, drive, chorus or phaser is doing (these reshape the whole signal, so while one is engaged all of it counts as effect). Reverb and delay tails stay. | Off |
| Delay > reverb | clean delay ... delay into reverb | fully up |
| Delay tone | dark (down to ~600 Hz, each repeat murkier) ... bright (thin, low end cut) | noon |
| Delay stereo | Independent / Cross-feed / Ping-pong | Cross-feed |
| Free time | 50 ms ... 2.5 s | 375 ms (noon) |
| Clock in | Auto (1 or 24) / 1 / 2 / 4 / 24 pulses per beat | Auto |
| Hiss | off ... double (crackle stays) | noon |
| Reverb type | Plate / Shimmer / Room | Plate |
| Reverb pre-delay | 0 ... 100 ms | 12 ms |
| Reverb tone | dark (down to ~900 Hz) ... bright (top lifted, low end cut) | noon |
| Record | Post FX / Pre FX | Post FX |
| Bypass tails | Ring out / Cut (bypass crossfades straight to the dry input) | Ring out |

- While the menu is open the effects carry on. Afterwards, any knob turned in the menu keeps its effect
  where it was until you turn the knob back to it (same pickup as after setting a CV depth).
- The preset area is shared by all Alchemy firmwares; a slot saved by one is ignored by the others.
- Settings saved by v0.6 and earlier are not carried over.

## Bypass all

- A gate on J7 does the same for as long as it is high (above 1.5 V).
- While bypassed the buttons go dim white and each amount ring shows neutral with a dim pip at the
  knob's real position.
- Behaves exactly like throwing all three amount knobs into the deadband. Set **Bypass tails** to Cut
  to go straight to the dry input.

## USB MIDI

Listens on all channels.

| CC | Controls | Values |
|---|---|---|
| 20 | Row 1 amount (TIME) | 64 = noon. Bypassed from 36 to 91; below is the CCW effect, above the CW effect |
| 21 | Row 1 modifier (MIX) | 0 to 127 |
| 22 | Row 2 amount (DRIVE) | as CC 20 |
| 23 | Row 2 modifier (TONE) | 64 = flat |
| 24 | Row 3 amount (SPACE) | as CC 20 |
| 25 | Row 3 modifier (FEEDBACK / RATE) | 0 to 127 |
| 26 / 27 / 28 | Variant of row 1 / 2 / 3 | 0 to 42 first, 43 to 85 second, 86 to 127 third |
| 29 | Record | 64 and up starts, below 64 stops |
| 30 | Bypass all | 64 and up bypassed, below 64 active |
| 31 | Delay subdivision | range split into eight: 0-15 is 1/2, 16-31 dotted 1/4, 32-47 1/4, 48-63 dotted 1/8, 64-79 1/4 triplet, 80-95 1/8, 96-111 1/8 triplet, 112-127 1/16 |
| 32 | Tuner | 64 and up on, below 64 off |

Variants and subdivisions set by CC aren't written to memory, so automation doesn't wear the flash;
the variant last picked on the panel (or loaded from a preset) is what returns at power-on.

## Recording

- Records the final stereo output (after the limiter) as 24-bit / 48 kHz WAV, or the input if Record is
  Pre FX. The card must be FAT32.
- The WAV header is rewritten every 4 s. The take being recorded is locked against changes while open.
- Buffers about 7 s in SDRAM, so ordinary cards keep up easily; amber flashes mean a slow or worn card.
- Takes stop automatically at the FAT32 4 GB limit (about 4 hours).
- The log in the web programmer records each take as it starts and is saved, and says why a recording
  failed.

## Live values (web programmer Device console)

| Value | Meaning |
|---|---|
| CPU load | average audio load, % |
| Audio overruns | blocks that ran out of time since boot (should stay at 0) |
| Clock tempo | locked tempo in BPM from J3 or MIDI (0 = no clock) |
| J3 pulses per beat | 1 or 24 as detected (0 = no J3 clock) |
| Tape speed | the reel's current speed (1 = normal) |
| Recording / Take number / Recording dropouts | SD recorder state |

## Safe mode stages

1 static init, 2 main, 3 hardware init, 4 load saved variants, 5 speed engine, 6 tape/vinyl, 7 drive,
8 reverb/delay, 9 chorus/trem, 10 phaser/flanger, 11 control setup, 12 audio started, 13 first control
frame, 14 to 19 inside the audio callback (entry, speed row, age, drive, modulation, space).

## Build and versioning

- The build stamps `version.txt` and the git hash into the HostLink identity, so the web programmer
  shows exactly what's running. The Alchemy SDK (v0.13.0) and libDaisy are submodules pinned to the
  tested commits.
- Every push builds a test binary, available under the Actions tab as a workflow artifact.
- Releases use [release-please](https://github.com/googleapis/release-please), which keeps a release PR
  open that bumps `version.txt` and `CHANGELOG.md`. Merging it tags the release and the **Release**
  workflow builds the firmware at that tag.

## Tuning constants

| What | Where |
|---|---|
| Deadband edges (10 and 2 o'clock) | `kDeadLoHour` / `kDeadHiHour`, `src/athanor.cpp` |
| Speed range (stop to 2×) | `AudioCallback`, `src/athanor.cpp` |
| Clock thresholds and fallback | `kClkHiV`, `kClkLoV`, `kFallbackSec` |
| Drive levels | `src/drive.cpp` |
| Tape / vinyl | `src/age.cpp` |
| Chorus / trem / phaser / flanger | `src/modfx.cpp` |
| Rate ranges and clock divisions | `RateFor()`, `src/athanor.cpp` |
| Variant colours | `kLooks`, `src/athanor.cpp` |
| Reverb / delay voicing | `src/fx.cpp` |
| Saved state | SDK presets; the live state autosaves to slot 2 (`kStateSlot`, `src/athanor.cpp`) |
| Capicola voicing (stretch, grain size, transient threshold, fade, shaper) | `src/stretch_engine.cpp` |
| Reel inertia (speed row) | `kReelHz`, `kReelDamping`, `src/athanor.cpp` |
| Interval steps and glide | `kDown` / `kUp`, `kStepHz`, `kStepDamping`, `src/athanor.cpp` |
| Interval shifter (grain time, delay limits, splice search) | `src/shifter.cpp` |
| SD recorder (buffer, chunk size, header sync) | `src/recorder.h`, `src/recorder.cpp` |
| MIDI CC numbers | `kCcKnob0`, `kCcVariant`, `kCcRecord`, `kCcBypass`, `src/athanor.cpp` |
| MIDI clock lock and smoothing | `src/midi_clock.h` |
| CV jacks, depth range, dead zone | `kCvJack`, `OnPoll()`, `src/athanor.cpp` |
| Memory layout (reverb in internal SRAM, SD DMA buffers) | `athanor.lds` (copy of the SDK script + `.d2_bss` and `.axi_bss`) |

## Tests

`tests/host_test.cpp` is a desktop sanity test for all the DSP (`make test`). The probes in `tests/`
measure specific things; those marked ✓ run in `make test`.

- `pitch_probe`: speed tracking and reel overshoot.
- `shift_probe` ✓: Interval shifter: each step in tune, delay against the input, held-chord cleanliness.
- `tuner_probe` ✓: right ring / right note, and reading accuracy for oscillators, strings and strums.
- `drive_probe` ✓: every level, flavour and amount is as loud as the input, still distorted, with no
  jump when slammed on.
- `div_probe` ✓: a subdivision change crossfades without a click or pitch swoop.
- `clock_probe` ✓: J3 clock: 1 / 24 PPQN detection, steadiness under polling jitter, tempo changes.
- `midi_clock_probe` ✓: MIDI clock lock, jitter rejection, tempo changes, Start alignment, CC mapping.
- `rec_probe` ✓: the SD recorder on the real FatFS and the SDK's RAM disk: sample-exact takes,
  power-cut header sync, dropouts, card failure and recovery, no unaligned DMA.
- `wow_probe`: wow/flutter depth in cents.
- `rev_probe`: reverb click detection.
- `rev_balance_probe`: reverb left/right balance.
- `plate_ir`: plate impulse response.
