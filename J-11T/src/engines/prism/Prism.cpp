// Prism.cpp - a wavetable synthesizer engine for the J-T plugins, by BIG1990.
//
// SPDX-License-Identifier: MIT
//
// An original design in the wavetable-synth tradition: three wavetable oscillators (16 built-in tables, each a
// 12-frame morph generated at start-up from harmonic recipes, band-limited with one mip per octave), osc1 with a
// small unison stack, two "mutators" (FM, hard sync, ring, phase warp, fold) that act on osc1 and osc2, two
// state-variable filters (series or parallel), three ADSR envelopes (amp, filter, mod), three LFOs, an 8-slot
// modulation matrix, and the shared BIG1990 chorus/phaser. 8 voices, poly or mono with glide.
//
// Everything on the audio thread is allocation free. The wavetables are built once (shared by all instances).

#include <algorithm>
#include <cstring>
#include <cmath>
#include <mutex>
#include "mpc_plugin.h"
#include "dsp/math.h"
#include "dsp/smoother.h"
#include "dsp/adsr.h"
#include "dsp/lfo.h"
#include "dsp/svf.h"
#include "dsp/noise.h"
#include "big_modfx.h"

using namespace mpc::dsp;

namespace {

constexpr int kPresetCC = 3;
constexpr int kTables = 32, kFrames = 12, kMips = 9, kN = 1024, kHarm = 128;

static inline float glideKnobToMs(float g) { return g <= 0.0f ? 0.0f : 1500.0f * std::pow(g * 0.1f, 2.2f); }

// ---------------------------------------------------------------- wavetable bank
struct WaveBank
{
    std::vector<float> data;     // [table][frame][mip][kN + 1]
    float* at(int t, int f, int m) { return data.data() + (((size_t)t * kFrames + f) * kMips + m) * (kN + 1); }
    const float* at(int t, int f, int m) const { return data.data() + (((size_t)t * kFrames + f) * kMips + m) * (kN + 1); }
};

static double besselJ(int n, double x)
{
    if (n < 0) return ((n & 1) ? -1.0 : 1.0) * besselJ(-n, x);
    if (x < 1e-9) return n == 0 ? 1.0 : 0.0;
    double sum = 0;
    for (int m = 0; m < 60; ++m)
    {
        const double lg = (2 * m + n) * std::log(x * 0.5) - std::lgamma((double)m + 1) - std::lgamma((double)(m + n) + 1);
        const double t = std::exp(lg);
        sum += (m & 1) ? -t : t;
        if (m > x && t < 1e-14) break;
    }
    return sum;
}

struct Spec { float c[kHarm + 1]; float s[kHarm + 1]; };

static inline void clr(Spec& p) { std::memset(&p, 0, sizeof(p)); }
static void setSaw(Spec& p) { clr(p); for (int h = 1; h <= kHarm; ++h) p.s[h] = 2.0f / (3.14159265f * h); }
static void setSquare(Spec& p) { clr(p); for (int h = 1; h <= kHarm; h += 2) p.s[h] = 4.0f / (3.14159265f * h); }
static void setTri(Spec& p) { clr(p); for (int h = 1; h <= kHarm; h += 2) p.c[h] = 8.0f / (9.8696044f * h * h) * ((h % 4 == 1) ? 1.0f : -1.0f); }
static void setSine(Spec& p) { clr(p); p.s[1] = 1.0f; }
static void setPulse(Spec& p, float w)
{
    clr(p);
    for (int h = 1; h <= kHarm; ++h)
    {
        const float a = 6.2831853f * h * w;
        p.c[h] = 2.0f * std::sin(a) / (3.14159265f * h);
        p.s[h] = 2.0f * (1.0f - std::cos(a)) / (3.14159265f * h);
    }
}
static void lerpSpec(Spec& o, const Spec& a, const Spec& b, float t)
{
    for (int h = 0; h <= kHarm; ++h) { o.c[h] = a.c[h] + (b.c[h] - a.c[h]) * t; o.s[h] = a.s[h] + (b.s[h] - a.s[h]) * t; }
}

static float formantEnv(float fHz, const float* F, const float* G)
{
    float e = 0;
    for (int k = 0; k < 3; ++k) { const float bw = 80.0f + 0.12f * F[k]; const float d = (fHz - F[k]) / bw; e += G[k] * std::exp(-0.5f * d * d); }
    return e + 0.02f;
}
static const float kVow[5][3] = {{730, 1090, 2440}, {530, 1840, 2480}, {270, 2290, 3010}, {570, 840, 2410}, {300, 870, 2240}};   // a e i o u

static void vowelSpec(Spec& p, float pos, const int* order, bool scatter, unsigned seed)
{
    clr(p);
    const float x = pos * 4.0f; int i0 = (int)x; if (i0 > 3) i0 = 3; const float fr = x - i0;
    float F[3], G[3] = {1.0f, 0.7f, 0.35f};
    for (int k = 0; k < 3; ++k) F[k] = kVow[order[i0]][k] + (kVow[order[i0 + 1]][k] - kVow[order[i0]][k]) * fr;
    Xorshift32 r(seed);
    for (int h = 1; h <= kHarm; ++h)
    {
        const float a = formantEnv(110.0f * h, F, G) / (float)h * 0.9f;
        const float ph = scatter ? r.nextBipolar() * 3.14159f : 0.0f;
        p.s[h] = a * std::cos(ph); p.c[h] = a * std::sin(ph);
    }
}

// Builds a spectrum from one cycle of a time-domain function y(x), x in [0,1).
template <class F> static void fromTime(Spec& p, F y)
{
    static float cosT[kN], sinT[kN]; static bool init = false;
    if (!init) { for (int i = 0; i < kN; ++i) { cosT[i] = std::cos(6.2831853f * i / kN); sinT[i] = std::sin(6.2831853f * i / kN); } init = true; }
    float w[kN];
    for (int n = 0; n < kN; ++n) w[n] = (float)y((double)n / kN);
    clr(p);
    for (int h = 1; h <= kHarm; ++h)
    {
        double cs = 0, ss = 0; int idx = 0;
        for (int n = 0; n < kN; ++n) { cs += w[n] * cosT[idx]; ss += w[n] * sinT[idx]; idx = (idx + h) & (kN - 1); }
        p.c[h] = (float)(2.0 * cs / kN); p.s[h] = (float)(2.0 * ss / kN);
    }
}
static inline double sawD(double x) { return 1.0 - 2.0 * (x - std::floor(x)); }

static void genFrame(int tb, float t, Spec& p)
{
    clr(p);
    switch (tb)
    {
        case 0: { Spec a, b; setSaw(a); setSquare(b); lerpSpec(p, a, b, t); break; }                                   // Analog
        case 1: { Spec k[5]; setSine(k[0]); setTri(k[1]); setSaw(k[2]); setSquare(k[3]); setPulse(k[4], 0.18f);
                  const float x = t * 4.0f; int i = (int)x; if (i > 3) i = 3; lerpSpec(p, k[i], k[i + 1], x - i); break; }   // Shapes
        case 2: setPulse(p, 0.5f - 0.46f * t); break;                                                                     // PWM
        case 3: { static const int o[5] = {0, 1, 2, 3, 4}; vowelSpec(p, t, o, false, 1); break; }                         // Vowel
        case 4:                                                                                                           // Organ
        {
            static const int hs[9] = {1, 2, 3, 4, 5, 6, 8, 10, 12};
            for (int k = 0; k < 9; ++k) { const float on = clamp(t * 9.5f - (float)k + 1.0f, 0.0f, 1.0f); p.s[hs[k]] = on * (k == 0 ? 1.0f : 0.7f / (0.5f + 0.15f * k)); }
            break;
        }
        case 5:                                                                                                           // Bell
        {
            static const int hs[10] = {1, 2, 3, 4, 5, 6, 8, 9, 11, 13};
            for (int k = 0; k < 10; ++k) { const float a = std::exp(-(float)k * (1.25f - t)) * (k == 0 ? 1.0f : 0.8f); const float ph = 0.7f * k * k; p.s[hs[k]] = a * std::cos(ph); p.c[hs[k]] = a * std::sin(ph); }
            break;
        }
        case 6: for (int h = 1; h <= kHarm; ++h) { const float k = 1.0f + t * t * 40.0f; p.s[h] = 2.0f / (3.14159265f * h) / (1.0f + (h / k) * (h / k)); } break;   // Tilt
        case 7: for (int h = 1; h <= kHarm; ++h) { const float c0 = 2.0f + t * 30.0f; const float d = (h - c0) / 1.8f; p.s[h] = (1.0f / h) * (1.0f - 0.95f * std::exp(-0.5f * d * d)); } break;   // Hollow
        case 8: { const double b = t * 7.0; for (int h = 1; h <= kHarm; ++h) p.s[h] = (float)(besselJ(h - 1, b) + ((h & 1) ? -1.0 : 1.0) * besselJ(h + 1, b)); break; }   // FM
        case 9: { static const int o[5] = {4, 3, 0, 1, 2}; vowelSpec(p, t, o, true, 77); break; }                         // Choir
        case 10:                                                                                                          // Glitch
        {
            const float x = t * 5.0f; int i = (int)x; if (i > 4) i = 4; const float fr = x - i;
            for (int h = 1; h <= kHarm; ++h)
            {
                Xorshift32 a(1000u + (unsigned)i * 7919u + (unsigned)h * 104729u), b(1000u + (unsigned)(i + 1) * 7919u + (unsigned)h * 104729u);
                const float va = 0.5f + 0.5f * a.nextBipolar(), vb = 0.5f + 0.5f * b.nextBipolar();
                const float v = va + (vb - va) * fr; const float ph = std::sin((float)h * 1.7f) * 3.0f;
                const float amp = v * v / std::pow((float)h, 0.75f);
                p.s[h] = amp * std::cos(ph); p.c[h] = amp * std::sin(ph);
            }
            break;
        }
        case 11: { p.s[1] = 1.0f; for (int h = 2; h <= 12; ++h) p.s[h] = std::pow(t, 0.6f + 0.35f * (h - 2)) * 0.9f / (float)(h - 1); break; }   // SubGrowl
        case 12: for (int h = 1; h <= kHarm; ++h) p.s[h] = (1.0f / h) * (0.55f + 0.45f * std::cos(3.14159265f * h * t * 1.3f)); break;   // Comb
        case 13: for (int h = 1; h <= kHarm; ++h) p.s[h] = std::pow((float)h, -(2.3f - 1.7f * t)) * (h & 1 ? 1.0f : 0.85f); break;       // Pluck
        case 14: for (int h = 1; h <= 40; ++h) { const float c0 = 2.0f + 3.0f * t; const float d = (h - c0) / 1.3f; p.s[h] = (h == 1 ? 1.0f : 0.0f) + 0.6f * std::exp(-0.5f * d * d) * t + 0.25f / h * (h & 1 ? 1 : -0.6f); } break;   // Tine
        case 15:                                                                                                          // SyncSweep
        {
            const float r = 1.0f + t * 4.5f;
            for (int h = 1; h <= kHarm; ++h)
            {
                double cs = 0, ss = 0;
                for (int n = 0; n < kN; ++n)
                {
                    const double x = (double)n / kN; double y = std::fmod(x * r, 1.0); y = 1.0 - 2.0 * y;
                    const double a = 6.283185307 * h * x; cs += y * std::cos(a); ss += y * std::sin(a);
                }
                p.c[h] = (float)(2.0 * cs / kN); p.s[h] = (float)(2.0 * ss / kN);
            }
            break;
        }
        case 16: for (int h = 1; h <= kHarm; ++h) { const float k = 2.0f + t * t * 26.0f; const float f = 110.0f * h; const float d = (f - 900.0f) / 700.0f;   // Brass
                     p.s[h] = (1.0f / h) / (1.0f + std::pow(h / k, 3.0f)) * (1.0f + 1.4f * std::exp(-0.5f * d * d)); } break;
        case 17: for (int h = 1; h <= kHarm; ++h) { Xorshift32 r(31u + (unsigned)h * 977u); const float a = std::pow((float)h, -(1.15f - 0.55f * t)) * (0.85f + 0.15f * r.nextBipolar());   // Strings
                     const float ph = 0.35f * r.nextBipolar(); p.s[h] = a * std::cos(ph); p.c[h] = a * std::sin(ph); } break;
        case 18: { static const int o[5] = {1, 0, 3, 4, 2}; vowelSpec(p, t, o, false, 5); for (int h = 1; h <= kHarm; ++h) { p.s[h] *= (1.0f + 0.35f * std::sin(0.9f * h)); } break; }   // Voice
        case 19: for (int h = 1; h <= kHarm; ++h) { const float odd = (h & 1) ? 1.0f : 0.08f + 0.9f * t; const float k = 3.0f + 18.0f * (1.0f - 0.4f * t); p.s[h] = odd / (float)h / (1.0f + std::pow(h / k, 4.0f)); } break;   // Reed
        case 20: { static const int hs[14] = {1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 23, 29, 31, 37}; for (int k = 0; k < 14; ++k) { const float on = clamp(t * 15.0f - (float)k + 1.0f, 0.0f, 1.0f);   // Metal
                     const float a = on * (0.9f - 0.04f * k); const float ph = 1.9f * k * k; p.s[hs[k]] = a * std::cos(ph); p.c[hs[k]] = a * std::sin(ph); } p.s[1] = 1.0f; break; }
        case 21: { const double lv = std::pow(2.0, 7.0 - 6.0 * t); fromTime(p, [&](double x) { return std::floor(sawD(x) * lv + 0.5) / lv; }); break; }                       // Crush
        case 22: { const double g = 1.0 + t * 9.0; fromTime(p, [&](double x) { double v = g * std::sin(6.283185307 * x); v = std::fmod(v + 1.0 + 4.0 * 1000.0, 4.0); return (v < 2.0 ? v : 4.0 - v) - 1.0; }); break; }   // Fold
        case 23: fromTime(p, [&](double x) { const double v = std::sin(6.283185307 * x); const double full = std::fabs(v) * 2.0 - 1.0; const double half = v > 0 ? v * 2.0 - 1.0 : -1.0;     // Rectify
                     return t < 0.5 ? v + (full - v) * (t * 2.0) : full + (half - full) * (t * 2.0 - 1.0); }); break;
        case 24: { const double n = 9.0 - 8.2 * t; fromTime(p, [&](double x) { return std::floor(std::sin(6.283185307 * x) * n + 0.5) / n + 0.0 * sawD(x); }); break; }   // Stairs
        case 25: fromTime(p, [&](double x) { const double w1 = 0.5 - 0.4 * t, w2 = 0.25 + 0.2 * t; auto pl = [&](double u, double w) { return (u - std::floor(u)) < w ? 1.0 : -1.0; };   // PulseStack
                     return 0.5 * pl(x, w1) + 0.35 * pl(x * 2.0 + 0.13, w2) + 0.2 * pl(x * 3.0, 0.5); }); break;
        case 26: for (int h = 1; h <= kHarm; ++h) { Xorshift32 r(555u + (unsigned)h * 31337u); const float ph = r.nextBipolar() * 3.14159f; const float a = std::pow((float)h, -(0.35f + 1.1f * (1.0f - t))) * 0.6f;   // NoiseCloud
                     p.s[h] = a * std::cos(ph); p.c[h] = a * std::sin(ph); } break;
        case 27: for (int h = 1; h <= 48; ++h) { const float bark = std::exp(-0.5f * std::pow((h - (2.0f + 6.0f * t)) / 1.4f, 2.0f)); p.s[h] = (h == 1 ? 1.0f : 0.0f) + (h == 2 ? 0.55f : 0.0f) + (0.9f * t + 0.1f) * bark / (float)h * 3.0f + 0.08f / (float)h; } break;   // EPiano
        case 28: fromTime(p, [&](double x) { return 0.55 * sawD(x) + 0.45 * sawD(x * 2.0 + t); }); break;                                                                   // SawPhase
        case 29: { const double r = 1.0 + t * 6.0; const int r0 = (int)r; const double fr = r - r0; fromTime(p, [&](double x) { const double a = std::sin(6.283185307 * x);                // RingMod
                     return a * ((1.0 - fr) * std::sin(6.283185307 * x * r0) + fr * std::sin(6.283185307 * x * (r0 + 1))); }); break; }
        case 30: for (int h = 1; h <= kHarm; ++h) { const float c0 = 1.5f + t * 40.0f; const float d = (h - c0) / (0.6f + 0.02f * c0); p.s[h] = (1.0f / h) * (0.25f + 2.2f * std::exp(-0.5f * d * d)) / (1.0f + std::pow(h / (c0 * 1.6f + 3.0f), 4.0f)); } break;   // ResSweep
        case 31: { const double g = 1.0 + t * 24.0; fromTime(p, [&](double x) { return std::tanh(g * sawD(x) * 0.8); }); break; }                                                // Drive
    }
    double e = 0; for (int h = 1; h <= kHarm; ++h) e += 0.5 * ((double)p.c[h] * p.c[h] + (double)p.s[h] * p.s[h]);
    const float g = e > 1e-12 ? (float)(0.35 / std::sqrt(e)) : 0.0f;
    for (int h = 0; h <= kHarm; ++h) { p.c[h] *= g; p.s[h] *= g; }
}

static const WaveBank& bank()
{
    static WaveBank b;
    static std::once_flag once;
    std::call_once(once, []
    {
        b.data.assign((size_t)kTables * kFrames * kMips * (kN + 1), 0.0f);
        static float cosT[kN], sinT[kN];
        for (int i = 0; i < kN; ++i) { cosT[i] = std::cos(6.2831853f * i / kN); sinT[i] = std::sin(6.2831853f * i / kN); }
        for (int t = 0; t < kTables; ++t)
            for (int f = 0; f < kFrames; ++f)
            {
                Spec sp; genFrame(t, (float)f / (kFrames - 1), sp);
                for (int m = 0; m < kMips; ++m)
                {
                    const int nh = std::min(kHarm, (int)(21000.0f / (62.0f * (float)(1 << m))));
                    float* w = b.at(t, f, m);
                    for (int h = 1; h <= nh; ++h)
                    {
                        const float c = sp.c[h], s = sp.s[h];
                        if (c == 0.0f && s == 0.0f) continue;
                        int idx = 0;
                        for (int n = 0; n < kN; ++n) { w[n] += c * cosT[idx] + s * sinT[idx]; idx = (idx + h) & (kN - 1); }
                    }
                    w[kN] = w[0];
                }
            }
    });
    return b;
}

} // namespace

class Prism : public mpc::Plugin
{
public:
    // [P] Parameter order is permanent.
    enum Params
    {
        kVolume, kMode, kGlide, kLegato, kBendRange,
        kO1Table, kO1Pos, kO1Semi, kO1Fine, kO1Level, kO1Uni, kO1UniDet,
        kO2Table, kO2Pos, kO2Semi, kO2Fine, kO2Level,
        kO3Table, kO3Pos, kO3Semi, kO3Fine, kO3Level,
        kNoise,
        kM1Mode, kM1Amt, kM2Mode, kM2Amt,
        kF1Type, kF1Cut, kF1Res, kF1Drive, kF1Key, kF1Env,
        kF2Type, kF2Cut, kF2Res, kF2Key, kF2Env, kRoute,
        kVelSens,
        kAAttack, kADecay, kASustain, kARelease,
        kFAttack, kFDecay, kFSustain, kFRelease,
        kMAttack, kMDecay, kMSustain, kMRelease,
        kL1Shape, kL1Rate, kL1Pitch, kL1Filter, kL1Pos,
        kL2Shape, kL2Rate, kL3Shape, kL3Rate,
        kWheelPitch, kWheelFilter,
        kMx0Src, kMx0Dst, kMx0Amt, kMx1Src, kMx1Dst, kMx1Amt, kMx2Src, kMx2Dst, kMx2Amt, kMx3Src, kMx3Dst, kMx3Amt,
        kMx4Src, kMx4Dst, kMx4Amt, kMx5Src, kMx5Dst, kMx5Amt, kMx6Src, kMx6Dst, kMx6Amt, kMx7Src, kMx7Dst, kMx7Amt,
        kPhOn, kPhRate, kPhDepth, kPhCenter, kPhFeedback, kPhStages, kPhMix,
        kChOn, kChSpeed, kChDepth, kChSpread, kChIntensity, kChMix,
        kNumParams
    };
    enum Src { S_None, S_Lfo1, S_Lfo2, S_Lfo3, S_ModEnv, S_Vel, S_Key, S_Wheel, S_Rand, S_Count };
    enum Dst { D_None, D_O1Pos, D_O2Pos, D_O3Pos, D_O1Pit, D_O2Pit, D_O3Pit, D_AllPit, D_M1, D_M2, D_F1Cut, D_F2Cut, D_F1Res,
               D_O1Lvl, D_O2Lvl, D_O3Lvl, D_Amp, D_Noise, D_Count };

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Prism"; i.vendor = "BIG1990";
        i.uniqueId = MPC_FOURCC('B', 'P', 'r', 'z');
        i.version = 1000; i.isInstrument = true; i.numInputs = 0; i.numOutputs = 2;
        return i;
    }

    Prism() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        const std::vector<std::string> tables = {"Analog", "Shapes", "PWM", "Vowel", "Organ", "Bell", "Tilt", "Hollow", "FM", "Choir", "Glitch", "SubGrowl", "Comb", "Pluck", "Tine", "SyncSweep",
                                              "Brass", "Strings", "Voice", "Reed", "Metal", "Crush", "Fold", "Rectify", "Stairs", "PulseStack", "NoiseCloud", "EPiano", "SawPhase", "RingMod", "ResSweep", "Drive"};
        const std::vector<std::string> mut = {"Off", "FM", "Sync", "Ring", "Warp", "Fold"};
        const std::vector<std::string> srcs = {"None", "LFO1", "LFO2", "LFO3", "ModEnv", "Velocity", "Key", "Wheel", "Random"};
        const std::vector<std::string> dsts = {"None", "O1 Pos", "O2 Pos", "O3 Pos", "O1 Pitch", "O2 Pitch", "O3 Pitch", "All Pitch", "Mut1", "Mut2",
                                               "F1 Cut", "F2 Cut", "F1 Res", "O1 Lvl", "O2 Lvl", "O3 Lvl", "Amp", "Noise"};
        const std::vector<std::string> lfos = {"Sine", "Tri", "Saw", "Square", "S&H"};
        addParam(floatParam ("vol",     "Volume",       -40.0f, 24.0f, -3.0f, "dB", 1));
        addParam(choiceParam("mode",    "Mode",         {"Poly", "Mono"}, 0));
        addParam(floatParam ("glide",   "Glide",        0.0f, 10.0f, 0.0f, "", 1));
        addParam(boolParam  ("legato",  "Legato",       true));
        addParam(intParam   ("bend",    "Bend Range",   0, 12, 2, "st"));
        for (int o = 1; o <= 3; ++o)
        {
            const std::string n = "Osc" + std::to_string(o), id = "o" + std::to_string(o);
            addParam(choiceParam((id + "wt").c_str(),  (n + " Table").c_str(), tables, o == 1 ? 0 : 1));
            addParam(floatParam ((id + "pos").c_str(), (n + " Position").c_str(), 0.0f, 100.0f, 0.0f, "%", 0));
            addParam(intParam   ((id + "semi").c_str(),(n + " Semi").c_str(), -24, 24, 0, "st"));
            addParam(floatParam ((id + "fine").c_str(),(n + " Fine").c_str(), -100.0f, 100.0f, 0.0f, "ct", 0));
            addParam(floatParam ((id + "lvl").c_str(), (n + " Level").c_str(), 0.0f, 100.0f, o == 1 ? 100.0f : 0.0f, "%", 0));
            if (o == 1)
            {
                addParam(intParam  ("o1uni",  "Osc1 Unison", 1, 3, 1, ""));
                addParam(floatParam("o1udet", "Osc1 Uni Detune", 0.0f, 60.0f, 14.0f, "ct", 0));
            }
        }
        addParam(floatParam ("noise",   "Noise",        0.0f, 100.0f, 0.0f, "%", 0));
        addParam(choiceParam("m1mode",  "Mutator1",     mut, 0));
        addParam(floatParam ("m1amt",   "Mut1 Amount",  0.0f, 100.0f, 0.0f, "%", 0));
        addParam(choiceParam("m2mode",  "Mutator2",     mut, 0));
        addParam(floatParam ("m2amt",   "Mut2 Amount",  0.0f, 100.0f, 0.0f, "%", 0));
        addParam(choiceParam("f1type",  "Filter1 Type", {"LP 12", "LP 24", "HP 12", "BP", "Notch"}, 1));
        addParam(logParam   ("f1cut",   "Filter1 Cutoff", 20.0f, 18000.0f, 4000.0f, "Hz", 0));
        addParam(floatParam ("f1res",   "Filter1 Reso", 0.0f, 100.0f, 15.0f, "%", 0));
        addParam(floatParam ("f1drv",   "Filter1 Drive", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam ("f1key",   "Filter1 Key",  0.0f, 100.0f, 40.0f, "%", 0));
        addParam(floatParam ("f1env",   "Filter1 Env",  -100.0f, 100.0f, 30.0f, "%", 0));
        addParam(choiceParam("f2type",  "Filter2 Type", {"LP 12", "HP 12", "BP"}, 1));
        addParam(logParam   ("f2cut",   "Filter2 Cutoff", 20.0f, 18000.0f, 20.0f, "Hz", 0));
        addParam(floatParam ("f2res",   "Filter2 Reso", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam ("f2key",   "Filter2 Key",  0.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam ("f2env",   "Filter2 Env",  -100.0f, 100.0f, 0.0f, "%", 0));
        addParam(choiceParam("route",   "Routing",      {"Series", "Parallel"}, 0));
        addParam(floatParam ("velsens", "Velocity",     0.0f, 100.0f, 40.0f, "%", 0));
        const char* en[3] = {"a", "f", "m"}; const char* enn[3] = {"Amp", "Filt", "Mod"};
        const float d[3][4] = {{3, 300, 80, 200}, {5, 400, 30, 300}, {5, 400, 30, 300}};
        for (int e = 0; e < 3; ++e)
        {
            const std::string id = en[e], n = enn[e];
            addParam(logParam  ((id + "atk").c_str(), (n + " Attack").c_str(),  1.0f, 5000.0f, d[e][0], "ms", 0));
            addParam(logParam  ((id + "dec").c_str(), (n + " Decay").c_str(),   1.0f, 5000.0f, d[e][1], "ms", 0));
            addParam(floatParam((id + "sus").c_str(), (n + " Sustain").c_str(), 0.0f, 100.0f, d[e][2], "%", 0));
            addParam(logParam  ((id + "rel").c_str(), (n + " Release").c_str(), 1.0f, 5000.0f, d[e][3], "ms", 0));
        }
        addParam(choiceParam("l1shp",   "LFO1 Shape",   lfos, 0));
        addParam(logParam   ("l1rate",  "LFO1 Rate",    0.05f, 30.0f, 5.0f, "Hz", 2));
        addParam(floatParam ("l1pit",   "LFO1>Pitch",   0.0f, 12.0f, 0.0f, "st", 2, 0.5f));
        addParam(floatParam ("l1flt",   "LFO1>Filter",  0.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam ("l1pos",   "LFO1>Position",0.0f, 100.0f, 0.0f, "%", 0));
        addParam(choiceParam("l2shp",   "LFO2 Shape",   lfos, 1));
        addParam(logParam   ("l2rate",  "LFO2 Rate",    0.05f, 30.0f, 1.0f, "Hz", 2));
        addParam(choiceParam("l3shp",   "LFO3 Shape",   lfos, 4));
        addParam(logParam   ("l3rate",  "LFO3 Rate",    0.05f, 30.0f, 4.0f, "Hz", 2));
        addParam(floatParam ("whlpit",  "Wheel>Pitch",  0.0f, 12.0f, 0.0f, "st", 2, 0.5f));
        addParam(floatParam ("whlflt",  "Wheel>Filter", 0.0f, 100.0f, 0.0f, "%", 0));
        for (int s = 0; s < 8; ++s)
        {
            const std::string n = "Mx" + std::to_string(s + 1), id = "mx" + std::to_string(s);
            addParam(choiceParam((id + "s").c_str(), (n + " Source").c_str(), srcs, 0));
            addParam(choiceParam((id + "d").c_str(), (n + " Dest").c_str(), dsts, 0));
            addParam(floatParam ((id + "a").c_str(), (n + " Amount").c_str(), -100.0f, 100.0f, 0.0f, "%", 0));
        }
        addParam(boolParam ("phon",   "Phaser On",      false));
        addParam(logParam  ("phrate", "Phaser Rate",    0.05f, 5.0f, 0.5f, "Hz", 2));
        addParam(floatParam("phdep",  "Phaser Depth",   0.0f, 100.0f, 70.0f, "%", 0));
        addParam(logParam  ("phctr",  "Phaser Center",  100.0f, 5000.0f, 800.0f, "Hz", 0));
        addParam(floatParam("phfb",   "Phaser Feedback",-90.0f, 90.0f, 40.0f, "%", 0));
        addParam(choiceParam("phstg", "Phaser Stages",  {"2", "4", "6", "8", "12"}, 1));
        addParam(floatParam("phmix",  "Phaser Mix",     0.0f, 100.0f, 50.0f, "%", 0));
        addParam(boolParam ("chon",   "Chorus On",      false));
        addParam(logParam  ("chspd",  "Chorus Speed",   0.1f, 1.0f, 0.4f, "Hz", 2));
        addParam(floatParam("chdep",  "Chorus Depth",   0.0f, 100.0f, 50.0f, "%", 0));
        addParam(floatParam("chspr",  "Chorus Spread",  0.0f, 100.0f, 60.0f, "%", 0));
        addParam(floatParam("chint",  "Chorus Intensity", 0.0f, 100.0f, 35.0f, "%", 0));
        addParam(floatParam("chmix",  "Chorus Mix",     0.0f, 100.0f, 50.0f, "%", 0));
        if (numParams() != kNumParams) mpc::log("Prism: parameter count mismatch (%d vs %d)", numParams(), (int)kNumParams);

        auto program = [this](const char* name, std::initializer_list<std::pair<int, float>> overrides)
        {
            std::vector<float> v((size_t)numParams());
            for (int i = 0; i < numParams(); ++i) v[(size_t)i] = param(i).def;
            for (const auto& o : overrides) v[(size_t)o.first] = o.second;
            addProgram(name, std::move(v));
        };
#include "presets.inc"
        bank_ = &bank();
    }

    void prepare(double sampleRate, int) override
    {
        sr_ = (float)sampleRate;
        fx_.prepare(sampleRate); lim_.prepare(sampleRate, 0.85f);
        for (auto& v : voices_) { v.aenv.setSampleRate(sampleRate); v.fenv.setSampleRate(sampleRate); v.menv.setSampleRate(sampleRate); v.f1a.setSampleRate(sampleRate); v.f1b.setSampleRate(sampleRate); v.f2.setSampleRate(sampleRate); }
        for (auto& l : lfo_) l.setSampleRate(sampleRate);
        volume_.setTime(10.0f, sampleRate); volume_.snap(dbToGain(get(kVolume)));
        reset();
    }

    void reset() override
    {
        fx_.reset(); lim_.reset();
        for (auto& v : voices_) { v.active = false; v.held = false; v.aenv.reset(); v.fenv.reset(); v.menv.reset(); v.f1a.reset(); v.f1b.reset(); v.f2.reset(); }
        nStack_ = 0; sustain_ = false; wheel_ = 0; bend_ = 0; age_ = 0;
        volume_.snap(dbToGain(get(kVolume)));
    }

    void process(mpc::ProcessContext& ctx) override
    {
        ctx_ = &ctx;
        refresh();
        int pos = 0;
        for (int e = 0; e < ctx.numMidiEvents; ++e)
        {
            const mpc::MidiEvent& ev = ctx.midi[e];
            if (ev.sampleOffset > pos) { render(ctx, pos, ev.sampleOffset); pos = ev.sampleOffset; }
            handleMidi(ev);
        }
        render(ctx, pos, ctx.numFrames);
        float* L = ctx.outputs[0]; float* R = ctx.numOutputs > 1 ? ctx.outputs[1] : nullptr;
        for (int i = 0; i < ctx.numFrames; ++i)
        {
            const float g = volume_.process();
            float l = L[i] * g, r = (R ? R[i] : L[i]) * g;
            lim_.process(l, r);
            L[i] = softClip(sanitize(l)); if (R) R[i] = softClip(sanitize(r));
        }
        if (R) fx_.process(L, R, ctx.numFrames, readFx());
    }

private:
    static constexpr int kVoices = 8, kTick = 16;
    static constexpr float kVoiceGain = 0.45f;

    struct Voice
    {
        bool active = false, held = false;
        int note = 60, age = 0; float vel = 1.0f, rnd = 0.0f, curNote = 60.0f;
        float ph[3] = {0, 0, 0}, phU[2] = {0, 0};
        ADSR aenv, fenv, menv;
        SVF f1a, f1b, f2;
        float inc[3] = {0, 0, 0}, incU[2] = {0, 0};
        int mip[3] = {0, 0, 0};
        float pos[3] = {0, 0, 0}, lvl[3] = {0, 0, 0}, m1 = 0, m2 = 0, noiseLvl = 0, ampMod = 1;
        float f1cut = 1000, f1res = 0, f2cut = 20, f2res = 0;
        float aV = 0, fV = 0, mV = 0;
        Xorshift32 rng{0x1234567u};
        int ctrl = 0;
    };

    big::ModFx fx_; big::BusLimiter lim_;
    big::ModFxParams readFx() const
    {
        big::ModFxParams p; static const int stg[5] = {2, 4, 6, 8, 12};
        p.phOn = getBool(kPhOn); p.phRate = get(kPhRate); p.phDepth = get(kPhDepth) * 0.01f; p.phCenter = get(kPhCenter);
        p.phFb = get(kPhFeedback) * 0.01f; p.phStages = stg[clamp(getInt(kPhStages), 0, 4)]; p.phMix = get(kPhMix) * 0.01f;
        p.chOn = getBool(kChOn); p.chSpeed = get(kChSpeed); p.chDepth = get(kChDepth) * 0.01f; p.chSpread = get(kChSpread) * 0.01f;
        p.chInt = get(kChIntensity) * 0.01f; p.chMix = get(kChMix) * 0.01f;
        return p;
    }

    // ---- per-block settings
    bool mono_ = false, legato_ = true; float glideMs_ = 0, velSens_ = 0.4f, bendRange_ = 2;
    void refresh()
    {
        const bool m = getInt(kMode) == 1;
        if (m != mono_) { for (auto& v : voices_) { v.aenv.noteOff(); v.fenv.noteOff(); v.menv.noteOff(); v.held = false; } nStack_ = 0; mono_ = m; }
        legato_ = getBool(kLegato);
        glideMs_ = mono_ ? glideKnobToMs(get(kGlide)) : 0.0f;
        velSens_ = get(kVelSens) * 0.01f; bendRange_ = (float)getInt(kBendRange);
        volume_.setTarget(dbToGain(get(kVolume)));
        for (int i = 0; i < 3; ++i) { lfo_[i].setShape(getInt(i == 0 ? kL1Shape : (i == 1 ? kL2Shape : kL3Shape))); lfo_[i].setFrequency(get(i == 0 ? kL1Rate : (i == 1 ? kL2Rate : kL3Rate))); }
        for (auto& v : voices_)
        {
            // Declick: an envelope segment shorter than a few ms steps the amplitude (or the cutoff) in one go and is
            // heard as a pop, e.g. a long attack that ends in a 1 ms decay to zero sustain. Enforce small minimums.
            v.aenv.set(std::max(3.0f, get(kAAttack)), std::max(8.0f, get(kADecay)), get(kASustain) * 0.01f, std::max(8.0f, get(kARelease)));
            v.fenv.set(std::max(6.0f, get(kFAttack)), std::max(5.0f, get(kFDecay)), get(kFSustain) * 0.01f, std::max(5.0f, get(kFRelease)));
            v.menv.set(std::max(4.0f, get(kMAttack)), std::max(5.0f, get(kMDecay)), get(kMSustain) * 0.01f, std::max(5.0f, get(kMRelease)));
        }
    }

    // ---- MIDI
    void handleMidi(const mpc::MidiEvent& ev)
    {
        if (ev.isNoteOn()) noteOn(ev.note(), ev.velocity());
        else if (ev.isNoteOff()) noteOff(ev.note());
        else if (ev.isProgramChange()) selectProgram(ev.data[1]);
        else if (ev.isAllNotesOff()) panic();
        else if (ev.isController())
        {
            const int cc = ev.controller(), val = ev.controllerValue();
            if (cc == kPresetCC) selectProgram(val);
            else if (cc == 1) wheel_ = (float)val / 127.0f;
            else if (cc == 64)
            {
                sustain_ = val >= 64;
                if (!sustain_) for (auto& v : voices_) if (v.held) { v.held = false; relVoice(v); }
            }
        }
        else if (ev.isPitchBend()) bend_ = (float)ev.pitchBend() / 8192.0f;
    }
    void selectProgram(int index)
    {
        if (index < 0 || index >= (int)programs_.size()) return;
        currentProgram_ = index;
        const mpc::Program& p = programs_[(size_t)index];
        for (int k = 0; k < numParams() && k < (int)p.plainValues.size(); ++k) set(k, p.plainValues[(size_t)k]);
        refresh();
    }
    void relVoice(Voice& v) { v.aenv.noteOff(); v.fenv.noteOff(); v.menv.noteOff(); }
    void panic()
    {
        for (auto& v : voices_) { relVoice(v); v.held = false; }
        nStack_ = 0; sustain_ = false;
    }
    void trigger(Voice& v, int note, int vel, bool fresh)
    {
        v.note = note; v.vel = (float)vel / 127.0f; v.active = true; v.held = false; v.age = ++age_;
        v.rnd = v.rng.nextBipolar();
        if (fresh)
        {
            v.curNote = (float)note;
            for (int i = 0; i < 3; ++i) v.ph[i] = 0.0f;
            v.phU[0] = 0.31f; v.phU[1] = 0.67f;
            v.f1a.reset(); v.f1b.reset(); v.f2.reset();
        }
        v.aenv.noteOn(); v.fenv.noteOn(); v.menv.noteOn();
    }
    void noteOn(int note, int vel)
    {
        if (vel == 0) { noteOff(note); return; }
        if (mono_)
        {
            const bool wasHeld = nStack_ > 0;
            if (nStack_ < 16) stack_[nStack_++] = (uint8_t)note;
            Voice& v = voices_[0];
            if (wasHeld && legato_ && v.aenv.isHeld()) { v.note = note; v.vel = (float)vel / 127.0f; }
            else trigger(v, note, vel, !v.aenv.isActive() || glideMs_ <= 0.0f);
            monoGate_ = true;
            return;
        }
        int vi = -1, oldest = 0, oldAge = 0x7fffffff;
        for (int i = 0; i < kVoices; ++i) { if (!voices_[i].aenv.isActive()) { vi = i; break; } if (voices_[i].age < oldAge) { oldAge = voices_[i].age; oldest = i; } }
        if (vi < 0) vi = oldest;
        trigger(voices_[vi], note, vel, true);
    }
    void noteOff(int note)
    {
        if (mono_)
        {
            int w = 0; for (int i = 0; i < nStack_; ++i) if (stack_[i] != note) stack_[w++] = stack_[i]; nStack_ = w;
            Voice& v = voices_[0];
            if (nStack_ > 0) { v.note = stack_[nStack_ - 1]; }
            else if (sustain_) v.held = true; else relVoice(v);
            return;
        }
        for (auto& v : voices_) if (v.active && v.note == note && v.aenv.isHeld() && !v.held)
        { if (sustain_) v.held = true; else relVoice(v); }
    }

    // ---- wavetable read
    inline float readWT(int tb, float pos, int mip, float phase) const
    {
        const float fp = pos * (float)(kFrames - 1);
        int f0 = (int)fp; if (f0 > kFrames - 2) f0 = kFrames - 2; const float ff = fp - (float)f0;
        const float x = phase * (float)kN; int i0 = (int)x; const float fr = x - (float)i0; i0 &= (kN - 1);
        const float* a = bank_->at(tb, f0, mip) + i0; const float* b = bank_->at(tb, f0 + 1, mip) + i0;
        const float va = a[0] + (a[1] - a[0]) * fr, vb = b[0] + (b[1] - b[0]) * fr;
        return va + (vb - va) * ff;
    }

    static inline float srcVal(int s, const float* lfoV, const Voice& v, float wheel)
    {
        switch (s)
        {
            case S_Lfo1: return lfoV[0]; case S_Lfo2: return lfoV[1]; case S_Lfo3: return lfoV[2];
            case S_ModEnv: return v.mV; case S_Vel: return v.vel; case S_Key: return ((float)v.note - 60.0f) / 48.0f;
            case S_Wheel: return wheel; case S_Rand: return v.rnd;
        }
        return 0.0f;
    }

    void tick(Voice& v, const float* lfoV)
    {
        // destinations accumulate here
        float dst[D_Count]; for (int i = 0; i < D_Count; ++i) dst[i] = 0.0f;
        dst[D_AllPit] += lfoV[0] * get(kL1Pitch) + wheel_ * get(kWheelPitch);
        const float l1f = get(kL1Filter) * 0.01f, wf = get(kWheelFilter) * 0.01f;
        dst[D_F1Cut] += (lfoV[0] * l1f + wheel_ * wf) * 0.4f;
        const float l1p = get(kL1Pos) * 0.01f * lfoV[0] * 0.5f;
        dst[D_O1Pos] += l1p; dst[D_O2Pos] += l1p; dst[D_O3Pos] += l1p;
        for (int s = 0; s < 8; ++s)
        {
            const int src = getInt(kMx0Src + 3 * s), dd = getInt(kMx0Dst + 3 * s);
            if (src == S_None || dd == D_None) continue;
            const float a = get(kMx0Amt + 3 * s) * 0.01f * srcVal(src, lfoV, v, wheel_);
            switch (dd)
            {
                case D_O1Pit: case D_O2Pit: case D_O3Pit: case D_AllPit: dst[dd] += a * 24.0f; break;
                case D_F1Cut: case D_F2Cut: dst[dd] += a; break;           // octaves = a*5 below
                default: dst[dd] += a; break;
            }
        }
        // oscillators
        const int pos[3] = {kO1Pos, kO2Pos, kO3Pos}, semi[3] = {kO1Semi, kO2Semi, kO3Semi};
        const int fine[3] = {kO1Fine, kO2Fine, kO3Fine}, lvl[3] = {kO1Level, kO2Level, kO3Level};
        const float bendSt = bend_ * bendRange_;
        const float note = v.curNote;
        for (int o = 0; o < 3; ++o)
        {
            const float st = note + bendSt + (float)getInt(semi[o]) + get(fine[o]) * 0.01f + dst[D_AllPit] + dst[D_O1Pit + o];
            const float hz = clamp(midiToHz(st), 8.0f, 12000.0f);
            v.inc[o] = hz / sr_;
            v.mip[o] = clamp((int)std::ceil(std::log2(hz * (1.0f / 62.0f))), 0, kMips - 1);
            v.pos[o] = clamp(get(pos[o]) * 0.01f + dst[D_O1Pos + o], 0.0f, 1.0f);
            v.lvl[o] = clamp(get(lvl[o]) * 0.01f + dst[D_O1Lvl + o], 0.0f, 1.5f);
        }
        if (getInt(kO1Uni) > 1)
        {
            const float det = get(kO1UniDet);
            const float st0 = note + bendSt + (float)getInt(kO1Semi) + get(kO1Fine) * 0.01f + dst[D_AllPit] + dst[D_O1Pit];
            v.incU[0] = clamp(midiToHz(st0 + det * 0.01f), 8.0f, 12000.0f) / sr_;
            v.incU[1] = clamp(midiToHz(st0 - det * 0.01f * (getInt(kO1Uni) > 2 ? 1.0f : 0.0f)), 8.0f, 12000.0f) / sr_;
        }
        v.m1 = clamp(get(kM1Amt) * 0.01f + dst[D_M1], 0.0f, 1.0f); v.m2 = clamp(get(kM2Amt) * 0.01f + dst[D_M2], 0.0f, 1.0f);
        v.noiseLvl = clamp(get(kNoise) * 0.01f + dst[D_Noise], 0.0f, 1.0f);
        v.ampMod = clamp(1.0f + dst[D_Amp], 0.0f, 2.0f);
        // filters
        const float keyOct = (note - 60.0f) / 12.0f;
        const float fe = v.fV;
        const float oct1 = get(kF1Key) * 0.01f * keyOct + get(kF1Env) * 0.01f * fe * 5.0f + dst[D_F1Cut] * 5.0f;
        v.f1cut = clamp(get(kF1Cut) * std::exp2(oct1), 20.0f, 18000.0f); v.f1res = clamp(get(kF1Res) * 0.01f + dst[D_F1Res] * 0.5f, 0.0f, 1.0f);
        const float oct2 = get(kF2Key) * 0.01f * keyOct + get(kF2Env) * 0.01f * fe * 5.0f + dst[D_F2Cut] * 5.0f;
        v.f2cut = clamp(get(kF2Cut) * std::exp2(oct2), 20.0f, 18000.0f); v.f2res = clamp(get(kF2Res) * 0.01f, 0.0f, 1.0f);
        v.f1a.set(v.f1cut, v.f1res); v.f1b.set(v.f1cut, v.f1res * 0.3f);
        const float drv = get(kF1Drive) * 0.01f;
        v.f1a.setDrive(1.0f + drv * 6.0f);
        v.f2.set(v.f2cut, v.f2res);
    }

    void render(mpc::ProcessContext& ctx, int from, int to)
    {
        float* L = ctx.outputs[0]; float* R = ctx.numOutputs > 1 ? ctx.outputs[1] : ctx.outputs[0];
        if (from == 0) for (int i = 0; i < ctx.numFrames; ++i) { L[i] = 0; if (R != L) R[i] = 0; }
        const int tbl[3] = {getInt(kO1Table), getInt(kO2Table), getInt(kO3Table)};
        const int m1 = getInt(kM1Mode), m2 = getInt(kM2Mode), f1t = getInt(kF1Type), f2t = getInt(kF2Type);
        const bool par = getInt(kRoute) == 1; const int uni = getInt(kO1Uni);
        const float glideCoef = glideMs_ > 0.0f ? 1.0f - std::exp(-1.0f / (0.001f * glideMs_ * sr_)) : 1.0f;
        for (int n = from; n < to; ++n)
        {
            float lfoV[3]; for (int i = 0; i < 3; ++i) lfoV[i] = lfo_[i].process();
            float sumL = 0;
            for (int vi = 0; vi < kVoices; ++vi)
            {
                Voice& v = voices_[vi];
                if (!v.aenv.isActive()) { v.active = false; continue; }
                v.aV = v.aenv.process(); v.fV = v.fenv.process(); v.mV = v.menv.process();
                v.curNote += ((float)v.note - v.curNote) * glideCoef;
                if (v.ctrl-- <= 0) { v.ctrl = kTick - 1; tick(v, lfoV); }
                // oscillators: osc3 first (modulator for mutator 2), osc2 (modulator for mutator 1), then osc1
                bool w3 = false, w2 = false, w1 = false;
                const float o3 = readWT(tbl[2], v.pos[2], v.mip[2], v.ph[2]);
                v.ph[2] += v.inc[2]; w3 = v.ph[2] >= 1.0f; if (w3) v.ph[2] -= 1.0f;
                const float o2 = mutate(m2, v.m2, tbl[1], v.pos[1], v.mip[1], v.ph[1], v.inc[1], o3, w3, w2);
                const float o1 = mutate(m1, v.m1, tbl[0], v.pos[0], v.mip[0], v.ph[0], v.inc[0], o2, w2, w1);
                float x = o1 * v.lvl[0] + o2 * v.lvl[1] + o3 * v.lvl[2];
                if (uni > 1)
                {
                    float u = readWT(tbl[0], v.pos[0], v.mip[0], v.phU[0]); v.phU[0] += v.incU[0]; if (v.phU[0] >= 1.0f) v.phU[0] -= 1.0f;
                    if (uni > 2) { u += readWT(tbl[0], v.pos[0], v.mip[0], v.phU[1]); v.phU[1] += v.incU[1]; if (v.phU[1] >= 1.0f) v.phU[1] -= 1.0f; }
                    x = (x + u * v.lvl[0]) * (uni > 2 ? 0.58f : 0.7f);
                }
                if (v.noiseLvl > 0.0f) x += v.rng.nextBipolar() * v.noiseLvl * 0.5f;
                const float y = filt(v, x, f1t, f2t, par);
                const float g = v.aV * v.ampMod * (1.0f - velSens_ + velSens_ * v.vel) * kVoiceGain;
                sumL += y * g;
            }
            L[n] += sumL; if (R != L) R[n] += sumL;
        }
    }

    // Mutator: returns the slave oscillator sample and advances its phase. `mod` is the modulator oscillator's output,
    // `masterWrap` says the modulator's phase wrapped this sample (hard sync), `wrapped` reports this oscillator's own wrap.
    inline float mutate(int mode, float amt, int tb, float pos, int mip, float& ph, float inc, float mod, bool masterWrap, bool& wrapped)
    {
        if (mode == 2 && masterWrap) ph = 0.0f;
        float p = ph;
        if (mode == 1) { p += amt * 0.35f * mod; p -= std::floor(p); }
        else if (mode == 4) { p += amt * 0.35f * std::sin(6.2831853f * p); p -= std::floor(p); }
        float y = readWT(tb, pos, mip, p);
        if (mode == 3) y = y * (1.0f - amt) + amt * 2.0f * y * mod;
        else if (mode == 5) y = fastSin01(y * (0.16f * (1.0f + amt * 5.0f)));
        ph += (mode == 2) ? inc * (1.0f + amt * 6.0f) : inc;
        wrapped = ph >= 1.0f; if (wrapped) ph -= std::floor(ph);
        return y;
    }

    inline float filt(Voice& v, float x, int f1t, int f2t, bool par)
    {
        float a;
        if (f1t == 1) { a = v.f1a.process(x, SVF::Mode::Lowpass); a = v.f1b.process(a, SVF::Mode::Lowpass); }
        else a = v.f1a.process(x, f1t == 0 ? SVF::Mode::Lowpass : (f1t == 2 ? SVF::Mode::Highpass : (f1t == 3 ? SVF::Mode::Bandpass : SVF::Mode::Notch)));
        const SVF::Mode m2 = f2t == 0 ? SVF::Mode::Lowpass : (f2t == 1 ? SVF::Mode::Highpass : SVF::Mode::Bandpass);
        if (par) return 0.5f * (a + v.f2.process(x, m2));
        return v.f2.process(a, m2);
    }

    const WaveBank* bank_ = nullptr;
    Voice voices_[kVoices];
    LFO lfo_[3];
    Smoother volume_;
    uint8_t stack_[16]; int nStack_ = 0; bool monoGate_ = false, sustain_ = false;
    float wheel_ = 0, bend_ = 0, sr_ = 44100.0f; int age_ = 0;
    mpc::ProcessContext* ctx_ = nullptr;
};

MPC_PLUGIN_ENTRY(Prism)
