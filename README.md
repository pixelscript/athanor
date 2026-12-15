# Athanor

[![Build](../../actions/workflows/build.yml/badge.svg)](../../actions/workflows/build.yml)
[![Release](../../actions/workflows/release-please.yml/badge.svg)](../../releases/latest)

> **This repo has been made with the help of an LLM**

**A performance effects firmware for the end of your chain, for the Hermetic Modular Alchemy Lab
(V2).** Three stacked effect rows: tape speed (or age, or musical intervals), drive, and space. Each
row is played from one big knob with a **wide neutral deadband from 10 to 2 o'clock**. Throw it back
to the top and that effect is bypassed, so you can dive in and out mid-set.

The layout is inspired by Hermetic Modular's Spagyros (no Spagyros code is used). The tape-speed row
runs [Capicola](https://github.com/heavylight-industries/capicola)'s keyframe engine by Heavylight
Industries. See [Credits](#credits).

Signal flow: **In → Speed / Age / Interval → Drive → Space → Out**, in stereo.

```
        LEFT (amount)   BUTTON   RIGHT (modifier)        CV in
Row 1   [P1] TIME       B1       [P2] MIX                J4
Row 2   [P3] DRIVE      B2       [P4] TONE               J5
Row 3   [P5] SPACE      B3       [P6] FEEDBACK / RATE    J6
                                                 clock:  J3
```

A **tap** on a button moves its row to the next variant (the button LED and rings change colour).
Variants crossfade, so you can switch live. Your selections are saved automatically and restored at
power-on.

| Button | Variant | Amount CCW | Amount CW | Modifier |
|---|---|---|---|---|
| B1 | 1 Speed | tape slow-down to stop | tape speed-up to 2× | mix |
| B1 | 2 Age | tape | vinyl | wow + flutter / hiss + clicks |
| B1 | 3 Interval | down a 4th / octave / octave + 4th / 2 octaves | up a 5th / octave / octave + 5th / 2 octaves | mix |
| B2 | 1 Saturation | analog | digital | tone |
| B2 | 2 Distortion | analog | digital | tone |
| B2 | 3 Fuzz | analog | digital | tone |
| B3 | 1 Reverb | reverb | delay into reverb | feedback |
| B3 | 2 Chorus/trem | chorus | tremolo | rate |
| B3 | 3 Phaser/flanger | phaser | flanger | rate |

## Controls at a glance

| Action | How |
|---|---|
| Next variant | Tap a row's button |
| Set CV depth | Hold a row's button, turn the knob to modulate |
| Bypass all | **B1 + B2** (or a gate on J7) |
| Next delay subdivision | Hold **B3**, tap **B2** |
| Start / stop recording | Hold **B1 + B3** for 0.5 s |
| Tuner | Hold **B2** alone for 2 s |
| Settings and presets | Hold **B2 + B3** for 2 s |

A button used in any combination never changes its variant when released. Keep one button held and tap
the other to repeat the action.

## The amount knobs

Anywhere between 10 and 2 o'clock the row is bypassed. The ring shows the deadband as dim grey with a
white pointer dot; turning into either side lights it in that variant's colour. Rows fade in just past
the deadband edge, so leaving neutral never clicks.

## CV modulation (J4 / J5 / J6)

Each jack feeds one row and can move **either or both knobs**, each with its own depth:

- **Hold the row's button and turn the knob** you want the CV to move. Noon = off, CW = positive,
  CCW = inverted. The ring shows the depth (white positive, cyan inverted).
- Do it twice (once per knob) to modulate both.
- On release the knob returns to normal and its value stays put until you turn the knob back to it
  (a dim pip shows where the knob is), so nothing jumps.
- At full depth, ±5 V moves the knob half its travel. A bipolar LFO on an amount knob can sweep through
  the bypass deadband from one effect into the other.
- Unpatched jacks do nothing. Depths are also on Settings page 4 and in the web programmer.

## Row 1: Speed, Age, Interval

**Speed** is Capicola's tape-speed sound: CCW slows to a stop, CW speeds up to an octave. The knob sets
a *target*, and the speed you hear chases it like a heavy reel, with a little overshoot. MIX is dry/wet.

**Age** sets how old the sound is: CCW is tape (saturation, head bump, HF loss, a little wow and hiss),
CW is vinyl (narrow bandwidth, warmth, warp, crackle and hiss). MIX is the artefacts: more wow and
flutter for tape, more hiss, crackle and clicks for vinyl. **Hiss** in Settings scales the hiss.

**Interval** is a pitch shifter that snaps to musical steps and stays in time with the input (the
shifted copy is always within about 50 ms). Steps are on a harmonic ladder, so up and down add the
same two notes:

| Zone from deadband | CCW (down) | CW (up) |
|---|---|---|
| 1 | fourth | fifth |
| 2 | octave | octave |
| 3 | octave + fourth | octave + fifth |
| 4 | two octaves | two octaves |

MIX blends the shifted copy with the input, so around noon a fifth or octave plays as a two-note chord.
Step changes glide in about 70 ms. Put a stepped CV on the amount knob to play intervals as a sequence.
Dense chords can pick up a slight chorus-like shimmer.

## Row 2: Drive

B2 picks the level; the amount knob picks analog (CCW) or digital (CW). TONE is a tilt EQ (noon flat).

| Level | Analog (CCW) | Digital (CW) |
|---|---|---|
| 1 Saturation (green) | Subtle tube-style soft saturation | Clean hard clipping |
| 2 Distortion (orange) | Diode-style clipping | Bit-crush and sample-rate reduction into a hard clip |
| 3 Fuzz (red) | Gated, sputtery fuzz | Wavefolder, heavily crushed |

Every level is loudness-matched to the input (within 3 dB), so sweeping into distortion changes the
sound, not the volume.

## Row 3: Space

**Reverb / delay.** SPACE CCW is reverb, CW is a stereo delay that also feeds the reverb. FEEDBACK sets
the reverb decay (a small room up to about 6.5 s) in reverb mode, and the echo feedback in delay mode.
Tails ring out naturally when you return to neutral.

- **Reverb type** (Settings page 3): Plate, Shimmer (adds an octave-up layer) or Room.
- **Delay** options (Settings page 2): delay > reverb amount, repeat tone, stereo mode and free time.

**Chorus / tremolo** and **phaser / flanger.** FEEDBACK becomes **RATE**: an LFO speed, or a musical
division of the J3 clock when one is patched (the LFO also locks to the clock edges). Tails from
Reverb/delay keep ringing in the background after you switch away.

## Clock

**J3** takes a clock (rising edge above about 1.5 V). Athanor detects 1 pulse per beat or 24 PPQN
automatically; set **Clock in** (Settings page 2) for other rates. The tempo is locked, so the delay
sits still, and it glides to a new time like tape on a real tempo change. With no clock the delay uses
its **free time** (375 ms by default).

**USB MIDI clock** works the same way, one beat per quarter note. J3 wins when both are present. P6's
ring blinks white on every beat.

**Delay subdivision.** Hold B3 and tap B2 to step through 1/2, dotted 1/4, 1/4 (default), dotted 1/8,
1/4 triplet, 1/8, 1/8 triplet, 1/16. The choice is saved, and the delay crossfades to the new time
without a pitch swoop.

## Tuner

Hold **B2** alone for two seconds. Effects are bypassed while the tuner is on. On every ring, **noon is
in tune** (±50 cents); the needle is green within 3 cents, amber within 12, red beyond.

- **B1** steps through the modes, **B2** mutes the output, **B3** (or holding B2 again) exits.

| Mode | What the rings show |
|---|---|
| **C octaves** (cyan) | For tuning oscillators to C. One ring per octave, C1 to C6. |
| **Chromatic** (magenta) | Any note from about 30 Hz to 2 kHz: note, flat/sharp and octave. |
| **Guitar** (amber) | One ring per string (E A D G B E), all at once. A = 440 Hz. |

A guitar straight into a Eurorack input is very quiet. A preamp in front makes the tuner steadier.

## Settings and presets

Hold **B2 + B3** for two seconds. **B1** steps through four pages; **B2** or **B3** leaves. Effects
carry on while the menu is open.

| Page | P1 | P2 | P3 | P4 | P5 | P6 |
|---|---|---|---|---|---|---|
| 1 Setup | LED brightness | Tuner mode | Preset slot | Preset save / load | Mono input | Kill dry |
| 2 Delay | Delay > reverb | Delay tone | Delay stereo | Free time | Clock in | |
| 3 More | Hiss | Reverb type | Reverb pre-delay | Reverb tone | Record | Bypass tails |
| 4 CV depth | J4 > Time | J4 > Mix | J5 > Drive | J5 > Tone | J6 > Space | J6 > Feedback |

Notable options:

- **Mono input**: J1 feeds both channels.
- **Kill dry**: removes the untouched input, for use on a send / return. Effects and reverb/delay tails
  still come out.
- **Record**: Post FX (what you hear) or Pre FX (the input, for re-amping).
- **Bypass tails**: Ring out, or Cut (bypass goes straight to the dry input).

**Presets.** A preset holds the three variants, the delay subdivision and all Settings. Knob positions
are not saved, so throwing a knob to the top always turns its row off. The live state autosaves to
**preset slot 2** about 1.5 s after the last change and loads at power-on. Slot 1 belongs to the Blas
firmware; if slot 2 holds another firmware's preset, Athanor leaves it alone and stops autosaving until
you save an Athanor preset there. The web programmer shows the same settings by name and can save,
load, rename and back up presets.

## Bypass all

**B1 + B2** (or a high gate on J7) bypasses all three rows; do it again to come back. It behaves like
throwing all three amount knobs into the deadband: tails ring out and the tape reel spins back to
normal speed. Knob positions, CV and MIDI are unchanged when you return.

## USB MIDI

Athanor is a USB MIDI device on the same cable the web programmer uses, listening on all channels.
Besides clock (above), it responds to these CCs:

| CC | Controls | Values |
|---|---|---|
| 20 / 22 / 24 | Row 1 / 2 / 3 amount | 64 = noon; bypassed from 36 to 91 |
| 21 / 23 / 25 | Row 1 / 2 / 3 modifier | 0 to 127 (64 = flat for tone) |
| 26 / 27 / 28 | Variant of row 1 / 2 / 3 | 0-42 first, 43-85 second, 86-127 third |
| 29 | Record | 64+ starts, below stops |
| 30 | Bypass all | 64+ bypassed |
| 31 | Delay subdivision | range split into eight, 0-15 is 1/2 up to 112-127 is 1/16 |
| 32 | Tuner | 64+ on |

A knob set by CC holds that value until you turn the physical knob to it. CV still adds on top.
Variants and subdivisions set by CC aren't written to flash.

## Recording to SD

Hold **B1 + B3** for half a second to start; do it again to stop. It records the final stereo output
as **24-bit / 48 kHz WAV** (or the input, if Record is Pre FX) to `REC0001.WAV`, `REC0002.WAV`, and so
on, at the root of a **FAT32** card. If power is lost mid-take you keep everything up to the last few
seconds. Download the files over USB from the web programmer, or read the card on a computer.

The three buttons flash to tell you what happened:

| Buttons | Meaning |
|---|---|
| two short red flashes | recording started |
| short red blip every 3 s | still recording |
| one short white flash | stopped, take saved |
| one long red flash | couldn't start (no card, not FAT32, card full), or the card failed mid-take |
| one amber flash | the card fell behind and a moment was lost; recording continues |

## CPU meter and live values

**B3** doubles as a CPU meter: **red** means an audio block overran in the last 2 seconds, **amber**
means average load is above 80%. The first 3 seconds after boot are ignored.

With the module connected over USB, the web programmer's **Device console** shows a log and live values
(CPU load, audio overruns, clock tempo, J3 pulses per beat, tape speed, and SD recorder state).

## Safe mode (crash report)

If the firmware crashes it records where and restarts in **safe mode**: the buttons blink red and the
rings show a crash report. Take a photo of the panel; that is enough to find the exact line. USB stays
up, so you can reflash straight away, and the next power-on boots normally.

| Ring | Shows |
|---|---|
| P1 | Boot stage, 1 to 13 red LEDs |
| P3 | Boot stage beyond 13, in orange |
| P2 | Fault type: white = hard, blue = bus, yellow = usage, magenta = memory |
| P4 / P6 | Where in the code it crashed, as bits (white = 1) |
| P5 | Bus-fault flags, as bits (green = 1) |

## Download

Prebuilt firmware is attached to every [GitHub release](../../releases/latest) as
`athanor-vX.Y.Z.bin`, with the matching `.elf` for decoding crash reports.

## Flash

Hold **B3** through the roughly 2 s boot window until the rings breathe, then:

```sh
dfu-util -a 0 -s 0x90040000:leave -D athanor.bin -d ,0483:df11
# or, from source:
make program-dfu
```

You can also use the Hermetic Modular Web Programmer. The firmware speaks HostLink, so
`make program-live` works for later updates without the button dance.

## Build

You need `git`, `make`, `arm-none-eabi-gcc` (13.x) and `dfu-util`
(`brew install make dfu-util` and `brew install --cask gcc-arm-embedded`).

```sh
git clone --recurse-submodules <this repo> athanor && cd athanor
make libdaisy     # once (or ./setup.sh)
make              # -> build/athanor.bin
make test         # host-side DSP tests, no hardware needed
```

The Alchemy SDK and libDaisy are git submodules pinned to the tested commits. Voicing details, tuning constants and
the test probes are in [TECHNICAL_INFO.md](TECHNICAL_INFO.md).

## Releases

Releases are automated with [release-please](https://github.com/googleapis/release-please). Use
[Conventional Commits](https://www.conventionalcommits.org): `fix:` gives a patch release, `feat:` a
minor, and `feat!:` or a `BREAKING CHANGE:` footer a major. Merging the release PR tags the release,
and the **Release** workflow attaches the `.bin`, `.elf` and `SHA256SUMS.txt`. Enable **Settings →
Actions → General → "Allow GitHub Actions to create and approve pull requests"** once so release-please
can open its PR.

## Credits

Full details are in [CREDITS.md](CREDITS.md).

- **Capicola, by Heavylight Industries**
  ([github.com/heavylight-industries/capicola](https://github.com/heavylight-industries/capicola)):
  the Speed row is Capicola's keyframe time-stretch / pitch engine, from the DAFx26 paper
  *[Keyframe Time Stretching via Extrema Sampling](https://github.com/heavylight-industries/dafx26-paper)*.
  If you like it, go and get the full Capicola firmware.
- **Hermetic Modular's Spagyros**: the idea and panel layout (concept only, no code).
- **Hermetic Modular**: the Alchemy Lab hardware, the Alchemy SDK and the alchemy-template project this
  firmware started from.
- **Electrosmith**: libDaisy.
- **Jon Dattorro**: the plate reverb topology (*Effect Design, Part 1*, JAES 1997).
- **Parker, Zavalishin & Le Bivic**: first-order antiderivative anti-aliasing used by the analog drive
  shapers (DAFx-16).

## License

**GNU AGPL v3.0** (see [LICENSE](LICENSE)). Athanor includes Capicola's AGPL-3.0 engine, so the whole
firmware is too: if you distribute it, or hardware running it, you must offer the corresponding source.
The Alchemy SDK and libDaisy are MIT-licensed submodules under their own terms.
