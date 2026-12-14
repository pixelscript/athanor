// Host-side sanity test for Athanor DSP (no hardware).
#include <cstdio>
#include <cmath>
#include <vector>
#include <cstdlib>
#include <unistd.h>
#include "fx.h"
#include "drive.h"
#include "age.h"
#include "modfx.h"
#include "stretch_engine.h"
#include "shifter.h"
#include <chrono>
#include <algorithm>
#include "clock_in.h"
using namespace athanor;
static float plate[Plate::kMemFloats], dl[Space::kDelayFloats], dr[Space::kDelayFloats];
static const float SR=48000;
// drum-ish test signal: decaying noise bursts every 0.5 s + a tone
static float Sig(long n){ double t=n/SR; double ph=fmod(t,0.5); float burst=(float)exp(-ph*30)*((rand()/(float)RAND_MAX)*2-1)*0.6f;
  return burst + 0.2f*sinf(2*kPi*220*t)*(float)exp(-fmod(t,1.0)*2); }
struct Stats{double rms=0,peak=0;long n=0;bool bad=false; void add(float x){ if(!std::isfinite(x))bad=true; rms+=x*x; peak=fmax(peak,fabs(x)); n++;} void print(const char*s){printf("%-34s rms %.3f peak %.3f %s\n",s,sqrt(rms/n),peak,bad?"NAN!":"");}};
int main(){
  StretchEngine st; st.Init(SR); Drive dv; dv.Init(SR); static float am[2*Age::kWowFloats], cm[2*ChorusTrem::kFloats], pm[2*PhaserFlanger::kFloats]; Age ag; ag.Init(SR,am); static ChorusTrem ct; ct.Init(SR,cm); static PhaserFlanger pf; pf.Init(SR,pm); Space sp; sp.Init(SR,plate,dl,dr);
  const int B=64; float il[B],ir[B],ol[B],orr[B];
  long n=0;
  auto run=[&](const char* name,float seconds,auto setup,int stage){
    Stats s; Stats in;
    for(long b=0;b<(long)(seconds*SR/B);b++){
      setup();
      for(int i=0;i<B;i++){ il[i]=ir[i]=Sig(n++); in.add(il[i]); }
      if(stage==0){ st.Process(il,ir,ol,orr,B); }
      else { for(int i=0;i<B;i++){ol[i]=il[i];orr[i]=ir[i];} if(stage==1) dv.Process(ol,orr,B); else if(stage==2) sp.Process(ol,orr,B); else if(stage==3) ag.Process(ol,orr,B); else if(stage==4) ct.Process(ol,orr,B); else pf.Process(ol,orr,B); }
      for(int i=0;i<B;i++){ s.add(OutputLimit(ol[i])); s.add(OutputLimit(orr[i])); }
    }
    s.print(name);
  };
  printf("input reference: "); { Stats s; for(long i=0;i<SR*2;i++) s.add(Sig(i)); s.print(""); }
  run("stretch 1.0 (realtime)",3,[&]{st.SetStretch(1);},0);
  run("stretch 0.5 slow",4,[&]{st.SetStretch(0.5f);},0);
  run("stretch 0.0 freeze",3,[&]{st.SetStretch(0.0f);},0);
  st.Resync();
  run("stretch 2.0 speed (lag .5s)",4,[&]{st.SetGrainLeash(160); st.SetStretch(2); st.SetSpeedLagSamples(0.5*SR);},0);
  run("stretch 4.0 speed (lag 1.5s)",4,[&]{st.SetGrainLeash(40); st.SetStretch(4); st.SetSpeedLagSamples(1.5*SR);},0);
  run("stretch sweep 0..4",6,[&]{static float p=0; p+=0.0005f; float s=2+2*sinf(p); st.SetStretch(s); st.SetSpeedLagSamples((s>1?s-1:0)*0.5*SR);},0);
  printf("slices: %u\n", st.SliceCount());
  const char* L[3]={"sat","dist","fuzz"};
  for(int lv=0;lv<3;lv++) for(int sd=-1;sd<=1;sd+=2) for(float a: {0.3f,1.0f}){
    char nm[64]; snprintf(nm,64,"drive %s %s a=%.1f",L[lv],sd<0?"analog":"digital",a);
    run(nm,0.7f,[&]{dv.SetParams(lv,sd,a,0.5f);},1); }
  run("drive neutral",0.5f,[&]{dv.SetParams(2,0,0,0.5f);},1);
  run("age neutral",0.5f,[&]{ag.SetParams(0,0,0);},3);
  run("tape a=.5 m=0",1,[&]{ag.SetParams(-1,0.5f,0);},3);
  run("tape a=1 m=1",1,[&]{ag.SetParams(-1,1,1);},3);
  run("vinyl a=.5 m=0",1,[&]{ag.SetParams(1,0.5f,0);},3);
  run("vinyl a=1 m=1",1,[&]{ag.SetParams(1,1,1);},3);
  { Stats s; ag.SetParams(1,1,1); for(int b=0;b<SR/B;b++){ for(int i=0;i<B;i++)ol[i]=orr[i]=0; ag.Process(ol,orr,B); for(int i=0;i<B;i++) s.add(ol[i]); } s.print("vinyl noise floor (silence in)"); }
  run("age -> neutral",0.5f,[&]{ag.SetParams(0,0,0);},3);
  run("chorus a=.7 2Hz",1,[&]{ct.SetParams(-1,0.7f,{2.0f,0},0);},4);
  run("trem a=1 6Hz",1,[&]{ct.SetParams(1,1,{6.0f,0},0);},4);
  run("trem clocked 2/edge",1,[&]{static uint32_t e=0,k=0; if(++k%375==0) e++; ct.SetParams(1,0.8f,{4.0f,2.0f},e);},4);
  run("chorus/trem neutral",0.5f,[&]{ct.SetParams(0,0,{1,0},0);},4);
  run("phaser a=1 .5Hz",1,[&]{pf.SetParams(-1,1,{0.5f,0},0);},5);
  run("flanger a=1 .3Hz",1,[&]{pf.SetParams(1,1,{0.3f,0},0);},5);
  run("phaser/flanger neutral",0.5f,[&]{pf.SetParams(0,0,{1,0},0);},5);
  run("space neutral",1,[&]{sp.SetParams(0,0,0.5f);},2);
  run("space reverb 0.6 fb .5",3,[&]{sp.SetParams(-1,0.6f,0.5f);},2);
  run("space reverb 1.0 fb 1",6,[&]{sp.SetParams(-1,1,1);},2);
  run("space -> neutral tail",2,[&]{sp.SetParams(0,0,1);},2);
  run("space delay 0.6 fb .6",4,[&]{sp.SetDelaySeconds(0.25f); sp.SetParams(1,0.6f,0.6f);},2);
  run("space delay 1.0 fb 1.0",8,[&]{sp.SetDelaySeconds(0.3f); sp.SetParams(1,1,1);},2);
  run("space delay clock 3s(halved)",3,[&]{sp.SetDelaySeconds(3.0f); sp.SetParams(1,1,0.9f);},2);
  // silence after max feedback: does it blow up?
  { Stats s; sp.SetParams(1,1,1); for(int b=0;b<SR*10/B;b++){ for(int i=0;i<B;i++){ol[i]=orr[i]=0;} sp.Process(ol,orr,B); for(int i=0;i<B;i++) s.add(ol[i]); } s.print("space fb=1, 10s silence"); }
}

// ── Delay into reverb send (SetDelayReverb) ─────────────────────────────────
// Real checks (the run() lines above only print). Exits non-zero on failure.
static int g_fail = 0;
static void Check(bool ok, const char* what) { printf("  %s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) g_fail++; }
static float pl2[Plate::kMemFloats], dl2[Space::kDelayFloats], dr2[Space::kDelayFloats];
static float pl3[Plate::kMemFloats], dl3[Space::kDelayFloats], dr3[Space::kDelayFloats];

// Settle `sp` at (side, amount, fb), then feed an impulse and return `secs` of output (left).
static std::vector<float> Impulse(Space& sp, int side, float amount, float fb, float delay_s, float secs)
{
  const int B = 64; float l[B], r[B];
  sp.SetDelaySeconds(delay_s);
  for (int b = 0; b < (int)(0.5f * SR / B); b++) { sp.SetParams(side, amount, fb); for (int i = 0; i < B; i++) l[i] = r[i] = 0; sp.Process(l, r, B); }
  std::vector<float> out;
  for (int b = 0; b < (int)(secs * SR / B); b++) {
    sp.SetParams(side, amount, fb);
    for (int i = 0; i < B; i++) l[i] = r[i] = (b == 0 && i == 0) ? 1.0f : 0.0f;
    sp.Process(l, r, B);
    out.insert(out.end(), l, l + B);
  }
  return out;
}
static double Energy(const std::vector<float>& x, float t0, float t1)
{ double e = 0; for (long i = (long)(t0 * SR); i < (long)(t1 * SR) && i < (long)x.size(); i++) e += (double)x[i] * x[i]; return e; }

__attribute__((destructor)) static void DelayReverbChecks()
{
  printf("delay into reverb send\n");
  { // default must equal an explicit 1.0 (today's sound), sample for sample
    Space a; a.Init(SR, pl2, dl2, dr2); Space b; b.Init(SR, pl3, dl3, dr3); b.SetDelayReverb(1.0f);
    auto ya = Impulse(a, +1, 0.8f, 0.6f, 0.1f, 1.0f), yb = Impulse(b, +1, 0.8f, 0.6f, 0.1f, 1.0f);
    bool same = true; for (size_t i = 0; i < ya.size(); i++) same = same && ya[i] == yb[i];
    Check(same, "default send is 100%: delay mode sounds exactly as before");
  }
  { // 0%: a clean delay. Between the echo at 100 ms and the next at 200 ms there is nothing.
    Space a; a.Init(SR, pl2, dl2, dr2);                          // 100%
    Space b; b.Init(SR, pl3, dl3, dr3); b.SetDelayReverb(0.0f);   // 0%
    auto ya = Impulse(a, +1, 0.8f, 0.5f, 0.1f, 0.5f), yb = Impulse(b, +1, 0.8f, 0.5f, 0.1f, 0.5f);
    const double ga = Energy(ya, 0.13f, 0.19f), gb = Energy(yb, 0.13f, 0.19f);
    printf("    energy between echoes: 100%% %.3g, 0%% %.3g\n", ga, gb);
    Check(ga > 1e-4, "100%: reverb fills the space between echoes");
    Check(gb < 1e-4 * ga, "0%: nothing between echoes (no reverb)");
    const double e1 = Energy(yb, 0.095f, 0.125f), e2 = Energy(yb, 0.195f, 0.225f);
    printf("    0%%: echo 1 %.3g, echo 2 %.3g\n", e1, e2);
    Check(e1 > 1e-3 && e2 > 0.05 * e1 && e2 < e1, "0%: echoes repeat and fade with FEEDBACK");
    auto yc = Impulse(b, +1, 0.8f, 0.0f, 0.1f, 0.5f);
    Check(Energy(yc, 0.195f, 0.225f) < 1e-3 * Energy(yc, 0.095f, 0.125f), "0%: FEEDBACK at zero gives one echo");
  }
  { // the reverb side ignores the setting
    Space a; a.Init(SR, pl2, dl2, dr2);
    Space b; b.Init(SR, pl3, dl3, dr3); b.SetDelayReverb(0.0f);
    auto ya = Impulse(a, -1, 0.8f, 0.6f, 0.1f, 1.0f), yb = Impulse(b, -1, 0.8f, 0.6f, 0.1f, 1.0f);
    bool same = true; for (size_t i = 0; i < ya.size(); i++) same = same && ya[i] == yb[i];
    Check(same, "reverb side is unchanged by the setting");
  }
  printf(g_fail ? "delay into reverb FAILED (%d)\n" : "delay into reverb OK\n", g_fail);
  if (g_fail) { fflush(stdout); _exit(1); }
}

// ── Settings pages (delay tone/stereo, kill dry, pre-delay, reverb tone, noise, clock) ──
static float pre4[Space::kPreDelayFloats], pre5[Space::kPreDelayFloats];
static double HfEnergy(const std::vector<float>& x, float t0, float t1)
{ double e = 0; for (long i = (long)(t0 * SR) + 1; i < (long)(t1 * SR) && i < (long)x.size(); i++) { double d = x[i] - x[i-1]; e += d * d; } return e; }
// Impulse into one side only; returns left and right.
static void ImpulseLR(Space& sp, int side, float amount, float fb, float delay_s, float secs, bool left_only,
                      std::vector<float>& L, std::vector<float>& R)
{
  const int B = 64; float l[B], r[B];
  sp.SetDelaySeconds(delay_s);
  for (int b = 0; b < (int)(0.5f * SR / B); b++) { sp.SetParams(side, amount, fb); for (int i = 0; i < B; i++) l[i] = r[i] = 0; sp.Process(l, r, B); }
  L.clear(); R.clear();
  for (int b = 0; b < (int)(secs * SR / B); b++) {
    sp.SetParams(side, amount, fb);
    for (int i = 0; i < B; i++) { l[i] = (b == 0 && i == 0) ? 1.0f : 0.0f; r[i] = left_only ? 0.0f : l[i]; }
    sp.Process(l, r, B);
    L.insert(L.end(), l, l + B); R.insert(R.end(), r, r + B);
  }
}
// Onset: first sample after t0 whose magnitude exceeds 1% of the window's peak.
static float Onset(const std::vector<float>& x, float t0, float t1)
{ double pk = 0; for (long i = (long)(t0*SR); i < (long)(t1*SR); i++) pk = fmax(pk, fabs(x[i]));
  for (long i = (long)(t0*SR); i < (long)(t1*SR); i++) if (fabs(x[i]) > 0.01 * pk) return i / SR; return -1; }

__attribute__((destructor(200))) static void SettingsChecks()
{
  printf("settings pages\n");
  std::vector<float> L, R, L2, R2;
  { // attaching pre-delay memory at the default (12 ms) changes nothing
    Space a; a.Init(SR, pl2, dl2, dr2); Space b; b.Init(SR, pl3, dl3, dr3); b.UsePreDelayMemory(pre4); b.SetPreDelay(0.012f);
    auto ya = Impulse(a, -1, 0.8f, 0.6f, 0.1f, 1.0f), yb = Impulse(b, -1, 0.8f, 0.6f, 0.1f, 1.0f);
    bool same = true; for (size_t i = 0; i < ya.size(); i++) same = same && ya[i] == yb[i];
    Check(same, "pre-delay 12 ms (default) with extra memory: unchanged");
  }
  { // delay tone: dark repeats have less top than bright ones
    Space a; a.Init(SR, pl2, dl2, dr2); a.SetDelayReverb(0); a.SetDelayTone(0.0f);
    Space b; b.Init(SR, pl3, dl3, dr3); b.SetDelayReverb(0); b.SetDelayTone(1.0f);
    // the tone filter is in the feedback path: the second echo is the first filtered one
    auto ya = Impulse(a, +1, 0.8f, 0.6f, 0.1f, 0.3f), yb = Impulse(b, +1, 0.8f, 0.6f, 0.1f, 0.3f);
    const double ra = HfEnergy(ya, 0.19f, 0.23f) / Energy(ya, 0.19f, 0.23f), rb = HfEnergy(yb, 0.19f, 0.23f) / Energy(yb, 0.19f, 0.23f);
    printf("    2nd echo brightness (HF/energy): dark %.3g, bright %.3g\n", ra, rb);
    Check(rb > 100.0 * ra, "delay tone: bright repeats have far more top than dark");
    const double fa = HfEnergy(ya, 0.09f, 0.13f) / Energy(ya, 0.09f, 0.13f), fb = HfEnergy(yb, 0.09f, 0.13f) / Energy(yb, 0.09f, 0.13f);
    printf("    1st echo brightness: dark %.3g, bright %.3g\n", fa, fb);
    Check(fb > 10.0 * fa, "delay tone: the first echo is shaped too");
  }
  { // stereo modes, impulse in the left only, clean delay, feedback for a second repeat
    Space a; a.Init(SR, pl2, dl2, dr2); a.SetDelayReverb(0); a.SetDelayStereo(0);
    ImpulseLR(a, +1, 0.8f, 0.6f, 0.1f, 0.35f, true, L, R);
    Check(Energy(R, 0.09f, 0.33f) < 1e-6 * Energy(L, 0.09f, 0.33f), "independent: left echoes stay left");
    Space b; b.Init(SR, pl3, dl3, dr3); b.SetDelayReverb(0); b.SetDelayStereo(2);
    ImpulseLR(b, +1, 0.8f, 0.6f, 0.1f, 0.35f, true, L2, R2);
    const double l1 = Energy(L2, 0.09f, 0.13f), r1 = Energy(R2, 0.09f, 0.13f), l2 = Energy(L2, 0.19f, 0.23f), r2 = Energy(R2, 0.19f, 0.23f);
    printf("    ping-pong: echo 1 L %.3g R %.3g, echo 2 L %.3g R %.3g\n", l1, r1, l2, r2);
    Check(l1 > 100 * r1 && r2 > 100 * l2, "ping-pong: echoes alternate left, right");
  }
  { // kill dry: no dry at the impulse, wet still there
    Space a; a.Init(SR, pl2, dl2, dr2); a.SetKillDry(true);
    auto ya = Impulse(a, -1, 0.5f, 0.6f, 0.1f, 0.5f);
    printf("    kill dry: first sample %.3g, reverb energy %.3g\n", ya[0], Energy(ya, 0.03f, 0.5f));
    Check(fabs(ya[0]) < 1e-6 && Energy(ya, 0.03f, 0.5f) > 1e-3, "kill dry: no dry signal, reverb remains");
  }
  { // kill dry with a clean part: only that part leaves the dry path
    auto run = [&](float clean_frac) {
      Space a; a.Init(SR, pl2, dl2, dr2);
      const int B = 64; float l[B], r[B], cl[B], cr[B]; std::vector<float> out;
      for (int b = 0; b < 40; b++) {
        a.SetParams(-1, 0.5f, 0.6f);
        for (int i = 0; i < B; i++) { l[i] = r[i] = (b == 20 && i == 0) ? 1.0f : 0.0f; cl[i] = cr[i] = clean_frac * l[i]; }
        a.Process(l, r, B, cl, cr); out.insert(out.end(), l, l + B);
      }
      return out[20 * 64]; };
    const float all = run(1.0f), none = run(0.0f), half = run(0.5f);
    printf("    dry at the impulse: clean 100%% %.3g, 0%% %.3g, 50%% %.3g\n", all, none, half);
    Check(fabs(all) < 1e-6 && none > 0.3f && fabs(half - 0.5f * none) < 1e-4, "kill dry: removes only the clean part");
  }
  { // pre-delay: reverb starts later at 100 ms than at 0
    Space a; a.Init(SR, pl2, dl2, dr2); a.UsePreDelayMemory(pre4); a.SetPreDelay(0.0f);
    Space b; b.Init(SR, pl3, dl3, dr3); b.UsePreDelayMemory(pre5); b.SetPreDelay(0.1f);
    auto ya = Impulse(a, -1, 0.8f, 0.6f, 0.1f, 0.5f), yb = Impulse(b, -1, 0.8f, 0.6f, 0.1f, 0.5f);
    // remove the dry impulse at t=0 before finding the onset
    ya[0] = yb[0] = 0;
    const float oa = Onset(ya, 0.0f, 0.5f), ob = Onset(yb, 0.0f, 0.5f);
    printf("    reverb onset: pre-delay 0 ms -> %.1f ms, 100 ms -> %.1f ms\n", oa * 1000, ob * 1000);
    Check(ob - oa > 0.09f && ob - oa < 0.11f, "pre-delay: 100 ms starts the reverb ~100 ms later");
  }
  { // reverb tone: bright has more top than dark
    Space a; a.Init(SR, pl2, dl2, dr2); a.SetReverbTone(0.0f);
    Space b; b.Init(SR, pl3, dl3, dr3); b.SetReverbTone(1.0f);
    auto ya = Impulse(a, -1, 0.8f, 0.6f, 0.1f, 1.0f), yb = Impulse(b, -1, 0.8f, 0.6f, 0.1f, 1.0f);
    const double ra = HfEnergy(ya, 0.2f, 1.0f) / Energy(ya, 0.2f, 1.0f), rb = HfEnergy(yb, 0.2f, 1.0f) / Energy(yb, 0.2f, 1.0f);
    printf("    reverb brightness: dark %.3g, bright %.3g\n", ra, rb);
    Check(rb > 20.0 * ra, "reverb tone: bright tail has far more top than dark");
  }
  { // hiss: silence in; one level for tape and vinyl hiss, crackle untouched
    static float m1[2*Age::kWowFloats];
    auto noise = [&](int side, float hiss) {
      Age ag; ag.Init(SR, m1); ag.SetHiss(hiss);
      const int B = 64; float l[B], r[B]; double e = 0;
      for (int b = 0; b < (int)(2.0f * SR / B); b++) { ag.SetParams(side, 1.0f, 1.0f); for (int i = 0; i < B; i++) l[i] = r[i] = 0; ag.Process(l, r, B); if (b > SR / B) for (int i = 0; i < B; i++) e += l[i]*l[i]; }
      return e; };
    const double t0 = noise(-1, 0), t1 = noise(-1, 1), t2 = noise(-1, 2);
    const double v0 = noise(+1, 0), v1 = noise(+1, 1), v2 = noise(+1, 2);
    printf("    hiss 0/1/2: tape %.3g %.3g %.3g; vinyl %.3g %.3g %.3g\n", t0, t1, t2, v0, v1, v2);
    Check(t0 < 1e-12 && t2 > 3.5 * t1, "hiss: tape off is silent, 2x is ~4x the energy");
    Check(v0 > 1e-4 * v1 && v0 < v1 && v1 < v2, "hiss: vinyl crackle stays at 0, hiss adds on top");
  }
  { // clock: forced 2 and 4 ppqn read the right tempo; auto still detects 1 and 24
    auto tempo = [](int forced, float pulse_s, int pulses) {
      PulseClock c; c.SetPpqn(forced); uint32_t t = 1000000; int beats = 0;
      for (int i = 0; i < pulses; i++) { if (c.Edge(t)) beats++; t += (uint32_t)(pulse_s * 1e6f); }
      return std::make_pair(c.RawPeriod(), beats); };
    auto p2 = tempo(2, 0.25f, 20), p4 = tempo(4, 0.125f, 40), pa1 = tempo(0, 0.5f, 10), pa24 = tempo(0, 0.5f / 24, 100);
    printf("    beat: 2ppqn %.3f s (%d beats), 4ppqn %.3f s (%d), auto 1ppqn %.3f s, auto 24ppqn %.3f s\n",
           p2.first, p2.second, p4.first, p4.second, pa1.first, pa24.first);
    Check(fabs(p2.first - 0.5f) < 0.002f && p2.second == 10, "clock 2 ppqn: 0.5 s beat, every 2nd pulse");
    Check(fabs(p4.first - 0.5f) < 0.002f && p4.second == 10, "clock 4 ppqn: 0.5 s beat, every 4th pulse");
    Check(fabs(pa1.first - 0.5f) < 0.002f && fabs(pa24.first - 0.5f) < 0.002f, "clock auto: still detects 1 and 24 ppqn");
  }
  printf(g_fail ? "settings FAILED (%d)\n" : "settings OK\n", g_fail);
  if (g_fail) { fflush(stdout); _exit(1); }
}

// Shimmer: Space with the block-delayed Shifter loop, as athanor.cpp runs it.
static float pl6[Plate::kMemFloats], dl6[Space::kDelayFloats], dr6[Space::kDelayFloats], shm6[Shifter::kMemFloats];
static float room6[Room::kMemFloats];
static std::vector<float> ShimmerRun(int type, float mod, float f0, float secs)
{
  Space sp; sp.Init(SR, pl6, dl6, dr6); sp.UseRoomMemory(room6); sp.SetReverbType(type); sp.SetKillDry(true);
  Shifter sh; sh.Init(SR, shm6);
  const int B = 64; float l[B], r[B]; std::vector<float> o;
  for (int b = 0; b < (int)(secs * SR / B); b++) {
    sp.SetParams(-1, 1.0f, mod);
    for (int i = 0; i < B; i++) { long n = (long)b * B + i; l[i] = r[i] = n < SR ? 0.3f * sinf(2 * (float)M_PI * f0 * n / SR) : 0.0f; }
    sp.Process(l, r, B);
    if (sp.ShimmerActive()) { sh.SetRatio(sp.ShimmerRatio()); sh.Process(sp.ShimmerSend(), sp.ShimmerSend(), sp.ShimmerReturn(), sp.ShimmerReturn(), B); }
    else sh.Feed(sp.ShimmerSend(), sp.ShimmerSend(), B);
    o.insert(o.end(), l, l + B);
  }
  return o;
}
static double Tone(const std::vector<float>& x, float t0, float t1, double hz)
{ double re = 0, im = 0; for (long i = (long)(t0 * SR); i < (long)(t1 * SR); i++) { re += x[i] * cos(2 * M_PI * hz * i / SR); im += x[i] * sin(2 * M_PI * hz * i / SR); } return 2 * sqrt(re * re + im * im) / ((t1 - t0) * SR); }
__attribute__((destructor(300))) static void ShimmerChecks()
{
  printf("shimmer and room\n");
  const float f0 = 247.0f;
  auto p0 = ShimmerRun(0, 0.7f, f0, 4), p1 = ShimmerRun(1, 0.7f, f0, 4);
  const double a1 = Tone(p1,3,4,f0), a2 = Tone(p1,3,4,2*f0), a4 = Tone(p1,3,4,4*f0);
  const double rp = sqrt(Energy(p0,3,4) / SR), rs = sqrt(Energy(p1,3,4) / SR);
  printf("    tail 3-4 s: plate f0 %.4f 2f0 %.4f; shimmer f0 %.4f 2f0 %.4f 4f0 %.4f; rms plate %.4f shimmer %.4f\n",
         Tone(p0,3,4,f0), Tone(p0,3,4,2*f0), a1, a2, a4, rp, rs);
  Check(a2 > 0.15 * a1 && a2 < 0.8 * a1 && Tone(p0,3,4,2*f0) < 0.01 * Tone(p0,3,4,f0), "shimmer: octave added, under the plate's own tone");
  Check(a4 < 0.3 * a1 && rs < 1.5 * rp, "shimmer: double octave low, overall level near the plate");
  for (float fb : {0.3f, 0.5f, 0.7f, 1.0f}) {   // audible at every FEEDBACK, never piercing
    auto y = ShimmerRun(1, fb, f0, 4);
    double o1 = 0, o2 = 0;
    for (float t : {1.0f, 2.0f, 3.0f}) { o1 += Tone(y, t, t + 1, 2 * f0) / Tone(y, t, t + 1, f0) / 3; o2 = fmax(o2, Tone(y, t, t + 1, 4 * f0) / Tone(y, t, t + 1, f0)); }
    printf("    FEEDBACK %.1f: octave %.2f of the note (1-4 s average), second octave at most %.2f\n", fb, o1, o2);
    Check(o1 > 0.2 && o2 < 0.35, "shimmer: octave clearly there, second octave low");
  }
  for (int t = 1; t <= 1; t++) {
    auto y = ShimmerRun(t, 1.0f, f0, 40);
    double pk = 0; for (float v : y) pk = fmax(pk, fabs(v));
    const double e8 = Energy(y, 8, 9), e38 = Energy(y, 38, 39);
    printf("    type %d at max decay: peak %.3f, energy 8-9 s %.3g, 38-39 s %.3g\n", t, pk, e8, e38);
    Check(pk < 1.0 && e38 < 0.5 * e8, "shimmer at max decay: bounded and still decaying");
  }
  { // room: about the plate's level, decay follows FEEDBACK, bounded at the top
    auto pl = ShimmerRun(0, 0.6f, f0, 3), r0 = ShimmerRun(2, 0.0f, f0, 3), r6 = ShimmerRun(2, 0.6f, f0, 3), r1 = ShimmerRun(2, 1.0f, f0, 30);
    const double lp = Energy(pl, 0.2f, 1.0f), lr = Energy(r6, 0.2f, 1.0f);
    const double t0 = Energy(r0, 1.3f, 1.8f) / Energy(r0, 0.5f, 1.0f), t6 = Energy(r6, 1.3f, 1.8f) / Energy(r6, 0.5f, 1.0f);
    double pk = 0; for (float v : r1) pk = fmax(pk, fabs(v));
    printf("    room: level vs plate %.2f; tail after the note (0.3-0.8 s / during): feedback 0 %.3g, 0.6 %.3g; max decay peak %.3f, 25-26 s %.3g\n",
           sqrt(lr / lp), t0, t6, pk, Energy(r1, 25, 26));
    Check(lr > 0.25 * lp && lr < 4 * lp, "room: level close to the plate");
    Check(t6 > 10 * t0, "room: FEEDBACK lengthens the decay");
    Check(pk < 1.0 && Energy(r1, 25, 26) < 1e-3 * Energy(r1, 0.5f, 1.0f), "room at max decay: bounded, dies away");
  }
  { // plate -> room is sequential: the plate fades out in 100 ms, then the room takes the input
    auto run = [&](bool sw, float note_end) {
      Space sp; sp.Init(SR, pl6, dl6, dr6); sp.UseRoomMemory(room6); sp.SetKillDry(true);
      const int B = 64; float l[B], r[B]; std::vector<float> o;
      for (int b = 0; b < (int)(1 * SR / B); b++) {
        sp.SetReverbType(sw && b * B >= SR / 4 ? 2 : 0); sp.SetParams(-1, 1.0f, 0.8f);
        for (int i = 0; i < B; i++) { long n = (long)b * B + i; l[i] = r[i] = n < note_end * SR ? 0.3f * sinf(2 * (float)M_PI * 247 * n / SR) : 0.0f; }
        sp.Process(l, r, B); o.insert(o.end(), l, l + B);
      }
      return o; };
    auto a = run(false, 0.2f), c = run(true, 0.2f), d = run(false, 1.0f), e = run(true, 1.0f);
    printf("    switch at 0.25 s: old tail 0.4-0.6 s stayed %.3g, switched %.3g; playing through: 0.6-1 s plate %.3g, room %.3g\n",
           Energy(a, 0.4f, 0.6f), Energy(c, 0.4f, 0.6f), Energy(d, 0.6f, 1.0f), Energy(e, 0.6f, 1.0f));
    Check(Energy(c, 0.4f, 0.6f) < 1e-6 * Energy(a, 0.4f, 0.6f), "type change: the old reverb stops after its fade");
    Check(Energy(e, 0.6f, 1.0f) > 0.25 * Energy(d, 0.6f, 1.0f), "type change: the new reverb then takes the input");
    /* Click: the largest sample-to-sample step around the switch, against the plate run's. */
    double jump = 0, ref = 0;
    for (long i = (long)(0.24f * SR); i < (long)(0.5f * SR); i++) { jump = fmax(jump, fabs(e[i] - e[i - 1])); ref = fmax(ref, fabs(d[i] - d[i - 1])); }
    printf("    largest step around the switch %.4f (no switch %.4f)\n", jump, ref);
    Check(jump < 1.5 * ref, "type change: no click");
  }
  printf(g_fail ? "shimmer FAILED (%d)\n" : "shimmer OK\n", g_fail);
  if (g_fail) { fflush(stdout); _exit(1); }
}

// Stretch engine: skipping the render (nobody hears it) and resuming.
__attribute__((destructor(400))) static void StretchSkipChecks()
{
  printf("stretch render skip\n");
  auto run = [&](float skip_secs, float pitch) {
    StretchEngine st; st.Init(SR); st.SetPitch(pitch);
    const int B = 64; float l[B], r[B], ol[B], orr[B]; std::vector<float> o;
    for (int b = 0; b < (int)(3 * SR / B); b++) {
      for (int i = 0; i < B; i++) { long n = (long)b * B + i; l[i] = r[i] = 0.3f * sinf(2 * (float)M_PI * 220 * n / SR); }
      st.Process(l, r, ol, orr, B, b * B >= skip_secs * SR);
      o.insert(o.end(), ol, ol + B);
    }
    return o; };
  for (float p : {1.0f, 0.5f}) {
    auto a = run(0.0f, p), c = run(2.0f, p);
    double pk = 0; bool finite = true;
    for (long i = (long)(2.0f * SR); i < (long)c.size(); i++) { pk = fmax(pk, fabs(c[i])); finite &= std::isfinite(c[i]); }
    const double ea = Energy(a, 2.3f, 3.0f), ec = Energy(c, 2.3f, 3.0f), quiet = Energy(c, 1.0f, 2.0f);
    printf("    pitch %.1f: energy 2.3-3 s always %.3g, resumed at 2 s %.3g; while skipped %.3g; peak after resume %.3f\n", p, ea, ec, quiet, pk);
    Check(finite && pk < 0.6 && ec > 0.5 * ea && ec < 2.0 * ea && quiet == 0.0, "stretch: resumes cleanly after skipped blocks");
  }
  { // resuming after a long skip costs about a normal block (no walk across the skipped history)
    StretchEngine st; st.Init(SR); st.SetPitch(0.5f);
    const int B = 64; float l[B], r[B], ol[B], orr[B];
    auto fill = [&](int b) { for (int i = 0; i < B; i++) { long n = (long)b * B + i; l[i] = r[i] = 0.3f * sinf(2 * (float)M_PI * 220 * n / SR); } };
    const int skip = (int)(20 * SR / B);
    for (int b = 0; b < skip; b++) { fill(b); st.Process(l, r, ol, orr, B, false); }
    st.Resync();
    std::vector<double> t;
    for (int b = 0; b < 200; b++) {
      fill(skip + b);
      const auto t0 = std::chrono::steady_clock::now();
      st.Process(l, r, ol, orr, B, true);
      t.push_back(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    }
    std::vector<double> rest(t.begin() + 1, t.end());
    std::nth_element(rest.begin(), rest.begin() + rest.size() / 2, rest.end());
    const double med = rest[rest.size() / 2];
    printf("    resume after 20 s unheard: first block %.1f us, typical %.1f us (%.1fx)\n", t[0] * 1e6, med * 1e6, t[0] / med);
    Check(t[0] < 5.0 * med, "stretch: resuming after a long skip has no CPU spike");
  }
  { // paused outright (another row 1 variant), then back: clean, and as loud as always-on
    auto run = [&](bool pause) {
      StretchEngine st; st.Init(SR); st.SetPitch(0.5f);
      const int B = 64; float l[B], r[B], ol[B], orr[B]; std::vector<float> o;
      for (int b = 0; b < (int)(4 * SR / B); b++) {
        for (int i = 0; i < B; i++) { long n = (long)b * B + i; l[i] = r[i] = 0.3f * sinf(2 * (float)M_PI * 220 * n / SR); }
        if (pause && b * B >= SR && b * B < 3 * SR) st.Pause(ol, orr, B);   // paused 1-3 s
        else st.Process(l, r, ol, orr, B, true);
        o.insert(o.end(), ol, ol + B);
      }
      return o; };
    auto a = run(false), c = run(true);
    double pk = 0; bool finite = true;
    for (long i = (long)(3.0f * SR); i < (long)c.size(); i++) { pk = fmax(pk, fabs(c[i])); finite &= std::isfinite(c[i]); }
    printf("    paused 1-3 s: energy 3.3-4 s %.3g (always on %.3g), peak after %.3f, silent while paused %s\n",
           Energy(c, 3.3f, 4.0f), Energy(a, 3.3f, 4.0f), pk, Energy(c, 1.0f, 3.0f) == 0.0 ? "yes" : "no");
    Check(finite && pk < 0.6 && Energy(c, 1.0f, 3.0f) == 0.0 &&
          Energy(c, 3.3f, 4.0f) > 0.5 * Energy(a, 3.3f, 4.0f) && Energy(c, 3.3f, 4.0f) < 2.0 * Energy(a, 3.3f, 4.0f),
          "stretch: pausing outright and coming back is clean");
  }
  printf(g_fail ? "stretch render skip FAILED (%d)\n" : "stretch render skip OK\n", g_fail);
  if (g_fail) { fflush(stdout); _exit(1); }
}

// Drive: engaging shouldn't dip (or jump) while the loudness match settles.
__attribute__((destructor(500))) static void DriveEngageChecks()
{
  printf("drive engage\n");
  const int B = 64;
  for (int lv = 0; lv < 3; lv++)
    for (int sd : {-1, 1})
      for (float a : {0.1f, 0.5f}) {
        Drive dv; dv.Init(SR);
        float l[B], r[B]; std::vector<float> o;
        for (int b = 0; b < (int)(1.0f * SR / B); b++) {
          dv.SetParams(lv, b * B < SR / 2 ? 0 : sd, a, 0.5f);
          for (int i = 0; i < B; i++) { long n = (long)b * B + i; l[i] = r[i] = 0.3f * sinf(2 * (float)M_PI * 196 * n / SR) + 0.1f * sinf(2 * (float)M_PI * 587 * n / SR); }
          dv.Process(l, r, B); o.insert(o.end(), l, l + B);
        }
        auto db = [&](float t0, float t1) { return 10 * log10(Energy(o, t0, t1) / Energy(o, 0.85f, 0.95f) * (0.95f - 0.85f) / (t1 - t0)); };
        const double first = db(0.5f, 0.51f);   // the mix fades in here, from a cautious level
        double lo = 0, hi = -99;
        for (float t = 0.51f; t < 0.8f; t += 0.01f) { const double d = db(t, t + 0.01f); lo = fmin(lo, d); hi = fmax(hi, d); }
        printf("    L%d %s amount %.1f: first 10 ms %+.1f dB, then %+.1f .. %+.1f dB of settled\n", lv + 1, sd < 0 ? "analog " : "digital", a, first, lo, hi);
        Check(first > -4.5 && lo > -2.0 && hi < 1.5, "drive engage: no lasting dip or jump while the level match settles");
      }
  printf(g_fail ? "drive engage FAILED (%d)\n" : "drive engage OK\n", g_fail);
  if (g_fail) { fflush(stdout); _exit(1); }
}

// Space: cutting a tail short (fade, then clear) and cancelling a cut.
static float pl7[Plate::kMemFloats], dl7[Space::kDelayFloats], dr7[Space::kDelayFloats], room7[Room::kMemFloats];
__attribute__((destructor(600))) static void TailCutChecks()
{
  printf("tail cut\n");
  const int B = 64;
  // mode 0: no cut; 1: cut at 1 s (150 ms fade); 2: cut at 1 s (1 s fade), cancelled at 1.3 s;
  // 3: no first note (a fresh reverb for the second)
  auto run = [&](int mode, int type, bool& cleared, float& cleared_at) {
    Space sp; sp.Init(SR, pl7, dl7, dr7); sp.UseRoomMemory(room7); sp.SetReverbType(type); sp.SetKillDry(true);
    float l[B], r[B]; std::vector<float> o; cleared = false; cleared_at = -1;
    for (int b = 0; b < (int)(3 * SR / B); b++) {
      const float t = (float)b * B / SR;
      sp.SetParams(t < 0.5f || t >= 2.0f ? -1 : 0, 1.0f, 0.97f);   // input open, closed 0.5-2 s, open again
      if (mode && b == (int)(1.0f * SR / B)) sp.CutTails(mode == 1 ? 0.15f : 1.0f);
      if (mode == 2 && b == (int)(1.3f * SR / B)) sp.CancelCut();
      for (int i = 0; i < B; i++) { long n = (long)b * B + i; l[i] = r[i] = ((t < 0.3f && mode != 3) || (t >= 2.5f && t < 2.6f)) ? 0.3f * sinf(2 * (float)M_PI * 247 * n / SR) : 0.0f; }
      sp.Process(l, r, B); o.insert(o.end(), l, l + B);
      if (sp.TakeCleared()) { cleared = true; cleared_at = t; }
    }
    return o; };
  for (int type : {0, 2}) {
    bool c0, c1, c2, c3; float a0, a1, a2, a3;
    auto keep = run(0, type, c0, a0), cut = run(1, type, c1, a1), canc = run(2, type, c2, a2), fresh = run(3, type, c3, a3);
    double after = 0; for (long i = (long)(1.2f * SR); i < (long)(2.0f * SR); i++) after = fmax(after, fabs(cut[i]));
    double step = 0; for (long i = (long)(1.0f * SR); i < (long)(1.3f * SR); i++) step = fmax(step, fabs(cut[i] - cut[i - 1]));
    double ref = 0;  for (long i = (long)(1.0f * SR); i < (long)(1.3f * SR); i++) ref = fmax(ref, fabs(keep[i] - keep[i - 1]));
    printf("    %s: uncut tail 1.2-2 s %.3g; cut: silent after %.3g (peak), cleared at %.2f s, largest step %.4f (uncut %.4f)\n",
           type ? "room " : "plate", Energy(keep, 1.2f, 2.0f), after, a1, step, ref);
    Check(Energy(keep, 1.2f, 2.0f) > 1.0 && after == 0.0, "tail cut: silent once faded");
    Check(c1 && a1 > 1.1f && a1 < 1.45f, "tail cut: cleared within ~0.3 s");
    Check(step <= 1.2 * ref, "tail cut: no click");
    double diff = 0; for (long i = (long)(2.0f * SR); i < (long)(3.0f * SR); i++) diff = fmax(diff, fabs(cut[i] - fresh[i]));
    printf("    reopened at 2 s, new note at 2.5 s: after a cut vs a fresh reverb, biggest difference %.2g\n", diff);
    Check(diff < 1e-4, "tail cut: the reverb works again after, as if fresh");
    double before_note = 0; for (long i = (long)(2.0f * SR); i < (long)(2.5f * SR); i++) before_note = fmax(before_note, fabs(cut[i]));
    Check(before_note == 0.0, "tail cut: nothing stale comes back");
    printf("    cancelled at 1.3 s: tail 1.6-2 s %.3g (uncut %.3g), cleared %s\n", Energy(canc, 1.6f, 2.0f), Energy(keep, 1.6f, 2.0f), c2 ? "yes" : "no");
    Check(!c2 && Energy(canc, 1.6f, 2.0f) > 0.8 * Energy(keep, 1.6f, 2.0f), "tail cut: cancelling brings the tail back");
  }
  { // a delay tail: its lines are cleared in slices too, within ~0.6 s, then the delay is as fresh
    bool all_zero = false;
    auto drun = [&](bool cut, bool first, float& cleared_at) {
      Space sp; sp.Init(SR, pl7, dl7, dr7); sp.UseRoomMemory(room7); sp.SetKillDry(true); sp.SetDelaySeconds(0.3f);
      float l[B], r[B]; std::vector<float> o; cleared_at = -1;
      for (int b = 0; b < (int)(3 * SR / B); b++) {
        const float t = (float)b * B / SR;
        sp.SetParams(t < 0.5f || t >= 2.0f ? 1 : 0, 1.0f, 0.9f);
        if (cut && b == (int)(1.0f * SR / B)) sp.CutTails(0.15f);
        for (int i = 0; i < B; i++) { long n = (long)b * B + i; l[i] = r[i] = ((t < 0.3f && first) || (t >= 2.5f && t < 2.6f)) ? 0.3f * sinf(2 * (float)M_PI * 247 * n / SR) : 0.0f; }
        sp.Process(l, r, B); o.insert(o.end(), l, l + B);
        if (sp.TakeCleared()) {
          cleared_at = t;
          all_zero = true;   // every buffer the Space owns must be silent now
          for (float v : pl7) all_zero &= v == 0.0f;
          for (float v : dl7) all_zero &= v == 0.0f;
          for (float v : dr7) all_zero &= v == 0.0f;
          for (float v : room7) all_zero &= v == 0.0f;
        }
      }
      return o; };
    float ca, cb;
    auto cutd = drun(true, true, ca), fresh = drun(false, false, cb);
    const bool zero_after_cut = all_zero;
    double before = 0; for (long i = (long)(1.2f * SR); i < (long)(2.5f * SR); i++) before = fmax(before, fabs(cutd[i]));
    const double ec = Energy(cutd, 2.5f, 3.0f), ef = Energy(fresh, 2.5f, 3.0f);
    printf("    delay tail cut at 1 s: cleared at %.2f s, all memory zero: %s; new note energy %.4g vs fresh %.4g\n",
           ca, zero_after_cut ? "yes" : "no", ec, ef);
    Check(ca > 1.1f && ca < 1.8f, "tail cut: delay lines cleared within ~0.6 s");
    Check(zero_after_cut && before == 0.0, "tail cut: every buffer is silent once cleared");
    Check(ec > 0.5 * ef && ec < 2.0 * ef, "tail cut: the delay works again after");
  }
  printf(g_fail ? "tail cut FAILED (%d)\n" : "tail cut OK\n", g_fail);
  if (g_fail) { fflush(stdout); _exit(1); }
}
