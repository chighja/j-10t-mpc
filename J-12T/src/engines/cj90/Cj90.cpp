// Cj90.cpp - a two-layer analog polysynth engine for the J-T plugins, by BIG1990.
//
// SPDX-License-Identifier: MIT
//
// Inspired by the big late-1970s dual-layer polyphonic analog synthesizers: two independent layers (I and II), each with its
// own oscillators (saw, pulse with PWM, sub, noise, ring modulation), a high-pass and a resonant 24 dB low-pass filter, and
// two initial-level / attack-level / decay / sustain / release envelopes (one for the filter, one for the amplifier). On top:
// a modulation LFO, a vowel-style formant filter bank, aftertouch and mod-wheel expression, and the shared BIG1990
// chorus and phaser. 12 voices, poly or mono. An original design; it models the architecture, not any particular circuit.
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

constexpr int kPresetCC = 3, kVoices = 12, kTick = 16, kLayers = 2;

static inline float glideKnobToMs(float g) { return g <= 0.0f ? 0.0f : 1500.0f * std::pow(g * 0.1f, 2.2f); }
static inline float polyBlep(float t, float dt)
{
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}

// zero-delay state variable filter (12 dB), one instance per stage
struct Svf
{
    float ic1 = 0, ic2 = 0;
    void reset() { ic1 = ic2 = 0; }
    inline float run(float v0, float a1, float a2, float a3, float k, float& band, float& high)
    {
        const float v3 = v0 - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1; ic2 = 2.0f * v2 - ic2;
        band = v1; high = v0 - k * v1 - v2; return v2;
    }
};
struct SvfCoef { float a1, a2, a3, k; };
static inline SvfCoef svfCoef(float hz, float sr, float q)    // q: 0.5 (none) .. ~10
{
    const float g = std::tan(3.14159265f * std::min(hz, 0.45f * sr) / sr), k = 1.0f / q;
    const float a1 = 1.0f / (1.0f + g * (g + k));
    return {a1, g * a1, g * g * a1, k};
}

}  // namespace

class Cj90 : public mpc::Plugin
{
public:
    enum Params {
        kVolume = 0, kMode, kGlide, kBendRange, kTranspose, kVelSens, kBright,
        kLfoShape, kLfoRate, kLfoDelay, kLfoPitch, kLfoAmp, kWheelVib, kWheelFilt, kAtBright, kAtVib, kDrift,
        kFmtMix, kFmtVowel, kFmtRes,
        kLayerBase,                                   // 2 layers x kLStride parameters, layer I first
        kLayerEnd = kLayerBase + kLayers * 28,
        kPhOn = kLayerEnd, kPhRate, kPhDepth, kPhCenter, kPhFeedback, kPhStages, kPhMix,
        kChOn, kChSpeed, kChDepth, kChSpread, kChIntensity, kChMix,
        kNumParams
    };
    enum LField { L_Level, L_Oct, L_Saw, L_Pulse, L_Pw, L_Pwm, L_Sub, L_Noise, L_Det, L_Ring, L_Hp, L_Lp, L_Res, L_KTrack, L_FEnv, L_LfoF,
                  L_FIl, L_FAl, L_FA, L_FD, L_FS, L_FR, L_AIl, L_AAl, L_AA, L_AD, L_AS, L_AR, kLStride };
    static constexpr int lIndex(int layer1based, int field) { return kLayerBase + (layer1based - 1) * kLStride + field; }

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "CJ-90"; i.vendor = "BIG1990";
        i.uniqueId = MPC_FOURCC('B', 'C', 'J', '9');
        i.version = 1000; i.isInstrument = true; i.numInputs = 0; i.numOutputs = 2;
        return i;
    }

    Cj90() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        addParam(floatParam ("vol",     "Volume",        -40.0f, 24.0f, -3.0f, "dB", 1));
        addParam(choiceParam("mode",    "Mode",          {"Poly", "Mono"}, 0));
        addParam(floatParam ("glide",   "Glide",         0.0f, 10.0f, 0.0f, "", 1));
        addParam(intParam   ("bend",    "Ribbon Range",  0, 12, 2, "st"));
        addParam(intParam   ("trans",   "Transpose",     -24, 24, 0, "st"));
        addParam(floatParam ("velsens", "Velocity",      0.0f, 100.0f, 60.0f, "%", 0));
        addParam(floatParam ("bright",  "Brilliance",    0.0f, 100.0f, 50.0f, "%", 0));
        addParam(choiceParam("lshp",    "LFO Shape",     {"Sine", "Triangle", "Saw Down", "Square", "S&H"}, 0));
        addParam(logParam   ("lrate",   "LFO Rate",      0.05f, 20.0f, 5.0f, "Hz", 2));
        addParam(floatParam ("ldelay",  "LFO Delay",     0.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam ("lpitch",  "LFO Pitch",     0.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam ("lamp",    "LFO Tremolo",   0.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam ("whlvib",  "Wheel>Vibrato", 0.0f, 100.0f, 50.0f, "%", 0));
        addParam(floatParam ("whlflt",  "Wheel>Filter",  -100.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam ("atbr",    "Press>Brilliance", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam ("atvib",   "Press>Vibrato", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam ("drift",   "Analog Drift",  0.0f, 30.0f, 3.0f, "ct", 1));
        addParam(floatParam ("fmix",    "Formant Mix",   0.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam ("fvow",    "Formant Vowel", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam ("fres",    "Formant Peak",  0.0f, 100.0f, 50.0f, "%", 0));
        for (int l = 1; l <= kLayers; ++l)
        {
            const std::string id = l == 1 ? "a_" : "b_", nm = l == 1 ? "I " : "II ";
            const bool one = l == 1;
            auto fp = [&](const char* s, const char* n, float lo, float hi, float d, const char* u, int dec)
                { addParam(floatParam((id + s).c_str(), (nm + n).c_str(), lo, hi, d, u, dec)); };
            auto lp = [&](const char* s, const char* n, float lo, float hi, float d, const char* u, int dec)
                { addParam(logParam((id + s).c_str(), (nm + n).c_str(), lo, hi, d, u, dec)); };
            fp("level", "Level", 0.0f, 100.0f, one ? 100.0f : 0.0f, "%", 0);
            addParam(choiceParam((id + "oct").c_str(), (nm + "Octave").c_str(), {"16'", "8'", "4'"}, 1));
            fp("saw", "Saw", 0.0f, 100.0f, 100.0f, "%", 0);
            fp("pulse", "Pulse", 0.0f, 100.0f, 0.0f, "%", 0);
            fp("pw", "Pulse Width", 5.0f, 95.0f, 50.0f, "%", 0);
            fp("pwm", "PWM Depth", 0.0f, 100.0f, 0.0f, "%", 0);
            fp("sub", "Sub", 0.0f, 100.0f, 0.0f, "%", 0);
            fp("noise", "Noise", 0.0f, 100.0f, 0.0f, "%", 0);
            fp("det", "Osc Detune", 0.0f, 50.0f, 8.0f, "ct", 1);
            fp("ring", "Ring Mod", 0.0f, 100.0f, 0.0f, "%", 0);
            lp("hp", "HP Cutoff", 20.0f, 4000.0f, 20.0f, "Hz", 0);
            lp("lp", "LP Cutoff", 40.0f, 18000.0f, 4000.0f, "Hz", 0);
            fp("res", "Resonance", 0.0f, 100.0f, 10.0f, "%", 0);
            fp("ktrk", "Key Track", 0.0f, 100.0f, 50.0f, "%", 0);
            fp("fenv", "Filter Env Amt", -100.0f, 100.0f, 30.0f, "%", 0);
            fp("lfof", "LFO>Filter", 0.0f, 100.0f, 0.0f, "%", 0);
            fp("f_il", "Filter Initial", 0.0f, 100.0f, 0.0f, "%", 0);
            fp("f_al", "Filter Attack Lvl", 0.0f, 100.0f, 100.0f, "%", 0);
            lp("f_a", "Filter Attack", 0.002f, 10.0f, 0.05f, "s", 3);
            lp("f_d", "Filter Decay", 0.005f, 10.0f, 0.6f, "s", 3);
            fp("f_s", "Filter Sustain", 0.0f, 100.0f, 40.0f, "%", 0);
            lp("f_r", "Filter Release", 0.005f, 10.0f, 0.4f, "s", 3);
            fp("a_il", "Amp Initial", 0.0f, 100.0f, 0.0f, "%", 0);
            fp("a_al", "Amp Attack Lvl", 0.0f, 100.0f, 100.0f, "%", 0);
            lp("a_a", "Amp Attack", 0.002f, 10.0f, 0.01f, "s", 3);
            lp("a_d", "Amp Decay", 0.005f, 10.0f, 0.5f, "s", 3);
            fp("a_s", "Amp Sustain", 0.0f, 100.0f, 80.0f, "%", 0);
            lp("a_r", "Amp Release", 0.005f, 10.0f, 0.3f, "s", 3);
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
        if (numParams() != kNumParams) mpc::log("Cj90: parameter count mismatch (%d vs %d)", numParams(), (int)kNumParams);

        auto program = [this](const char* name, std::initializer_list<std::pair<int, float>> overrides)
        {
            std::vector<float> v((size_t)numParams());
            for (int i = 0; i < numParams(); ++i) v[(size_t)i] = param(i).def;
            for (const auto& o : overrides) v[(size_t)o.first] = o.second;
            addProgram(name, std::move(v));
        };
#include "presets.inc"
        refresh();
    }

    void prepare(double sampleRate, int) override
    {
        sr_ = (float)sampleRate;
        fx_.prepare(sampleRate); lim_.prepare(sampleRate, 0.85f);
        volume_.setTime(10.0f, sampleRate); volume_.snap(dbToGain(get(kVolume)));
        reset();
    }

    void reset() override
    {
        fx_.reset(); lim_.reset();
        for (auto& v : voices_) { v = Voice(); }
        for (auto& f : fmt_) f.reset();
        nStack_ = 0; sustain_ = false; wheel_ = 0; bend_ = 0; press_ = 0; age_ = 0;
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
        float* L = ctx.outputs[0]; float* R = ctx.numOutputs > 1 ? ctx.outputs[1] : nullptr;
        // formant bank (global): three band-pass filters at vowel formants, mixed with the dry signal
        const float fm = cfg_.fmtMix;
        SvfCoef fc[3] = {};
        if (fm > 0.001f) for (int b = 0; b < 3; ++b) fc[b] = svfCoef(cfg_.fmtHz[b], sr_, cfg_.fmtQ);
        for (int i = 0; i < ctx.numFrames; ++i)
        {
            const float g = volume_.process();
            float x = L[i];
            if (fm > 0.001f)
            {
                float wet = 0.0f, bnd, hi;
                for (int b = 0; b < 3; ++b) { fmt_[b].run(x, fc[b].a1, fc[b].a2, fc[b].a3, fc[b].k, bnd, hi); wet += bnd * kFmtGain[b]; }
                x = x * (1.0f - fm) + wet * fm * cfg_.fmtComp;
            }
            float l = x * g;
            lim_.process(l, l);
            const float o = softClip(sanitize(l));
            L[i] = o; if (R) R[i] = o;
        }
        if (R) fx_.process(L, R, ctx.numFrames, readFx());
    }

private:
    static constexpr float kVoiceGain = 0.22f;
    static constexpr float kFmtGain[3] = {1.0f, 0.8f, 0.5f};

    struct LCfg
    {
        float level = 0, saw = 0, pulse = 0, pw = 0.5f, pwm = 0, sub = 0, noise = 0, detCt = 0, ring = 0, hp = 20, lp = 4000, q = 0.7f,
              kTrk = 0.5f, fEnv = 0, lfoF = 0, octMul = 1.0f;
        float fIl = 0, fAl = 1, fA = 0.05f, fD = 0.5f, fS = 0.4f, fR = 0.4f, aIl = 0, aAl = 1, aA = 0.01f, aD = 0.5f, aS = 0.8f, aR = 0.3f;
    };
    struct Cfg
    {
        LCfg l[kLayers];
        int transpose = 0, lfoShape = 0; float velScale = 0.6f, brightOct = 0, lfoHz = 5, lfoDelayS = 0, lfoPitch = 0, lfoAmp = 0, wheelVib = 0, wheelFilt = 0,
              atBright = 0, atVib = 0, driftCt = 0, fmtMix = 0, fmtQ = 4, fmtComp = 1; float fmtHz[3] = {700, 1200, 2600};
    } cfg_;

    struct Env { float v = 0; int stage = 4; };      // 0 attack, 1 decay, 2 sustain, 3 release, 4 off
    struct LState
    {
        float pa = 0, pb = 0, ps = 0, pr = 0;
        Env fe, ae; Svf hp, lp1, lp2;
        float g = 0, gs = 0;         // amp gain (ramped over each control tick)
    };
    struct Voice
    {
        bool active = false, held = false, released = false;
        int note = 60, age = 0, ctrl = 0; float vel = 1.0f, curNote = 60.0f, driftCt = 0.0f, lfoT = 0.0f, lfoSh = 0.0f, lfoPh = 0.0f;
        LState l[kLayers];
        SvfCoef hpc[kLayers], lpc[kLayers]; float inc[kLayers] = {0, 0}, incB[kLayers] = {0, 0}, incR[kLayers] = {0, 0}, pwv[kLayers] = {0.5f, 0.5f};
        float tremG = 1.0f;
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

    bool mono_ = false; float glideMs_ = 0, bendRange_ = 2, glideCoef_ = 1.0f;
    void refresh()
    {
        const bool m = getInt(kMode) == 1;
        if (m != mono_) { for (auto& v : voices_) { if (v.active) relVoice(v); v.held = false; } nStack_ = 0; mono_ = m; }
        glideMs_ = mono_ ? glideKnobToMs(get(kGlide)) : 0.0f;
        bendRange_ = (float)getInt(kBendRange);
        volume_.setTarget(dbToGain(get(kVolume)));
        Cfg& c = cfg_;
        c.transpose = getInt(kTranspose); c.velScale = get(kVelSens) * 0.01f; c.brightOct = (get(kBright) - 50.0f) * (3.0f / 50.0f);
        c.lfoShape = getInt(kLfoShape); c.lfoHz = get(kLfoRate);
        { const float d = get(kLfoDelay) * 0.01f; c.lfoDelayS = d * d * 4.0f; }
        c.lfoPitch = get(kLfoPitch) * 0.01f; c.lfoAmp = get(kLfoAmp) * 0.01f; c.wheelVib = get(kWheelVib) * 0.01f; c.wheelFilt = get(kWheelFilt) * 0.01f;
        c.atBright = get(kAtBright) * 0.01f; c.atVib = get(kAtVib) * 0.01f; c.driftCt = get(kDrift);
        c.fmtMix = get(kFmtMix) * 0.01f;
        {   // vowel path: A -> E -> I -> O -> U, three formants each
            static const float F[5][3] = {{730, 1090, 2440}, {530, 1840, 2480}, {270, 2290, 3010}, {570, 840, 2410}, {300, 870, 2240}};
            const float pos = get(kFmtVowel) * 0.01f * 4.0f; const int i0 = std::min(3, (int)pos); const float fr = pos - (float)i0;
            for (int b = 0; b < 3; ++b) c.fmtHz[b] = F[i0][b] + (F[i0 + 1][b] - F[i0][b]) * fr;
            c.fmtQ = 2.0f + get(kFmtRes) * 0.01f * 10.0f; c.fmtComp = 0.6f + 0.02f * c.fmtQ;
        }
        for (int li = 0; li < kLayers; ++li)
        {
            LCfg& p = c.l[li]; const int b = kLayerBase + li * kLStride;
            p.level = get(b + L_Level) * 0.01f;
            p.octMul = getInt(b + L_Oct) == 0 ? 0.5f : (getInt(b + L_Oct) == 1 ? 1.0f : 2.0f);
            p.saw = get(b + L_Saw) * 0.01f; p.pulse = get(b + L_Pulse) * 0.01f; p.pw = get(b + L_Pw) * 0.01f; p.pwm = get(b + L_Pwm) * 0.01f;
            p.sub = get(b + L_Sub) * 0.01f; p.noise = get(b + L_Noise) * 0.01f; p.detCt = get(b + L_Det); p.ring = get(b + L_Ring) * 0.01f;
            p.hp = get(b + L_Hp); p.lp = get(b + L_Lp); p.q = 0.55f + get(b + L_Res) * 0.01f * 9.0f;
            p.kTrk = get(b + L_KTrack) * 0.01f; p.fEnv = get(b + L_FEnv) * 0.01f; p.lfoF = get(b + L_LfoF) * 0.01f;
            p.fIl = get(b + L_FIl) * 0.01f; p.fAl = get(b + L_FAl) * 0.01f; p.fA = get(b + L_FA); p.fD = get(b + L_FD); p.fS = get(b + L_FS) * 0.01f; p.fR = get(b + L_FR);
            p.aIl = get(b + L_AIl) * 0.01f; p.aAl = get(b + L_AAl) * 0.01f; p.aA = get(b + L_AA); p.aD = get(b + L_AD); p.aS = get(b + L_AS) * 0.01f; p.aR = get(b + L_AR);
        }
    }

    void handleMidi(const mpc::MidiEvent& ev)
    {
        if (ev.isNoteOn()) noteOn(ev.note(), ev.velocity());
        else if (ev.isNoteOff()) noteOff(ev.note());
        else if (ev.isProgramChange()) selectProgram(ev.data[1]);
        else if (ev.isAllNotesOff()) panic();
        else if (ev.isAftertouch()) press_ = (float)ev.data[1] / 127.0f;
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
        for (int l = 0; l < kLayers; ++l) { if (v.l[l].fe.stage < 3) v.l[l].fe.stage = 3; if (v.l[l].ae.stage < 3) v.l[l].ae.stage = 3; }
    }
    void panic() { for (auto& v : voices_) { relVoice(v); v.held = false; } nStack_ = 0; sustain_ = false; }

    void trigger(Voice& v, int note, int vel, bool fresh)
    {
        const Cfg& c = cfg_;
        v.note = note; v.vel = (float)vel / 127.0f; v.active = true; v.held = false; v.released = false; v.age = ++age_;
        if (fresh)
        {
            v.curNote = (float)note;
            for (int l = 0; l < kLayers; ++l)
            {
                LState& s = v.l[l]; s.pa = v.rng.nextBipolar() * 0.5f + 0.5f; s.pb = v.rng.nextBipolar() * 0.5f + 0.5f; s.ps = 0.0f; s.pr = 0.0f;
                s.hp.reset(); s.lp1.reset(); s.lp2.reset(); s.g = 0.0f;
            }
        }
        v.driftCt = c.driftCt > 0.0f ? v.rng.nextBipolar() * c.driftCt : 0.0f;
        for (int l = 0; l < kLayers; ++l)
        {
            const LCfg& p = c.l[l]; LState& s = v.l[l];
            if (fresh || s.fe.stage == 4) s.fe.v = p.fIl;
            if (fresh || s.ae.stage == 4) s.ae.v = p.aIl;
            s.fe.stage = 0; s.ae.stage = 0;
        }
        v.lfoT = 0.0f; v.lfoSh = v.rng.nextBipolar(); v.lfoPh = 0.0f;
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
            if (wasHeld && v.active && !v.released) { v.note = note; v.vel = (float)vel / 127.0f; }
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
            int k = -1; for (int i = 0; i < nStack_; ++i) if (stack_[i] == note) k = i;
            if (k < 0) return;
            for (int i = k; i + 1 < nStack_; ++i) stack_[i] = stack_[i + 1];
            --nStack_;
            Voice& v = voices_[0];
            if (nStack_ > 0) { v.note = stack_[nStack_ - 1]; return; }
            if (sustain_) v.held = true; else relVoice(v);
            return;
        }
        for (auto& v : voices_)
            if (v.active && !v.released && !v.held && v.note == note) { if (sustain_) v.held = true; else relVoice(v); }
    }

    // ---- control-rate update (every kTick samples)
    static float stepEnv(Env& e, float il, float al, float a, float d, float s, float r, float dt)
    {
        switch (e.stage)
        {
        case 0: { const float step = dt / std::max(0.001f, a); const float span = std::fabs(al - il) + 1e-3f;
                  if (al >= e.v) { e.v += span * step; if (e.v >= al) { e.v = al; e.stage = 1; } }
                  else { e.v -= span * step; if (e.v <= al) { e.v = al; e.stage = 1; } } break; }
        case 1: { const float step = dt / std::max(0.001f, d); const float span = std::fabs(al - s) + 1e-3f;
                  if (e.v > s) { e.v -= span * step; if (e.v <= s) { e.v = s; e.stage = 2; } }
                  else { e.v += span * step; if (e.v >= s) { e.v = s; e.stage = 2; } } break; }
        case 2: e.v = s; break;
        case 3: { e.v *= std::exp(-3.0f * dt / std::max(0.001f, r)); if (e.v <= 0.004f) { e.v = 0.0f; e.stage = 4; } break; }
        default: e.v = 0.0f; break;
        }
        return e.v;
    }

    void tick(Voice& v, bool first)
    {
        const Cfg& c = cfg_; const float dt = (float)kTick / sr_;
        v.ctrl = kTick;
        const float target = (float)v.note;
        if (glideMs_ > 0.0f && !first) v.curNote += (target - v.curNote) * glideCoef_; else v.curNote = target;
        v.lfoT += dt; v.lfoPh += c.lfoHz * dt; if (v.lfoPh >= 1.0f) { v.lfoPh -= 1.0f; v.lfoSh = v.rng.nextBipolar(); }
        float lfo;
        switch (c.lfoShape)
        {
        case 1: lfo = 4.0f * std::fabs(v.lfoPh - 0.5f) - 1.0f; break;
        case 2: lfo = 1.0f - 2.0f * v.lfoPh; break;
        case 3: lfo = v.lfoPh < 0.5f ? 1.0f : -1.0f; break;
        case 4: lfo = v.lfoSh; break;
        default: lfo = std::sin(6.2831853f * v.lfoPh); break;
        }
        const float fade = c.lfoDelayS > 0.001f ? std::min(1.0f, v.lfoT / c.lfoDelayS) : 1.0f;
        const float vibDepth = clamp(c.lfoPitch * fade + wheel_ * c.wheelVib + press_ * c.atVib, 0.0f, 1.5f);
        const float vibSt = lfo * vibDepth * 0.6f;
        const float semis = v.curNote + (float)c.transpose + bend_ * bendRange_ + vibSt + v.driftCt * 0.01f;
        const float f0 = 440.0f * std::exp2((semis - 69.0f) / 12.0f);
        v.tremG = 1.0f - c.lfoAmp * 0.5f * (1.0f + lfo) * fade;
        const float velG = (1.0f - c.velScale) + c.velScale * v.vel;
        bool any = false;
        for (int l = 0; l < kLayers; ++l)
        {
            const LCfg& p = c.l[l]; LState& s = v.l[l];
            const float fe = stepEnv(s.fe, p.fIl, p.fAl, p.fA, p.fD, p.fS, p.fR, dt);
            const float ae = stepEnv(s.ae, p.aIl, p.aAl, p.aA, p.aD, p.aS, p.aR, dt);
            const float f = f0 * p.octMul;
            const float dm = std::exp2(p.detCt * 0.5f / 1200.0f);
            v.inc[l] = f * dm / sr_; v.incB[l] = f / dm / sr_; v.incR[l] = f * 1.4983f / sr_;
            v.pwv[l] = clamp(p.pw + p.pwm * lfo * 0.45f, 0.05f, 0.95f);
            const float oct = p.kTrk * (semis - 60.0f) / 12.0f + p.fEnv * fe * 6.0f + p.lfoF * lfo * 1.5f + c.brightOct
                              + press_ * c.atBright * 3.0f + wheel_ * c.wheelFilt * 3.0f;
            v.lpc[l] = svfCoef(clamp(p.lp * std::exp2(oct), 30.0f, 0.45f * sr_), sr_, p.q);
            v.hpc[l] = svfCoef(clamp(p.hp * std::exp2(p.kTrk * (semis - 60.0f) / 12.0f * 0.5f), 15.0f, 0.45f * sr_), sr_, 0.7f);
            const float tgt = p.level * ae * ae * velG;
            s.gs = (tgt - s.g) / (float)kTick;
            if (s.ae.stage != 4 || s.g > 1.0e-5f || tgt > 1.0e-5f) any = true;
        }
        if (!any && v.released) v.active = false;
    }

    void render(mpc::ProcessContext& ctx, int from, int to)
    {
        float* L = ctx.outputs[0];
        if (from == 0) for (int i = 0; i < ctx.numFrames; ++i) { L[i] = 0; if (ctx.numOutputs > 1) ctx.outputs[1][i] = 0; }
        const Cfg& c = cfg_;
        glideCoef_ = glideMs_ > 0.0f ? 1.0f - std::exp(-(float)kTick / (0.001f * glideMs_ * sr_)) : 1.0f;
        for (int vi = 0; vi < kVoices; ++vi)
        {
            Voice& v = voices_[vi];
            if (!v.active) continue;
            for (int n = from; n < to; ++n)
            {
                if (v.ctrl-- <= 0) { tick(v, false); if (!v.active) break; }
                float sum = 0.0f;
                for (int l = 0; l < kLayers; ++l)
                {
                    const LCfg& p = c.l[l]; LState& s = v.l[l];
                    s.g += s.gs;
                    if (s.g <= 1.0e-6f && s.gs <= 0.0f) { advance(v, s, l); continue; }
                    float x = 0.0f;
                    const float dA = v.inc[l], dB = v.incB[l];
                    if (p.saw > 0.0f) x += p.saw * (2.0f * s.pa - 1.0f - polyBlep(s.pa, dA));
                    if (p.pulse > 0.0f)
                    {
                        float q = s.pb + v.pwv[l]; q -= (float)(int)q;
                        x += p.pulse * ((s.pb < v.pwv[l] ? 1.0f : -1.0f) + polyBlep(s.pb, dB) - polyBlep(q, dB));
                    }
                    if (p.sub > 0.0f)
                    {
                        const float ph = s.ps, d2 = dA * 0.5f; const float h = ph < 0.5f ? ph + 0.5f : ph - 0.5f;
                        x += p.sub * ((ph < 0.5f ? 1.0f : -1.0f) + polyBlep(ph, d2) - polyBlep(h, d2));
                    }
                    if (p.noise > 0.0f) x += p.noise * v.rng.nextBipolar();
                    if (p.ring > 0.0f) x += p.ring * (2.0f * s.pa - 1.0f) * std::sin(6.2831853f * s.pr);
                    advance(v, s, l);
                    float bnd, hi;
                    s.hp.run(x, v.hpc[l].a1, v.hpc[l].a2, v.hpc[l].a3, v.hpc[l].k, bnd, hi);
                    const float lp1 = s.lp1.run(hi, v.lpc[l].a1, v.lpc[l].a2, v.lpc[l].a3, v.lpc[l].k, bnd, hi);
                    const float lp2 = s.lp2.run(lp1, v.lpc[l].a1, v.lpc[l].a2, v.lpc[l].a3, 1.4f, bnd, hi);
                    sum += lp2 * s.g;
                }
                L[n] += sum * v.tremG * kVoiceGain;
            }
        }
    }
    inline void advance(Voice& v, LState& s, int l)
    {
        s.pa += v.inc[l]; s.pa -= (float)(int)s.pa;
        s.pb += v.incB[l]; s.pb -= (float)(int)s.pb;
        s.ps += v.inc[l] * 0.5f; s.ps -= (float)(int)s.ps;
        s.pr += v.incR[l]; s.pr -= (float)(int)s.pr;
    }

    Voice voices_[kVoices];
    Svf fmt_[3];
    Smoother volume_;
    uint8_t stack_[16]; int nStack_ = 0; bool sustain_ = false;
    float wheel_ = 0, bend_ = 0, press_ = 0, sr_ = 44100.0f; int age_ = 0;
};
constexpr float Cj90::kFmtGain[3];

MPC_PLUGIN_ENTRY(Cj90)
