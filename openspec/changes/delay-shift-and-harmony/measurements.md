# Measurements (task 1)

Taken 2026-12-15 on an Apple M2 with Apple clang 16 at `-O2`, from a prototype outside the shipping path: `app/dsp` at
`origin/main` `a4df4cbb`, with the LFO removed and the shift stage added after design.md's rules. These replace the
prototype table in design.md. No cap was missed.

One detail the prototype settled: when a fade starts, both heads also move on that same sample, and when one ends the new
head moves on the next. The slope then never pauses, and every age read is still one the Lean proof covers.

## 1.1 Output before the LFO is removed

64-bit FNV-1a over the bits of every left and right sample. The prototype at Shift 0 gave the same hash in all 34 cases;
a Shift of 0.001 in one case changed it. "time 1" and "time 1, width 1" match because the line has no room left for spread.

| Case | Hash |
|---|---|
| reference | `a5f3b63c51b7ef64` |
| time 0 | `6e1f0168e5227f18` |
| time 0.3 | `9d72cf07dedbce6c` |
| time 0.7 | `805136908f974e56` |
| time 0.9 | `0f8d72f1a79944e3` |
| time 1 | `f09f436ba6253fa5` |
| time 1, width 1 | `f09f436ba6253fa5` |
| send 0 | `266b3312cb1d9783` |
| send 1 | `a09f62e1ca5d07f3` |
| feedback 0 | `2f673dbc71d345b4` |
| feedback 1 | `71868ec8ba6f46c9` |
| width 0 | `678ec3d01754ac9f` |
| width 1 | `6a94336633300c15` |
| width balance 0 | `678ec3d01754ac9f` |
| width balance 0.5 | `acdae32cea2f07b5` |
| freeze 0.5 | `7992054c27ebffd8` |
| freeze 1 after 0.5 s | `83df26fcf0ddc580` |
| latched after 0.5 s | `604cbd06c8c82e8b` |
| reverse 0.5 | `3b7973af19effe5b` |
| reverse 1 | `3f80d92b1373d7e8` |
| diffusion 0.5 | `080f1f5b45bc3968` |
| diffusion 1 | `adf28202690a9651` |
| fb drive 0 | `0ca761948ea93eef` |
| fb drive 1 | `033367e0835c8f51` |
| fb tone 0 | `cc8082c49f6140ee` |
| fb tone 0.5 | `aa91c5b25109005f` |
| crush 0.5 | `2e6a4e8a18ebb8b9` |
| crush 1 | `bc085dd66ab1b6e3` |
| all moved | `c81472070eddb6fc` |
| 44.1 kHz | `5eedb64da5c3b9ba` |
| 96 kHz | `48996cc95b163357` |
| 176.4 kHz | `50ca570d976fbba6` |
| 192 kHz | `59d4c0b1abfc5f86` |
| 384 kHz | `9ff22ed9c7d33fe0` |

The program that produced them, built with `-std=c++20 -O2 -DFROGGERS_DSP_CHECKS`:

```cpp
// FNV-1a over the bits of every wet.l and wet.r, so any one-bit change at any sample shows.
#include "dsp/Delay.hpp"
#include <bit>
#include <cstdio>
#include <cstdint>
using namespace synth_froggers;
struct C { const char* name; float sr=48000,dtim=.5f,dsnd=.8f,dfbk=.6f,dwid=.4f,dfrz=0,drev=0,ddif=0,fbdr=.5f,fbtn=1,wbal=1,crsh=0; bool latch=false; int n=48000; };
int main(){
  C c[64]; int k=0; auto add=[&](const char* nm)->C&{ c[k]=C{}; c[k].name=nm; return c[k++]; };
  add("reference"); add("time 0").dtim=0; add("time 0.3").dtim=.3f; add("time 0.7").dtim=.7f; {auto&x=add("time 0.9");x.dtim=.9f;x.n=192000;} {auto&x=add("time 1");x.dtim=1;x.n=240000;}
  {auto&x=add("time 1, width 1");x.dtim=1;x.dwid=1;x.n=240000;}
  add("send 0").dsnd=0; add("send 1").dsnd=1; add("feedback 0").dfbk=0; add("feedback 1").dfbk=1; add("width 0").dwid=0; add("width 1").dwid=1;
  add("width balance 0").wbal=0; add("width balance 0.5").wbal=.5f; add("freeze 0.5").dfrz=.5f; add("freeze 1 after 0.5 s").dfrz=1; add("latched after 0.5 s").latch=true;
  add("reverse 0.5").drev=.5f; add("reverse 1").drev=1; add("diffusion 0.5").ddif=.5f; add("diffusion 1").ddif=1; add("fb drive 0").fbdr=0; add("fb drive 1").fbdr=1;
  add("fb tone 0").fbtn=0; add("fb tone 0.5").fbtn=.5f; add("crush 0.5").crsh=.5f; add("crush 1").crsh=1;
  {auto&x=add("all moved");x.dtim=.62f;x.dfbk=.9f;x.dwid=.8f;x.dfrz=.2f;x.drev=.4f;x.ddif=.6f;x.fbdr=.8f;x.fbtn=.6f;x.wbal=.7f;x.crsh=.3f;}
  add("44.1 kHz").sr=44100; {auto&x=add("96 kHz");x.sr=96000;x.n=96000;} {auto&x=add("176.4 kHz");x.sr=176400;x.n=176400;} {auto&x=add("192 kHz");x.sr=192000;x.n=192000;} {auto&x=add("384 kHz");x.sr=384000;x.n=384000;}
  for(int i=0;i<k;++i){ const C&x=c[i]; dsp::StereoDelay d; d.SetSampleRate(x.sr); d.SetFeedbackDrive(x.fbdr); d.SetFeedbackTone(x.fbtn); d.SetWidthBalance(x.wbal); d.SetCrush(x.crsh);
    dsp::DelayParams p; p.dtim=x.dtim;p.dsnd=x.dsnd;p.dfbk=x.dfbk;p.dwid=x.dwid;p.dmix=1;p.drev=x.drev;p.ddif=x.ddif;p.dmod=0; p.dfrz=x.dfrz;
    const bool late=x.dfrz==1||x.latch; if(late)p.dfrz=0;
    std::uint32_t lcg=20261215u; std::uint64_t h=1469598103934665603ull; double e=0; dsp::DelayWetPair w{};
    for(int j=0;j<x.n;++j){ if(late&&j==x.n/2){p.dfrz=x.dfrz;p.dfrzLatched=x.latch;} lcg=lcg*1664525u+1013904223u; const float in=static_cast<float>(lcg>>8)/16777216.f-.5f; w=d.Process(in,p);
      for(float v:{w.l,w.r}){ h^=std::bit_cast<std::uint32_t>(v); h*=1099511628211ull; e+=v*v; } }
    std::printf("%-22s n=%6d rms=%.4f hash=%016llx last=%a,%a\n",x.name,x.n,std::sqrt(e/x.n/2),(unsigned long long)h,w.l,w.r); }
}
```

## 1.3 Pitch

Cents from the exact ratio. All six rates agree within half a cent.

| Check | Result | Worst |
|---|---|---|
| Four repeats, T 500 ms, 440 Hz burst | -10, -6, -10, -6 | 10.3 |
| Shift 0, same burst | 0.0 on every repeat | 0.0 |
| Steady 440 Hz, T 250 ms, floor to top in twelve steps | 0 falling steadily to -12.8; rises at every step | 12.8 |
| Reverse, rising burst, three repeats | -7, +5, -5; level falls, rises, falls | 6.8 |

Steady 440 Hz at Harmony's centre, 605 Hz wanted, 48 kHz (the 5 ms row varies by up to 8 cents between rates):

| Delay time | Restarts per second | Strongest frequency | Cents |
|---|---|---|---|
| 100 ms and longer | 8 | 602.2 Hz | -8 |
| 50 ms | 18 | 598.9 Hz | -18 |
| 20 ms | 60 | 620.2 Hz | +43 |
| 10 ms | 151 | 590.5 Hz | -42 |
| 5 ms | 304 | 743.8 Hz | +358 |

**Low notes miss the ratio even at long Delay times.** Restarts `P` seconds apart let a steady tone `f` out only at
`f + k/P`. Every note tested landed on the allowed frequency nearest its target. Steady tones at T 250 ms, 48 kHz, in cents:

| Note | Harmony centre: measured, limit | Harmony top: measured, limit |
|---|---|---|
| 55 Hz | +83, 95 | +129, 152 |
| 82.4 Hz | +23, 63 | +37, 100 |
| 98 Hz | +48, 53 | +75, 84 |
| 110 Hz | -8, 47 | -13, 75 |
| 164.8 Hz | +23, 31 | +37, 49 |
| 220 Hz | -8, 23 | -13, 37 |
| 330 Hz | -8, 16 | -13, 25 |
| 440 Hz | -8, 12 | -13, 18 |

The limit is in Lean: an allowed frequency always lies within `1/(2P)` of the target, and some notes miss by exactly that.
That the nearest one is the strongest is measured, not proved. The drift is accepted (R13).

## 1.4 Clicks

Shift stage alone, 100 Hz sine at 0.5. Largest sample-to-sample step multiplied by the sample rate, so one figure serves
every rate.

| Case | Measured | Proved limit | No crossfade | No 5 ms limit |
|---|---|---|---|---|
| Restarts and Harmony jumps, full Shift | 643 | 751 | over 40,000 | same |
| Shift jumps, latch pressed and released | 700 | 1,040 | over 25,000 | over 42,000 |
| Delay time jumping 1 ms to 2 s and back | 3,201 | 3,700 | over 43,000 | same |
| Everything at random | 2,754 | 3,940 | over 41,000 | over 36,000 |

The limits hold at every phase of the sine, in exact arithmetic. Jumping Delay time up from near its minimum is the loudest
because the fade there is only a third of a millisecond long.

Level, with noise through the stage at Harmony's centre: equal power never dips below the lower end. A linear blend dips
2.2 dB, only just past the 2 dB the spec's control needs.

## 1.5 Grit and rounding

Level relative to the tone going in, over one uninterrupted sweep.

| Tone | Browser, 48 kHz: folded | Browser: residue of reading between samples | Mac app, 192 kHz: residue, worst ratio |
|---|---|---|---|
| 5 kHz | none | -38 dB | -63 dB |
| 10 kHz | none | -23 dB | -50 dB |
| 15 kHz | 21.8 kHz at -3 dB, ratio 7/4 | -16 dB | -43 dB |
| 20 kHz | 13 kHz at -5 dB, ratio 7/4 | -11 dB | -37 dB |

In the browser the residue appears at every ratio tested above 1, so it supplies much of the grit. The shifted tone itself
also loses level there on each pass: about 1.2 dB at 10 kHz and 5 dB at 20 kHz.

At 384 kHz the sweep starts moving at Harmony 0.0013, 1.7 cents above a ratio of 1. At 192 kHz it is 0.0007, and at 48 kHz
0.0002. Rounding is never worse than 1.7 cents anywhere on the knob.

## 1.6 Cost

Whole delay, share of one core on the same M2.

| | Now | Shift at 0 or 1 | Shift at half |
|---|---|---|---|
| Mac app and plugin on a 48 kHz device, 192 kHz | 1.10% | 1.11% | 1.23% |
| Browser, 48 kHz, WebAssembly in Node | 0.52% | 0.53% | 0.62% |

Not timed: 384 kHz, Intel, Windows or a phone.

## Proofs

`E_ClickPitch.lean`, Lean 4.32.0 core, no `sorry` and no added axioms. It assumes a signal bounded in level and slope, gains
that move at most their full travel in 5 ms, and a sweep that repeats steadily. It says nothing about float rounding.
