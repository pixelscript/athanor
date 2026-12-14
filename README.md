# Athanor

[![Build](../../actions/workflows/build.yml/badge.svg)](../../actions/workflows/build.yml)
[![Release](../../actions/workflows/release-please.yml/badge.svg)](../../releases/latest)

> **This repo has been made with the help of an LLM**

**A performance effects firmware for the end of your chain, for the Hermetic Modular Alchemy Lab
(V2).** Three stacked effect rows: tape speed (or tape/vinyl age, or musical intervals), drive, and space. Each row is
played from one big knob, and that knob has a **wide neutral deadband from 10 to 2 o'clock**. Throw
it back to the top and that effect is fully bypassed, so you can dive in and back out mid-set
without hunting for "off".

Athanor's layout is **inspired by Hermetic Modular's Spagyros**, the Alchemy Lab's own three-slot
end-of-chain FX firmware: three rows in series, depth on the left, parameter on the right, a button
to change the effect. No Spagyros code is used. See [Credits](#credits).

The tape-speed row runs **[Capicola](https://github.com/heavylight-industries/capicola)'s keyframe
engine by Heavylight Industries**. See [Credits](#credits).

Each row has one **amount** knob on the left, one **modifier** knob on the right, a button that steps
through that row's variants, and a CV input that can modulate either or both knobs. Hold **B1 + B3**
to record the output to the SD card, press **B1 + B2** to bypass everything, hold **B3 and tap B2** to
change the delay's subdivision, hold **B2 + B3** for two seconds for settings and presets, and plug in
USB for **MIDI clock and CC control**.

```
        LEFT (amount)   BUTTON   RIGHT (modifier)        CV in
Row 1   [P1] TIME       B1       [P2] MIX                J4
Row 2   [P3] DRIVE      B2       [P4] TONE               J5
Row 3   [P5] SPACE      B3       [P6] FEEDBACK / RATE    J6
                                                 clock:  J3
```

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

A **tap** moves to the row's next variant, wrapping round. The variant changes when you release the
button. The button LED and that row's rings change colour to show which one you're on. Your
selections (and CV depths) are saved about 1.5 s after the last change and come back at power-on
(see [Settings and presets](#settings-and-presets)).
Switching variants crossfades, so you can do it live.

Signal flow: **In → Speed / Age / Interval → Drive → Space → Out**, in stereo.

## The amount knobs

Each amount knob has a wide **neutral deadband from 10 o'clock to 2 o'clock**. Anywhere in that
zone the row is bypassed, so you can throw the knob back to the top mid-performance and know it's off.

- The LED ring shows the deadband as dim grey, with a white dot for the pointer while you're neutral.
- The left (CCW) and right (CW) zones are tinted in their flavour's colour. They light up from the
  deadband edge out to the pointer as you turn into them.
- Each row fades in over the first few degrees past the deadband edge, so leaving neutral never clicks.

## CV modulation (J4 / J5 / J6)

**J4**, **J5** and **J6** feed rows 1, 2 and 3. Each jack can move **either or both knobs of its
row**, each with its own depth, set like an attenuverter:

- **Hold the row's button and turn the knob you want the CV to move.** The first knob you turn is
  the one you're setting. Noon = off, CW = positive depth, CCW = inverted. While you hold, that
  knob's ring shows the depth: white for positive, cyan for inverted, with a detent at noon.
- To modulate both knobs, do it twice: hold + turn the left knob, release, then hold + turn the
  right knob. One LFO can, say, push the drive up while pulling the tone down.
- **Release.** The knob goes back to its normal job, but its value stays where it was until you turn
  the knob back to it (a dim pip shows where the knob physically is). So setting a depth never makes
  the effect, mix, tone or feedback jump.
- **Depth range:** at full depth, ±5 V moves the virtual knob half its travel. On an amount knob, a
  bipolar LFO can sweep from one effect, through the bypass deadband, into the other. Both rings
  follow the modulated position, with a dim pip at the physical knob.
- **Unpatched jacks** contribute nothing, and depths default to off.
- The same depths are on page 4 of the Settings menu and in the web programmer.

## Row 1, variant 1: Speed (Capicola's pitch control)

This row plays **Capicola's PITCH control**, the tape-speed sound: grains play back slower or
faster, so the pitch drops or rises like tape. Capicola's stretch grid and transient snapping keep
the timing locked to your input. Everything is voiced like Capicola's factory settings: 0.57×
stretch grid, transient snapping at the noon threshold, 642-keyframe grains, a 20 ms fade, and the
sinc keyframe shaper at drive 1. The shaper's +6 dB is trimmed back so the wet signal sits level
with the dry.

| Knob | Effect |
|---|---|
| TIME CCW | **Tape slow-down**: 1× down to a full stop. The level fades away in the last stretch, like a real tape stop. |
| TIME CW | **Tape speed-up**: 1× up to 2× (an octave up). |
| MIX | Dry/wet blend. |

**Reel inertia ("momentum").** The knob sets a *target* speed, and the speed you hear chases it like
a heavy reel. Fast moves swoop and overshoot by about 16%, then settle in roughly 0.3 s. Let go back
into the deadband and you hear the reel spin back up (or down) to normal speed before the row hands
back to the dry signal. To change the feel, edit `kReelHz` (lower = heavier reel) and `kReelDamping`
(lower = more overshoot) in `src/athanor.cpp`.

## Row 1, variant 2: Age (tape / vinyl)

AMOUNT sets the overall **age**: one knob makes everything older together. MIX becomes the
artefacts knob.

| Knob | Tape (CCW) | Vinyl (CW) |
|---|---|---|
| AMOUNT | Saturation, head bump, high-frequency loss, a touch of wow and hiss | Narrower bandwidth (bass and treble roll-off), mono-ing, warmth, off-centre warp, a light crackle floor and hiss |
| MIX | **More wow and flutter**: slow, irregular wow plus capstan flutter, with level wobble and the odd dropout near the top. Pitch swing goes from nothing, to about ±65 cents halfway, to over a semitone at full. | **More hiss, crackle and clicks** |

**Hiss** in Settings (page 3) sets the tape and vinyl hiss together: off up to double, noon as
designed. Vinyl crackle and clicks aren't affected, so vinyl with no hiss still crackles.

The Speed engine keeps recording in the background, so switching back to it is instant.

## Row 1, variant 3: Interval

A pitch shifter that **snaps to musical steps** and **stays in time with what you play**. The amount
knob picks the step, on a **harmonic ladder**: every step is the input's own fifth or octave, so both
directions add the same two notes and the chord stays rooted on what you play. Each side of the
deadband is split into four equal zones:

| Zone | CCW (down) | CW (up) | From a C |
|---|---|---|---|
| just past the deadband | a fourth (×3/4) | a fifth (×3/2) | G |
| | an octave (×1/2) | an octave (×2) | C |
| | an octave and a fourth (×3/8) | an octave and a fifth (×3) | G |
| fully round | two octaves (×1/4) | two octaves (×4) | C |

**MIX** blends the shifted copy with the incoming audio: fully CW is only the shifted signal, and
around noon you hear both, so a fifth or an octave plays as a two-note chord. The intervals are pure
(just intonation), so fifths ring cleanly against the dry note.

Interval has its own engine, separate from Speed. Speed is a tape: its timing drifts and catches up,
which is the point. Interval is a delay-line shifter (two crossfading "tape heads" a few
milliseconds behind the input, spliced where the waveforms match). It has no time grid to drift, so
the shifted copy is **always within about 50 ms of the input**, typically 10 to 40 ms, however long
you hold a step.

- Moving between steps glides quickly (about 70 ms), with a hint of swoop.
- The zones have a little hysteresis, so a knob or CV sitting on a border doesn't chatter. Put CV
  into J4 with some depth on the amount knob, and a stepped CV plays the intervals as a sequence.
- Single notes, octaves and fifths shift cleanly. Dense chords and full mixes pick up a slight
  chorus-like shimmer, most at two octaves down. That is the trade for staying in time.
- Drum hits can occasionally double (a short flam) on the up steps.

## Row 2: Drive

B2 picks the level; the amount knob picks analog (CCW) or digital (CW).

| Level (B2 colour) | Analog (CCW) | Digital (CW) |
|---|---|---|
| 1 Saturation (green) | Subtle tube-style asymmetric soft saturation | Clean digital hard clipping |
| 2 Distortion (orange) | Mid-pushed, diode-style clipping | Bit-crush (12 to 4 bits) and sample-rate reduction into a hard clip |
| 3 Fuzz (red) | Gated, sputtery fuzz with a starved bias, so decays break up | Wavefolder, heavily crushed and decimated |

TONE is a tilt EQ on the driven signal: noon is flat, CCW is darker, CW is brighter. Its ring lights
outward from noon. The analog shapers are anti-aliased; the digital ones alias deliberately.

**Loudness matching.** Every level and flavour comes out about as loud as the signal going in,
whatever the amount and tone. The drive measures the loudness of its input and of the driven signal
continuously (weighted toward what the ear finds loud, over about 80 ms) and turns the driven
signal down, or up by at most 3 dB, to match. Sweeping into distortion or fuzz changes the sound,
not the volume.

- The fast peaks are still squashed, so it still sounds driven, but slower dynamics follow your
  playing: a quiet passage stays quiet instead of being pulled up to full level, so fuzz sustains
  less than an unmatched fuzz would.
- At low input levels the two saturation flavours have little to bite on and stay close to clean.

## Row 3, variant 1: Reverb / delay

| Knob | Effect |
|---|---|
| SPACE CCW | **Reverb** (Dattorro plate). Turning further sends more signal in and ducks the dry. **Reverb type** in Settings (page 3): **Plate**; **Shimmer**, the plate with an octave-up layer at about half the note's level that rings along with it (a little of the tail is pitched again for bloom, but octaves don't stack, so it never gets piercing); or **Room**, shorter and denser, FEEDBACK taking its decay from about 0.25 to 3 s. Switching between plate and room fades the old tail out over 100 ms, then the new reverb starts (the two never run at once, which keeps the CPU load steady). Once SPACE is back at noon (or row 3 is on another effect), a tail rings for up to 8 s on its own, then fades out over 1 s; if the CPU is busy (over 85%) it fades in 150 ms instead. Turning SPACE up again during the fade brings the tail back. |
| SPACE CW | **Delay into reverb**: stereo delay with 25% cross-feed, whose echoes also feed the plate. Settings page 2 shapes it: **Delay > reverb** (fully down is a clean delay), the repeats' **tone**, **stereo** (independent, cross-feed or ping-pong) and the **free** time with no clock. |
| FEEDBACK | In reverb mode it sets the reverb decay, from a small room up to about 6.5 s (shimmer about 8 s). In delay mode it sets the echo feedback; the reverb decay follows it more gently. Both behave as they always have up to about halfway, then bend smoothly toward their maximum, so tails never run on for long. |

Snapping SPACE back to neutral **closes the sends but leaves the returns open**, so the tails ring out
naturally. FEEDBACK keeps controlling whichever mode you used last, so you can shape a tail while
it decays.

## Row 3, variants 2 and 3: Chorus / tremolo, phaser / flanger

FEEDBACK becomes **RATE**: an LFO speed with no clock patched, or a musical division of the J3 clock
when one is patched.

| | Amount | Rate, free | Rate, clocked (cycles per clock pulse) |
|---|---|---|---|
| Chorus (CCW) | Depth and mix (two voices per side, wide stereo) | 0.05 to 3 Hz | 1/8, 1/4, 1/2, 1 |
| Tremolo (CW) | Depth. The shape squares up past halfway, and the top quarter turns into a stereo pan-trem | 0.5 to 14 Hz | 1/2, 1, 1.5, 2, 3, 4, 6, 8 |
| Phaser (CCW) | Sweep width, feedback and mix (6 stages) | 0.05 to 4 Hz | 1/16, 1/8, 1/4, 1/2, 1 |
| Flanger (CW) | Sweep width, feedback and mix | 0.03 to 2 Hz | 1/16, 1/8, 1/4, 1/2 |

When clocked, the LFO also phase-locks to the clock edges, so a trem at 2 per pulse stays on the 8ths.

Switching away from Reverb **lets the reverb and delay tails ring out** in the background. They stop
once the tail has been below -80 dB for a second.

## J3: clock in

Patch a clock into **J3** (rising edge above about 1.5 V). Athanor works out by itself whether it is
**one pulse per beat or 24 PPQN**: pulses closer together than about 150 ms are treated as 24 PPQN.
For other rates set **Clock in** (Settings page 2) to 1, 2, 4 or 24 pulses per beat; a 16th-note
clock is 4.

The tempo is **locked**, so the delay sits still:

- The beat is measured across several pulses, and while new measurements stay within 1.5% of the
  locked tempo it only drifts slowly toward their long-term average.
- Two beats in a row outside that band are a real tempo change: it re-locks, and the delay glides to
  the new time like tape.
- When the clock stops for 2.5 beats (at least a second), the delay falls back to its **free time**
  (Settings page 2, 375 ms unless you change it), or to MIDI clock if that is running. Beats longer than 2.5 s are halved until they fit.

P6's ring blinks white at 12 o'clock on every beat. The modulation variants use the same clock for
their rates. MIDI clock gets the same tempo lock.

## Buttons

Tap = next variant; hold + turn a knob = that knob's CV depth (see above). Each button LED shows its
row's current variant colour. B3 doubles as a CPU meter and overrides its colour when needed:

- **Red**: an audio block overran in the last 2 seconds (real overload; you'd hear clicks).
- **Amber**: average load is above 80% (close to the limit).

Over HostLink, `cpu.overrun.row1` (with `cpu.overrun.speed`, the Speed engine's part of it),
`cpu.overrun.row2`, `cpu.overrun.row3` and `cpu.overrun.rest` show where the time went in the last
block that overran (% of a block), to find what spiked.

The first 3 seconds after boot are ignored.

Audio runs in 128-sample blocks (2.67 ms at 48 kHz), for CPU headroom; J3's clock is polled on its
own 4 kHz timer, so short clock pulses are still caught.

To save CPU, the Speed engine is paused while row 1 is on Tape / Vinyl or Interval. Its history
skips that time, so a tape stop engaged within a second or so of switching back to Speed can briefly
reach audio from before the switch.

## Tuner

**Hold B2 on its own for two seconds** (without turning a knob) to switch the six rings to a tuner.
The effects are bypassed while it is on. Inside the tuner:

- **B1** steps through the three modes in the order below (its colour shows which); the choice is
  saved. The mode can also be picked in the Settings menu.
- **B2** mutes or unmutes the output (red when muted).
- **B3** leaves the tuner. Holding B2 for two seconds again also leaves.

On every ring, **noon is in tune**. The ring spans 50 cents flat (left) to 50 cents sharp (right),
about 8 cents per LED, blended between LEDs so smaller movements show. The needle is green within
3 cents (and the whole ring glows), amber within 12, red beyond, and sits at the end of the ring
when a note is more than 50 cents out.

| Mode (B1 colour) | What the rings show |
|---|---|
| **C octaves** (cyan) | For tuning oscillators to C. One ring per octave: C1 C2 C3 down the left, C4 C5 C6 down the right. The ring for the octave your oscillator is in lights up; it hears a C that is up to about a tone and a half out, so you can find it from a distance. |
| **Chromatic** (magenta) | Any single note from about 30 Hz to 2 kHz (C1 to C7). Top-left ring: which of the 12 notes, C at the left to B at the right (naturals faint white, sharps faint blue, yours bright). Top-right ring: flat / sharp. Middle-left ring: the octave, as that many LEDs (four LEDs = the octave of middle C and A440). |
| **Guitar** (amber) | One ring per string, all at once: E A D down the left column, G B E down the right. Strum, and every string that is ringing shows how flat or sharp it is. Standard tuning, A = 440 Hz. |

- In **C octaves**, only the lowest ring that hears something lights: the higher ones would only be
  showing your oscillator's overtones.
- In **Guitar**, the low strings' overtones sit almost on top of the B and high E strings' notes. In
  the tests this pulls a strummed B or high E reading by 1 to 2 cents at worst, so strum to see which
  strings are out and pluck a string on its own for the last cent.
- A guitar plugged straight into a Eurorack input is very quiet. The tuner reads down to roughly
  -65 dB, but a preamp or instrument input in front makes it steadier.
- In **Chromatic**, very bright waveforms above about 2 kHz can read an octave low.

## Two-button presses

| Buttons | Action |
|---|---|
| **B1 + B2** | Bypass all. Fires the moment the second button goes down. |
| **Hold B3, tap B2** | Next delay subdivision. Fires when B2 is let go, and only for a quick tap. |
| **B1 + B3**, held half a second | Start / stop recording. |
| **B2 + B3**, held two seconds | Open the Settings menu. |

- A button that took part in any of these never changes its variant when you let go.
- **Keep one button held and tap the other to repeat the action.** Hold B3 and tap B2 to step through
  the subdivisions one by one; hold B1 and tap B2 to punch the bypass in and out.
- Recording still needs the pair held for half a second each time, so it can't be started by a stray
  tap.

## Delay subdivision

**Hold B3 and tap B2** to step the delay to its next subdivision of the beat. It wraps round,
neither button changes its variant, and the choice is saved. (Holding B2 first and tapping B3 does
nothing; holding both for two seconds opens the Settings menu.)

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

- For about a second after a change, the bottom-right ring shows the eight positions as faint
  ticks with the current one in white, longest on the left.
- The delay **crossfades** to the new time, so the rhythm switches without a pitch swoop. Tempo
  changes still glide like tape.
- The beat comes from J3, MIDI clock, or the free time (375 ms unless set). The chorus, tremolo, phaser and
  flanger rates are not affected.

## Settings and presets

**Hold B2 + B3 for two seconds** to open the Settings menu. **B1** steps through its four pages; **B2**
or **B3** leaves.

| Page | P1 | P2 | P3 | P4 | P5 | P6 |
|---|---|---|---|---|---|---|
| 1 Setup | LED brightness | Tuner mode | Preset slot | Preset save / load | Mono input | Kill dry |
| 2 Delay | Delay > reverb | Delay tone | Delay stereo | Free time | Clock in | |
| 3 More | Hiss | Reverb type | Reverb pre-delay | Reverb tone | Record | Bypass tails |
| 4 CV depth | J4 > Time | J4 > Mix | J5 > Drive | J5 > Tone | J6 > Space | J6 > Feedback |

Defaults leave Athanor sounding exactly as before:

| Setting | Range | Default |
|---|---|---|
| Mono input | Off / On: J1 feeds both channels | Off |
| Kill dry | Off / On: the untouched input is removed, for a send / return. Effects still come out: row 1's shifted signal, and anything tape / vinyl, drive, chorus or phaser is doing (these reshape the whole signal, so while one is engaged all of it counts as effect). Reverb and delay tails stay. | Off |
| Delay > reverb | clean delay ... delay into reverb | fully up |
| Delay tone | dark (down to ~600 Hz, each repeat murkier) ... bright (thin, low end cut) | noon |
| Delay stereo | Independent / Cross-feed / Ping-pong | Cross-feed |
| Free time | delay time with no clock, 50 ms ... 2.5 s | 375 ms (noon) |
| Clock in | J3 pulses per beat: Auto (1 or 24) / 1 / 2 / 4 / 24 | Auto |
| Hiss | tape and vinyl hiss, off ... double (crackle stays) | noon |
| Reverb type | Plate / Shimmer (octave layer) / Room | Plate |
| Reverb pre-delay | 0 ... 100 ms | 12 ms |
| Reverb tone | dark (down to ~900 Hz) ... bright (top lifted, low end cut) | noon |
| Record | Post FX (what you hear) / Pre FX (the input, for re-amping) | Post FX |
| Bypass tails | Ring out / Cut (bypass all crossfades straight to the dry input) | Ring out |

- While the menu is open the effects carry on exactly as they were. Afterwards, any knob you turned
  in the menu keeps its effect where it was until you turn the knob back to that position (a dim pip
  shows where the knob is), the same pickup as after setting a CV depth.
- **What a preset holds:** the three variants, the delay subdivision and everything in the Settings
  menu. The knob positions are **not** saved: a knob always means what it points at, so throwing one
  to the top always turns its row off.
- **Power-on state:** Athanor keeps its current state in **preset slot 2**, writing it 1.5 s after the
  last change (after the take, if you are recording), and loads it at power-on. Slot 1 is where the
  Blas firmware keeps its state, so the two don't disturb each other. If slot 2 holds another
  firmware's preset, Athanor leaves it alone and stops autosaving until you save an Athanor preset
  there from the menu.
- The other slots are ordinary presets. The preset area is shared by all Alchemy firmwares; a slot
  saved by one is ignored by the others.
- Plug in USB and the web programmer shows the same settings by name and can save, load, rename and
  back up presets.
- Settings saved by v0.6 and earlier are not carried over: the first power-on starts from the
  defaults.

## Bypass all

Press **B1 and B2 together** to bypass all three rows at once; press them again to bring everything
back. It acts the moment the second button goes down, and neither button changes its variant.

- A **gate on J7** does the same for as long as it is high (above 1.5 V), so a sequencer can punch
  the effects in and out.
- While bypassed, the three buttons go dim white and each amount ring shows neutral, with a dim pip
  where the knob really is.
- It behaves exactly like throwing all three amount knobs into the deadband: reverb and delay tails
  ring out, and the tape reel spins back to normal speed. Set **Bypass tails** to Cut (Settings page
  3) to go straight to the dry input instead. Your knob positions, CV and MIDI are all
  still there when you come back.

## USB MIDI

Athanor is a USB MIDI device on the same cable the web programmer uses (they work side by side). It
listens on **all channels**.

**Clock.** MIDI clock sets the delay time and the clocked LFO rates, exactly as a clock on J3 does,
one beat per quarter note. **J3 wins** whenever it has a clock; MIDI takes over when J3 is silent.
MIDI Start re-aligns the beat. When the transport stops, the last tempo is held, so the delay time
doesn't lurch.

**Control changes.**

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
| 31 | Delay subdivision | the range split into eight: 0 to 15 is 1/2, 16 to 31 dotted 1/4, 32 to 47 1/4, 48 to 63 dotted 1/8, 64 to 79 1/4 triplet, 80 to 95 1/8, 96 to 111 1/8 triplet, 112 to 127 1/16 |
| 32 | Tuner | 64 and up on, below 64 off |

- A knob set by CC **holds that value until you turn the physical knob to it** (a dim pip shows where
  the knob is), the same pickup used after setting a CV depth. Nothing jumps when you grab a knob.
- CV still adds on top of a value set by CC.
- Variants and the delay subdivision chosen by CC aren't written to memory, so automation doesn't wear the flash; the variant
  you last picked on the panel (or loaded from a preset) is what comes back at power-on.

## Recording to SD

Hold **B1 and B3 together for half a second** to start recording; do it again to stop. Neither
button changes its variant when you do this.

- Records the **final stereo output** (after the limiter) as **24-bit / 48 kHz WAV**, or the input
  if **Record** is set to Pre FX (Settings page 3), at the card's root: `REC0001.WAV`, `REC0002.WAV`, and so on. The card must be **FAT32**.
- The WAV header is rewritten every 4 seconds, so if the power goes mid-take you keep everything up to
  the last few seconds.
- Download takes over USB from the web programmer's file view (the card can stay in the module), or
  read the card on a computer. The take being recorded is locked against changes while it's open.

The buttons tell you briefly what happened, all three at once:

| Buttons | Meaning |
|---|---|
| **two short red flashes** | recording started |
| a short red blip every 3 s | still recording |
| **one short white flash** | stopped, take saved |
| **one long red flash** | couldn't start (no card, not FAT32, card full), or the card failed mid-take (the take is closed and kept) |
| one amber flash | the card fell behind and a moment was lost; recording carries on |

The recorder buffers about 7 seconds in SDRAM, so ordinary cards keep up easily; amber flashes mean
a slow or worn card. Takes stop automatically at the FAT32 4 GB limit (about 4 hours).

## Live values and log (web programmer)

With the module connected over USB, the web programmer's **Device console** shows a log and live
values from Athanor:

| Value | Meaning |
|---|---|
| CPU load | average audio load, % |
| Audio overruns | blocks that ran out of time since boot (should stay at 0) |
| Clock tempo | locked tempo in BPM from J3 or MIDI (0 = no clock) |
| J3 pulses per beat | 1 or 24 as detected (0 = no J3 clock) |
| Tape speed | the reel's current speed (1 = normal) |
| Recording / Take number / Recording dropouts | SD recorder state |

The log records each take as it starts and is saved, and says why a recording failed.

## Safe mode (crash report)

If the firmware ever crashes, it records where and resets itself. The bootloader then runs again,
and the firmware starts in **safe mode** instead of normal operation. You'll see:

- **The buttons** blinking red.
- **The rings** showing a crash report:

| Ring | Shows |
|---|---|
| P1 (top left) | Boot stage, 1 to 13 red LEDs |
| P3 (middle left) | Boot stage beyond 13, in orange (the audio callback is 14 to 19) |
| P2 (top right) | Fault type: white = hard, blue = bus, yellow = usage, magenta = memory |
| P4 / P6 (right) | Where in the code it crashed, as bits (white = 1) |
| P5 (bottom left) | Bus-fault flags, as bits (green = 1) |

Take a photo of the panel; that's enough to find the exact line. Safe mode keeps the USB link up,
so the web programmer can reflash straight away. The next power-on boots normally again.

Stages: 1 static init, 2 main, 3 hardware init, 4 load saved variants, 5 speed engine, 6 tape/vinyl,
7 drive, 8 reverb/delay, 9 chorus/trem, 10 phaser/flanger, 11 control setup, 12 audio started,
13 first control frame, 14 to 19 inside the audio callback (entry, speed row, age, drive, modulation,
space).

## Download

Prebuilt firmware is attached to every [GitHub release](../../releases/latest) as
`athanor-vX.Y.Z.bin`, along with the matching `.elf` for decoding crash reports. Every push also
builds a test binary, available under the **Actions** tab as a workflow artifact.

## Build

You need `git`, `make`, `arm-none-eabi-gcc` (13.x) and `dfu-util` (`brew install make dfu-util` and
`brew install --cask gcc-arm-embedded`).

```sh
git clone --recurse-submodules <this repo> athanor && cd athanor
make libdaisy     # once (or ./setup.sh)
make              # -> build/athanor.bin
make test         # host-side DSP tests, no hardware needed
```

The Alchemy SDK (v0.13.0) and libDaisy are git submodules pinned to the commits this firmware is
tested against. The build stamps `version.txt` and the git hash into the HostLink identity, so the
web programmer shows exactly what's running.

## Releases and versioning

Releases are automated with [release-please](https://github.com/googleapis/release-please).
Write commit messages in [Conventional Commits](https://www.conventionalcommits.org) style:

- `fix: …` gives a patch release.
- `feat: …` gives a minor release.
- `feat!: …` or a `BREAKING CHANGE:` footer gives a major release.

release-please keeps a release PR open that bumps `version.txt` and `CHANGELOG.md`. Merging it tags
the release, and the **Release** workflow builds the firmware at that tag and attaches the `.bin`,
the `.elf` and `SHA256SUMS.txt`.

Repository setting needed once: **Settings → Actions → General → Workflow permissions → "Allow GitHub
Actions to create and approve pull requests"**, so release-please can open its PR.

## Flash

Put the module in update mode: hold **B3** through the roughly 2 s boot window, until the rings breathe. Then run:

```sh
dfu-util -a 0 -s 0x90040000:leave -D athanor.bin -d ,0483:df11
# or, from source:
make program-dfu
```

You can also use the Hermetic Modular Web Programmer. The firmware speaks HostLink, so `make program-live`
works for later updates without the button dance.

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

`tests/host_test.cpp` is a desktop sanity test for all the DSP (`make test`). The probes in
`tests/` measure specific things:

- `pitch_probe`: speed tracking and reel overshoot.
- `shift_probe`: the Interval shifter: each step in tune, the delay against the input, and how
  cleanly a held chord comes through (runs in `make test`).
- `tuner_probe`: the tuner: right ring / right note, and reading accuracy for oscillators, single
  strings and strums (runs in `make test`).
- `drive_probe`: every drive level, flavour and amount comes out as loud as the input, still
  distorted, with no jump when slammed on (runs in `make test`).
- `div_probe`: a delay subdivision change crossfades without a click or pitch swoop (runs in
  `make test`).
- `clock_probe`: J3 clock: 1 / 24 PPQN detection, steadiness under polling jitter, tempo changes (runs
  in `make test`).
- `midi_clock_probe`: MIDI clock lock, jitter rejection, tempo changes, Start alignment and the CC
  mapping (runs in `make test`).
- `rec_probe`: the SD recorder on the real FatFS and the SDK's RAM disk: sample-exact takes, power-cut
  header sync, dropouts, card failure and recovery, and no unaligned DMA (runs in `make test`).
- `wow_probe`: wow/flutter depth in cents.
- `rev_probe`: reverb click detection.
- `rev_balance_probe`: reverb left/right balance.
- `plate_ir`: plate impulse response.

## Credits

Full details, with file-level attribution, are in [CREDITS.md](CREDITS.md).

- **Capicola, by Heavylight Industries**
  ([github.com/heavylight-industries/capicola](https://github.com/heavylight-industries/capicola)).
  The tape-speed row is Capicola's keyframe time-stretch / pitch engine, from the author's peer-reviewed
  DAFx26 paper, *[Keyframe Time Stretching via Extrema Sampling](https://github.com/heavylight-industries/dafx26-paper)*.
  This includes the sparse keyframe analyzer, granular reader, TKEO transient detector, ZDF filters
  and tabulated waveshapers. The sound of the Speed row, including the pitch behaviour it's modelled
  on, is the author's work; Athanor just puts it behind a deadbanded knob with reel inertia. If you
  like it, go and get the full Capicola firmware.
- **Hermetic Modular's Spagyros**: the idea and panel layout Athanor builds on (three effect rows in
  series, depth + parameter per row, a button per row to change effect, per-row depth CV). Concept
  only; no Spagyros code is used.
- **Hermetic Modular**: the Alchemy Lab hardware, the Alchemy SDK and the alchemy-template project
  this firmware started from.
- **Electrosmith**: libDaisy.
- **Jon Dattorro**: the plate reverb topology (*Effect Design, Part 1*, JAES 1997).
- **Parker, Zavalishin & Le Bivic**: first-order antiderivative anti-aliasing (ADAA) used by the
  analog drive shapers (*Reducing the Aliasing of Nonlinear Waveshaping Using Continuous-Time
  Convolution*, DAFx-16).

## License

**GNU AGPL v3.0** (see [LICENSE](LICENSE)). Athanor includes Capicola's engine, which is AGPL-3.0,
so the whole firmware is too. If you distribute this firmware, or hardware running it, you must
offer the corresponding source. The Alchemy SDK and libDaisy are MIT-licensed submodules under their
own terms.
