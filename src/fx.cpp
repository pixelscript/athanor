/**
 * @file fx.cpp
 * @brief See fx.h.
 */
#include "fx.h"

#include <cstring>

namespace athanor {

namespace {
/* Unchanged up to `knee`, then bends smoothly toward `cap` (never past it). */
inline float SoftCap(float v, float knee, float cap)
{
    return v <= knee ? v : knee + (cap - knee) * std::tanh((v - knee) / (cap - knee));
}
constexpr float kShimGain  = 1.5f;                 // octave layer, ~half the note's level
constexpr float kShimBloom = 0.25f;                // how much of the tail is pitched again
constexpr float kShimLpHz = 3000.0f, kShimHpHz = 250.0f;   // loop band: dark, so octaves don't pierce
constexpr float kShimThr  = 0.12f;                 // loop level the follower holds to
constexpr float kShimAtk  = 0.01f, kShimRel = 0.0003f;
} // namespace

/* ═════════════════════════════════════════════════════════════════════════
 *  Plate
 * ═════════════════════════════════════════════════════════════════════════ */

namespace {
/* Bump allocator over the caller's block. */
struct Arena
{
    float*   base;
    uint32_t used, cap;
    float*   Take(uint32_t n)
    {
        if (used + n > cap) n = (cap > used) ? cap - used : 0;   // degrade, never overrun
        float* p = base + used;
        used += n;
        return p;
    }
};

void InitLine(DelayLine& d, Arena& a, uint32_t need)
{
    const uint32_t sz = need + 4;
    d.Init(a.Take(sz), sz);
}
} // namespace

void Plate::Clear()
{
    if (!mem_) return;
    std::memset(mem_, 0, kMemFloats * sizeof(float));
    bw_z_ = damp_z1_ = damp_z2_ = fb_l_ = fb_r_ = 0.0f;
}

void Plate::Init(float sr, float* mem)
{
    mem_   = mem;
    sr_    = sr;
    scale_ = sr / 29761.0f;
    Arena a{mem, 0, kMemFloats};
    auto S = [this](float n) { return (uint32_t)(n * scale_ + 0.5f); };

    pre_len_ = (uint32_t)(0.012f * sr);           // 12 ms pre-delay
    pre_tap_ = pre_len_;
    InitLine(pre_, a, pre_len_);

    const float in_lens[4] = {142.f, 107.f, 379.f, 277.f};
    for (int i = 0; i < 4; i++)
    {
        in_ap_[i].len = S(in_lens[i]);
        InitLine(in_ap_[i].d, a, in_ap_[i].len);
    }

    const float ap1[2] = {672.f, 908.f};
    const float d1[2]  = {4453.f, 4217.f};
    const float ap2[2] = {1800.f, 2656.f};
    const float d2[2]  = {3720.f, 3163.f};
    for (int i = 0; i < 2; i++)
    {
        len_ap1_[i] = ap1[i] * scale_;
        InitLine(tank_ap1_[i].d, a, (uint32_t)(len_ap1_[i] + 32.0f * scale_));
        len_d1_[i] = S(d1[i]);
        InitLine(tank_d1_[i], a, len_d1_[i]);
        tank_ap2_[i].len = S(ap2[i]);
        /* Dattorro's left output taps the first 1800-sample allpass at
         * 1913, past its own length. Size the line to cover the tap, or the
         * read wraps into the neighbouring buffer and clicks. */
        InitLine(tank_ap2_[i].d, a, (uint32_t)((i == 0 ? 1913.f : ap2[i]) * scale_ + 0.5f) + 8u);
        len_d2_[i] = S(d2[i]);
        InitLine(tank_d2_[i], a, len_d2_[i]);
    }

    /* Output taps (Dattorro table), left then right. */
    const float taps[14] = {266.f, 2974.f, 1913.f, 1996.f, 1990.f, 187.f, 1066.f,
                            353.f, 3627.f, 1228.f, 2673.f, 2111.f, 335.f, 121.f};
    for (int i = 0; i < 14; i++) tap_[i] = S(taps[i]);

    lfo_ph_  = 0.0f;
    lfo_inc_ = 0.6f / sr;   // ~0.6 Hz tank wander
    bw_z_ = damp_z1_ = damp_z2_ = fb_l_ = fb_r_ = 0.0f;
}

void Plate::Tick(float in, float& out_l, float& out_r)
{
    /* Input: pre-delay → bandwidth LP → four diffusers. */
    pre_.Write(in);
    float x = pre_.Tap(pre_tap_);
    bw_z_ += bw_ * (x - bw_z_);
    x = bw_z_;
    x = in_ap_[0].Tick(x, 0.75f);
    x = in_ap_[1].Tick(x, 0.75f);
    x = in_ap_[2].Tick(x, 0.625f);
    x = in_ap_[3].Tick(x, 0.625f);

    /* Tank modulation: two quadrature sine-ish LFOs (parabolic approx). */
    lfo_ph_ += lfo_inc_;
    if (lfo_ph_ >= 1.0f) lfo_ph_ -= 1.0f;
    auto tri = [](float p) { p -= std::floor(p); return 4.0f * std::fabs(p - 0.5f) - 1.0f; };
    const float exc = 12.0f * scale_;
    const float m0  = len_ap1_[0] + exc * tri(lfo_ph_);
    const float m1  = len_ap1_[1] + exc * tri(lfo_ph_ + 0.25f);

    const float dd1 = 0.70f;   // decay diffusion 1
    const float dd2 = 0.50f;   // decay diffusion 2

    /* Half A (fed by half B's tail). */
    float a = x + fb_r_;
    a = tank_ap1_[0].TickMod(a, -dd1, m0);
    tank_d1_[0].Write(a);
    a = tank_d1_[0].Tap(len_d1_[0]);
    damp_z1_ += (1.0f - damp_) * (a - damp_z1_);
    a = damp_z1_ * decay_;
    a = tank_ap2_[0].Tick(a, dd2);
    tank_d2_[0].Write(a);
    const float tail_a = tank_d2_[0].Tap(len_d2_[0]) * decay_;

    /* Half B (fed by half A's tail). */
    float b = x + fb_l_;
    b = tank_ap1_[1].TickMod(b, -dd1, m1);
    tank_d1_[1].Write(b);
    b = tank_d1_[1].Tap(len_d1_[1]);
    damp_z2_ += (1.0f - damp_) * (b - damp_z2_);
    b = damp_z2_ * decay_;
    b = tank_ap2_[1].Tick(b, dd2);
    tank_d2_[1].Write(b);
    const float tail_b = tank_d2_[1].Tap(len_d2_[1]) * decay_;

    fb_l_ = tail_a;   // A → B
    fb_r_ = tail_b;   // B → A

    float l = 0.0f, r = 0.0f;
    l += tank_d1_[0].Tap(tap_[0]);
    l += tank_d1_[0].Tap(tap_[1]);
    l -= tank_ap2_[0].d.Tap(tap_[2]);
    l += tank_d2_[0].Tap(tap_[3]);
    l -= tank_d1_[1].Tap(tap_[4]);
    l -= tank_ap2_[1].d.Tap(tap_[5]);
    l -= tank_d2_[1].Tap(tap_[6]);

    r += tank_d1_[1].Tap(tap_[7]);
    r += tank_d1_[1].Tap(tap_[8]);
    r -= tank_ap2_[1].d.Tap(tap_[9]);
    r += tank_d2_[1].Tap(tap_[10]);
    r -= tank_d1_[0].Tap(tap_[11]);
    r -= tank_ap2_[0].d.Tap(tap_[12]);
    r -= tank_d2_[0].Tap(tap_[13]);

    out_l = 0.35f * l;
    out_r = 0.35f * r;
}

/* ═════════════════════════════════════════════════════════════════════════
 *  Space
 * ═════════════════════════════════════════════════════════════════════════ */

namespace {
/* Cubic soft clip: linear-ish to ±0.5, saturates to ±1 at |x| = 1.5. */
inline float LoopClip(float x)
{
    x = Clamp(x, -1.5f, 1.5f);
    return x - (x * x * x) * (1.0f / 6.75f);
}
} // namespace

/* ── Room ──────────────────────────────────────────────────────────── */

namespace {
constexpr float kRoomLineMs[8] = {23.1f, 27.7f, 31.3f, 36.7f, 41.9f, 47.3f, 53.9f, 61.1f};
constexpr float kRoomErL[6]    = {4.3f, 7.9f, 11.3f, 16.1f, 21.7f, 28.9f};
constexpr float kRoomErR[6]    = {5.1f, 9.1f, 13.7f, 17.9f, 24.1f, 31.3f};
constexpr float kRoomErG[6]    = {0.80f, -0.62f, 0.50f, -0.40f, 0.31f, -0.24f};
constexpr float kRoomInj[8]    = {1.0f, -1.0f, 1.0f, 1.0f, -1.0f, 1.0f, -1.0f, -1.0f};
} // namespace

void Room::Init(float sr, float* mem)
{
    sr_  = sr;
    mem_ = mem;
    /* Lengths are set at up to 48 kHz so they always fit the memory. */
    const float fs = sr < 48000.0f ? sr : 48000.0f;
    auto samples = [&](float ms, uint32_t max) {
        uint32_t v = (uint32_t)(ms * 0.001f * fs);
        return v < 2u ? 2u : (v > max ? max : v);
    };
    float* p = mem;
    er_ = p; p += kErSize; erw_ = 0;
    for (int k = 0; k < 6; k++) { tap_l_[k] = samples(kRoomErL[k], kErSize - 1); tap_r_[k] = samples(kRoomErR[k], kErSize - 1); }
    const float diff_ms[2] = {3.1f, 7.3f};
    for (int k = 0; k < 2; k++) { diff_[k].buf = p; diff_[k].len = samples(diff_ms[k], 512); p += diff_[k].len; }
    for (int k = 0; k < 8; k++) { line_[k].buf = p; line_[k].len = samples(kRoomLineMs[k], 3000); p += line_[k].len; }
    Clear();
    SetDampingHz(5000.0f);
    rt_ = -1.0f;
    SetDecay(0.8f);
}

void Room::Clear()
{
    if (!mem_) return;
    std::memset(mem_, 0, kMemFloats * sizeof(float));
    for (int k = 0; k < 8; k++) { damp_[k] = 0.0f; line_[k].p = 0; }
    for (auto& d : diff_) d.p = 0;
}

void Room::SetDecay(float rt60)
{
    if (std::fabs(rt60 - rt_) < 1.0e-3f) return;
    rt_ = rt60;
    for (int k = 0; k < 8; k++) g_[k] = std::pow(10.0f, -3.0f * (float)line_[k].len / (rt60 * sr_));
}

void Room::Tick(float in, float& out_l, float& out_r)
{
    constexpr uint32_t m = kErSize - 1u;
    float el = 0.0f, er = 0.0f;
    for (int k = 0; k < 6; k++)
    {
        el += kRoomErG[k] * er_[(erw_ - tap_l_[k]) & m];
        er += kRoomErG[k] * er_[(erw_ - tap_r_[k]) & m];
    }
    er_[erw_] = in;
    erw_ = (erw_ + 1u) & m;

    /* Two allpass diffusers (g 0.6) on the way into the network. */
    float x = 0.5f * in + 0.25f * (el + er);
    for (auto& d : diff_)
    {
        const float z = d.buf[d.p];
        const float v = x + 0.6f * z;
        d.buf[d.p] = v;
        if (++d.p >= d.len) d.p = 0;
        x = z - 0.6f * v;
    }

    float dd[8], sum = 0.0f;
    for (int k = 0; k < 8; k++)
    {
        damp_[k] += damp_a_ * (line_[k].buf[line_[k].p] - damp_[k]);
        dd[k] = damp_[k] * g_[k];
        sum += dd[k];
    }
    sum *= 0.25f;   // Householder, N = 8
    for (int k = 0; k < 8; k++)
    {
        Ring& r = line_[k];
        r.buf[r.p] = dd[k] - sum + kRoomInj[k] * x;
        if (++r.p >= r.len) r.p = 0;
    }

    out_l = 1.25f * el + 1.1f * (dd[0] - dd[2] + dd[4] - dd[6]);
    out_r = 1.25f * er + 1.1f * (dd[1] - dd[3] + dd[5] - dd[7]);
}

void Space::Init(float sr, float* plate_mem, float* dly_l, float* dly_r)
{
    sr_ = sr;
    plate_.Init(sr, plate_mem);
    rev_hp_.SetHz(150.0f, sr);
    plate_.SetDecay(0.6f);
    plate_.SetDamping(0.3f);
    dl_[0].Init(dly_l, kDelayFloats);
    dl_[1].Init(dly_r, kDelayFloats);
    dly_zero_ = kDelayFloats;   // Init zeroes the lines
    for (int i = 0; i < 2; i++)
    {
        dl_lp_[i].SetHz(5500.0f, sr);
        dl_dc_[i].r = 1.0f - 2.0f * kPi * 60.0f / sr;   // ~60 Hz HP in the loop
    }
    dly_target_ = 0.375f * sr;
    /* Delay time glides (~120 ms) so clock changes sound like tape, not clicks. */
    dly_time_.Init(dly_target_, 1.0f - std::exp(-1.0f / (0.12f * sr)));
    xf_     = 0.0f;
    xf_dec_ = 1.0f / (0.06f * sr);   // 60 ms crossfade between subdivisions

    const float k = 1.0f - std::exp(-1.0f / (0.01f * sr));   // 10 ms
    rev_send_.Init(0.0f, k);
    dly_send_.Init(0.0f, k);
    dly_to_rev_.Init(0.0f, k);
    dry_.Init(1.0f, k);
    dly_fb_.Init(0.0f, k);
    shim_g_.Init(0.0f, 1.0f - std::exp(-1.0f / (0.05f * sr)));
    sw_step_ = 1.0f / (0.1f * sr);   // 100 ms type-change fade out
    sw_up_   = 1.0f / (0.03f * sr);  // then 30 ms in
    cur_rev_ = 0;
    sw_gain_ = 1.0f;
    shim_lp_.SetHz(kShimLpHz, sr);
    shim_hp_.SetHz(kShimHpHz, sr);
}

void Space::SetDelaySeconds(float s, bool crossfade)
{
    /* Too-long clocks halve until they fit the buffer. */
    while (s > kMaxDelaySec) s *= 0.5f;
    if (s < 0.02f) s = 0.02f;
    const float target = s * sr_;
    if (xf_has_pend_)
    {
        /* A change is already waiting for the running crossfade to finish:
         * just keep its destination up to date. */
        xf_pend_ = target;
        return;
    }
    if (crossfade && target != dly_target_)
    {
        if (xf_ > 0.0f)
        {
            /* Still crossfading from the last change. Restarting now would
             * drop a tap that is still audible (a click), so queue this one. */
            xf_pend_     = target;
            xf_has_pend_ = true;
            return;
        }
        StartCrossfade(target);
        return;
    }
    dly_target_ = target;
}

/* Keep reading the old time while it fades out; the new tap starts at the new
 * time straight away (no glide, so no pitch swoop). */
void Space::StartCrossfade(float target)
{
    xf_old_     = dly_time_.v;
    xf_         = 1.0f;
    dly_time_.v = target;
    dly_target_ = target;
}


void Space::SetParams(int side, float amount, float modifier)
{
    amount   = Clamp(amount, 0.0f, 1.0f);
    modifier = Clamp(modifier, 0.0f, 1.0f);
    const float engage = Clamp(amount / 0.06f, 0.0f, 1.0f);

    /* Sends: the amount fades the signal INTO the effects. Returns are always
     * open, so when you snap back to the deadband the tails ring out. */
    t_rev_send_   = (side < 0) ? engage * amount : (side > 0) ? engage * amount * dly_rev_ : 0.0f;
    t_dly_send_   = (side > 0)  ? engage * amount : 0.0f;
    t_dry_        = kill_dry_ ? 0.0f : (side != 0) ? 1.0f - 0.65f * amount * amount : 1.0f;

    /* The modifier keeps following the last side used, even from the
     * deadband, so you can shape the tail while it decays. */
    if (side != 0) last_side_ = side;

    if (last_side_ < 0)
    {
        rev_decay_     = SoftCap(0.30f + 0.67f * modifier, 0.65f, 0.83f);   // as before, top capped (~6.5 s)
        t_dly_fb_      = 0.0f;
        t_dly_to_rev_  = 0.0f;
        plate_.SetDamping(0.25f + tone_off_);
    }
    else
    {
        rev_decay_     = SoftCap(0.40f + 0.45f * modifier, 0.65f, 0.80f);
        t_dly_fb_      = SoftCap(0.98f * modifier, 0.60f, 0.82f);   // as before to ~60%, then capped
        t_dly_to_rev_  = dly_rev_;                   // 0: clean delay
        plate_.SetDamping(0.40f + tone_off_);
    }
    plate_.SetDecay(rev_decay_);
    shim_amt_ = kShimGain;
    if (has_room_)
    {
        const float x = Clamp((rev_decay_ - 0.30f) / 0.53f, 0.0f, 1.0f);
        room_.SetDecay(0.25f * std::pow(12.0f, x));   // 0.25 .. 3 s
    }
}

namespace {
inline float OnePoleA(float hz, float sr) { return 1.0f - std::exp(-2.0f * kPi * hz / sr); }
} // namespace

void Space::SetDelayTone(float k)
{
    k = Clamp(k, 0.0f, 1.0f);
    if (k == dtone_k_) return;
    dtone_k_ = k;
    float hz = 5500.0f * std::exp2((k - 0.5f) * 4.0f);   // ~1.4 kHz .. top of the band
    if (hz > 0.45f * sr_) hz = 0.45f * sr_;
    dly_hz_ = hz;
    for (int i = 0; i < 2; i++) dl_lp_[i].SetHz(hz, sr_);
    /* Past noon, more on what enters the line (first echo too): dark adds
     * a two-pole low-pass down to 600 Hz, bright a low cut up to 900 Hz. */
    dtone_ = (k != 0.5f);
    const float u = 2.0f * std::fabs(k - 0.5f);
    dlp_a_ = (k < 0.5f) ? OnePoleA(5500.0f * std::exp2(-u * 3.2f), sr_) : 1.0f;
    dhp_a_ = (k > 0.5f) ? OnePoleA(900.0f * u * std::sqrt(u), sr_) : 0.0f;
}

void Space::SetReverbTone(float k)
{
    k = Clamp(k, 0.0f, 1.0f);
    if (k == rtone_k_) return;
    rtone_k_ = k;
    tone_off_ = (0.5f - k) * 0.6f;
    rtone_ = (k != 0.5f);
    const float u = 2.0f * std::fabs(k - 0.5f);
    /* Dark: two-pole low-pass on the wet, 20 kHz down to ~900 Hz.
     * Bright: up to +8 dB shelf above ~3 kHz and a low cut up to 750 Hz. */
    rlp_a_    = (k < 0.5f) ? OnePoleA(20000.0f * std::exp2(-u * 4.47f), sr_) : 1.0f;
    rshelf_   = (k > 0.5f) ? 1.5f * u : 0.0f;
    rshelf_a_ = OnePoleA(3000.0f, sr_);
    rhp_a_    = (k > 0.5f) ? OnePoleA(150.0f + 600.0f * u, sr_) : 0.0f;
    room_.SetDampingHz(5000.0f * std::exp2((k - 0.5f) * 3.0f));
}

void Space::SetPreDelay(float sec)
{
    const float max_sec = has_pre_x_ ? 0.1f : 0.012f;
    if (sec < 0.0f) sec = 0.0f;
    if (sec > max_sec) sec = max_sec;
    const uint32_t s    = (uint32_t)std::lround(sec * sr_);
    const uint32_t own  = plate_.MaxPreDelaySamples();
    plate_.SetPreDelaySamples(s < own ? s : own);
    pre_x_tap_ = (has_pre_x_ && s > own) ? s - own : 0u;
}


void Space::CutTails(float fade_s)
{
    if (cut_state_ != 0) return;
    cut_state_ = 1;
    cut_gain_  = 1.0f;
    cut_dir_   = -1.0f;
    cut_step_  = 1.0f / (fade_s * sr_ + 1.0f);
}

/* One 4 KB slice of the clear per block, small so it never adds a CPU spike
 * (a big memset, in SDRAM especially, would also flush the cache). Delay
 * lines already written silent are skipped. At least 128 blocks, so the
 * caller's shimmer shifter is flushed too. */
bool Space::ClearStep()
{
    struct Region { float* p; uint32_t n; uint32_t slice; };
    const bool dly_silent = dly_zero_ >= kDelayFloats;
    const Region regions[] = {
        {plate_.Mem(), Plate::kMemFloats, 1024},
        {has_room_ ? room_.Mem() : nullptr, Room::kMemFloats, 1024},
        {dly_silent ? nullptr : dl_[0].buf, dl_[0].size, 1024},
        {dly_silent ? nullptr : dl_[1].buf, dl_[1].size, 1024},
        {has_pre_x_ ? pre_x_.buf : nullptr, pre_x_.size, 1024},
    };
    constexpr uint32_t kRegions = sizeof(regions) / sizeof(regions[0]);
    while (clear_region_ < kRegions)
    {
        const Region& g = regions[clear_region_];
        if (!g.p || clear_pos_ >= g.n) { clear_region_++; clear_pos_ = 0; continue; }
        const uint32_t take = (g.n - clear_pos_ < g.slice) ? g.n - clear_pos_ : g.slice;
        std::memset(g.p + clear_pos_, 0, take * sizeof(float));
        clear_pos_ += take;
        break;   // one slice a block
    }
    return clear_region_ >= kRegions && ++clear_blocks_ >= 128u;
}

void Space::FinishClear()
{
    plate_.ResetState();
    if (has_room_) room_.ResetState();
    for (int c = 0; c < 2; c++) { dl_lp_[c].z = 0.0f; dl_dc_[c].x1 = dl_dc_[c].y1 = 0.0f; dlp_z_[c][0] = dlp_z_[c][1] = dhp_z_[c] = 0.0f;
                                  rlp_z_[c][0] = rlp_z_[c][1] = rshelf_z_[c] = 0.0f; }
    rev_hp_.z = rhp_z_ = 0.0f;
    shim_lp_.z = shim_hp_.z = shim_env_ = 0.0f;
    shim_g_.v = 0.0f;
    for (std::size_t i = 0; i < kMaxBlock; i++) shim_send_[i] = shim_ret_[i] = 0.0f;
    xf_ = 0.0f;
    dly_quiet_ = 0;
    clear_region_ = clear_pos_ = clear_blocks_ = 0;
    cut_state_ = 0;
    cut_gain_  = 1.0f;
    cleared_   = true;
}

void Space::Process(float* l, float* r, std::size_t n, const float* clean_l, const float* clean_r)
{
    if (cut_state_ == 2)
    {
        /* Clearing: dry only, nothing goes in, a slice of memory per block. */
        for (std::size_t i = 0; i < n; i++)
        {
            const float dry = dry_.Tick(t_dry_);
            l[i] = (clean_l ? l[i] - clean_l[i] : l[i]) * dry;
            r[i] = (clean_r ? r[i] - clean_r[i] : r[i]) * dry;
        }
        for (std::size_t i = 0; i < kMaxBlock; i++) shim_send_[i] = 0.0f;
        wet_peak_ = 0.0f;
        if (ClearStep()) FinishClear();
        return;
    }

    float pk = 0.0f, dpk = 0.0f;
    /* Delay unused (no send, echoes died away): skip it, writing silence so
     * nothing stale comes back when it's used again. */
    const bool dly_idle = t_dly_send_ == 0.0f && dly_send_.v < 1.0e-6f && xf_ == 0.0f && dly_quiet_ > 0u;
    for (std::size_t i = 0; i < n; i++)
    {
        const float rs  = rev_send_.Tick(t_rev_send_);
        const float ds  = dly_send_.Tick(t_dly_send_);
        const float dtr = dly_to_rev_.Tick(t_dly_to_rev_);
        const float dry = dry_.Tick(t_dry_);
        const float fb  = dly_fb_.Tick(t_dly_fb_);
        float dt = dly_time_.Tick(dly_target_);
        if (dt > (float)(kDelayFloats - 4)) dt = (float)(kDelayFloats - 4);
        float yl = 0.0f, yr = 0.0f;
        if (dly_idle)
        {
            dl_[0].Write(0.0f);
            dl_[1].Write(0.0f);
            if (dly_zero_ < kDelayFloats) dly_zero_++;
        }
        else
        {
        /* Stereo delay, 25% cross-feed in the loop for width. */
        yl = dl_[0].TapF(dt);
        yr = dl_[1].TapF(dt);
        if (xf_ > 0.0f)
        {
            const float g = xf_ * xf_ * (3.0f - 2.0f * xf_);   // smooth old-tap weight
            yl += g * (dl_[0].TapF(xf_old_) - yl);
            yr += g * (dl_[1].TapF(xf_old_) - yr);
            xf_ -= xf_dec_;
            if (xf_ <= 0.0f)
            {
                xf_ = 0.0f;
                if (xf_has_pend_)
                {
                    xf_has_pend_ = false;
                    if (xf_pend_ != dly_target_) StartCrossfade(xf_pend_);
                }
            }
        }
        /* The loop: 25% cross-feed for width (default), none (independent
         * channels), or a full swap with the input sent left (ping-pong). */
        float fl, fr, inl = l[i] * ds, inr = r[i] * ds;
        if (stereo_ == 1)
        {
            fl = dl_dc_[0].Tick(dl_lp_[0].Tick(0.75f * yl + 0.25f * yr));
            fr = dl_dc_[1].Tick(dl_lp_[1].Tick(0.75f * yr + 0.25f * yl));
        }
        else if (stereo_ == 0)
        {
            fl = dl_dc_[0].Tick(dl_lp_[0].Tick(yl));
            fr = dl_dc_[1].Tick(dl_lp_[1].Tick(yr));
        }
        else
        {
            fl = dl_dc_[0].Tick(dl_lp_[0].Tick(yr));
            fr = dl_dc_[1].Tick(dl_lp_[1].Tick(yl));
            inl = (l[i] + r[i]) * ds;
            inr = 0.0f;
        }
        float vl = inl + fl * fb, vr = inr + fr * fb;
        if (dtone_)
        {
            float* v[2] = {&vl, &vr};
            for (int c = 0; c < 2; c++)
            {
                float x = *v[c];
                dlp_z_[c][0] += dlp_a_ * (x - dlp_z_[c][0]);
                dlp_z_[c][1] += dlp_a_ * (dlp_z_[c][0] - dlp_z_[c][1]);
                x = dlp_z_[c][1];
                dhp_z_[c] += dhp_a_ * (x - dhp_z_[c]);
                *v[c] = x - dhp_z_[c];
            }
        }
        const float wl0 = LoopClip(vl), wr0 = LoopClip(vr);
        dl_[0].Write(wl0);
        dl_[1].Write(wr0);
        dly_zero_ = (wl0 == 0.0f && wr0 == 0.0f) ? (dly_zero_ < kDelayFloats ? dly_zero_ + 1u : dly_zero_) : 0u;
        dpk = std::fmax(dpk, std::fabs(yl) + std::fabs(yr));
        }

        /* Plate: mono-summed send plus the echoes (in delay mode). */
        float rin = 0.5f * (l[i] + r[i]) * rs + 0.25f * (yl + yr) * dtr;
        rin -= rev_hp_.Tick(rin);   // low cut into the plate: no boomy build-up
        if (rtone_) { rhp_z_ += rhp_a_ * (rin - rhp_z_); rin -= rhp_z_; }
        if (has_pre_x_)
        {
            pre_x_.Write(rin);                      // always fed: no stale audio on change
            if (pre_x_tap_) rin = pre_x_.Tap(pre_x_tap_);
        }
        /* Shimmer: the tail, pitched up a block ago, back into the plate.
         * Less gain at long decays, and a level follower, keep it bounded. */
        const bool  blk = i < kMaxBlock;
        const float g   = shim_g_.Tick(rev_type_ == 1 ? 1.0f : 0.0f);
        /* Plate <-> room: fade the running one out with no new input, then
         * clear the other and start it. Never both at once. */
        if ((rev_type_ == 2 ? 1 : 0) != cur_rev_)
        {
            rin = 0.0f;
            sw_gain_ -= sw_step_;
            if (sw_gain_ <= 0.0f)
            {
                cur_rev_ ^= 1;
                if (cur_rev_) room_.Clear(); else plate_.Clear();
                sw_gain_ = 1.0f;
                sw_in_   = 0.0f;
            }
        }
        else if (sw_in_ < 1.0f)
        {
            /* The new one's input fades in (~30 ms): an abrupt start would
             * echo as a click at every reflection. */
            sw_in_ += sw_up_;
            if (sw_in_ > 1.0f) sw_in_ = 1.0f;
            rin *= sw_in_;
        }
        const bool room = cur_rev_ == 1;
        float pin = rin;
        if (g > 0.0f && blk)
        {
            float s = shim_lp_.Tick(shim_ret_[i]);
            s -= shim_hp_.Tick(s);
            const float a = std::fabs(s);
            shim_env_ += (a > shim_env_ ? kShimAtk : kShimRel) * (a - shim_env_);
            const float duck = shim_env_ > kShimThr ? kShimThr / shim_env_ : 1.0f;
            pin += LoopClip(s * g * duck * shim_amt_);
        }
        float rl, rr;
        if (room) room_.Tick(rin, rl, rr);
        else      plate_.Tick(pin, rl, rr);
        if (sw_gain_ < 1.0f) { rl *= sw_gain_; rr *= sw_gain_; }
        /* Shimmer source: mostly what goes into the plate (one clean octave
         * layer), plus a little of its tail for bloom, so octaves don't stack. */
        if (blk) shim_send_[i] = rin + kShimBloom * 0.5f * (rl + rr);
        if (rtone_)
        {
            float* v[2] = {&rl, &rr};
            for (int c = 0; c < 2; c++)
            {
                float x = *v[c];
                rlp_z_[c][0] += rlp_a_ * (x - rlp_z_[c][0]);
                rlp_z_[c][1] += rlp_a_ * (rlp_z_[c][0] - rlp_z_[c][1]);
                x = rlp_z_[c][1];
                rshelf_z_[c] += rshelf_a_ * (x - rshelf_z_[c]);
                *v[c] = x + rshelf_ * (x - rshelf_z_[c]);
            }
        }

        float wl = 0.6f * yl + rl;
        float wr = 0.6f * yr + rr;
        if (cut_state_ == 1)
        {
            cut_gain_ += cut_dir_ * cut_step_;
            if (cut_gain_ < 0.0f) cut_gain_ = 0.0f;
            if (cut_gain_ >= 1.0f) { cut_gain_ = 1.0f; cut_state_ = 0; }   // cancelled
            wl *= cut_gain_;
            wr *= cut_gain_;
        }
        pk = std::fmax(pk, std::fmax(std::fabs(wl), std::fabs(wr)));
        const float xl = clean_l ? l[i] - clean_l[i] : l[i];
        const float xr = clean_r ? r[i] - clean_r[i] : r[i];
        l[i] = xl * dry + wl;
        r[i] = xr * dry + wr;
    }
    wet_peak_ = pk;
    if (!dly_idle) dly_quiet_ = (dpk < 1.0e-5f) ? dly_quiet_ + 1u : 0u;
    if (cut_state_ == 1 && cut_gain_ <= 0.0f) cut_state_ = 2;   // faded: clear from the next block
}

} // namespace athanor
