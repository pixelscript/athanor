/**
 * @file fx.h
 * @brief Athanor rows 2 and 3 — overdrive/wavefolder and reverb/delay.
 *
 * Pure DSP, no hardware dependencies (host-testable). Large buffers live in
 * SDRAM and are handed in by the caller via Init().
 */
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace athanor {

constexpr float kPi = 3.14159265358979f;

inline float Clamp(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

/* ── One-pole helpers ──────────────────────────────────────────────────── */

/** One-pole lowpass, coefficient from cutoff in Hz. */
struct OnePoleLp
{
    float z = 0.0f, a = 1.0f;
    void  SetHz(float hz, float sr) { a = 1.0f - std::exp(-2.0f * kPi * hz / sr); }
    float Tick(float x) { z += a * (x - z); return z; }
};

/** Parameter smoother: exponential approach, coefficient per call. */
struct Smooth
{
    float v = 0.0f, k = 0.1f;
    void  Init(float value, float coeff) { v = value; k = coeff; }
    float Tick(float target) { v += k * (target - v); return v; }
};

/** DC blocker (one-pole highpass, ~10 Hz). */
struct DcBlock
{
    float x1 = 0.0f, y1 = 0.0f, r = 0.9987f;
    float Tick(float x) { const float y = x - x1 + r * y1; x1 = x; y1 = y; return y; }
};

/** Cheap white noise, -1..1 (xorshift32). */
struct Rng
{
    uint32_t s = 0x12345678u;
    inline uint32_t NextU() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    inline float    Next() { return (float)(int32_t)NextU() * (1.0f / 2147483648.0f); }
    inline float    Uni()  { return (float)(NextU() >> 8) * (1.0f / 16777216.0f); }   // 0..1
};

inline float Frac(float x) { return x - std::floor(x); }

/**
 * Phase accumulator LFO (0..1) that can lock to an external clock: on every
 * clock edge its phase is pulled halfway toward where it should be for
 * `cycles_per_edge` cycles per clock pulse.
 */
struct SyncLfo
{
    float    ph = 0.0f;
    uint32_t last_edges = 0;

    inline void Advance(float inc) { ph += inc; if (ph >= 1.0f) ph -= 1.0f; }
    void OnClock(uint32_t edges, float cycles_per_edge)
    {
        if (edges == last_edges) return;
        last_edges = edges;
        if (cycles_per_edge <= 0.0f) return;
        const float expect = Frac((float)(edges % 4096u) * cycles_per_edge);
        float err = ph - expect;
        err -= std::floor(err + 0.5f);          // wrap to -0.5..0.5
        ph = Frac(ph - 0.5f * err);
    }
};

/** First-order ADAA state + helper. f = the function, F = its antiderivative. */
struct Adaa
{
    float x1 = 0.0f, F1 = 0.0f;
    bool  live = false;

    template <typename Fn, typename AFn>
    inline float Run(float x, Fn f, AFn Fa)
    {
        const float Fx = Fa(x);
        if (!live) { x1 = x; F1 = Fx; live = true; return f(x); }
        const float d = x - x1;
        const float y = (std::fabs(d) > 1.0e-3f) ? (Fx - F1) / d : f(0.5f * (x + x1));
        x1 = x;
        F1 = Fx;
        return y;
    }
    inline void Idle() { live = false; }
};

/* ── Row 3: reverb / reverb + delay ───────────────────────────────────── */

/** Fractional delay line over a caller-owned buffer of any length. */
struct DelayLine
{
    float*   buf  = nullptr;
    uint32_t size = 1;
    uint32_t w    = 0;   // next write slot

    void Init(float* b, uint32_t n)
    {
        buf = b; size = n ? n : 1; w = 0;
        for (uint32_t i = 0; i < size; i++) buf[i] = 0.0f;
    }
    inline void Write(float x)
    {
        buf[w] = x;
        if (++w >= size) w = 0;
    }
    /** Integer tap: d >= 1 is the sample written d writes ago (d < size). */
    inline float Tap(uint32_t d) const
    {
        if (d >= size) d = size - 1;   // never read outside the line
        int32_t i = (int32_t)w - (int32_t)d;
        if (i < 0) i += (int32_t)size;
        return buf[i];
    }
    /** Fractional tap (linear), 1 <= d < size - 1. */
    inline float TapF(float d) const
    {
        const uint32_t di = (uint32_t)d;
        const float    f  = d - (float)di;
        int32_t i = (int32_t)w - (int32_t)di;
        if (i < 0) i += (int32_t)size;
        int32_t j = i - 1;
        if (j < 0) j += (int32_t)size;
        return buf[i] + f * (buf[j] - buf[i]);
    }
};

/** Allpass diffuser built on a DelayLine (Schroeder form). */
struct Allpass
{
    DelayLine d;
    uint32_t  len = 1;
    inline float Tick(float x, float g)
    {
        const float z = d.Tap(len);
        const float v = x + g * z;
        d.Write(v);
        return z - g * v;
    }
    inline float TickMod(float x, float g, float len_f)
    {
        const float z = d.TapF(len_f);
        const float v = x + g * z;
        d.Write(v);
        return z - g * v;
    }
};

/**
 * Dattorro plate reverb (1997 "Effect Design Part 1" topology), delay lengths
 * rescaled from 29.76 kHz to the running rate, with slow modulation on the
 * two tank input allpasses to keep long tails from ringing metallic.
 */
class Plate
{
  public:
    /** Total floats of SDRAM the plate needs (call before Init). */
    static constexpr uint32_t kMemFloats = 40000;   // 160 KB: exact fit at 48 kHz (internal SRAM)

    void Init(float sr, float* mem);
    void SetDecay(float d) { decay_ = Clamp(d, 0.0f, 0.985f); }
    void SetDamping(float d) { damp_ = Clamp(d, 0.0f, 0.95f); }
    /** Pre-delay within the plate's own 12 ms line (longer: see Space). */
    void SetPreDelaySamples(uint32_t s) { pre_tap_ = s < 1u ? 1u : (s > pre_len_ ? pre_len_ : s); }
    uint32_t MaxPreDelaySamples() const { return pre_len_; }
    /** Mono in, stereo out. */
    void Tick(float in, float& out_l, float& out_r);
    /** Silence the tank (its memory and filter states). */
    void Clear();
    float* Mem() { return mem_; }
    void ResetState() { bw_z_ = damp_z1_ = damp_z2_ = fb_l_ = fb_r_ = 0.0f; }

  private:
    float* mem_ = nullptr;
    float sr_ = 48000.0f, scale_ = 1.0f;
    float decay_ = 0.6f, damp_ = 0.3f, bw_ = 0.9995f;
    float bw_z_ = 0.0f, damp_z1_ = 0.0f, damp_z2_ = 0.0f;
    float lfo_ph_ = 0.0f, lfo_inc_ = 0.0f;
    DelayLine pre_;
    uint32_t  pre_len_ = 1;
    uint32_t  pre_tap_ = 1;
    Allpass   in_ap_[4];
    Allpass   tank_ap1_[2];          // modulated
    DelayLine tank_d1_[2];
    Allpass   tank_ap2_[2];
    DelayLine tank_d2_[2];
    uint32_t  len_d1_[2], len_d2_[2];
    float     len_ap1_[2];
    uint32_t  tap_[14];
    float     fb_l_ = 0.0f, fb_r_ = 0.0f;
};

/**
 * Room: early reflections into an 8-line feedback delay network
 * (Householder mix), damped per line. Shorter and denser than the plate.
 * Each line is a ring exactly its delay long, so a tick is one read and one
 * write per line; ~72 KB in all, small enough for internal RAM.
 */
class Room
{
  public:
    static constexpr uint32_t kErSize = 2048;   // power of two (43 ms)
    static constexpr uint32_t kMemFloats = 18432;

    void Init(float sr, float* mem);
    void Clear();
    float* Mem() { return mem_; }
    void ResetState() { for (float& d : damp_) d = 0.0f; }
    /** RT60 in seconds. */
    void SetDecay(float rt60);
    void SetDampingHz(float hz) { damp_a_ = 1.0f - std::exp(-2.0f * kPi * hz / sr_); }
    /** Mono in, stereo out. */
    void Tick(float in, float& out_l, float& out_r);

  private:
    struct Ring { float* buf = nullptr; uint32_t len = 1, p = 0; };
    float*   mem_ = nullptr;
    float    sr_ = 48000.0f, rt_ = -1.0f;
    float*   er_ = nullptr;
    uint32_t erw_ = 0;
    Ring     line_[8], diff_[2];
    uint32_t tap_l_[6] = {}, tap_r_[6] = {};
    float    g_[8] = {}, damp_[8] = {}, damp_a_ = 0.5f;
};

/**
 * Space: the end-of-chain ambience.
 *
 *   side -1  reverb only.   amount = send/wet,  modifier = reverb decay
 *   side +1  delay → reverb amount = send/wet,  modifier = delay feedback
 *                           (reverb decay follows it more gently;
 *                           SetDelayReverb sets how much reaches the reverb)
 *   side  0  neutral — sends close, but tails keep ringing out naturally.
 *
 * The delay time is set by the caller (J3 clock period, or a fallback).
 */
class Space
{
  public:
    static constexpr uint32_t kDelayFloats = 131072;   // per channel, 2.73 s @ 48 kHz
    static constexpr float    kMaxDelaySec = 2.5f;

    void Init(float sr, float* plate_mem, float* dly_l, float* dly_r);
    void SetParams(int side, float amount, float modifier);
    /** Delay mode only: how much of the delay (input and echoes) also goes into
     *  the reverb, 0..1. 0 is a clean delay; 1 (default) is delay into reverb. */
    void SetDelayReverb(float send) { dly_rev_ = send < 0.0f ? 0.0f : (send > 1.0f ? 1.0f : send); }
    /** Delay repeats' tone, 0..1: dark to bright. 0.5 (default) is the original 5.5 kHz. */
    void SetDelayTone(float k);
    /** Delay stereo: 0 independent channels, 1 cross-feed (default), 2 ping-pong. */
    void SetDelayStereo(int mode) { stereo_ = mode < 0 ? 0 : (mode > 2 ? 2 : mode); }
    /** Reverb and delay outputs only, no dry (for a send / return). */
    void SetKillDry(bool k) { kill_dry_ = k; }
    /** Reverb pre-delay in seconds. Up to the plate's 12 ms built in; longer
     *  needs UsePreDelayMemory(). Default 12 ms. */
    void SetPreDelay(float sec);
    /** Extra memory for pre-delays past 12 ms (kPreDelayFloats floats). */
    void UsePreDelayMemory(float* mem) { pre_x_.Init(mem, kPreDelayFloats); has_pre_x_ = true; }
    static constexpr uint32_t kPreDelayFloats = 4608;   // 96 ms @ 48 kHz
    /** Reverb tone, 0..1: dark to bright. 0.5 (default) is the original voicing. */
    void SetReverbTone(float k);
    /** Tempo changes glide like tape. With `crossfade` the delay switches to
     *  the new time through a short crossfade instead (no pitch swoop): for
     *  changing subdivision. */
    void SetDelaySeconds(float s, bool crossfade = false);
    /** Reverb type: 0 plate, 1 shimmer (plate + octave up), 2 room (needs
     *  UseRoomMemory()). Shimmer needs the caller to pitch ShimmerSend() into
     *  ShimmerReturn() between blocks (see athanor.cpp). On a change between
     *  plate and room the old tail fades out over 100 ms first. */
    void SetReverbType(int t) { rev_type_ = t < 0 ? 0 : (t > 2 ? 2 : t); if (rev_type_ == 2 && !has_room_) rev_type_ = 0; }
    /** Shimmer and room memory are caller-provided; the room's must be
     *  Room::kMemFloats (fast internal RAM recommended). */
    void UseRoomMemory(float* mem) { room_.Init(sr_, mem); has_room_ = true; }
    float ShimmerRatio() const { return 2.0f; }
    /** Shimmer is on or still fading out: the caller should run its shifter. */
    bool  ShimmerActive() const { return rev_type_ == 1 || shim_g_.v > 1.0e-5f; }
    static constexpr std::size_t kMaxBlock = 256;
    /** The reverb tail (mono) from the last Process(). */
    const float* ShimmerSend() const { return shim_send_; }
    /** Fill with the pitched tail for the next Process() (one block later). */
    float* ShimmerReturn() { return shim_ret_; }
    /** `clean_l/r` (optional): the part of the input that is the untouched
     *  source. It's taken out of the dry path only (the sends still get it). */
    void Process(float* l, float* r, std::size_t n,
                 const float* clean_l = nullptr, const float* clean_r = nullptr);
    /** Peak of the wet (reverb + echo) output over the last Process(). */
    float WetPeak() const { return wet_peak_; }
    /** End the tails early: fade the wet out over `fade_s`, then clear the
     *  memory a small slice per block (cheap). Then TakeCleared() is true once. */
    void CutTails(float fade_s);
    /** Input back while still fading: fade the wet back in instead. */
    void CancelCut() { if (cut_state_ == 1) cut_dir_ = 1.0f; }
    bool Cutting() const { return cut_state_ != 0; }
    bool TakeCleared() { const bool c = cleared_; cleared_ = false; return c; }

  private:
    float wet_peak_ = 0.0f;
    float sr_ = 48000.0f;
    Plate plate_;
    DelayLine dl_[2];
    OnePoleLp dl_lp_[2];
    DcBlock   dl_dc_[2];
    OnePoleLp rev_hp_;
    float     dly_target_ = 18000.0f;
    Smooth    dly_time_;
    float     xf_old_ = 18000.0f;   // previous delay time, fading out
    float     xf_ = 0.0f;           // 1 -> 0 while crossfading
    float     xf_dec_ = 0.0f;
    float     xf_pend_ = 0.0f;      // a change that arrived mid-crossfade, applied when it ends
    bool      xf_has_pend_ = false;
    void      StartCrossfade(float target);

    Smooth rev_send_, dly_send_, dly_to_rev_, dry_, dly_fb_;
    float  t_rev_send_ = 0.0f, t_dly_send_ = 0.0f, t_dly_to_rev_ = 0.0f;
    float  t_dry_ = 1.0f, t_dly_fb_ = 0.0f;
    float  rev_decay_ = 0.6f;
    float  dly_rev_ = 1.0f;
    float  dly_hz_ = 5500.0f;
    int    stereo_ = 1;
    bool   kill_dry_ = false;
    float  tone_off_ = 0.0f;
    DelayLine pre_x_;
    bool      has_pre_x_ = false;
    uint32_t  pre_x_tap_ = 0;   // extra pre-delay past the plate's own, 0 = none
    int       rev_type_ = 0;
    Room      room_;
    bool      has_room_ = false;
    /* Type changes are sequential, so two reverbs never run at once: the old
     * one fades out (no new input), then the new one is cleared and starts. */
    int       cur_rev_ = 0;           // running: 0 plate, 1 room
    uint32_t  dly_quiet_ = 0;       // blocks the delay has been silent
    uint32_t  dly_zero_ = 0;        // zeros written to the delay lines in a row
    int       cut_state_ = 0;       // 0 running, 1 fading the wet out, 2 clearing
    float     cut_gain_ = 1.0f, cut_step_ = 0.0f, cut_dir_ = -1.0f;
    uint32_t  clear_region_ = 0, clear_pos_ = 0, clear_blocks_ = 0;
    bool      cleared_ = false;
    bool      ClearStep();
    void      FinishClear();
    float     sw_gain_ = 1.0f, sw_in_ = 1.0f, sw_step_ = 0.0f, sw_up_ = 0.0f;
    /* Tone beyond noon (noon: none of this runs). Delay: on the loop write.
     * Reverb: on the wet output, plus a low cut into it when bright. */
    bool      dtone_ = false, rtone_ = false;
    float     rtone_k_ = -1.0f, dtone_k_ = 0.5f;   // forces the first SetReverbTone()
    float     dlp_a_ = 1.0f, dhp_a_ = 0.0f, dlp_z_[2][2] = {}, dhp_z_[2] = {};
    float     rlp_a_ = 1.0f, rshelf_ = 0.0f, rshelf_a_ = 0.0f, rhp_a_ = 0.0f;
    float     rlp_z_[2][2] = {}, rshelf_z_[2] = {}, rhp_z_ = 0.0f;
    Smooth    shim_g_;
    OnePoleLp shim_lp_, shim_hp_;
    float     shim_env_ = 0.0f, shim_amt_ = 0.0f;
    float     shim_send_[kMaxBlock] = {};
    float     shim_ret_[kMaxBlock] = {};
    int    last_side_ = -1;
};

/** Final output safety: transparent below 0.8, soft knee above. */
inline float OutputLimit(float x)
{
    const float a = std::fabs(x);
    if (a <= 0.8f) return x;
    const float y = 0.8f + 0.2f * std::tanh((a - 0.8f) * 5.0f);
    return x < 0.0f ? -y : y;
}

/**
 * Stereo-linked peak limiter for the output. Turns the gain down instead of
 * reshaping the waveform, so loud reverb/delay peaks don't turn into
 * one-sided clipping crackle. Instant attack, ~120 ms release; both channels
 * share one gain so the stereo image doesn't lurch. The soft clip above only
 * catches what slips past (it never engages below 0.8 after limiting).
 */
struct Limiter
{
    float g = 1.0f, rel = 0.0f;
    float thr = 0.75f;
    void Init(float sr) { rel = 1.0f - std::exp(-1.0f / (0.12f * sr)); g = 1.0f; }
    inline void Process(float& l, float& r)
    {
        const float pk = std::fmax(std::fabs(l), std::fabs(r));
        const float want = (pk * g > thr) ? thr / pk : 1.0f;
        if (want < g) g = want;              // instant attack
        else          g += rel * (want - g); // smooth release
        l = OutputLimit(l * g);
        r = OutputLimit(r * g);
    }
};
} // namespace athanor
