/**
 * @file athanor.cpp
 * @brief Athanor — a performance end-of-chain effect for the Hermetic Modular
 *        Alchemy Lab.
 *
 * Three rows, flowing top -> bottom. In every row the LEFT knob is a bipolar
 * "amount" with a wide neutral deadband from 10 to 2 o'clock (snap it back to
 * the top and that row is bypassed). The RIGHT knob is a modifier. Each row's
 * button steps through that row's variants (remembered across power cycles):
 *
 *   B1  Row 1   1 Speed: tape slow-down / speed-up (pitch)  mod = mix
 *               2 Age:   tape / vinyl                      mod = wow+flutter / hiss+clicks
 *               3 Interval: time-locked pitch shifter, snapped to musical steps
 *                        harmonic ladder (only the root and its fifth):
 *                        CCW -4th / -oct / -oct-4th / -2 oct,
 *                        CW  +5th / +oct / +oct+5th / +2 oct    mod = mix
 *   B2  Row 2   1 Saturation  analog / digital             mod = tone
 *               2 Distortion  analog / digital
 *               3 Fuzz        analog / digital
 *   B3  Row 3   1 Reverb / delay + reverb                  mod = feedback
 *               2 Chorus / tremolo                         mod = rate
 *               3 Phaser / flanger                         mod = rate
 *
 * J3: clock in, one pulse per beat or 24 ppqn (detected). Delay time follows
 * the clock; LFO rates snap to divisions.
 * J4 / J5 / J6: CV into the Time / Drive / Space rows. Each jack can move
 * both knobs of its row, each with its own depth (attenuverter): hold the
 * row's button and turn the knob you want the CV to move.
 *
 * Hold B1 + B3 together for half a second to start / stop recording the
 * output to the SD card (REC0001.WAV, ... 24-bit stereo).
 *
 * Press B2 + B3 together to step the delay's subdivision (1/2 ... 1/16 of
 * the clock's beat).
 *
 * Press B1 + B2 together to bypass all three rows (again to bring them
 * back); a gate on J7 does the same while it is high.
 *
 * Hold B2 on its own for two seconds for the tuner: the six rings become six
 * guitar strings, six octaves of C, or a chromatic tuner (B1 steps through
 * them, B2 mutes, B3 leaves).
 *
 * USB MIDI (same cable as the web programmer): MIDI clock drives the delay
 * time and LFO rates when nothing is patched to J3; CCs 20..30 play the six
 * knobs, the variants, record and bypass. See README.
 *
 * Row 1 uses Capicola's keyframe time-stretch engine
 * (c) heavylight-industries — https://github.com/heavylight-industries/capicola
 * so this firmware is distributed under the GNU AGPL v3.0 (see LICENSE).
 */

#include <cmath>
#include <cstring>
#include <type_traits>

#include "daisy_seed.h"
#include "sys/dma.h"
#include "util/CpuLoadMeter.h"
#include "alchemy/hw/alchemy_lab.h"
#include "alchemy/version.h"
#include "alchemy/host_link/diagnostics.h"
#include "alchemy/host_link/host.h"
#include "alchemy/storage/fs_extension.h"
#include "alchemy/storage/sd_card.h"
#include "alchemy/control/tick_timebase.h"
#include "alchemy/midi/types.h"
#include "alchemy/midi/usb_transport.h"
#include "alchemy/surface/button_bank.h"
#include "alchemy/surface/control_loop.h"
#include "alchemy/surface/page.h"
#include "alchemy/surface/presets.h"
#include "alchemy/surface/settings.h"
#include "alchemy/surface/virtual_button.h"
#include "alchemy/surface/virtual_knob.h"

#include "age.h"
#include "clock_in.h"
#include "crashlog.h"
#include "drive.h"
#include "fx.h"
#include "midi_clock.h"
#include "modfx.h"
#include "recorder.h"
#include "shifter.h"
#include "tuner.h"
#include "stretch_engine.h"

using namespace alchemy;

static_assert(std::is_same_v<AlchemyLab, AlchemyLabV2>,
              "Athanor requires Alchemy Lab V2 (build with BOARD=v2)");
using athanor::Clamp;
using athanor::LfoRate;

#ifndef ATHANOR_VERSION
#define ATHANOR_VERSION "0.3.0"
#endif
#ifndef ATHANOR_GIT_HASH
#define ATHANOR_GIT_HASH "dev"
#endif

/* ═════════════════════════════════════════════════════════════════════════
 *  Deadband geometry
 * ═════════════════════════════════════════════════════════════════════════
 * The LED arc (and the pot sweep) runs 7:30 -> 4:30, i.e. 9 clock-hours over
 * norm 0..1. The neutral zone spans 10 o'clock -> 2 o'clock. */
static constexpr float kArcStartHour = 7.5f;
static constexpr float kArcSpanHours = 9.0f;
static constexpr float kDeadLoHour   = 10.0f;
static constexpr float kDeadHiHour   = 14.0f;
static constexpr float kDeadLo = (kDeadLoHour - kArcStartHour) / kArcSpanHours;   // ~0.278
static constexpr float kDeadHi = (kDeadHiHour - kArcStartHour) / kArcSpanHours;   // ~0.722

/** Split an amount knob into side (-1 / 0 / +1) and depth 0..1 within it. */
static inline void SplitAmount(float n, int& side, float& amt)
{
    if (n < kDeadLo)      { side = -1; amt = (kDeadLo - n) / kDeadLo; }
    else if (n > kDeadHi) { side = +1; amt = (n - kDeadHi) / (1.0f - kDeadHi); }
    else                  { side = 0;  amt = 0.0f; }
    amt = Clamp(amt, 0.0f, 1.0f);
}

/* ═════════════════════════════════════════════════════════════════════════
 *  Variants and colours
 * ═════════════════════════════════════════════════════════════════════════ */
using Rgb = LedPanel::Rgb;

struct VariantLook
{
    Rgb left, right;   // amount ring: CCW / CW flavour
    Rgb mod;           // modifier ring
    Rgb button;        // row button
};

static constexpr uint8_t kNumVariants[3] = {3, 3, 3};

static constexpr VariantLook kLooks[3][3] = {
    {   /* Row 1 */
        {{0x00, 0x50, 0xFF}, {0x00, 0xFF, 0x90}, {0x40, 0xA0, 0xFF}, {0x00, 0x90, 0xFF}},  // time
        {{0xFF, 0x60, 0x10}, {0x20, 0xC0, 0xC0}, {0xFF, 0xB0, 0x60}, {0xFF, 0x70, 0x20}},  // tape/vinyl
        {{0xFF, 0x20, 0xC0}, {0xFF, 0xD0, 0x00}, {0xD0, 0x90, 0xFF}, {0xC0, 0x20, 0xFF}},  // interval
    },
    {   /* Row 2: analog warm / digital cool; level shown on button + tone ring */
        {{0xFF, 0x60, 0x00}, {0x00, 0xA0, 0xFF}, {0x40, 0xFF, 0x40}, {0x40, 0xFF, 0x40}},  // sat
        {{0xFF, 0x60, 0x00}, {0x00, 0xA0, 0xFF}, {0xFF, 0xA0, 0x00}, {0xFF, 0xA0, 0x00}},  // dist
        {{0xFF, 0x60, 0x00}, {0x00, 0xA0, 0xFF}, {0xFF, 0x10, 0x10}, {0xFF, 0x10, 0x10}},  // fuzz
    },
    {   /* Row 3 */
        {{0x90, 0x30, 0xFF}, {0xFF, 0xC0, 0x10}, {0xC0, 0x80, 0xFF}, {0x90, 0x30, 0xFF}},  // verb/delay
        {{0x00, 0xC0, 0xFF}, {0xFF, 0x30, 0x80}, {0x80, 0xD0, 0xFF}, {0x00, 0xC0, 0xFF}},  // chorus/trem
        {{0x40, 0xFF, 0x60}, {0xFF, 0xF0, 0x40}, {0xC0, 0xFF, 0x80}, {0x80, 0xFF, 0x40}},  // phaser/flanger
    },
};

static constexpr Rgb kNeutral {0x30, 0x30, 0x30};
static constexpr Rgb kWhite   {0xFF, 0xFF, 0xFF};

static volatile uint8_t variant[3] = {0, 0, 0};

/* Delay subdivision: the delay time as a multiple of the beat. Hold B3 and
 * tap B2 (or MIDI CC 31) to step through them, longest to shortest. */
struct DelayDiv { float beats; const char* name; };
static constexpr DelayDiv kDelayDivs[] = {
    {2.0f,        "1/2"},
    {1.5f,        "dotted 1/4"},
    {1.0f,        "1/4"},
    {0.75f,       "dotted 1/8"},
    {2.0f / 3.0f, "1/4 triplet"},
    {0.5f,        "1/8"},
    {1.0f / 3.0f, "1/8 triplet"},
    {0.25f,       "1/16"},
};
static constexpr uint8_t kNumDelayDivs   = sizeof(kDelayDivs) / sizeof(kDelayDivs[0]);
static constexpr uint8_t kDefaultDelayDiv = 2;      // one beat
static volatile uint8_t  delayDiv        = kDefaultDelayDiv;
/* MIDI can change the live variants and subdivision; only what was chosen
 * on the panel (or loaded from a preset) is saved and comes back at
 * power-on: that copy lives in the ButtonBank below. */
static volatile bool     delayDivShow    = false;   // ring shows the choice briefly...
static volatile uint32_t delayDivShownMs = 0;       // ...from this moment (a real timestamp, never a flag)
static constexpr int32_t kDelayDivShowMs = 1200;

/* ═════════════════════════════════════════════════════════════════════════
 *  Rings
 * ═════════════════════════════════════════════════════════════════════════ */
struct AmountStyle { Rgb left, right; int row; };
struct ModStyle    { Rgb color; bool bipolar; bool clock_pip; int row; };

/* ── CV modulation ──────────────────────────────────────────────────────
 * J4 / J5 / J6 each feed one row, and can move BOTH of that row's knobs,
 * each with its own depth (a per-knob attenuverter: noon = off, CW = +,
 * CCW = inverted). Hold the row's button and turn the knob you want to
 * modulate; its ring shows the depth while you hold. +-5 V at full depth
 * moves the virtual knob +-half its travel, so a bipolar LFO on an amount
 * knob can sweep from one effect, through the bypass deadband, into the
 * other. Depths are indexed by pot: 0 1 / 2 3 / 4 5 = left/right per row. */
static constexpr uint8_t kCvJack[3] = {1u, 2u, 3u};        // cv_jacks[] index: J4, J5, J6
static constexpr uint8_t kAmtPot[3] = {0u, 2u, 4u};        // left-hand knob per row
static constexpr uint8_t kModPot[3] = {1u, 3u, 5u};        // right-hand knob per row
static volatile float cvDepth[6]  = {0, 0, 0, 0, 0, 0};    // -1..+1, per pot
static volatile float cvOffset[6] = {0, 0, 0, 0, 0, 0};    // depth * volts / 10 (norm units)
static float          cvLp[3]     = {0.0f, 0.0f, 0.0f};
static volatile float amtValue[3] = {0.5f, 0.5f, 0.5f};    // effective amount (held while editing)
static volatile float modValue[3] = {1.0f, 0.5f, 0.5f};    // effective modifier
static volatile int8_t editing[3] = {-1, -1, -1};          // pot whose depth is being set, -1 none
static volatile bool  catching[6] = {false, false, false, false, false, false}; // waiting for pickup
static float          heldVal[6]  = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};       // value held meanwhile

/* Bypass-all: B1 + B2 (or MIDI CC 30) latches it, a gate on J7 holds it.
 * Every amount knob is treated as if it sat in the deadband, so it behaves
 * exactly like throwing all three knobs to the top: tails ring out, the
 * reel spins back to normal speed. */
static bool          bypassLatch = false;
static bool          bypassGate  = false;
static volatile bool bypassAll   = false;

struct Gesture
{
    bool   down     = false;
    int8_t target   = -1;     // pot being edited this hold (-1 = none yet)
    bool   consumed = false;  // used by a chord: no variant step on release
    bool   menuPress = false; // began in (or closed) the Settings menu: inert
    float  refAmt   = 0.0f;   // knob positions at press
    float  refMod   = 0.0f;
    uint32_t downMs = 0;      // when it went down
};
static Gesture gesture[3];

static inline float CvNorm(float knob, uint8_t pot)
{
    return Clamp(knob + cvOffset[pot], 0.0f, 1.0f);
}

/** An amount knob as played: knob (or MIDI) + CV, or neutral while bypassed. */
/* ── Tuner ──────────────────────────────────────────────────────────────
 * Hold B2 alone for two seconds (without turning a knob). While it is on,
 * the effects are bypassed and the rings show the tuner:
 *   C octaves  one ring per octave: C1 C2 C3 down the left, C4 C5 C6 down the right
 *   Chromatic  top-left = which note, top-right = flat / sharp, middle-left = octave
 *   Guitar     one ring per string: E A D down the left, G B E down the right
 * B1 steps through the three, B2 mutes / unmutes the output, B3 (or holding
 * B2 again) leaves. */
static athanor::Tuner tuner;
static volatile bool  tunerOn      = false;
static volatile bool  tunerMute    = false;
static uint8_t        tunerMode    = 0;        // saved
static constexpr uint32_t kTunerHoldMs = 2000;
static constexpr uint8_t  kBandOfPot[6] = {0, 3, 1, 4, 2, 5};   // left column low, right column high
static constexpr Rgb      kTunerLook[athanor::Tuner::kNumModes] = {
    {0x00, 0xC0, 0xFF},   // C octaves: cyan
    {0xE0, 0x30, 0xFF},   // chromatic: magenta
    {0xFF, 0x90, 0x00},   // guitar: amber
};

static inline float AmtNorm(int row)
{
    return (bypassAll || tunerOn) ? 0.5f : CvNorm(amtValue[row], (uint8_t)(row * 2));
}

static AmountStyle amountStyle[3];
static ModStyle    modStyle[3];

static volatile float    clockPeriodSec = 0.0f;   // 0 = no clock
static volatile uint32_t clockEdgeMs    = 0;
static volatile uint32_t clockEdges     = 0;

static void ApplyLooks()
{
    for (int r = 0; r < 3; r++)
    {
        const VariantLook& l = kLooks[r][variant[r]];
        amountStyle[r].left  = l.left;
        amountStyle[r].right = l.right;
        amountStyle[r].row   = r;
        modStyle[r].color    = l.mod;
        modStyle[r].row      = r;
    }
}

/** While a row button is held and a knob is being assigned: that knob's CV
 *  depth, bipolar from noon (white = positive, cyan = inverted). */
static void DrawDepth(LedPanel& p, uint8_t pot, const ArcGeometry& g, float d)
{
    const uint8_t last = (g.arc_leds > 1) ? (uint8_t)(g.arc_leds - 1) : 1u;
    const float   half = 0.5f / (float)last;
    const float   dn   = 0.5f + 0.5f * d;
    const Rgb     dc   = (d >= 0.0f) ? kWhite : Rgb{0x00, 0xC0, 0xFF};
    for (uint8_t i = 0; i < g.arc_leds; i++)
    {
        const float ln = (float)i / (float)last;
        const bool lit = (dn >= 0.5f) ? (ln >= 0.5f - half && ln <= dn + half)
                                      : (ln <= 0.5f + half && ln >= dn - half);
        p.SetRingByHour(pot, g.start_hour + (float)i * g.step_hours,
                        p.ScaleGlobal(lit ? dc : Rgb{0x06, 0x06, 0x06}));
    }
}

/** Dim pip where the knob physically sits, when CV / pickup moves the value away. */
static void DrawPhysPip(LedPanel& p, uint8_t pot, const ArcGeometry& g, float phys, float shown)
{
    if (std::fabs(shown - phys) <= 0.02f) return;
    const uint8_t last = (g.arc_leds > 1) ? (uint8_t)(g.arc_leds - 1) : 1u;
    p.SetRingByHour(pot, g.start_hour + (float)(int)(phys * (float)last + 0.5f) * g.step_hours,
                    p.ScaleGlobal(Rgb{0x50, 0x50, 0x50}));
}

/** Tuner needle on one ring: noon is in tune, the ring spans -50..+50 cents
 *  (about 8 cents per LED, blended between LEDs so smaller moves show). Green
 *  within 3 cents, when the whole ring also glows; amber within 12; red
 *  beyond, pinned at the end when off by more than 50. */
static void DrawCents(LedPanel& p, uint8_t pot, const ArcGeometry& g, bool active, float cents, float level)
{
    const int last = (g.arc_leds > 1) ? (int)g.arc_leds - 1 : 1;
    const int mid  = last / 2;
    const float ac = std::fabs(cents);
    const Rgb   col = (ac < 3.0f) ? Rgb{0x00, 0xFF, 0x30} : (ac < 12.0f ? Rgb{0xFF, 0xB0, 0x00} : Rgb{0xFF, 0x10, 0x00});
    const float pos = (float)mid + Clamp(cents / 50.0f, -1.0f, 1.0f) * (float)mid;
    const int   lo  = (int)std::floor(pos);
    const float fr  = pos - (float)lo;
    for (int i = 0; i <= last; i++)
    {
        Rgb c{0, 0, 0};
        if (active)
        {
            float w = (i == lo) ? 1.0f - fr : ((i == lo + 1) ? fr : 0.0f);
            if (ac < 3.0f) w = (i == mid) ? 1.0f : 0.12f;            // in tune: centre bright, ring glows
            c = LedPanel::Scale(col, w * level);
        }
        if (i == mid && c.r == 0 && c.g == 0 && c.b == 0) c = Rgb{0x10, 0x10, 0x10};   // noon marker
        p.SetRingByHour(pot, g.start_hour + (float)i * g.step_hours, p.ScaleGlobal(c));
    }
}

static void DrawBlank(LedPanel& p, uint8_t pot, const ArcGeometry& g)
{
    for (uint8_t i = 0; i < g.arc_leds; i++)
        p.SetRingByHour(pot, g.start_hour + (float)i * g.step_hours, Rgb{0, 0, 0});
}

static void DrawTuner(LedPanel& p, uint8_t pot, const ArcGeometry& g)
{
    using athanor::Tuner;
    const Tuner::Mode mode = tuner.GetMode();
    if (mode == Tuner::kGuitar)
    {
        const Tuner::Reading rd = tuner.Band(kBandOfPot[pot]);
        DrawCents(p, pot, g, rd.active, rd.cents, rd.level);
    }
    else if (mode == Tuner::kCOctaves)
    {
        /* Only the fundamental's ring reads; the octaves above it would only
         * be showing its overtones. */
        const int  band = kBandOfPot[pot];
        const bool mine = (tuner.Fundamental() == band);
        const Tuner::Reading rd = tuner.Band(band);
        DrawCents(p, pot, g, mine, rd.cents, rd.level);
    }
    else if (mode == Tuner::kChromatic)
    {
        const int last = (g.arc_leds > 1) ? (int)g.arc_leds - 1 : 1;
        if (pot == 0)
        {
            /* Twelve notes, C at the left to B: naturals faint white, sharps
             * faint blue, the note being played bright. */
            static constexpr bool kSharp[12] = {false, true, false, true, false, false, true, false, true, false, true, false};
            const int   note   = tuner.NoteClass();
            const bool  intune = std::fabs(tuner.NoteCents()) < 3.0f;
            for (int i = 0; i <= last; i++)
            {
                Rgb c{0, 0, 0};
                if (i < 12)
                {
                    c = kSharp[i] ? Rgb{0x00, 0x06, 0x1C} : Rgb{0x14, 0x14, 0x14};
                    if (i == note) c = intune ? Rgb{0x00, 0xFF, 0x30} : kWhite;
                }
                p.SetRingByHour(pot, g.start_hour + (float)i * g.step_hours, p.ScaleGlobal(c));
            }
        }
        else if (pot == 1)
            DrawCents(p, pot, g, tuner.HasNote(), tuner.NoteCents(), 1.0f);
        else if (pot == 2)
        {
            /* Octave: that many LEDs from the left (octave 4 holds middle C and A440). */
            const int oct = tuner.HasNote() ? tuner.Octave() : 0;
            for (int i = 0; i <= last; i++)
                p.SetRingByHour(pot, g.start_hour + (float)i * g.step_hours,
                                p.ScaleGlobal(i < oct ? Rgb{0x00, 0x60, 0x80} : Rgb{0, 0, 0}));
        }
        else
            DrawBlank(p, pot, g);
    }
    else
        DrawBlank(p, pot, g);
}

/** Amount ring: dim deadband, each side tinted, lit from the edge to the pointer. */
static void DrawAmountRing(LedPanel& p, uint8_t pot, const ArcGeometry& g,
                           float norm, uint32_t /*t_ms*/, void* ctx)
{
    const AmountStyle& s = *static_cast<const AmountStyle*>(ctx);
    if (tunerOn) { DrawTuner(p, pot, g); return; }
    if (editing[s.row] == (int8_t)pot) { DrawDepth(p, pot, g, cvDepth[pot]); return; }
    const uint8_t last  = (g.arc_leds > 1) ? (uint8_t)(g.arc_leds - 1) : 1u;
    const float   phys  = norm;
    norm = AmtNorm(s.row);   // the value actually playing
    const int  ptr     = (int)(norm * (float)last + 0.5f);
    const bool neutral = (norm >= kDeadLo && norm <= kDeadHi);

    for (uint8_t i = 0; i < g.arc_leds; i++)
    {
        const float hour = g.start_hour + (float)i * g.step_hours;
        const float ln   = (float)i / (float)last;
        Rgb c;
        if (ln >= kDeadLo - 1e-3f && ln <= kDeadHi + 1e-3f)
            c = (neutral && i == ptr) ? kWhite : LedPanel::Scale(kNeutral, 0.5f);
        else if (ln < kDeadLo)
            c = (norm < kDeadLo && ln >= norm - 0.5f / (float)last)
                    ? s.left : LedPanel::Scale(s.left, 0.08f);
        else
            c = (norm > kDeadHi && ln <= norm + 0.5f / (float)last)
                    ? s.right : LedPanel::Scale(s.right, 0.08f);
        p.SetRingByHour(pot, hour, p.ScaleGlobal(c));
    }
    DrawPhysPip(p, pot, g, phys, norm);
}

/** Modifier ring: level (or bipolar from noon) in the variant colour. */
static void DrawModRing(LedPanel& p, uint8_t pot, const ArcGeometry& g,
                        float norm, uint32_t t_ms, void* ctx)
{
    const ModStyle& s = *static_cast<const ModStyle*>(ctx);
    if (tunerOn) { DrawTuner(p, pot, g); return; }
    if (editing[s.row] == (int8_t)pot) { DrawDepth(p, pot, g, cvDepth[pot]); return; }
    const uint8_t last = (g.arc_leds > 1) ? (uint8_t)(g.arc_leds - 1) : 1u;
    const float   half = 0.5f / (float)last;

    /* Just after the delay subdivision changes, the bottom-right ring shows
     * which of the eight it is: one white LED, longest at the left. */
    if (s.row == 2 && delayDivShow && (int32_t)(t_ms - delayDivShownMs) < kDelayDivShowMs)
    {
        const int at = (int)((float)delayDiv * (float)last / (float)(kNumDelayDivs - 1) + 0.5f);
        for (uint8_t i = 0; i < g.arc_leds; i++)
        {
            /* Faint ticks mark the eight positions. */
            bool tick = false;
            for (uint8_t d = 0; d < kNumDelayDivs; d++)
                if ((int)((float)d * (float)last / (float)(kNumDelayDivs - 1) + 0.5f) == (int)i) tick = true;
            const Rgb c = ((int)i == at) ? kWhite : (tick ? LedPanel::Scale(s.color, 0.25f) : Rgb{0, 0, 0});
            p.SetRingByHour(pot, g.start_hour + (float)i * g.step_hours, p.ScaleGlobal(c));
        }
        return;
    }

    const float phys = norm;
    norm = CvNorm(modValue[s.row], pot);   // effective value (pickup hold + CV)
    for (uint8_t i = 0; i < g.arc_leds; i++)
    {
        const float hour = g.start_hour + (float)i * g.step_hours;
        const float ln   = (float)i / (float)last;
        bool lit;
        if (s.bipolar)
            lit = (norm >= 0.5f) ? (ln >= 0.5f - half && ln <= norm + half)
                                 : (ln <= 0.5f + half && ln >= norm - half);
        else
            lit = ln <= norm + half;
        p.SetRingByHour(pot, hour, p.ScaleGlobal(lit ? s.color : LedPanel::Scale(s.color, 0.08f)));
    }
    DrawPhysPip(p, pot, g, phys, norm);
    if (s.clock_pip && clockPeriodSec > 0.0f && (t_ms - clockEdgeMs) < 50u)
        p.SetRingByHour(pot, 12.0f, p.ScaleGlobal(kWhite));
}

/* ═════════════════════════════════════════════════════════════════════════
 *  Knobs (pot indices: 0 1 / 2 3 / 4 5 = left/right per row)
 * ═════════════════════════════════════════════════════════════════════════ */
static VirtualKnob timeAmt  = VirtualKnob(kPotTopLeft, "Time")
    .Ident("time.amount")
    .Help("Speed: CCW slows the tape to a stop, CW speeds it up to 2x (with reel inertia). Age: CCW tape, CW vinyl. Interval: CCW down a 4th / octave / octave+4th / 2 octaves, CW up a 5th / octave / octave+5th / 2 octaves (always the root's fifth or octave). 10-2 o'clock: off.")
    .Ring(Custom(DrawAmountRing, &amountStyle[0]));
static VirtualKnob timeMix  = VirtualKnob(kPotTopRight, "Mix")
    .Ident("time.mix")
    .Help("Speed: dry/wet. Tape: wow and flutter. Vinyl: hiss, crackle and clicks. Interval: dry/wet (noon = dry + shifted, a two-note chord).")
    .Ring(Custom(DrawModRing, &modStyle[0]));
static VirtualKnob driveAmt = VirtualKnob(kPotMiddleLeft, "Drive")
    .Ident("drive.amount")
    .Help("CCW: analog. CW: digital. B2 picks saturation / distortion / fuzz. 10-2 o'clock: off.")
    .Ring(Custom(DrawAmountRing, &amountStyle[1]));
static VirtualKnob driveTone = VirtualKnob(kPotMiddleRight, "Tone")
    .Ident("drive.tone")
    .Help("Tilt EQ on the drive: noon flat, CCW darker, CW brighter.")
    .Ring(Custom(DrawModRing, &modStyle[1]));
static VirtualKnob spaceAmt = VirtualKnob(kPotBottomLeft, "Space")
    .Ident("space.amount")
    .Help("Reverb/delay, chorus/tremolo or phaser/flanger (B3). 10-2 o'clock: off.")
    .Ring(Custom(DrawAmountRing, &amountStyle[2]));
static VirtualKnob spaceFb  = VirtualKnob(kPotBottomRight, "Feedback")
    .Ident("space.feedback")
    .Help("Reverb/delay: feedback. Chorus/trem/phaser/flanger: rate (clock-synced on J3).")
    .Ring(Custom(DrawModRing, &modStyle[2]));

static Page mainPage = Page(0).Name("Athanor").Knobs(timeAmt, timeMix,
                                                    driveAmt, driveTone,
                                                    spaceAmt, spaceFb);

/* ═════════════════════════════════════════════════════════════════════════
 *  Hardware, DSP
 * ═════════════════════════════════════════════════════════════════════════ */
static AlchemyLab     hw;
static ControlLoop    loop(hw);

/* ── Saved state: SDK presets ───────────────────────────────────────────
 * What is saved: the three variants and the delay subdivision (host-only
 * button state in a ButtonBank, which holds four at most), and the tuner
 * mode, the six CV depths and the LED brightness (Settings controls). The knobs themselves are NOT saved: they
 * always mean what they point at, so the deadband stays trustworthy.
 *
 * The state autosaves to preset slot 2 and is loaded from there at
 * power-on (slot 1 is where Blas keeps its own state). The other slots are
 * ordinary presets: save / load in the Settings menu (hold B2 + B3 for two
 * seconds) or from the web programmer. */
static constexpr uint8_t kStateSlot = 1;      /* "slot 2" on the panel */

/* The preset store carries a 20 KB staging buffer. It goes in AXI SRAM
 * (after the loaded image) so the fast DTCM keeps its room for the stack.
 * That section is not zeroed at startup, which is fine: every member of
 * Presets has an initialiser, so its constructor sets the whole object. */
static Presets __attribute__((section(".axi_bss"))) presets(hw.seed.qspi);
static Settings   settings(hw);
static ButtonBank bank;

static const char* const kRow1Names[3] = {"Speed", "Age", "Interval"};
static const char* const kRow2Names[3] = {"Saturation", "Distortion", "Fuzz"};
static const char* const kRow3Names[3] = {"Reverb / delay", "Chorus / tremolo", "Phaser / flanger"};
static const char* const kDelayNames[kNumDelayDivs] = {
    "1/2", "dotted 1/4", "1/4", "dotted 1/8", "1/4 triplet", "1/8", "1/8 triplet", "1/16"};
static const char* const kTunerNames[athanor::Tuner::kNumModes] = {"C octaves", "Chromatic", "Guitar"};

static void SetVariant(int r, uint8_t z)
{
    if (z < kNumVariants[r] && variant[r] != z) { variant[r] = z; ApplyLooks(); }
}
static void SetVariant1(uint8_t z) { SetVariant(0, z); }
static void SetVariant2(uint8_t z) { SetVariant(1, z); }
static void SetVariant3(uint8_t z) { SetVariant(2, z); }
static void SetDelayDiv(uint8_t z) { if (z < kNumDelayDivs) delayDiv = z; }
static void SetTunerMode(uint8_t z);

static VirtualButton bVariant[3] = {
    VirtualButton("time.variant",  "Row 1 effect").Selector(kRow1Names).Bind(SetVariant1),
    VirtualButton("drive.variant", "Row 2 drive").Selector(kRow2Names).Bind(SetVariant2),
    VirtualButton("space.variant", "Row 3 effect").Selector(kRow3Names).Bind(SetVariant3),
};
static VirtualButton bDelayDiv = VirtualButton("delay.div", "Delay subdivision")
    .Selector(kDelayNames).Default(kDefaultDelayDiv).Bind(SetDelayDiv);
static SelectorHandle tunerModeCtl;            /* Settings, Setup page, P2 */
/* Settings pages: 1 Setup, 2 Delay, 3 More, 4 CV depth. */
static SelectorHandle monoCtl;                 /* Setup P5: J1 to both channels      */
static SelectorHandle killDryCtl;              /* Setup P6: reverb / delay wet only  */
static KnobHandle     delayReverbCtl;          /* Delay P1: delay into reverb        */
static KnobHandle     delayToneCtl;            /* Delay P2: repeats dark..bright      */
static SelectorHandle delayStereoCtl;          /* Delay P3: independent / cross / ping-pong */
static KnobHandle     freeTimeCtl;             /* Delay P4: delay time with no clock  */
static SelectorHandle clockPpqnCtl;            /* Delay P5: J3 pulses per beat        */
static KnobHandle     hissCtl;                 /* More P1: tape + vinyl hiss */
static SelectorHandle reverbTypeCtl;           /* More P2 */
static KnobHandle     preDelayCtl;             /* More P3: reverb pre-delay 0..100 ms */
static KnobHandle     reverbToneCtl;           /* More P4 */
static SelectorHandle recordPointCtl;          /* More P5: post / pre FX              */
static SelectorHandle bypassTailsCtl;          /* More P6: ring out / cut             */
static constexpr uint8_t kCvDepthPage = 3;
static const char* const kOffOn[2]        = {"Off", "On"};
static const char* const kStereoNames[3]  = {"Independent", "Cross-feed", "Ping-pong"};
static const char* const kPpqnNames[5]    = {"Auto (1 / 24)", "1", "2", "4", "24"};
static constexpr int     kPpqnValues[5]   = {0, 1, 2, 4, 24};
static const char* const kRecordNames[2]  = {"Post FX", "Pre FX"};
static const char* const kTailNames[2]    = {"Ring out", "Cut"};
static const char* const kReverbTypeNames[3] = {"Plate", "Shimmer", "Room"};
static uint16_t       tunerModeOffset = 0;

/* CV depths: one Settings control per knob (page 2 of the menu, laid out
 * like the panel). The control stores a knob position, noon = no CV; the
 * hold-and-turn gesture writes the same value. */
static BipolarHandle depthCtl[6];
static uint16_t      depthOffset[6] = {};      /* where each sits in the Settings blob */
static const char* const kDepthIdent[6] = {"cv.time.amount", "cv.time.mix", "cv.drive.amount",
                                           "cv.drive.tone", "cv.space.amount", "cv.space.feedback"};
static const char* const kDepthName[6]  = {"J4 > Time", "J4 > Mix", "J5 > Drive",
                                           "J5 > Tone", "J6 > Space", "J6 > Feedback"};

static inline float DepthFromPos(float pos)
{
    float d = (pos - 0.5f) * 2.0f;                /* -1..+1, noon = 0 */
    if (std::fabs(d) < 0.06f) return 0.0f;        /* detent at noon   */
    d = (d > 0.0f) ? (d - 0.06f) / 0.94f : (d + 0.06f) / 0.94f;
    return Clamp(d, -1.0f, 1.0f);
}

static void DeclareState()
{
    settings.UseBrightness();                    /* page 1: P1            */
    settings.UsePresets(presets);                /*         P3 slot, P4 save / load */
    tunerModeCtl = settings.Page(0).Pot(kPotTopRight).Selector(kTunerNames)
        .Ident("tuner.mode").Name("Tuner mode");
    monoCtl = settings.Page(0).Pot(kPotBottomLeft).Selector(kOffOn).Default(0)
        .Ident("in.mono").Name("Mono input")
        .Help("On: J1 feeds both channels, for a mono source.");
    killDryCtl = settings.Page(0).Pot(kPotBottomRight).Selector(kOffOn).Default(0)
        .Ident("out.kill_dry").Name("Kill dry")
        .Help("On: the untouched input is removed; effects and tails still come out (for a send / return).");
    settings.Page(0).Name("Setup");

    delayReverbCtl = settings.Page(1).Pot(kPotTopLeft).Knob().Default(1.0f)
        .Color(kWhite).Ident("space.delay_reverb").Name("Delay > reverb")
        .Help("How much of the delay also goes into the reverb. Fully down is a clean delay.");
    delayToneCtl = settings.Page(1).Pot(kPotTopRight).Knob().Default(0.5f)
        .Color(kWhite).Ident("space.delay_tone").Name("Delay tone")
        .Help("The repeats: dark (each one murkier) to bright. Noon is the original.");
    delayStereoCtl = settings.Page(1).Pot(kPotMiddleLeft).Selector(kStereoNames).Default(1)
        .Ident("space.delay_stereo").Name("Delay stereo")
        .Help("Independent channels, a little cross-feed (original), or ping-pong.");
    freeTimeCtl = settings.Page(1).Pot(kPotMiddleRight).Knob().Default(0.5f)
        .Color(kWhite).Ident("space.free_time").Name("Free time")
        .Help("Delay time with no clock: 50 ms to 2.5 s. Noon is 375 ms.");
    clockPpqnCtl = settings.Page(1).Pot(kPotBottomLeft).Selector(kPpqnNames).Default(0)
        .Ident("clock.ppqn").Name("Clock in")
        .Help("J3 pulses per beat. Auto tells 1 from 24.");
    settings.Page(1).Name("Delay");

    hissCtl = settings.Page(2).Pot(kPotTopLeft).Knob().Default(0.5f)
        .Color(kWhite).Ident("age.hiss").Name("Hiss")
        .Help("Tape and vinyl hiss: off to double. Noon is the original. Crackle stays.");
    reverbTypeCtl = settings.Page(2).Pot(kPotTopRight).Selector(kReverbTypeNames).Default(0)
        .Ident("space.reverb_type").Name("Reverb type")
        .Help("Plate; Shimmer (plate with a soft octave above as it rings); Room (shorter, denser).");
    preDelayCtl = settings.Page(2).Pot(kPotMiddleLeft).Knob().Default(0.12f)
        .Color(kWhite).Ident("space.pre_delay").Name("Reverb pre-delay")
        .Help("0 to 100 ms before the reverb starts. Default 12 ms.");
    reverbToneCtl = settings.Page(2).Pot(kPotMiddleRight).Knob().Default(0.5f)
        .Color(kWhite).Ident("space.reverb_tone").Name("Reverb tone")
        .Help("Dark to bright. Noon is the original.");
    recordPointCtl = settings.Page(2).Pot(kPotBottomLeft).Selector(kRecordNames).Default(0)
        .Ident("rec.point").Name("Record")
        .Help("Post FX records what you hear; Pre FX records the input, for re-amping later.");
    bypassTailsCtl = settings.Page(2).Pot(kPotBottomRight).Selector(kTailNames).Default(0)
        .Ident("bypass.tails").Name("Bypass tails")
        .Help("Bypass all: let reverb and delay tails ring out, or cut straight to dry.");
    settings.Page(2).Name("More");

    settings.Page(kCvDepthPage).Name("CV depth");
    for (uint8_t p = 0; p < 6; p++)
        depthCtl[p] = settings.Page(kCvDepthPage).Pot(p).Bipolar()
            .Color(kWhite).AltColor(Rgb{0x00, 0xE0, 0xFF}).CenterColor(kWhite)
            .Ident(kDepthIdent[p]).Name(kDepthName[p]);
    uint16_t at = 0;
    for (uint8_t pg = 0; pg < settings.NumPages(); pg++)
        for (uint8_t p = 0; p < kNumPots; p++)
        {
            if (pg == kCvDepthPage && p < 6u) depthOffset[p] = at;
            if (pg == 0u && p == kPotTopRight) tunerModeOffset = at;
            at = static_cast<uint16_t>(at + Settings::PersistedBytesFor(settings.KindAt(pg, p)));
        }

    bank.Global(bVariant[0]).Global(bVariant[1]).Global(bVariant[2]).Global(bDelayDiv);

    presets.Manage(settings);
    presets.Manage(bank);
    presets.UseNames();
}

static hostlink::Host host(presets, "athanor", "Athanor", ATHANOR_VERSION, ATHANOR_GIT_HASH);
/* SD card: the recorder writes takes; HostLink's filesystem block lets the
 * web programmer list / download them over USB. */
static alchemy::SdCard               sdCard;
static hostlink::FsExtension         fsExt(sdCard);
static athanor::Recorder             recorder;

/* Live values and a log in the web programmer's Device console (same USB
 * connection; nothing waits on a client). */
static hostlink::Diagnostics     debug;
static hostlink::Gauge<float>    gCpu("cpu.load", "CPU load");
static hostlink::Gauge<uint32_t> gOverruns("cpu.overruns", "Audio overruns");
static hostlink::Gauge<float>    gBpm("clock.bpm", "Clock tempo");
static hostlink::Gauge<uint32_t> gPpqn("clock.ppqn", "J3 pulses per beat");
static hostlink::Gauge<float>    gSpeed("tape.speed", "Tape speed");
static hostlink::Gauge<bool>     gRec("rec.active", "Recording");
static hostlink::Gauge<uint32_t> gTake("rec.take", "Take number");
static hostlink::Gauge<uint32_t> gDrops("rec.dropouts", "Recording dropouts");
/* Where the time went in the last block that overran (% of a block). */
static hostlink::Gauge<float>    gOvRow1("cpu.overrun.row1", "Overrun: row 1");
static hostlink::Gauge<float>    gOvStretch("cpu.overrun.speed", "Overrun: row 1, Speed engine part");
static hostlink::Gauge<float>    gOvRow2("cpu.overrun.row2", "Overrun: rows 2 and 2b");
static hostlink::Gauge<float>    gOvRow3("cpu.overrun.row3", "Overrun: row 3 (space)");
static hostlink::Gauge<float>    gOvRest("cpu.overrun.rest", "Overrun: everything else");
static volatile uint32_t         overrunCount = 0;
static volatile float            reelShown    = 1.0f;

/* Recording feedback on the three button LEDs (see OnRender). */
enum class Flash : uint8_t { None, Started, Problem, Stopped, Dropout };
static volatile Flash    flashKind = Flash::None;
static volatile uint32_t flashMs   = 0;

static constexpr uint16_t kBlock = 128;    // 2.67 ms
/* Per-block steps below were tuned at 64-sample blocks; this keeps their timing. */
static constexpr float    kBlockScale = kBlock / 64.0f;

static athanor::StretchEngine stretch;
static athanor::Shifter       shifter;      // Interval: time-locked pitch shifter
static athanor::Shifter       shimmer;      // reverb shimmer: pitches the tail back into the plate
static athanor::Age           age;
static athanor::Drive         drive;
static athanor::Space         space;
static athanor::ChorusTrem    chorusTrem;
static athanor::PhaserFlanger phaserFlanger;
static athanor::Limiter       limiter;

/* Reverb in internal D2 SRAM (see athanor.lds); delays stay in SDRAM. */
static float __attribute__((section(".d2_bss"), aligned(4))) plateMem[athanor::Plate::kMemFloats];
static float DSY_SDRAM_BSS delayL[athanor::Space::kDelayFloats];
static float DSY_SDRAM_BSS delayR[athanor::Space::kDelayFloats];
static float DSY_SDRAM_BSS ageMem[2 * athanor::Age::kWowFloats];
static float DSY_SDRAM_BSS preDelayMem[athanor::Space::kPreDelayFloats];
static float DSY_SDRAM_BSS chorusMem[2 * athanor::ChorusTrem::kFloats];
static float DSY_SDRAM_BSS phaserMem[2 * athanor::PhaserFlanger::kFloats];
static float DSY_SDRAM_BSS shiftMem[athanor::Shifter::kMemFloats];
static float DSY_SDRAM_BSS shimMem[athanor::Shifter::kMemFloats];
/* The room reads 20+ places per sample: internal RAM, not SDRAM. */
static float __attribute__((section(".axi_bss"), aligned(4))) roomMem[athanor::Room::kMemFloats];
static float DSY_SDRAM_BSS tunerMem[athanor::Tuner::kMemFloats];

namespace crash = athanor::crash;

/* Row 1 smoothing / state (audio thread only). */
static athanor::Smooth engageSm, mixSm;
static bool            timeActive = false;
static float           reelPitch  = 1.0f;     // playback speed actually played
static float           reelVel    = 0.0f;     // its rate of change (per second)
static constexpr float kReelHz      = 1.6f;   // reel "spring": ~0.3 s to settle
static constexpr float kReelDamping = 0.5f;   // < 1: overshoots ~16%, tape-like
static constexpr float kMinPitch    = 0.02f;  // never quite 0 (fades still finish)
static constexpr float kMaxPitch    = 4.6f;   // room for +2 oct (4x) plus overshoot
static constexpr float kStepHz      = 7.0f;   // Interval: a quick reel, ~70 ms per step,
static constexpr float kStepDamping = 0.75f;  //   with a hint of tape swoop
static float           reelHz       = kReelHz;
static float           reelDamping  = kReelDamping;
static int             intervalStep = -1;     // current Interval step 0..3 (-1 = none)

/* Row 3 state (audio thread only). */
static float    spaceFbHeld   = 0.5f;   // reverb/delay feedback while another variant plays
static uint32_t spaceQuiet    = 0;      // blocks of silent tail
static bool     spaceAsleep   = false;
static uint32_t tailBlocks    = 0;       // blocks a tail has rung with nothing going in
static int      lastModSide[2] = {-1, -1};

/* CPU meter. B3: red = an audio block overran in the last 2 s,
 * amber = average load above 80%. The first 3 s after boot are ignored. */
static daisy::CpuLoadMeter cpu;
static volatile float      cpuAvg      = 0.0f;
static volatile uint32_t   overrunMs   = 0;
static uint32_t            tRow1 = 0, tStretchEnd = 0, tRow2 = 0, tRow3 = 0, tRest = 0;   // section marks, this block
static volatile float      ovRow1 = 0, ovStretch = 0, ovRow2 = 0, ovRow3 = 0, ovRest = 0;
static uint32_t            blockStart  = 0;
static float               ticksPerBlockInv = 0.0f;

/* ═════════════════════════════════════════════════════════════════════════
 *  Autosave: a moment after the last change the state is written to its
 *  preset slot (one sector erase, ~50 ms).
 * ═════════════════════════════════════════════════════════════════════════ */
static uint32_t stateHash = 0, savedHash = 0, stateSinceMs = 0;
static bool     autosaveOk = false;
static uint8_t  hashBuf[512];

static uint32_t LiveHash()
{
    const size_t len = presets.SerializeLive(hashBuf, sizeof(hashBuf));
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) { h ^= hashBuf[i]; h *= 16777619u; }
    return h ^ (uint32_t)len;
}

static void Autosave(uint32_t t_ms, bool busy)
{
    static uint32_t lastCheck = 0;
    if (!autosaveOk || (t_ms - lastCheck) < 250u) return;
    lastCheck = t_ms;
    const uint32_t h = LiveHash();
    if (h != stateHash) { stateHash = h; stateSinceMs = t_ms; return; }
    if (h == savedHash || busy || (t_ms - stateSinceMs) < 1500u) return;
    /* The preset area is shared with other Alchemy firmwares. If the slot
     * holds someone else's preset, leave it alone: saving an Athanor preset
     * there from the Settings menu takes it over. */
    const Presets::SlotInfo info = presets.InfoFor(kStateSlot);
    if (info.valid && !info.schema_match) return;
    if (presets.Save(kStateSlot)) savedHash = h;
    else                          autosaveOk = false;   /* don't hammer a failing flash */
}

static volatile bool healthy = false;   // survived the first 5 s

/* ═════════════════════════════════════════════════════════════════════════
 *  J3 clock + buttons (1 ms poll)
 * ═════════════════════════════════════════════════════════════════════════ */
static constexpr float    kClkHiV      = 1.5f;
static constexpr float    kClkLoV      = 0.6f;
static constexpr float    kFallbackSec = 0.375f;   // Free time at noon
/** Delay time with no clock (Settings, Delay P4): 50 ms .. 2.5 s, noon exactly 375 ms. */
static inline float FreeTimeSec(float k)
{
    k = Clamp(k, 0.0f, 1.0f);
    return (k < 0.5f) ? kFallbackSec * std::pow(0.05f / kFallbackSec, (0.5f - k) * 2.0f)
                      : kFallbackSec * std::pow(2.5f / kFallbackSec, (k - 0.5f) * 2.0f);
}
/* J3 has two watchers, merged into one stream of edges (see EdgeMerge):
 *  - the control loop, every millisecond: fast enough for 1 ms triggers, but
 *    blind while an SD-card or flash write holds it up;
 *  - the audio callback, every 1.3 ms: never held up, so it covers those
 *    gaps. It reads the ADC directly (the SDK's calibrated reading is only
 *    refreshed by the control loop) and stamps edges with the raw hardware
 *    tick, which the control loop converts to its own microsecond clock. */
static athanor::EdgeCapture j3Capture;
static athanor::EdgeMerge   j3Merge;
static bool                 j3LoopHigh = false;
static uint16_t*            j3Adc    = nullptr;
static volatile float       j3Trim   = 0.0f;    // calibrated minus nominal volts, learned

static inline float J3NominalVolts()
{
    /* Same convention as the SDK's CvInput: flipped ADC, design scale. */
    const float value = 1.0f - (float)(*j3Adc) * (1.0f / 65535.0f);
    return (value - 0.5f) * (kV2VddaDesign / kV2CvInGainDesign);
}

/* J3 is polled at 4 kHz on its own timer (lowest priority; audio preempts
 * it), so short clock pulses are caught whatever the audio block size. */
static daisy::TimerHandle j3Timer;
static void J3Poll(void*)
{
    if (j3Adc) j3Capture.Sample(J3NominalVolts() + j3Trim, daisy::System::GetTick());
}
/* J3: 1 or 24 pulses per beat (detected), measured across several pulses and
 * then tempo-locked, so polling jitter never reaches the delay time. */
static athanor::PulseClock j3Clock;
static athanor::TempoLock  j3Lock;
static athanor::TempoLock  midiLock;

/* ═════════════════════════════════════════════════════════════════════════
 *  USB MIDI (shares the USB connection with HostLink)
 * ═════════════════════════════════════════════════════════════════════════
 * Clock: 24 ppqn timing clock becomes the beat for the delay time and the
 * LFO divisions whenever J3 has no clock of its own.
 *
 * Control changes, any channel:
 *   CC 20..25  the six knobs, top-left to bottom-right (64 = noon, so an
 *              amount knob is bypassed around the middle of the CC range)
 *   CC 26..28  variant of row 1 / 2 / 3 (0-42 first, 43-85 second, 86-127 third)
 *   CC 29      record: 64+ start, below 64 stop
 *   CC 30      bypass all: 64+ bypassed, below 64 active
 *   CC 31      delay subdivision: the range split into eight, 1/2 ... 1/16
 *   CC 32      tuner: 64+ on, below 64 off
 * A knob set by CC holds that value until the physical knob is turned to it
 * (the same pickup as after a depth edit), so nothing jumps. */
static constexpr uint8_t kCcKnob0   = 20;
static constexpr uint8_t kCcVariant = 26;
static constexpr uint8_t kCcRecord  = 29;
static constexpr uint8_t kCcBypass  = 30;
static constexpr uint8_t kCcDelayDiv = 31;
static constexpr uint8_t kCcTuner    = 32;

static midi::DaisyUsbPort<> midiPort;
static TickTimebase         midiTime;
static athanor::MidiClock   midiClock;
static bool                 midiReady = false;
static uint32_t             midiNowMs = 0;

static void ApplyLooks();

static void SetTunerMode(uint8_t z)
{
    if (z >= athanor::Tuner::kNumModes) return;
    tunerMode = z;
    if (tunerOn) tuner.SetMode((athanor::Tuner::Mode)tunerMode);
}

static void SetTuner(bool on)
{
    if (on == tunerOn) return;
    if (on)
    {
        tuner.SetMode((athanor::Tuner::Mode)tunerMode);
        tunerMute = false;
    }
    tunerOn = on;
    debug.Info(on ? "Tuner on" : "Tuner off");
}

static bool OnMidiEvent(const midi::Event& e)
{
    using midi::EventType;
    switch (e.type)
    {
        case EventType::TimingClock: midiClock.Tick(e.time_us); break;
        case EventType::Start:       midiClock.Start(); break;
        case EventType::Continue:    midiClock.Continue(); break;
        case EventType::Stop:        midiClock.Stop(); break;
        case EventType::ControlChange:
        {
            const uint8_t cc = e.data1;
            const uint8_t v  = (uint8_t)(e.value > 127 ? 127 : e.value);
            if (cc >= kCcKnob0 && cc < kCcKnob0 + 6)
            {
                const uint8_t pot = (uint8_t)(cc - kCcKnob0);
                heldVal[pot]  = athanor::CcToKnob(v);
                catching[pot] = true;
            }
            else if (cc >= kCcVariant && cc < kCcVariant + 3)
            {
                const int r = cc - kCcVariant;
                uint8_t   n = (uint8_t)((v * 3u) / 128u);
                if (n >= kNumVariants[r]) n = (uint8_t)(kNumVariants[r] - 1u);
                if (n != variant[r]) { variant[r] = n; ApplyLooks(); }   // live only: not saved
            }
            else if (cc == kCcRecord)
            {
                if (v >= 64) { if (!recorder.Active()) recorder.Start(midiNowMs); }
                else if (recorder.Recording()) recorder.Stop();
            }
            else if (cc == kCcBypass)
                bypassLatch = (v >= 64);
            else if (cc == kCcTuner)
                SetTuner(v >= 64);
            else if (cc == kCcDelayDiv)
            {
                const uint8_t n = (uint8_t)((v * kNumDelayDivs) / 128u);
                if (n != delayDiv) { delayDiv = n; delayDivShownMs = midiNowMs; delayDivShow = true; }   // live only: not saved
            }
            break;
        }
        default: break;
    }
    return true;
}

static void OnPoll(uint32_t t_ms)
{
    if (!healthy && t_ms > 5000u) { healthy = true; crash::Mark(crash::kRunning); }

    const float* phys = loop.Phys();

    /* The control loop's microsecond clock (MIDI and J3 edges share it). */
    if (midiTime.Initialized()) midiTime.Update(daisy::System::GetTick());
    if (midiReady)
    {
        midiNowMs = t_ms;
        midiPort.Poll(midiTime.GetSample(), OnMidiEvent);
        midiClock.Poll(midiTime.NowUs());
    }

    /* Settings menu (hold B2 + B3 for two seconds): while it is open the
     * buttons and knobs belong to it. Every effect keeps the value it had,
     * and afterwards a knob that was turned in the menu stays held until it
     * is brought back (the same pickup as after a depth edit). */
    const bool   menu = settings.IsActive();
    static bool  wasMenu = false;
    if (menu && !wasMenu)
    {
        for (int b = 0; b < 3; b++)
        {
            const uint8_t pa = kAmtPot[b], pm = kModPot[b];
            if (!catching[pa]) heldVal[pa] = amtValue[b];
            if (!catching[pm]) heldVal[pm] = modValue[b];
            catching[pa] = catching[pm] = true;
            editing[b] = -1;
            gesture[b].target   = -1;
            gesture[b].consumed = true;
        }
    }
    const bool menuEdge = menu || wasMenu;   /* a press now is the menu's */
    wasMenu = menu;

    /* Two buttons down is a chord or a combo, never a tap or a depth edit. */
    {
        int downNow = 0;
        for (int b = 0; b < 3; b++) if (hw.buttons[b].Pressed()) downNow++;
        if (downNow >= 2)
            for (int b = 0; b < 3; b++) if (gesture[b].down) gesture[b].consumed = true;
    }

    /* Buttons. A tap (release without turning anything) steps that row to its
     * next variant. Hold + turn either knob of the row to set that knob's CV
     * depth: the first knob moved becomes the target for this hold. Its own
     * value is held meanwhile, and afterwards stays held until the knob is
     * brought back to it (pickup), so nothing jumps. */
    static VirtualKnob* const kAmtKnob[3] = {&timeAmt, &driveAmt, &spaceAmt};
    static float depthLastPos = -1.0f;       /* last knob position written as a depth */
    for (int b = 0; b < 3; b++)
    {
        Gesture&      gs = gesture[b];
        const uint8_t pa = kAmtPot[b], pm = kModPot[b];
        const float   ka = phys[pa], km = phys[pm];
        if (hw.buttons[b].RisingEdge())
        {
            gs.down      = true;
            gs.target    = -1;
            gs.consumed  = menuEdge;
            gs.menuPress = menuEdge;
            gs.downMs    = t_ms;
            gs.refAmt    = ka;
            gs.refMod    = km;
            if (!catching[pa]) heldVal[pa] = amtValue[b];
            if (!catching[pm]) heldVal[pm] = modValue[b];
        }
        if (gs.down && gs.target < 0 && !gs.consumed && !tunerOn && !menu)   // (no depth editing in the tuner)
        {
            if (std::fabs(km - gs.refMod) > 0.02f)      gs.target = (int8_t)pm;
            else if (std::fabs(ka - gs.refAmt) > 0.02f) gs.target = (int8_t)pa;
            if (gs.target >= 0)
            {
                editing[b]   = gs.target;
                depthLastPos = -1.0f;        /* always write the first position */
            }
        }
        if (gs.down && gs.target >= 0)
        {
            /* The knob's position becomes the depth control's value. */
            const float pos = Clamp(phys[gs.target], 0.0f, 1.0f);
            if (std::fabs(pos - depthLastPos) >= 0.002f)
            {
                depthLastPos = pos;
                settings.SetSerializedField(depthOffset[gs.target], reinterpret_cast<const uint8_t*>(&pos),
                                            sizeof(float), phys);
            }
        }
        if (hw.buttons[b].FallingEdge() && gs.down)
        {
            gs.down = false;
            if (gs.target >= 0)
            {
                editing[b]          = -1;
                catching[gs.target] = true;
            }
            else if (!gs.consumed && tunerOn)
            {
                /* Tuner: B1 next mode, B2 mute, B3 leave. */
                if (b == 0)
                {
                    const uint8_t next = (uint8_t)((tunerMode + 1u) % athanor::Tuner::kNumModes);
                    settings.SetSerializedField(tunerModeOffset, &next, 1u, phys);   // saved
                    SetTunerMode(next);
                }
                else if (b == 1) tunerMute = !tunerMute;
                else             SetTuner(false);
            }
            else if (!gs.consumed)
            {
                variant[b] = (uint8_t)((variant[b] + 1u) % kNumVariants[b]);
                bank.SetZone(bVariant[b], variant[b]);   // a panel choice: this is what gets saved
                ApplyLooks();
            }
        }

        /* Effective values: frozen while assigning / until picked up. */
        const bool holdA = (editing[b] == (int8_t)pa) || catching[pa];
        const bool holdM = (editing[b] == (int8_t)pm) || catching[pm];
        amtValue[b] = holdA ? heldVal[pa] : kAmtKnob[b]->Norm();
        modValue[b] = holdM ? heldVal[pm] : km;
        if (!menu)
        {
            if (editing[b] != (int8_t)pa && catching[pa] && std::fabs(ka - heldVal[pa]) < 0.025f) catching[pa] = false;
            if (editing[b] != (int8_t)pm && catching[pm] && std::fabs(km - heldVal[pm]) < 0.025f) catching[pm] = false;
        }
    }

    /* B2 held on its own for two seconds, nothing turned: tuner on / off. */
    {
        Gesture& g2 = gesture[1];
        if (!menu && g2.down && !g2.consumed && g2.target < 0 && !gesture[0].down && !gesture[2].down
            && (t_ms - g2.downMs) >= kTunerHoldMs)
        {
            g2.consumed = true;              // releasing it does nothing more
            SetTuner(!tunerOn);
        }
    }
    if (tunerOn) tuner.Poll();

    /* Two-button actions fire each time the pair becomes pressed together, so
     * you can keep one button held and tap the other to repeat the action
     * (a button that took part in one never steps its variant on release).
     *
     * B1 + B2 together: bypass all three rows / bring them back. Acts the
     * moment the second button goes down. J7 gate: bypassed while high. */
    {
        Gesture& g1 = gesture[0];
        Gesture& g2 = gesture[1];
        static bool chordHeld = false;
        const bool both = !tunerOn && !menu && g1.down && g2.down && !g1.menuPress && !g2.menuPress
                          && g1.target < 0 && g2.target < 0 && !gesture[2].down;
        if (both)
        {
            g1.consumed = g2.consumed = true;
            if (!chordHeld) { chordHeld = true; bypassLatch = !bypassLatch; }
        }
        else
            chordHeld = false;   // either button up: the next press together fires again

        const float gv = hw.j7.Volts();
        if (!bypassGate && gv > kClkHiV)      bypassGate = true;
        else if (bypassGate && gv < kClkLoV)  bypassGate = false;
        bypassAll = bypassLatch || bypassGate;
    }

    /* Hold B3 and tap B2: next delay subdivision (wraps); keep B3 held and
     * tap again to step on. The bottom-right ring shows which one for a
     * moment. It has to be a quick tap: B2 + B3 held together for two
     * seconds opens the Settings menu instead. */
    {
        Gesture& g2 = gesture[1];
        Gesture& g3 = gesture[2];
        static bool     armed   = false;     /* B2 went down while B3 was held */
        static bool     prev2   = false;
        const bool      down2   = g2.down;
        if (down2 && !prev2)
            armed = !tunerOn && !menu && !g2.menuPress && !g3.menuPress && g3.down && g3.target < 0
                    && !gesture[0].down && g3.downMs != g2.downMs;
        if (!down2 && prev2)
        {
            if (armed && !menu && g3.down && !gesture[0].down && (t_ms - g2.downMs) < 400u)
            {
                delayDiv        = (uint8_t)((delayDiv + 1u) % kNumDelayDivs);
                bank.SetZone(bDelayDiv, delayDiv);   // a panel choice: this is what gets saved
                delayDivShownMs = t_ms;
                delayDivShow    = true;
                debug.Info("Delay: %s", kDelayDivs[delayDiv].name);
            }
            armed = false;
        }
        if (gesture[0].down || menu) armed = false;
        prev2 = down2;
        if (delayDivShow && (int32_t)(t_ms - delayDivShownMs) >= kDelayDivShowMs) delayDivShow = false;
    }

    /* B1 + B3 held together for 0.5 s: start / stop SD recording. Neither
     * button steps its variant on release. */
    {
        Gesture& g1 = gesture[0];
        Gesture& g3 = gesture[2];
        static uint32_t chordSinceMs = 0;
        static bool     chordFired   = false;
        const bool both = !menu && g1.down && g3.down && !g1.menuPress && !g3.menuPress
                          && g1.target < 0 && g3.target < 0;
        if (both)
        {
            g1.consumed = g3.consumed = true;   // a chord is never a tap
            if (chordSinceMs == 0) chordSinceMs = t_ms ? t_ms : 1u;
            if (!chordFired && (t_ms - chordSinceMs) >= 500u)
            {
                chordFired = true;
                if (recorder.Active()) recorder.Stop();
                else                   recorder.Start(t_ms);
            }
        }
        else   // either button up: pressing together again starts a new hold
        {
            chordSinceMs = 0;
            chordFired   = false;
        }
    }
    recorder.Poll(t_ms);
    Flash fl = Flash::None;
    static uint32_t recDrops = 0;
    const unsigned  take = (unsigned)recorder.TakeNumber();
    switch (recorder.TakeEvent())
    {
        case athanor::Recorder::Event::Started:
            fl = Flash::Started; recDrops = 0;
            debug.Info("Recording REC%04u.WAV", take);
            break;
        case athanor::Recorder::Event::Stopped:
            fl = Flash::Stopped;
            debug.Info("Saved REC%04u.WAV (%u dropouts)", take, (unsigned)recDrops);
            break;
        case athanor::Recorder::Event::Failed:
            fl = Flash::Problem;
            debug.Warn("Recording could not start: no card, not FAT32, or card full");
            break;
        case athanor::Recorder::Event::CardError:
            fl = Flash::Problem;
            debug.Error("SD card error: REC%04u.WAV closed early", take);
            break;
        case athanor::Recorder::Event::Dropout:
            fl = Flash::Dropout; recDrops++;
            debug.Warn("SD card fell behind: audio lost in REC%04u.WAV", take);
            break;
        default: break;
    }
    /* Gauges, ~10 Hz. */
    if ((t_ms % 100u) == 0u)
    {
        gCpu.Set(cpuAvg * 100.0f);
        gOverruns.Set(overrunCount);
        gOvRow1.Set(ovRow1); gOvStretch.Set(ovStretch); gOvRow2.Set(ovRow2); gOvRow3.Set(ovRow3); gOvRest.Set(ovRest);
        gBpm.Set(clockPeriodSec > 0.0f ? 60.0f / clockPeriodSec : 0.0f);
        gPpqn.Set((uint32_t)j3Clock.Ppqn());
        gSpeed.Set(reelShown);
        gRec.Set(recorder.Recording());
        gTake.Set(recorder.TakeNumber());
        gDrops.Set(recDrops);
    }
    if (fl != Flash::None)
    {
        flashMs   = daisy::System::GetNow();   // a real timestamp; flashKind is the flag
        flashKind = fl;
    }

    /* CV inputs J4 / J5 / J6 -> offsets for both knobs of their row (5 ms
     * smoothing, small dead zone so an unpatched jack's noise can't nudge
     * anything). */
    for (int r = 0; r < 3; r++)
    {
        float v = hw.cv_jacks[kCvJack[r]].Volts();
        v = Clamp(v, -5.5f, 5.5f);
        cvLp[r] += 0.2f * (v - cvLp[r]);
        float vv = cvLp[r];
        if (std::fabs(vv) < 0.04f) vv = 0.0f;
        cvDepth[kAmtPot[r]]  = DepthFromPos(depthCtl[kAmtPot[r]].Value() * 0.5f + 0.5f);
        cvDepth[kModPot[r]]  = DepthFromPos(depthCtl[kModPot[r]].Value() * 0.5f + 0.5f);
        cvOffset[kAmtPot[r]] = cvDepth[kAmtPot[r]] * vv * 0.1f;
        cvOffset[kModPot[r]] = cvDepth[kModPot[r]] * vv * 0.1f;
    }
    /* Tuner mode chosen in the menu, the browser or a loaded preset. */
    if (tunerModeCtl.Value() != tunerMode) SetTunerMode(tunerModeCtl.Value());

    /* Save 1.5 s after the last change, once the panel is at rest and no
     * take is being recorded (the erase would hold the SD writer up). */
    Autosave(t_ms, menu || recorder.Active() || gesture[0].down || gesture[1].down || gesture[2].down);

    /* Keep the audio thread's J3 reading in step with the calibrated one
     * (slowly, and only while the two agree, i.e. not mid-edge). */
    {
        const float diff = hw.j3.Volts() - J3NominalVolts();
        if (diff > -1.0f && diff < 1.0f) j3Trim = j3Trim + 0.02f * (diff - j3Trim);
    }

    /* Clock edges: first those the audio thread caught (converted from raw
     * ticks to this loop's clock), then this poll's own reading. The merge
     * drops whichever watcher reports a pulse second. */
    bool j3Edge = false;
    auto on_edge = [&](uint32_t us) {
        if (!j3Merge.Accept(us)) return;
        j3Clock.SetPpqn(kPpqnValues[clockPpqnCtl.Value() % 5]);
        const bool beat = j3Clock.Edge(us);              // true on beats only
        if (beat) j3Edge = true;
        /* Lock on the first measurement, then refine once per beat. */
        if (j3Clock.RawPeriod() > 0.0f && (beat || j3Lock.Period() <= 0.0f))
            j3Lock.Update(j3Clock.RawPeriod());
    };
    const TickTimebase::Sample nowSample = midiTime.GetSample();
    const uint32_t             nowUs     = midiTime.NowUs();
    uint32_t                   tick;
    while (j3Capture.Pop(tick))
    {
        uint32_t us;
        if (nowSample.TimeOf(tick, us)) on_edge(us);
    }
    {
        const float v = hw.j3.Volts();
        if (!j3LoopHigh && v > kClkHiV)      { j3LoopHigh = true; on_edge(nowUs); }
        else if (j3LoopHigh && v < kClkLoV)  j3LoopHigh = false;
    }

    if (j3Clock.Lost(nowUs))
    {
        j3Clock.Reset();
        j3Lock.Reset();
        j3Merge.Reset();
    }

    /* MIDI clock gets the same tempo lock. Its tempo is held after the
     * transport stops. */
    static uint32_t midiEdgesSeen = 0;
    const uint32_t  me       = midiClock.Edges();
    const bool      midiEdge = (me != midiEdgesSeen);
    midiEdgesSeen = me;
    if (midiClock.PeriodSec() > 0.0f && (midiEdge || midiLock.Period() <= 0.0f))
        midiLock.Update(midiClock.PeriodSec());

    /* Which clock plays: J3 whenever it is running, otherwise MIDI. */
    const bool useJ3 = j3Lock.Period() > 0.0f;
    clockPeriodSec = useJ3 ? j3Lock.Period() : midiLock.Period();
    if (useJ3 ? j3Edge : midiEdge)
    {
        clockEdgeMs = t_ms;
        clockEdges  = clockEdges + 1u;
    }
}

/* ═════════════════════════════════════════════════════════════════════════
 *  Button LEDs: the row's current variant colour (B3 doubles as CPU meter)
 * ═════════════════════════════════════════════════════════════════════════ */
/* Recording status, briefly, on all three buttons:
 *   two short red flashes   recording started
 *   one long red flash      couldn't start (no card / not FAT32 / full) or
 *                           the card failed mid-take (take closed)
 *   one short white flash   stopped, take saved
 *   one amber flash         the card fell behind and a moment was lost
 *   a red blip every 3 s    still recording */
static bool FlashColour(uint32_t now, Rgb& c)
{
    const Flash k = flashKind;
    if (k != Flash::None)
    {
        /* Signed: a redraw in the same millisecond (or a hair before) is t = 0. */
        const int32_t  dt = (int32_t)(now - flashMs);
        const uint32_t t  = dt < 0 ? 0u : (uint32_t)dt;
        bool on = false; uint32_t len = 0; Rgb col{0xFF, 0x00, 0x00};
        switch (k)
        {
            case Flash::Started: on = (t < 130u) || (t >= 260u && t < 390u); len = 520u; break;
            case Flash::Problem: on = t < 700u; len = 900u; break;
            case Flash::Stopped: on = t < 160u; len = 300u; col = kWhite; break;
            case Flash::Dropout: on = t < 400u; len = 600u; col = Rgb{0xFF, 0x80, 0x00}; break;
            default: break;
        }
        if (t >= len) flashKind = Flash::None;
        else { c = on ? col : Rgb{0, 0, 0}; return true; }
    }
    if (recorder.Recording() && ((now / 100u) % 30u) == 0u)
    {
        c = Rgb{0xFF, 0x00, 0x00};
        return true;
    }
    return false;
}

static void OnRender(uint32_t /*t_ms*/)
{
    if (settings.IsActive()) return;        /* the menu paints its own panel */
    const uint32_t now = daisy::System::GetNow();
    Rgb flash;
    const bool flashing = FlashColour(now, flash);
    for (int b = 0; b < 3; b++)
    {
        Rgb c = LedPanel::Scale(kLooks[b][variant[b]].button, 0.35f);
        if (b == 2)
        {
            if (cpuAvg > 0.8f) c = Rgb{0xFF, 0x80, 0x00};
            if (overrunMs != 0 && (now - overrunMs) < 2000u) c = Rgb{0xFF, 0x00, 0x00};
        }
        if (bypassAll) c = Rgb{0x30, 0x30, 0x30};   // all rows bypassed: buttons go dim white
        if (tunerOn)
        {
            /* B1 = tuner mode colour, B2 = red when muted, B3 = the way out. */
            if (b == 0)      c = LedPanel::Scale(kTunerLook[tunerMode < athanor::Tuner::kNumModes ? tunerMode : 0], 0.6f);
            else if (b == 1) c = tunerMute ? Rgb{0xFF, 0x00, 0x00} : Rgb{0x18, 0x18, 0x18};
            else             c = Rgb{0x30, 0x30, 0x30};
        }
        if (flashing) c = flash;
        hw.leds.SetButtonPair((uint8_t)b, hw.leds.ScaleGlobal(c));
    }
}

/* ═════════════════════════════════════════════════════════════════════════
 *  LFO rates for the modulation variants
 * ═════════════════════════════════════════════════════════════════════════
 * Free: exponential sweep of the modifier knob. Clocked (J3): the knob picks
 * a division, as LFO cycles per clock pulse (a pulse is usually a beat). */
static LfoRate RateFor(int fx, float m, float clk)
{
    static constexpr float kLo[4] = {0.05f, 0.5f, 0.05f, 0.03f};
    static constexpr float kHi[4] = {3.0f, 14.0f, 4.0f, 2.0f};
    static constexpr float kChorus[]  = {0.125f, 0.25f, 0.5f, 1.0f};
    static constexpr float kTrem[]    = {0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f};
    static constexpr float kPhaser[]  = {0.0625f, 0.125f, 0.25f, 0.5f, 1.0f};
    static constexpr float kFlanger[] = {0.0625f, 0.125f, 0.25f, 0.5f};
    m = Clamp(m, 0.0f, 1.0f);
    if (clk > 0.0f)
    {
        const float* t; int n;
        switch (fx)
        {
            case 0:  t = kChorus;  n = 4; break;
            case 1:  t = kTrem;    n = 8; break;
            case 2:  t = kPhaser;  n = 5; break;
            default: t = kFlanger; n = 4; break;
        }
        int i = (int)(m * (float)n);
        if (i >= n) i = n - 1;
        return {t[i] / clk, t[i]};
    }
    return {kLo[fx] * std::pow(kHi[fx] / kLo[fx], m), 0.0f};
}

/* ═════════════════════════════════════════════════════════════════════════
 *  Audio
 * ═════════════════════════════════════════════════════════════════════════ */
static void AudioCallback(daisy::AudioHandle::InputBuffer  in,
                          daisy::AudioHandle::OutputBuffer out,
                          size_t                           n)
{
    crash::Mark(crash::kAudioEnter);
    cpu.OnBlockStart();
    blockStart = daisy::System::GetTick();
    if (n > kBlock) n = kBlock;

    /* J3 clock: sample the jack; a rising edge is stamped with the raw tick
     * (blockStart) for the control loop to place on its own clock. */


    const float    sr      = hw.SampleRate();
    const float    clk     = clockPeriodSec;
    const float    beatSec = (clk > 0.0f) ? clk : FreeTimeSec(freeTimeCtl.Value());
    const uint32_t edges   = clockEdges;
    const int      v1 = variant[0], v2 = variant[1], v3 = variant[2];
    const float*   inL = in[0];
    const float*   inR = (monoCtl.Value() == 1u) ? in[0] : in[1];   // Mono input: J1 to both

    crash::Mark(crash::kAudioRow1);
    tRow1 = daisy::System::GetTick();
    /* ── Row 1: tape speed (Capicola pitch) / tape + vinyl / interval ─ */
    int   tSide; float tAmt;
    SplitAmount(AmtNorm(0), tSide, tAmt);
    const bool  reelRow = (v1 == 0) || (v1 == 2);     // variants on the pitch engine
    const int   stSide  = reelRow ? tSide : 0;
    const float mod1    = CvNorm(modValue[0], 1);

    /* Capicola's PITCH control with tape-reel inertia. The knob sets a target
     * playback speed; the speed actually played is a mass-spring-damper
     * chasing it, so moves swoop like a heavy reel spinning up or down and
     * overshoot a little. Timing stays locked to the input (Capicola's
     * stretch grid and transient snapping do that). Releasing the knob back
     * to neutral lets the reel spin back to 1x audibly before the row hands
     * back to the dry signal.
     *   Speed:    continuous. CCW 1x -> stopped, CW 1x -> 2x.
     *   Interval: four steps per side, out to two octaves, on a harmonic
     *             ladder: every step is the input's own fifth or octave, so
     *             both directions add the same two notes (from a C: G and C).
     *             Up: x3/2, x2, x3, x4. Down: x3/4, x1/2, x3/8, x1/4. The modifier
     *             stays MIX, so the dry input plus the shifted copy plays
     *             as a two-note chord. */
    float pitchTarget = 1.0f;
    if (v1 == 2)
    {
        static constexpr float kDown[4] = {0.75f, 0.5f, 0.375f, 0.25f};
        static constexpr float kUp[4]   = {1.5f, 2.0f, 3.0f, 4.0f};
        if (stSide != 0)
        {
            /* Four equal zones per side, with a little hysteresis so a knob
             * (or CV) sitting on a border doesn't chatter between steps. */
            const float z = tAmt * 4.0f;
            int s = intervalStep;
            if (s < 0 || z < (float)s - 0.08f || z > (float)(s + 1) + 0.08f)
                s = (int)z;
            if (s > 3) s = 3;
            intervalStep = s;
            pitchTarget  = (stSide < 0) ? kDown[s] : kUp[s];
        }
        else
            intervalStep = -1;
        reelHz      = kStepHz;
        reelDamping = kStepDamping;
    }
    else
    {
        if (stSide < 0)      pitchTarget = 1.0f - tAmt;          // 1 -> 0 (tape stop)
        else if (stSide > 0) pitchTarget = 1.0f + tAmt;          // 1 -> 2 (octave up)
        if (v1 == 0) { reelHz = kReelHz; reelDamping = kReelDamping; }
        intervalStep = -1;
    }
    {
        const float dt = (float)n / sr;
        const float w  = 2.0f * athanor::kPi * reelHz;
        reelVel += (w * w * (pitchTarget - reelPitch) - 2.0f * reelDamping * w * reelVel) * dt;
        reelPitch += reelVel * dt;
        if (reelPitch < kMinPitch) { reelPitch = kMinPitch; if (reelVel < 0.0f) reelVel = 0.0f; }
        if (reelPitch > kMaxPitch) { reelPitch = kMaxPitch; if (reelVel > 0.0f) reelVel = 0.0f; }
    }
    /* Speed plays the reel through Capicola's engine (tape feel: timing
     * drifts and snaps back on transients). Interval plays it through the
     * delay-line shifter instead, which has no time grid to drift: the
     * shifted copy stays within ~50 ms of the input however long it's held,
     * so dry + shifted land together as a chord. */
    const bool interval = (v1 == 2);
    stretch.SetPitch(interval ? 1.0f : reelPitch);
    shifter.SetRatio(reelPitch);
    reelShown = reelPitch;

    const bool spinning = std::fabs(reelPitch - 1.0f) > 0.004f || std::fabs(reelVel) > 0.02f;
    const bool active   = reelRow && (stSide != 0 || spinning);
    if (active && !timeActive && !interval) stretch.Resync();     // engage from "now"
    timeActive = active;

    /* Near a full stop the tape runs out of level, like a real tape stop. */
    const float stopGain = Clamp(reelPitch / 0.12f, 0.0f, 1.0f);   // (always 1 at Interval's speeds)
    const float engage   = engageSm.Tick(active ? 1.0f : 0.0f);
    const float mixT     = (v1 == 0 || v1 == 2) ? mod1 : mixSm.v;   // Speed / Interval: mix
    const float wet      = engage * mixSm.Tick(mixT);

    static float wl[kBlock], wr[kBlock];
    float*       bl = out[0];
    float*       br = out[1];

    /* Both engines always have live history (the shifter is fed even when it
     * isn't heard), and switching between Speed and Interval crossfades
     * their outputs over ~20 ms, so changing variant mid-effect neither
     * drops out nor clicks. */
    static float sl[kBlock], sr2[kBlock];
    static float ivMix = 0.0f;                          // 0 = Capicola, 1 = shifter
    const float  ivFrom = ivMix;
    ivMix = Clamp(ivMix + (interval ? 1.0f : -1.0f) * (kBlockScale / 15.0f), 0.0f, 1.0f);   // ~20 ms
    const bool   shifting = (ivFrom > 0.0f) || (ivMix > 0.0f);

    /* Capicola: on Speed it renders all the time (kept warm: resuming cold
     * costs a CPU spike on the module). On Interval or Tape / Vinyl it's
     * paused outright (a quarter or more of the CPU on the module), except
     * while its output is still fading out after a variant change. */
    const bool stretchNeeded = (v1 == 0) || (wet > 1.0e-5f && (ivFrom < 1.0f || ivMix < 1.0f));
    if (stretchNeeded) stretch.Process(inL, inR, wl, wr, n, true);
    else               stretch.Pause(wl, wr, n);
    tStretchEnd = daisy::System::GetTick();
    if (shifting) shifter.Process(inL, inR, sl, sr2, n);
    else          shifter.Feed(inL, inR, n);
    const float ivStep = (ivMix - ivFrom) / (float)n;
    for (size_t i = 0; i < n; i++)
    {
        float yl = stopGain * wl[i], yr = stopGain * wr[i];
        if (shifting)
        {
            const float g = ivFrom + ivStep * (float)(i + 1);
            yl += g * (sl[i] - yl);
            yr += g * (sr2[i] - yr);
        }
        bl[i] = inL[i] + wet * (yl - inL[i]);
        br[i] = inR[i] + wet * (yr - inR[i]);
    }

    crash::Mark(crash::kAudioAge);
    tRow2 = daisy::System::GetTick();
    age.SetHiss(2.0f * hissCtl.Value());
    age.SetParams((v1 == 1) ? tSide : 0, tAmt, mod1);
    if (age.Busy()) age.Process(bl, br, n);

    crash::Mark(crash::kAudioDrive);
    /* ── Row 2: drive ────────────────────────────────────────────────── */
    int   dSide; float dAmt;
    SplitAmount(AmtNorm(1), dSide, dAmt);
    drive.SetParams(v2, dSide, dAmt, CvNorm(modValue[1], 3));
    drive.Process(bl, br, n);

    crash::Mark(crash::kAudioMod);
    /* ── Row 3: space / chorus + trem / phaser + flanger ─────────────── */
    int   sSide; float sAmt;
    SplitAmount(AmtNorm(2), sSide, sAmt);
    const float mod3 = CvNorm(modValue[2], 5);

    {
        const int side = (v3 == 1) ? sSide : 0;
        if (side != 0) lastModSide[0] = side;
        chorusTrem.SetParams(side, sAmt, RateFor(lastModSide[0] < 0 ? 0 : 1, mod3, clk), edges);
        if (chorusTrem.Busy()) chorusTrem.Process(bl, br, n);
    }
    {
        const int side = (v3 == 2) ? sSide : 0;
        if (side != 0) lastModSide[1] = side;
        phaserFlanger.SetParams(side, sAmt, RateFor(lastModSide[1] < 0 ? 2 : 3, mod3, clk), edges);
        if (phaserFlanger.Busy()) phaserFlanger.Process(bl, br, n);
    }

    crash::Mark(crash::kAudioSpace);
    tRow3 = daisy::System::GetTick();
    {
        /* Tempo changes glide like tape; a new subdivision crossfades in. */
        static uint8_t lastDiv = 0xFF;
        const uint8_t  div     = delayDiv < kNumDelayDivs ? delayDiv : kDefaultDelayDiv;
        space.SetDelaySeconds(beatSec * kDelayDivs[div].beats, lastDiv != 0xFF && div != lastDiv);
        lastDiv = div;
    }
    space.SetDelayReverb(delayReverbCtl.Value());
    space.SetDelayTone(delayToneCtl.Value());
    space.SetDelayStereo(delayStereoCtl.Value());
    space.SetPreDelay(0.1f * preDelayCtl.Value());
    space.SetReverbTone(reverbToneCtl.Value());
    space.SetReverbType(reverbTypeCtl.Value());

    /* Kill dry: take out only the untouched input (what row 1 lets through
     * clean). Tape / vinyl, drive, chorus and phaser reshape the whole signal,
     * so while one is engaged its output counts as effect and stays. */
    static float cleanL[kBlock], cleanR[kBlock];
    static float killSm = 0.0f;
    const bool  insert  = (v1 == 1 && tSide != 0) || dSide != 0 || ((v3 == 1 || v3 == 2) && sSide != 0);
    const float killTgt = (killDryCtl.Value() == 1u && !insert) ? 1.0f : 0.0f;
    const bool  killing = killTgt > 0.0f || killSm > 0.0f;
    if (killing)
    {
        const float k = 1.0f / (0.02f * sr);   // ~20 ms
        for (size_t i = 0; i < n; i++)
        {
            killSm += k * (killTgt - killSm);
            if (killSm < 1.0e-4f && killTgt == 0.0f) killSm = 0.0f;
            cleanL[i] = killSm * (1.0f - wet) * inL[i];
            cleanR[i] = killSm * (1.0f - wet) * inR[i];
        }
    }
    if (v3 == 0)
    {
        spaceFbHeld = mod3;
        space.SetParams(sSide, sAmt, mod3);
        if (sSide != 0) { spaceAsleep = false; spaceQuiet = 0; }
    }
    else
        space.SetParams(0, 0.0f, spaceFbHeld);   // sends closed, tails ring out
    if (!spaceAsleep)
    {
        space.Process(bl, br, n, killing ? cleanL : nullptr, killing ? cleanR : nullptr);
        if (space.ShimmerActive())
        {
            shimmer.SetRatio(space.ShimmerRatio());
            shimmer.Process(space.ShimmerSend(), space.ShimmerSend(),
                            space.ShimmerReturn(), space.ShimmerReturn(), n);
        }
        else
            shimmer.Feed(space.ShimmerSend(), space.ShimmerSend(), n);
        if (v3 != 0 || sSide == 0)
        {
            /* Nothing new going in: sleep once the tail has been below
             * -80 dB for a second. Tails are cut short (faded, then cleared)
             * when the CPU is busy, or after 8 s on their own. */
            spaceQuiet = (space.WetPeak() < 1.0e-4f) ? spaceQuiet + 1u : 0u;
            if (spaceQuiet > (uint32_t)(sr / (float)kBlock)) spaceAsleep = true;
            tailBlocks++;
            if (!space.Cutting())
            {
                if (cpuAvg > 0.85f)                                   space.CutTails(0.15f);
                else if (tailBlocks > (uint32_t)(8.0f * sr / kBlock)) space.CutTails(1.0f);
            }
            if (space.TakeCleared()) spaceAsleep = true;
        }
        else
        {
            tailBlocks = 0;
            space.CancelCut();
        }
    }
    else if (killing)
        for (size_t i = 0; i < n; i++) { bl[i] -= cleanL[i]; br[i] -= cleanR[i]; }

    tRest = daisy::System::GetTick();
    for (size_t i = 0; i < n; i++)
    {
        limiter.Process(bl[i], br[i]);
    }

    /* Bypass all with tails set to Cut: crossfade to the dry input (~10 ms). */
    {
        static float cut = 0.0f;
        const float  want = (bypassAll && bypassTailsCtl.Value() == 1u) ? 1.0f : 0.0f;
        if (cut != want || want > 0.0f)
        {
            const float step = 1.0f / (0.01f * sr);
            for (size_t i = 0; i < n; i++)
            {
                cut += (want > cut) ? step : -step;
                cut = Clamp(cut, 0.0f, 1.0f);
                bl[i] += cut * (inL[i] - bl[i]);
                br[i] += cut * (inR[i] - br[i]);
            }
        }
    }

    /* Tuner: listens to the input; optionally mutes the output (5 ms fade). */
    {
        const bool on = tunerOn;
        if (on) tuner.Push(inL, inR, n);
        static float muteGain = 1.0f;
        const float  want = (on && tunerMute) ? 0.0f : 1.0f;
        if (muteGain != want || want < 1.0f)
        {
            const float from = muteGain;
            muteGain += Clamp(want - muteGain, -0.25f * kBlockScale, 0.25f * kBlockScale);   // ~5 ms
            const float step = (muteGain - from) / (float)n;
            for (size_t i = 0; i < n; i++)
            {
                const float gm = from + step * (float)(i + 1);
                bl[i] *= gm;
                br[i] *= gm;
            }
        }
    }
    if (recordPointCtl.Value() == 1u) recorder.Push(inL, inR, n);   // Pre FX: the input
    else                              recorder.Push(bl, br, n);     // final output -> SD ring (no-op when idle)

    crash::Mark(healthy ? (uint32_t)crash::kRunning : (uint32_t)crash::kFirstTick);
    cpu.OnBlockEnd();
    cpuAvg = cpu.GetAvgCpuLoad();
    const float    load = (float)(daisy::System::GetTick() - blockStart) * ticksPerBlockInv;
    const uint32_t ms   = daisy::System::GetNow();
    if (load > 0.98f && ms > 3000u)
    {
        overrunMs = ms ? ms : 1u; overrunCount = overrunCount + 1u;
        const uint32_t tEnd = daisy::System::GetTick();
        ovRow1 = (float)(tRow2 - tRow1) * ticksPerBlockInv * 100.0f;
        ovStretch = (float)(tStretchEnd - tRow1) * ticksPerBlockInv * 100.0f;
        ovRow2 = (float)(tRow3 - tRow2) * ticksPerBlockInv * 100.0f;
        ovRow3 = (float)(tRest - tRow3) * ticksPerBlockInv * 100.0f;
        ovRest = (float)((tRow1 - blockStart) + (tEnd - tRest)) * ticksPerBlockInv * 100.0f;
    }
}

/* ═════════════════════════════════════════════════════════════════════════
 *  Main
 * ═════════════════════════════════════════════════════════════════════════ */
/* ═════════════════════════════════════════════════════════════════════════
 *  Safe mode: the previous boot crashed. Show where, and keep HostLink up so
 *  the web programmer can reflash without the B3 dance. See README.
 * ═════════════════════════════════════════════════════════════════════════ */
static crash::Record crashSnap;

static void DrawBits(uint8_t pot, uint32_t bits, uint8_t n, Rgb on, Rgb off)
{
    for (uint8_t i = 0; i < 13; i++)
    {
        Rgb c = (i < n) ? (((bits >> i) & 1u) ? on : off) : Rgb{0, 0, 0};
        hw.leds.SetRingByHour(pot, 7.5f + 0.75f * (float)i, hw.leds.ScaleGlobal(c));
    }
}

static void DrawCount(uint8_t pot, uint32_t count, Rgb on)
{
    for (uint8_t i = 0; i < 13; i++)
        hw.leds.SetRingByHour(pot, 7.5f + 0.75f * (float)i,
                              hw.leds.ScaleGlobal(i < count ? on : Rgb{0x08, 0x08, 0x08}));
}

static void SafeRender(uint32_t t_ms)
{
    const uint32_t st = crashSnap.stage;
    DrawCount(kPotTopLeft, st > 13 ? 13 : st, Rgb{0xFF, 0x00, 0x00});
    DrawCount(kPotMiddleLeft, st > 13 ? st - 13 : 0, Rgb{0xFF, 0x80, 0x00});
    static constexpr Rgb kKind[5] = {{0x40, 0x40, 0x40}, {0xFF, 0xFF, 0xFF}, {0x00, 0x40, 0xFF},
                                     {0xFF, 0xFF, 0x00}, {0xFF, 0x00, 0xFF}};
    DrawCount(kPotTopRight, 13, kKind[crashSnap.kind < 5 ? crashSnap.kind : 0]);
    const uint32_t off = crashSnap.pc - 0x24000000u;
    DrawBits(kPotMiddleRight, off >> 1, 13, Rgb{0xFF, 0xFF, 0xFF}, Rgb{0x00, 0x00, 0x30});
    DrawBits(kPotBottomRight, off >> 14, 6, Rgb{0xFF, 0xFF, 0xFF}, Rgb{0x00, 0x00, 0x30});
    DrawBits(kPotBottomLeft, crashSnap.cfsr >> 8, 8, Rgb{0x00, 0xFF, 0x00}, Rgb{0x00, 0x20, 0x00});
    const Rgb b = ((t_ms / 400u) & 1u) ? Rgb{0xFF, 0x00, 0x00} : Rgb{0x20, 0x00, 0x00};
    for (uint8_t i = 0; i < 3; i++) hw.leds.SetButtonPair(i, hw.leds.ScaleGlobal(b));
}

[[noreturn]] static void SafeMode()
{
    crashSnap.stage = crash::rec->stage;
    crashSnap.kind  = crash::rec->kind;
    crashSnap.pc    = crash::rec->pc;
    crashSnap.lr    = crash::rec->lr;
    crashSnap.cfsr  = crash::rec->cfsr;
    crashSnap.hfsr  = crash::rec->hfsr;
    crashSnap.bfar  = crash::rec->bfar;
    crashSnap.count = crash::rec->count;
    crash::Acknowledge();   // next power-on boots normally again

    hw.Init(daisy::SaiHandle::Config::SampleRate::SAI_48KHZ, kBlock);
    DeclareState();                          /* the host describes the same state; nothing is loaded */
    presets.Init();
    loop.Use(host).OnRender(SafeRender);
    for (;;) loop.Tick();
}

int main()
{
    if (crash::PreviousBootCrashed()) SafeMode();
    crash::Mark(crash::kMainStart);

    hw.Init(daisy::SaiHandle::Config::SampleRate::SAI_48KHZ, kBlock);
    const float sr = hw.SampleRate();
    crash::Mark(crash::kHwInit);

    /* Saved state. BootLoad lets the host capture the factory defaults (and
     * loads slot 1 if it happens to hold an Athanor preset); Athanor's own
     * state, when there is one, then loads from its slot. */
    DeclareState();
    presets.Init();
    presets.BootLoad();
    presets.Load(kStateSlot);
    for (int r = 0; r < 3; r++)
        if (bVariant[r].Zone() < kNumVariants[r]) variant[r] = bVariant[r].Zone();
    if (bDelayDiv.Zone() < kNumDelayDivs) delayDiv = bDelayDiv.Zone();
    if (tunerModeCtl.Value() < athanor::Tuner::kNumModes) tunerMode = tunerModeCtl.Value();
    for (int p = 0; p < 6; p++) cvDepth[p] = DepthFromPos(depthCtl[p].Value() * 0.5f + 0.5f);
    autosaveOk = presets.FitsInSlot() && presets.LiveSize() <= sizeof(hashBuf);
    stateHash = savedHash = autosaveOk ? LiveHash() : 0u;
    crash::Mark(crash::kLoadVariants);
    modStyle[0] = {{0, 0, 0}, false, false, 0};
    modStyle[1] = {{0, 0, 0}, true, false, 1};    // tone: bipolar from noon
    modStyle[2] = {{0, 0, 0}, false, true, 2};    // blinks on J3 clock
    ApplyLooks();

    stretch.Init(sr);
    crash::Mark(crash::kStretchInit);
    age.Init(sr, ageMem);
    crash::Mark(crash::kAgeInit);
    drive.Init(sr);
    crash::Mark(crash::kDriveInit);
    space.Init(sr, plateMem, delayL, delayR);
    space.UsePreDelayMemory(preDelayMem);
    space.UseRoomMemory(roomMem);
    crash::Mark(crash::kSpaceInit);
    chorusTrem.Init(sr, chorusMem);
    crash::Mark(crash::kChorusInit);
    phaserFlanger.Init(sr, phaserMem);
    shifter.Init(sr, shiftMem);
    shimmer.Init(sr, shimMem);
    tuner.Init(sr, tunerMem);
    crash::Mark(crash::kPhaserInit);

    /* Per-block smoothers (64-sample blocks ~ 1.33 ms). */
    const float kSm = 1.0f - std::pow(1.0f - 0.08f, kBlockScale);   // ~17 ms, per block
    engageSm.Init(0.0f, kSm);
    mixSm.Init(1.0f, kSm);

    limiter.Init(sr);
    sdCard.Init();                      // owns volume "0:" (lazy, no disk I/O)
    recorder.Init(&sdCard, (uint32_t)(sr + 0.5f));
    host.Extend(fsExt);
    gCpu.Unit("%");
    gBpm.Unit("BPM");
    gSpeed.Unit("x");
    debug.Watch(gCpu);   debug.Watch(gOverruns); debug.Watch(gBpm); debug.Watch(gPpqn); debug.Watch(gSpeed);
    debug.Watch(gRec);   debug.Watch(gTake);     debug.Watch(gDrops);
    for (auto* g : {&gOvRow1, &gOvStretch, &gOvRow2, &gOvRow3, &gOvRest}) { g->Unit("%"); debug.Watch(*g); }
    host.Extend(debug);
    /* USB MIDI on the same composite device as HostLink. If it can't start,
     * everything else carries on without it. */
    midiClock.Reset();
    j3Clock.Reset();
    j3Capture.SetThresholds(kClkHiV, kClkLoV);
    j3Adc = hw.seed.adc.GetPtr(kCvAdcOffset + 0u);   // J3 is the first CV input
    {
        daisy::TimerHandle::Config tc;
        tc.periph     = daisy::TimerHandle::Config::Peripheral::TIM_5;
        tc.dir        = daisy::TimerHandle::Config::CounterDir::UP;
        tc.enable_irq = true;
        tc.period     = 0xFFFFFFFFu;
        j3Timer.Init(tc);
        j3Timer.SetPeriod(j3Timer.GetFreq() / 4000u - 1u);   // 4 kHz
        j3Timer.SetCallback(J3Poll);
        j3Timer.Start();
    }
    if (daisy::System::GetTickFreq() != 0u)
    {
        midiTime.Init(daisy::System::GetTickFreq(), daisy::System::GetTick());   // also J3's clock
        /* Name the shared USB device before either service starts it. */
        usb::Device::Shared().Configure(daisy::UsbHandle::FS_EXTERNAL, "Athanor");
        midiReady = midiPort.Init({}, {0, 1});
    }
    debug.Info("Athanor " ATHANOR_VERSION " (" ATHANOR_GIT_HASH "), Alchemy SDK " ALCHEMY_SDK_VERSION);
    if (!midiReady) debug.Warn("USB MIDI did not start");
    if (!autosaveOk) debug.Warn("State too large to autosave");
    cpu.Init(sr, kBlock);
    ticksPerBlockInv = sr / ((float)daisy::System::GetTickFreq() * (float)kBlock);

    loop.Use(mainPage)
        .Use(settings)
        .Use(bank)
        .Use(host)
        .OnPoll(OnPoll)
        .OnRender(OnRender);
    crash::Mark(crash::kLoopSetup);

    hw.StartAudio(AudioCallback);
    crash::Mark(crash::kAudioStarted);

    loop.Tick();
    crash::Mark(crash::kFirstTick);
    for (;;) loop.Tick();
}
