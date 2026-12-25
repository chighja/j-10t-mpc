// Hexa.cpp - a six-operator FM synthesizer engine for the J-T plugins, by BIG1990.
//
// SPDX-License-Identifier: MIT
//
// An original implementation of the classic 6-operator, 32-algorithm phase-modulation architecture: sine operators with
// four-rate / four-level envelopes in a logarithmic level domain, keyboard level and rate scaling, velocity sensitivity,
// ratio or fixed frequency, operator feedback, a pitch envelope and a vibrato/tremolo LFO. It reads the same voice
// parameters a classic 6-op voice is made of, so such voices can be imported 1:1. It is a clone of the *behaviour*, not a
// bit-exact emulation: curves and rates are modelled from the published behaviour of the hardware.
// On top of that there is a small set of performance controls (brightness, envelope time, tone, detune, ...) so the
// J-T panel macros have something musical to move. 16 voices, poly or mono, with the shared BIG1990 chorus/phaser.
//
// Everything on the audio thread is allocation free.

#include <algorithm>
#include <cstring>
#include <cmath>
#include "mpc_plugin.h"
#include "dsp/math.h"
#include "dsp/smoother.h"
#include "dsp/noise.h"
#include "big_modfx.h"

using namespace mpc::dsp;

namespace {

constexpr int kPresetCC = 3;
constexpr int kOps = 6, kVoices = 16, kTick = 16, kTabBits = 12, kTabN = 1 << kTabBits;

static inline float glideKnobToMs(float g) { return g <= 0.0f ? 0.0f : 1500.0f * std::pow(g * 0.1f, 2.2f); }

// ---- the 32 algorithms. edges: "ab" = operator a modulates operator b. Operators are numbered 1..6.
struct AlgDef { const char* edges; const char* car; int fbSrc, fbDst; };
static const AlgDef kAlgDefs[32] = {
    {"65 54 43 21", "13", 6, 6},       {"65 54 43 21", "13", 2, 2},
    {"65 54 32 21", "14", 6, 6},       {"65 54 32 21", "14", 4, 6},
    {"65 43 21", "135", 6, 6},         {"65 43 21", "135", 5, 6},
    {"65 53 43 21", "13", 6, 6},       {"65 53 43 21", "13", 4, 4},       {"65 53 43 21", "13", 2, 2},
    {"32 21 64 54", "14", 3, 3},       {"32 21 64 54", "14", 6, 6},
    {"21 43 53 63", "13", 2, 2},       {"21 43 53 63", "13", 6, 6},
    {"64 54 43 21", "13", 6, 6},       {"64 54 43 21", "13", 2, 2},
    {"65 51 43 31 21", "1", 6, 6},     {"65 51 43 31 21", "1", 2, 2},
    {"65 54 41 31 21", "1", 3, 3},
    {"32 21 64 65", "145", 6, 6},
    {"31 32 64 54", "124", 3, 3},
    {"31 32 64 65", "1245", 3, 3},
    {"21 63 64 65", "1345", 6, 6},
    {"32 64 65", "1245", 3, 3},
    {"63 64 65", "12345", 6, 6},
    {"64 65", "12345", 6, 6},
    {"32 54 64", "124", 6, 6},         {"32 54 64", "124", 3, 3},
    {"21 54 43", "136", 5, 5},
    {"43 65", "1235", 6, 6},
    {"54 43", "1236", 5, 5},
    {"65", "12345", 6, 6},
    {"", "123456", 6, 6},
};

struct Alg
{
    uint8_t modList[kOps][kOps]; uint8_t nMod[kOps];   // operators (0-based) that modulate op i
    uint8_t carList[kOps]; int nCar = 0; bool isCar[kOps];
    int fbSrc = 5, fbDst = 5;
};

// Log-domain level mapping ("units": 8 per octave of amplitude, 127 = full scale).
static const uint8_t kLevelLut[20] = {0, 5, 9, 13, 17, 20, 23, 25, 27, 29, 31, 33, 35, 37, 39, 41, 42, 43, 45, 46};
static inline float lvlUnits(int level) { return (float)(level >= 20 ? 28 + level : kLevelLut[level < 0 ? 0 : level]); }

static const uint8_t kExpScale[33] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 14, 16, 19, 23, 27, 33, 39, 47, 56, 66, 80, 94, 110, 126,
                                      142, 158, 174, 190, 206, 222, 238, 250};
static int scaleCurve(int group, int depth, int curve)
{
    int s;
    if (curve == 0 || curve == 3) s = (group * depth * 329) >> 12;
    else s = (kExpScale[std::min(group, 32)] * depth * 329) >> 15;
    return curve < 2 ? -s : s;
}
static int keyLevelScale(int note, int bp, int ld, int rd, int lc, int rc)
{
    const int offset = note - bp - 17;
    return offset >= 0 ? scaleCurve((offset + 1) / 3, rd, rc) : scaleCurve((-offset + 1) / 3, ld, lc);
}

static inline float velUnits(float sens, int vel)
{
    const int i = std::min(63, std::max(0, vel >> 1));
    const float d = i == 0 ? 0.0f : 254.0f * std::pow((float)i / 63.0f, 0.31f);
    return sens * (d - 239.0f) * (1.0f / 16.0f);
}

// Envelope speed in units per second for a DX-style rate value (0..99 plus rate scaling).
static inline float rateSpeed(int rate, int rs)
{
    int q = (rate * 41) >> 6; q = std::min(63, q + rs);
    return 0.168f * (float)(4 + (q & 3)) * (float)(1 << (q >> 2));
}

// Pitch envelope level -> units (128 units = 48 semitones).
static float pegUnits(int level)
{
    static const int stepUp[18] = {1, 2, 2, 2, 2, 2, 2, 2, 3, 3, 4, 5, 7, 8, 9, 10, 14, 18};
    const int d = std::min(49, std::max(-50, level - 50));
    const int a = d < 0 ? -d : d;
    float u = (float)std::min(a, 31);
    for (int k = 32; k <= a && k <= 49; ++k) u += (float)stepUp[k - 32];
    if (d < 0) { u = -u; if (d == -50) u -= 1.0f; }
    return u;
}

static const float kPmsDepthSt[8] = {0.0f, 0.47f, 0.94f, 1.55f, 2.6f, 4.3f, 7.2f, 12.0f};  // semitones at full depth
static const float kAmsUnits[4] = {0.0f, 10.0f, 17.0f, 40.0f};

struct Tables
{
    float sine[kTabN + 1];
    Alg alg[32];
    Tables()
    {
        for (int i = 0; i <= kTabN; ++i) sine[i] = std::sin(6.283185307f * (float)i / (float)kTabN);
        for (int a = 0; a < 32; ++a)
        {
            Alg& g = alg[a]; std::memset(&g, 0, sizeof g);
            const char* p = kAlgDefs[a].edges;
            while (*p)
            {
                if (*p == ' ') { ++p; continue; }
                const int from = p[0] - '1', to = p[1] - '1'; p += 2;
                g.modList[to][g.nMod[to]++] = (uint8_t)from;
            }
            for (const char* c = kAlgDefs[a].car; *c; ++c) { g.carList[g.nCar++] = (uint8_t)(*c - '1'); g.isCar[*c - '1'] = true; }
            g.fbSrc = kAlgDefs[a].fbSrc - 1; g.fbDst = kAlgDefs[a].fbDst - 1;
        }
    }
};
static const Tables& tables() { static const Tables t; return t; }

} // namespace

class Hexa : public mpc::Plugin
{
public:
    // [P] Parameter order is permanent.
    enum Params
    {
        kVolume, kMode, kGlide, kLegato, kBendRange,
        kAlgorithm, kFeedback, kTranspose, kVelSens, kBright, kDetune, kTone, kETime, kModDecay, kCarAttack, kCarDecay, kCarSustain, kCarRelease,
        kLfoShape, kLfoRate, kLfoDelay, kLfoPmd, kLfoAmd, kLfoSync, kPitchSens, kWheelPmd, kWheelAmd,
        kPeR1, kPeR2, kPeR3, kPeR4, kPeL1, kPeL2, kPeL3, kPeL4,
        kOpBase,                                   // 6 operators x kOpStride parameters, operator 1 first
        kOpEnd = kOpBase + 6 * 21,
        kPhOn = kOpEnd, kPhRate, kPhDepth, kPhCenter, kPhFeedback, kPhStages, kPhMix,
        kChOn, kChSpeed, kChDepth, kChSpread, kChIntensity, kChMix,
        kNumParams
    };
    enum OpField { F_Lvl, F_Mode, F_Coarse, F_Fine, F_Det, F_R1, F_R2, F_R3, F_R4, F_L1, F_L2, F_L3, F_L4,
                   F_VelSens, F_Ams, F_RateScale, F_BreakPt, F_LDepth, F_RDepth, F_LCurve, F_RCurve, kOpStride };
    static constexpr int opIndex(int op1based, int field) { return kOpBase + (op1based - 1) * kOpStride + field; }

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Hexa"; i.vendor = "BIG1990";
        i.uniqueId = MPC_FOURCC('B', 'H', 'x', 'a');
        i.version = 1000; i.isInstrument = true; i.numInputs = 0; i.numOutputs = 2;
        return i;
    }

    Hexa() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        const std::vector<std::string> lfos = {"Triangle", "Saw Down", "Saw Up", "Square", "Sine", "S&H"};
        std::vector<std::string> algs; for (int a = 1; a <= 32; ++a) algs.push_back(std::to_string(a));
        addParam(floatParam ("vol",     "Volume",        -40.0f, 24.0f, -3.0f, "dB", 1));
        addParam(choiceParam("mode",    "Mode",          {"Poly", "Mono"}, 0));
        addParam(floatParam ("glide",   "Glide",         0.0f, 10.0f, 0.0f, "", 1));
        addParam(boolParam  ("legato",  "Legato",        true));
        addParam(intParam   ("bend",    "Bend Range",    0, 12, 2, "st"));
        addParam(intParam   ("alg",     "Algorithm",     1, 32, 1, ""));
        addParam(intParam   ("fb",      "Feedback",      0, 7, 0, ""));
        addParam(intParam   ("trans",   "Transpose",     -24, 24, 0, "st"));
        addParam(floatParam ("velsens", "Velocity",      0.0f, 100.0f, 100.0f, "%", 0));
        addParam(floatParam ("bright",  "Brightness",    0.0f, 100.0f, 50.0f, "%", 0));
        addParam(floatParam ("detune",  "Voice Detune",  0.0f, 30.0f, 0.0f, "ct", 1));
        addParam(logParam   ("tone",    "Tone",          200.0f, 18000.0f, 18000.0f, "Hz", 0));
        addParam(logParam   ("etime",   "Env Time",      0.25f, 4.0f, 1.0f, "x", 2));
        addParam(logParam   ("mdec",    "Mod Decay",     0.25f, 4.0f, 1.0f, "x", 2));
        addParam(logParam   ("catk",    "Carrier Attack",0.25f, 8.0f, 1.0f, "x", 2));
        addParam(logParam   ("cdec",    "Carrier Decay", 0.25f, 8.0f, 1.0f, "x", 2));
        addParam(floatParam ("csus",    "Carrier Sustain", 0.0f, 100.0f, 100.0f, "%", 0));
        addParam(logParam   ("crel",    "Carrier Release", 0.25f, 8.0f, 1.0f, "x", 2));
        addParam(choiceParam("lshp",    "LFO Shape",     lfos, 4));
        addParam(logParam   ("lrate",   "LFO Rate",      0.06f, 50.0f, 5.0f, "Hz", 2));
        addParam(floatParam ("ldelay",  "LFO Delay",     0.0f, 99.0f, 0.0f, "", 0));
        addParam(floatParam ("lpmd",    "LFO Pitch Depth", 0.0f, 99.0f, 0.0f, "", 0));
        addParam(floatParam ("lamd",    "LFO Amp Depth", 0.0f, 99.0f, 0.0f, "", 0));
        addParam(boolParam  ("lsync",   "LFO Key Sync",  true));
        addParam(intParam   ("pms",     "Pitch Mod Sens", 0, 7, 3, ""));
        addParam(floatParam ("whlpmd",  "Wheel>Pitch Depth", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam ("whlamd",  "Wheel>Amp Depth", 0.0f, 100.0f, 0.0f, "%", 0));
        for (int s = 1; s <= 4; ++s) addParam(intParam(("per" + std::to_string(s)).c_str(), ("Pitch EG Rate " + std::to_string(s)).c_str(), 0, 99, 99, ""));
        for (int s = 1; s <= 4; ++s) addParam(intParam(("pel" + std::to_string(s)).c_str(), ("Pitch EG Level " + std::to_string(s)).c_str(), 0, 99, 50, ""));
        const std::vector<std::string> curves = {"-LIN", "-EXP", "+EXP", "+LIN"};
        for (int o = 1; o <= 6; ++o)
        {
            const std::string id = "o" + std::to_string(o), n = "Op" + std::to_string(o) + " ";
            auto I = [&](const char* s, const char* nm, int lo, int hi, int def, const char* unit = "")
            { addParam(intParam((id + s).c_str(), (n + nm).c_str(), lo, hi, def, unit)); };
            I("lvl", "Level", 0, 99, o == 1 ? 99 : 0);
            addParam(choiceParam((id + "mode").c_str(), (n + "Freq Mode").c_str(), {"Ratio", "Fixed"}, 0));
            I("crs", "Coarse", 0, 31, 1); I("fin", "Fine", 0, 99, 0); I("det", "Detune", -7, 7, 0);
            for (int s = 1; s <= 4; ++s) I(("r" + std::to_string(s)).c_str(), ("Rate " + std::to_string(s)).c_str(), 0, 99, 99);
            for (int s = 1; s <= 4; ++s) I(("l" + std::to_string(s)).c_str(), ("Level " + std::to_string(s)).c_str(), 0, 99, s == 4 ? 0 : 99);
            I("vs", "Vel Sens", 0, 7, 0); I("ams", "Amp Mod Sens", 0, 3, 0); I("rs", "Rate Scale", 0, 7, 0);
            I("bp", "Break Point", 0, 99, 39); I("ld", "Left Depth", 0, 99, 0); I("rd", "Right Depth", 0, 99, 0);
            addParam(choiceParam((id + "lc").c_str(), (n + "Left Curve").c_str(), curves, 0));
            addParam(choiceParam((id + "rc").c_str(), (n + "Right Curve").c_str(), curves, 0));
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
        if (numParams() != kNumParams) mpc::log("Hexa: parameter count mismatch (%d vs %d)", numParams(), (int)kNumParams);

        auto program = [this](const char* name, std::initializer_list<std::pair<int, float>> overrides)
        {
            std::vector<float> v((size_t)numParams());
            for (int i = 0; i < numParams(); ++i) v[(size_t)i] = param(i).def;
            for (const auto& o : overrides) v[(size_t)o.first] = o.second;
            addProgram(name, std::move(v));
        };
#define OP(n, f) (opIndex((n), (f)))
#include "presets.inc"
#undef OP
        tab_ = &tables();
        refresh();
    }

    void prepare(double sampleRate, int) override
    {
        sr_ = (float)sampleRate;
        fx_.prepare(sampleRate); lim_.prepare(sampleRate, 0.85f);
        volume_.setTime(10.0f, sampleRate); volume_.snap(dbToGain(get(kVolume)));
        toneZ_ = 0.0f;
        reset();
    }

    void reset() override
    {
        fx_.reset(); lim_.reset();
        for (auto& v : voices_) { v.active = false; v.held = false; v.released = false; }
        nStack_ = 0; sustain_ = false; wheel_ = 0; bend_ = 0; age_ = 0; toneZ_ = 0.0f;
        volume_.snap(dbToGain(get(kVolume)));
    }

    void process(mpc::ProcessContext& ctx) override
    {
        refresh();
        int pos = 0;
        for (int e = 0; e < ctx.numMidiEvents; ++e)
        {
            const mpc::MidiEvent& ev = ctx.midi[e];
            if (ev.sampleOffset > pos) { render(ctx, pos, ev.sampleOffset); pos = ev.sampleOffset; }
            handleMidi(ev);
        }
        render(ctx, pos, ctx.numFrames);
        lfoGlobal_ += (double)cfg_.lfoHz * (double)ctx.numFrames / (double)sr_;
        lfoGlobal_ -= std::floor(lfoGlobal_);
        float* L = ctx.outputs[0]; float* R = ctx.numOutputs > 1 ? ctx.outputs[1] : nullptr;
        const bool toneOn = cfg_.toneHz < 17900.0f;
        const float tk = 1.0f - std::exp(-6.2831853f * cfg_.toneHz / sr_);
        for (int i = 0; i < ctx.numFrames; ++i)
        {
            const float g = volume_.process();
            float x = L[i];
            if (toneOn) { toneZ_ += tk * (x - toneZ_); x = toneZ_; }
            float l = x * g;
            lim_.process(l, l);   // mono signal: same value to both sides
            const float o = softClip(sanitize(l));
            L[i] = o; if (R) R[i] = o;
        }
        if (R) fx_.process(L, R, ctx.numFrames, readFx());
    }

private:
    static constexpr float kVoiceGain = 0.30f;

    struct OpCfg
    {
        int level = 0, mode = 0, coarse = 1, fine = 0, det = 0, vs = 0, ams = 0, rs = 0, bp = 39, ld = 0, rd = 0, lc = 0, rc = 0;
        int rate[4] = {99, 99, 99, 99}, lev[4] = {99, 99, 99, 0};
        float ratio = 1.0f, fixedHz = 1.0f, detMul = 1.0f, lvlU = 0.0f;
        float levU[4] = {127, 127, 127, 0};     // envelope targets in units, after carrier sustain scaling
        float mult[5] = {1, 1, 1, 1, 1};        // per-stage rate multipliers (attack, d1, d2, sustain(unused), release)
    };
    struct Cfg
    {
        const Alg* alg = nullptr; int algIndex = 0, fb = 0, transpose = 0, lfoShape = 4, pms = 3;
        float fbScale = 0, velScale = 1, brightU = 0, detuneCt = 0, toneHz = 18000.0f, lfoHz = 5, lfoDelayS = 0, pmd = 0, amd = 0;
        float wheelPmd = 0, wheelAmd = 0;
        bool lfoSync = true;
        int peRate[4] = {99, 99, 99, 99}; float peU[4] = {0, 0, 0, 0};
        OpCfg op[kOps];
    } cfg_;

    struct Voice
    {
        bool active = false, held = false, released = false;
        int note = 60, age = 0, ctrl = 0; float vel = 1.0f, curNote = 60.0f, detCt = 0.0f;
        float ph[kOps] = {0, 0, 0, 0, 0, 0}, inc[kOps] = {0, 0, 0, 0, 0, 0};
        float e[kOps] = {0, 0, 0, 0, 0, 0}; int stage[kOps] = {5, 5, 5, 5, 5, 5};
        float kv[kOps] = {0, 0, 0, 0, 0, 0};                       // key-scaling + velocity units (static per note)
        float g[kOps] = {0, 0, 0, 0, 0, 0}, gs[kOps] = {0, 0, 0, 0, 0, 0};
        float fb0 = 0, fb1 = 0;
        float pe = 0; int peStage = 5;
        float lfoPh = 0, lfoT = 0, lfoSh = 0;
        Xorshift32 rng{0x2468ACEu};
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

    // ---- per-block settings: read every parameter once
    bool mono_ = false, legato_ = true; float glideMs_ = 0, bendRange_ = 2;
    void refresh()
    {
        const bool m = getInt(kMode) == 1;
        if (m != mono_) { for (auto& v : voices_) { v.released = true; v.held = false; for (int o = 0; o < kOps; ++o) v.stage[o] = std::min(v.stage[o], 4) == 5 ? 5 : 4; v.peStage = 4; } nStack_ = 0; mono_ = m; }
        legato_ = getBool(kLegato);
        glideMs_ = mono_ ? glideKnobToMs(get(kGlide)) : 0.0f;
        bendRange_ = (float)getInt(kBendRange);
        volume_.setTarget(dbToGain(get(kVolume)));
        Cfg& c = cfg_;
        c.algIndex = clamp(getInt(kAlgorithm) - 1, 0, 31); c.alg = &tab_->alg[c.algIndex];
        c.fb = getInt(kFeedback); c.fbScale = c.fb > 0 ? std::exp2((float)c.fb - 8.0f) : 0.0f;
        c.transpose = getInt(kTranspose); c.velScale = get(kVelSens) * 0.01f;
        c.brightU = (get(kBright) - 50.0f) * (24.0f / 50.0f / 0.7525f);
        c.detuneCt = get(kDetune); c.toneHz = get(kTone);
        c.lfoShape = getInt(kLfoShape); c.lfoHz = get(kLfoRate);
        { const float d = get(kLfoDelay) * (1.0f / 99.0f); c.lfoDelayS = d * d * 5.0f; }
        c.pmd = get(kLfoPmd); c.amd = get(kLfoAmd); c.pms = getInt(kPitchSens);
        c.wheelPmd = get(kWheelPmd) * 0.01f; c.wheelAmd = get(kWheelAmd) * 0.01f; c.lfoSync = getBool(kLfoSync);
        for (int s = 0; s < 4; ++s) { c.peRate[s] = getInt(kPeR1 + s); c.peU[s] = pegUnits(getInt(kPeL1 + s)); }
        const float etime = 1.0f / get(kETime), mdec = 1.0f / get(kModDecay), catk = 1.0f / get(kCarAttack),
                    cdec = 1.0f / get(kCarDecay), crel = 1.0f / get(kCarRelease);
        const float susDrop = (1.0f - get(kCarSustain) * 0.01f) * 56.0f;
        for (int o = 0; o < kOps; ++o)
        {
            OpCfg& p = c.op[o]; const int b = kOpBase + o * kOpStride;
            p.level = getInt(b + F_Lvl); p.mode = getInt(b + F_Mode); p.coarse = getInt(b + F_Coarse); p.fine = getInt(b + F_Fine); p.det = getInt(b + F_Det);
            for (int s = 0; s < 4; ++s) { p.rate[s] = getInt(b + F_R1 + s); p.lev[s] = getInt(b + F_L1 + s); }
            p.vs = getInt(b + F_VelSens); p.ams = getInt(b + F_Ams); p.rs = getInt(b + F_RateScale);
            p.bp = getInt(b + F_BreakPt); p.ld = getInt(b + F_LDepth); p.rd = getInt(b + F_RDepth); p.lc = getInt(b + F_LCurve); p.rc = getInt(b + F_RCurve);
            p.ratio = (p.coarse == 0 ? 0.5f : (float)p.coarse) * (1.0f + (float)p.fine * 0.01f);
            p.fixedHz = std::pow(10.0f, (float)(p.coarse & 3) + (float)p.fine * 0.01f);
            p.detMul = std::exp2((float)p.det * 1.2f / 1200.0f);
            p.lvlU = lvlUnits(p.level);
            const bool car = c.alg->isCar[o];
            for (int s = 0; s < 4; ++s) p.levU[s] = lvlUnits(p.lev[s]);
            if (car) { p.levU[2] = std::max(0.0f, p.levU[2] - susDrop); }
            p.mult[0] = etime * (car ? catk : 1.0f);
            p.mult[1] = etime * (car ? cdec : mdec);
            p.mult[2] = etime * (car ? cdec : mdec);
            p.mult[3] = 1.0f;
            p.mult[4] = etime * (car ? crel : 1.0f);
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
    void relVoice(Voice& v)
    {
        v.released = true;
        for (int o = 0; o < kOps; ++o) if (v.stage[o] < 4) v.stage[o] = 4;
        if (v.peStage < 4) v.peStage = 4;
    }
    void panic()
    {
        for (auto& v : voices_) { relVoice(v); v.held = false; }
        nStack_ = 0; sustain_ = false;
    }

    void trigger(Voice& v, int note, int vel, bool fresh)
    {
        const Cfg& c = cfg_;
        v.note = note; v.vel = (float)vel / 127.0f; v.active = true; v.held = false; v.released = false; v.age = ++age_;
        if (fresh)
        {
            v.curNote = (float)note;
            for (int o = 0; o < kOps; ++o) v.ph[o] = 0.0f;
            v.fb0 = v.fb1 = 0.0f;
        }
        v.detCt = c.detuneCt > 0.0f ? v.rng.nextBipolar() * c.detuneCt : 0.0f;
        for (int o = 0; o < kOps; ++o)
        {
            const OpCfg& p = c.op[o];
            const float sens = (float)p.vs * c.velScale;
            const int ks = keyLevelScale(note, p.bp, p.ld, p.rd, p.lc, p.rc);
            v.kv[o] = (float)ks + velUnits(sens, vel);
            // envelope starts from where it is (a fresh voice sits at the release level)
            if (fresh || v.stage[o] == 5) v.e[o] = p.levU[3];
            v.stage[o] = 0;
        }
        v.pe = c.peU[3]; v.peStage = 0;
        v.lfoT = 0.0f; v.lfoSh = v.rng.nextBipolar();
        v.lfoPh = c.lfoSync ? 0.0f : (float)lfoGlobal_;
        tick(v, true);
    }
    void noteOn(int note, int vel)
    {
        if (vel == 0) { noteOff(note); return; }
        if (mono_)
        {
            const bool wasHeld = nStack_ > 0;
            if (nStack_ < 16) stack_[nStack_++] = (uint8_t)note;
            Voice& v = voices_[0];
            if (wasHeld && legato_ && v.active && !v.released) { v.note = note; v.vel = (float)vel / 127.0f; }
            else trigger(v, note, vel, !v.active || glideMs_ <= 0.0f);
            return;
        }
        int vi = -1, oldest = 0, oldAge = 0x7fffffff;
        for (int i = 0; i < kVoices; ++i)
        {
            if (!voices_[i].active) { vi = i; break; }
            if (voices_[i].age < oldAge) { oldAge = voices_[i].age; oldest = i; }
        }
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
        for (auto& v : voices_) if (v.active && v.note == note && !v.released && !v.held)
        { if (sustain_) v.held = true; else relVoice(v); }
    }

    // ---- control-rate update of one voice: envelopes, gains, frequencies
    void tick(Voice& v, bool first)
    {
        const Cfg& c = cfg_; const float dt = (float)kTick / sr_;
        // LFO
        v.lfoT += dt; v.lfoPh += c.lfoHz * dt;
        if (v.lfoPh >= 1.0f) { v.lfoPh -= std::floor(v.lfoPh); v.lfoSh = v.rng.nextBipolar(); }
        float lfo;
        switch (c.lfoShape)
        {
            case 0: lfo = v.lfoPh < 0.5f ? 4.0f * v.lfoPh - 1.0f : 3.0f - 4.0f * v.lfoPh; break;
            case 1: lfo = 1.0f - 2.0f * v.lfoPh; break;
            case 2: lfo = 2.0f * v.lfoPh - 1.0f; break;
            case 3: lfo = v.lfoPh < 0.5f ? 1.0f : -1.0f; break;
            case 4: lfo = tab_->sine[(int)(v.lfoPh * (float)kTabN) & (kTabN - 1)]; break;
            default: lfo = v.lfoSh; break;
        }
        float ramp = 1.0f;
        if (c.lfoDelayS > 0.0f) ramp = clamp((v.lfoT - c.lfoDelayS) / (0.5f * c.lfoDelayS + 0.02f), 0.0f, 1.0f);
        const float pmd = std::min(99.0f, c.pmd + wheel_ * c.wheelPmd * 99.0f) * (1.0f / 99.0f);
        const float amd = std::min(99.0f, c.amd + wheel_ * c.wheelAmd * 99.0f) * (1.0f / 99.0f);
        const float lfoSemis = lfo * ramp * pmd * kPmsDepthSt[clamp(c.pms, 0, 7)];
        const float lfoUni = (0.5f + 0.5f * lfo) * ramp * amd;
        // pitch envelope
        stepPitchEnv(v, dt);
        const float peSemis = v.pe * (48.0f / 128.0f);
        // pitch
        v.curNote += ((float)v.note - v.curNote) * glideCoef_;
        const float semis = (v.curNote - 60.0f) + (float)c.transpose + bend_ * bendRange_ + peSemis + lfoSemis + v.detCt * 0.01f;
        const float pitchMul = std::exp2(semis * (1.0f / 12.0f));
        const float baseHz = 261.6256f * pitchMul;
        bool alive = false;
        for (int o = 0; o < kOps; ++o)
        {
            const OpCfg& p = c.op[o];
            stepEnv(v, o, p, dt);
            const bool car = c.alg->isCar[o];
            float u = p.lvlU + v.kv[o] + (car ? 0.0f : c.brightU);
            u = clamp(u, 0.0f, 127.0f + (car ? 0.0f : 20.0f));
            float total = (u - 127.0f) + (v.e[o] - 127.0f) - kAmsUnits[clamp(p.ams, 0, 3)] * lfoUni;
            const float gTarget = total < -96.0f ? 0.0f : std::exp2(total * 0.125f);
            if (first) { v.g[o] = gTarget; v.gs[o] = 0.0f; }
            else { v.gs[o] = (gTarget - v.g[o]) * (1.0f / (float)kTick); }
            if (car && gTarget > 1.0e-5f) alive = true;
            if (car && v.stage[o] < 4 && !v.released) alive = true;
            float hz = p.mode == 1 ? p.fixedHz : baseHz * p.ratio * p.detMul;
            v.inc[o] = clamp(hz / sr_, 0.0f, 0.45f);
        }
        v.ctrl = kTick - 1;
        if (!first && v.released && !alive) v.active = false;
    }

    void stepPitchEnv(Voice& v, float dt)
    {
        const Cfg& c = cfg_;
        if (v.peStage >= 3 && v.peStage != 4) return;    // sustain
        if (v.peStage == 5) return;
        const int s = v.peStage;                          // 0..2 attack-ish stages, 4 release
        const float tgt = s == 4 ? c.peU[3] : c.peU[s];
        const int rate = c.peRate[s == 4 ? 3 : s];
        const float speed = 18.0f * std::exp2((float)rate * (1.0f / 9.0f));
        const float d = tgt - v.pe, step = speed * dt;
        if (std::fabs(d) <= step) { v.pe = tgt; v.peStage = s == 4 ? 5 : s + 1; }
        else v.pe += d > 0 ? step : -step;
    }

    void stepEnv(Voice& v, int o, const OpCfg& p, float dt)
    {
        for (int guard = 0; guard < 4; ++guard)
        {
            const int s = v.stage[o];
            if (s == 3 || s == 5) return;
            const float tgt = s == 4 ? p.levU[3] : p.levU[s];
            const int rate = s == 4 ? p.rate[3] : p.rate[s];
            const float spd = rateSpeed(rate, rateScaleOf(v, p)) * p.mult[s];
            float& e = v.e[o];
            if (e < tgt - 1.0e-3f)
            {
                if (tgt > 48.0f && e < 48.0f) e = 48.0f;
                const float f = std::max(0.03f, (16.3f - e * 0.125f) * (1.0f / 10.3f));
                e += 2.5f * spd * f * dt;
                if (e >= tgt - 0.3f) { e = tgt; v.stage[o] = s == 4 ? 5 : s + 1; continue; }
                return;
            }
            if (e > tgt + 1.0e-3f)
            {
                e -= spd * dt;
                if (e <= tgt) { e = tgt; v.stage[o] = s == 4 ? 5 : s + 1; continue; }
                return;
            }
            v.stage[o] = s == 4 ? 5 : s + 1;
        }
    }
    static int rateScaleOf(const Voice& v, const OpCfg& p)
    {
        const int x = std::min(31, std::max(0, v.note / 3 - 7));
        return (p.rs * x) >> 3;
    }

    void render(mpc::ProcessContext& ctx, int from, int to)
    {
        float* L = ctx.outputs[0];
        if (from == 0) for (int i = 0; i < ctx.numFrames; ++i) { L[i] = 0; if (ctx.numOutputs > 1) ctx.outputs[1][i] = 0; }
        const Cfg& c = cfg_; const Alg& al = *c.alg;
        glideCoef_ = glideMs_ > 0.0f ? 1.0f - std::exp(-(float)kTick / (0.001f * glideMs_ * sr_)) : 1.0f;
        const float outScale = kVoiceGain / std::sqrt((float)std::max(1, al.nCar));
        const int fbS = al.fbSrc, fbD = al.fbDst; const float fbK = c.fbScale;
        const float* sine = tab_->sine;
        for (int vi = 0; vi < kVoices; ++vi)
        {
            Voice& v = voices_[vi];
            if (!v.active) continue;
            for (int n = from; n < to; ++n)
            {
                if (v.ctrl-- <= 0) { tick(v, false); if (!v.active) break; }
                float out[kOps];
                const float fbv = (v.fb0 + v.fb1) * 0.5f * fbK;
                for (int o = kOps - 1; o >= 0; --o)
                {
                    float mod = 0.0f;
                    const int nm = al.nMod[o];
                    for (int k = 0; k < nm; ++k) mod += out[al.modList[o][k]];
                    mod *= 2.0f;                       // full-level modulator = 4*pi radians of phase deviation
                    if (o == fbD) mod += fbv;
                    float ph = v.ph[o] + v.inc[o]; ph -= (float)(int)ph; v.ph[o] = ph;
                    v.g[o] += v.gs[o];
                    if (v.g[o] <= 1.0e-6f) { out[o] = 0.0f; continue; }
                    float x = ph + mod + 16.0f; x -= (float)(int)x;
                    const float fi = x * (float)kTabN; const int i0 = (int)fi; const float fr = fi - (float)i0;
                    const float s = sine[i0] + (sine[i0 + 1] - sine[i0]) * fr;
                    out[o] = s * v.g[o];
                }
                v.fb1 = v.fb0; v.fb0 = out[fbS];
                float sum = 0.0f;
                for (int k = 0; k < al.nCar; ++k) sum += out[al.carList[k]];
                L[n] += sum * outScale;
            }
        }
    }

    const Tables* tab_ = nullptr;
    Voice voices_[kVoices];
    Smoother volume_;
    uint8_t stack_[16]; int nStack_ = 0; bool sustain_ = false;
    float wheel_ = 0, bend_ = 0, sr_ = 44100.0f, glideCoef_ = 1.0f, toneZ_ = 0.0f; int age_ = 0;
    double lfoGlobal_ = 0.0;
};

MPC_PLUGIN_ENTRY(Hexa)
