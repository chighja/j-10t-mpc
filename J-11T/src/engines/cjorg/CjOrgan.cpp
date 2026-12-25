// CjOrgan.cpp - a combo / drawbar organ engine for the J-T plugins, by BIG1990.
//
// SPDX-License-Identifier: MIT
//
// One engine for the family of electronic organs: top-octave-divider transistor combo organs (square-wave footages, octave
// repeat at the top, voice levers made of fixed filters, key click), a reedier dual-manual flavour, a tonewheel model (sines,
// foldback) and an FM-style pure-sine drawbar organ. Shared controls: nine drawbar footages, percussion, vibrato, seven
// "voice levers" (full, flute, bright, trumpet, trombone, kinura, string), key click, tone, drive, a rotary speaker, and the
// shared BIG1990 chorus and phaser. 24 voices. An original design; it models the architecture, not any particular circuit.
//
// Everything on the audio thread is allocation free (the rotary delay lines are allocated in prepare()).

#include <algorithm>
#include <cstring>
#include <cmath>
#include "mpc_plugin.h"
#include "dsp/math.h"
#include "dsp/smoother.h"
#include "dsp/noise.h"
#include "dsp/delay_line.h"
#include "big_modfx.h"

using namespace mpc::dsp;

namespace {

constexpr int kPresetCC = 3, kVoices = 24, kBars = 9, kTabN = 2048;
static const float kRatio[kBars] = {0.5f, 1.5f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 8.0f};

static inline float polyBlep(float t, float dt)
{
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}
static inline float frac(float x) { return x - (float)(int)x; }

struct Svf
{
    float ic1 = 0, ic2 = 0;
    void reset() { ic1 = ic2 = 0; }
    inline void run(float v0, float a1, float a2, float a3, float k, float& low, float& band, float& high)
    {
        const float v3 = v0 - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1; ic2 = 2.0f * v2 - ic2;
        low = v2; band = v1; high = v0 - k * v1 - v2;
    }
};
struct SvfCoef { float a1 = 0, a2 = 0, a3 = 0, k = 1; };
static inline SvfCoef svfCoef(float hz, float sr, float q)
{
    const float g = std::tan(3.14159265f * std::min(hz, 0.45f * sr) / sr), k = 1.0f / q;
    SvfCoef c; c.a1 = 1.0f / (1.0f + g * (g + k)); c.a2 = g * c.a1; c.a3 = g * c.a2; c.k = k; return c;
}

}  // namespace

class CjOrgan : public mpc::Plugin
{
public:
    enum Params {
        kVolume = 0, kModel, kBar0,                 // nine drawbars: 16', 5 1/3', 8', 4', 2 2/3', 2', 1 3/5', 1 1/3', 1'
        kBarEnd = kBar0 + kBars,
        kWave = kBarEnd, kClick, kRelease, kPerc, kPercDecay, kPercLevel, kVibDepth, kVibRate,
        kLever0,                                    // full, flute, bright, trumpet, trombone, kinura, string
        kLeverEnd = kLever0 + 7,
        kTone = kLeverEnd, kDrive, kRotary, kRotDepth, kTouch, kTranspose, kBendRange, kDrift,
        kPhOn, kPhRate, kPhDepth, kPhCenter, kPhFeedback, kPhStages, kPhMix,
        kChOn, kChSpeed, kChDepth, kChSpread, kChIntensity, kChMix,
        kNumParams
    };

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "CJ-Organ"; i.vendor = "BIG1990";
        i.uniqueId = MPC_FOURCC('B', 'C', 'J', 'O');
        i.version = 1000; i.isInstrument = true; i.numInputs = 0; i.numOutputs = 2;
        return i;
    }

    CjOrgan() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        for (int i = 0; i <= kTabN; ++i) sine_[i] = std::sin(6.2831853f * (float)i / (float)kTabN);
        addParam(floatParam ("vol",    "Volume",        -40.0f, 24.0f, -3.0f, "dB", 1));
        addParam(choiceParam("model",  "Organ Type",    {"Divider", "Reedy", "Tonewheel", "FM Bars"}, 2));
        static const char* ids[kBars] = {"db16", "db513", "db8", "db4", "db223", "db2", "db135", "db113", "db1"};
        static const char* nms[kBars] = {"16'", "5 1/3'", "8'", "4'", "2 2/3'", "2'", "1 3/5'", "1 1/3'", "1'"};
        for (int i = 0; i < kBars; ++i) addParam(intParam(ids[i], (std::string("Bar ") + nms[i]).c_str(), 0, 8, i == 2 ? 8 : 0, ""));
        addParam(floatParam ("wave",   "Wave Edge",     0.0f, 100.0f, 100.0f, "%", 0));
        addParam(floatParam ("click",  "Key Click",     0.0f, 100.0f, 20.0f, "%", 0));
        addParam(logParam   ("rel",    "Release",       5.0f, 600.0f, 30.0f, "ms", 0));
        addParam(choiceParam("perc",   "Percussion",    {"Off", "2nd", "3rd"}, 0));
        addParam(logParam   ("pdec",   "Perc Decay",    0.08f, 2.0f, 0.25f, "s", 2));
        addParam(floatParam ("plev",   "Perc Level",    0.0f, 100.0f, 70.0f, "%", 0));
        addParam(floatParam ("vibdep", "Vibrato Depth", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam(logParam   ("vibrt",  "Vibrato Rate",  2.0f, 10.0f, 6.0f, "Hz", 1));
        static const char* lid[7] = {"lv_full", "lv_flute", "lv_bright", "lv_trump", "lv_tromb", "lv_kinura", "lv_string"};
        static const char* lnm[7] = {"Lever Full", "Lever Flute", "Lever Bright", "Lever Trumpet", "Lever Trombone", "Lever Kinura", "Lever String"};
        for (int i = 0; i < 7; ++i) addParam(floatParam(lid[i], lnm[i], 0.0f, 100.0f, i == 0 ? 100.0f : 0.0f, "%", 0));
        addParam(logParam   ("tone",   "Tone",          500.0f, 18000.0f, 18000.0f, "Hz", 0));
        addParam(floatParam ("drive",  "Drive",         0.0f, 100.0f, 0.0f, "%", 0));
        addParam(choiceParam("rotary", "Rotary",        {"Off", "Slow", "Fast"}, 0));
        addParam(floatParam ("rotdep", "Rotary Depth",  0.0f, 100.0f, 70.0f, "%", 0));
        addParam(floatParam ("touch",  "Touch",         0.0f, 100.0f, 0.0f, "%", 0));
        addParam(intParam   ("trans",  "Transpose",     -24, 24, 0, "st"));
        addParam(intParam   ("bend",   "Bend Range",    0, 12, 2, "st"));
        addParam(floatParam ("drift",  "Analog Drift",  0.0f, 20.0f, 2.0f, "ct", 1));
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
        if (numParams() != kNumParams) mpc::log("CjOrgan: parameter count mismatch (%d vs %d)", numParams(), (int)kNumParams);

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
        rotL_.prepare((int)(0.004 * sampleRate) + 8); rotR_.prepare((int)(0.004 * sampleRate) + 8);
        volume_.setTime(10.0f, sampleRate); volume_.snap(dbToGain(get(kVolume)));
        reset();
    }

    void reset() override
    {
        fx_.reset(); lim_.reset(); rotL_.reset(); rotR_.reset();
        for (auto& v : voices_) v = Voice();
        for (auto& f : lev_) f.reset();
        xo_.reset(); toneZ_ = 0.0f; clickHp_ = 0.0f;
        sustain_ = false; wheel_ = 0; bend_ = 0; age_ = 0; vibPh_ = 0.0f; hornPh_ = drumPh_ = 0.0f; hornRate_ = drumRate_ = 0.0f; held_ = 0;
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
        vibPh_ = frac(vibPh_ + cfg_.vibHz * (float)ctx.numFrames / sr_);
        float* L = ctx.outputs[0]; float* R = ctx.numOutputs > 1 ? ctx.outputs[1] : nullptr;
        const Cfg& c = cfg_;
        SvfCoef fc[6];
        const float cf[6] = {900.0f, 2400.0f, 1300.0f, 420.0f, 1700.0f, 1200.0f};
        const float cq[6] = {0.8f, 0.9f, 1.9f, 1.4f, 3.2f, 0.7f};
        for (int k = 0; k < 6; ++k) fc[k] = svfCoef(cf[k], sr_, cq[k]);
        const SvfCoef xc = svfCoef(800.0f, sr_, 0.7f);
        const float toneK = 1.0f - std::exp(-6.2831853f * c.toneHz / sr_);
        const float driveG = 1.0f + c.drive * 5.0f;
        const float rotTgtH = c.rotary == 2 ? 6.6f : (c.rotary == 1 ? 0.8f : 0.0f), rotTgtD = c.rotary == 2 ? 5.7f : (c.rotary == 1 ? 0.6f : 0.0f);
        const float inertia = 1.0f - std::exp(-1.0f / (1.6f * sr_));
        const float dly0 = 0.0016f * sr_, dlyDepth = 0.0010f * sr_ * c.rotDepth;
        for (int i = 0; i < ctx.numFrames; ++i)
        {
            const float g = volume_.process();
            float x = L[i];
            // voice levers: parallel filters of the footage mix
            float lowv, bandv, highv, mix = x * c.lever[0];
            lev_[0].run(x, fc[0].a1, fc[0].a2, fc[0].a3, fc[0].k, lowv, bandv, highv); mix += lowv * 1.6f * c.lever[1];              // flute: low-passed
            lev_[1].run(x, fc[1].a1, fc[1].a2, fc[1].a3, fc[1].k, lowv, bandv, highv); mix += (highv + 0.5f * bandv) * 1.2f * c.lever[2];   // bright
            lev_[2].run(x, fc[2].a1, fc[2].a2, fc[2].a3, fc[2].k, lowv, bandv, highv); mix += bandv * 2.0f * c.lever[3];             // trumpet: nasal band
            lev_[3].run(x, fc[3].a1, fc[3].a2, fc[3].a3, fc[3].k, lowv, bandv, highv); mix += (lowv + bandv) * 1.5f * c.lever[4];    // trombone: dark
            lev_[4].run(x, fc[4].a1, fc[4].a2, fc[4].a3, fc[4].k, lowv, bandv, highv); mix += bandv * 2.6f * c.lever[5];             // kinura: reedy peak
            lev_[5].run(x, fc[5].a1, fc[5].a2, fc[5].a3, fc[5].k, lowv, bandv, highv); mix += (highv * 0.7f + bandv * 0.7f) * c.lever[6]; // string: thin
            toneZ_ += toneK * (mix - toneZ_); mix = toneZ_;
            float s = driveG > 1.01f ? softClip(mix * driveG) / (0.5f + 0.5f * driveG * 0.35f) : mix;
            s = sanitize(s) * g;
            float l, r;
            if (c.rotary == 0 && hornRate_ < 0.01f) { l = r = s; }
            else
            {
                hornRate_ += (rotTgtH - hornRate_) * inertia * 2.0f; drumRate_ += (rotTgtD - drumRate_) * inertia * 2.0f;
                hornPh_ = frac(hornPh_ + hornRate_ / sr_); drumPh_ = frac(drumPh_ + drumRate_ / sr_);
                float low, band, high; xo_.run(s, xc.a1, xc.a2, xc.a3, xc.k, low, band, high);
                const float hs = std::sin(6.2831853f * hornPh_), hc = std::cos(6.2831853f * hornPh_), ds = std::sin(6.2831853f * drumPh_), dc = std::cos(6.2831853f * drumPh_);
                const float d = c.rotDepth;
                rotL_.write(high); rotR_.write(high);
                const float hl = rotL_.readLinear(dly0 + dlyDepth * hs), hr = rotR_.readLinear(dly0 + dlyDepth * hc);
                l = low * (1.0f + 0.35f * d * ds) + hl * (1.0f + 0.7f * d * hs);
                r = low * (1.0f + 0.35f * d * dc) + hr * (1.0f + 0.7f * d * hc);
            }
            lim_.process(l, r);
            L[i] = softClip(sanitize(l)); if (R) R[i] = softClip(sanitize(r));
        }
        if (R) fx_.process(L, R, ctx.numFrames, readFx());
    }

private:
    static constexpr float kVoiceGain = 0.50f;

    struct Cfg
    {
        int model = 2, percMode = 0, rotary = 0; float bar[kBars] = {}, wave = 1, click = 0.2f, relCoef = 0.001f, percDec = 0.25f, percLev = 0.7f, vibDepth = 0, vibHz = 6,
              lever[7] = {1, 0, 0, 0, 0, 0, 0}, toneHz = 18000, drive = 0, rotDepth = 0.7f, touch = 0, driftCt = 0; int transpose = 0; float bendRange = 2;
        float barSum = 1.0f;
    } cfg_;

    struct Voice
    {
        bool active = false, released = false, held = false;
        int note = 60, age = 0; float vel = 1.0f, env = 0.0f, drift = 0.0f, clickEnv = 0.0f, percEnv = 0.0f, percPh = 0.0f;
        float ph[kBars] = {};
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

    void refresh()
    {
        volume_.setTarget(dbToGain(get(kVolume)));
        Cfg& c = cfg_;
        c.model = getInt(kModel); c.percMode = getInt(kPerc); c.rotary = getInt(kRotary);
        float sum = 0.0f;
        for (int i = 0; i < kBars; ++i) { c.bar[i] = (float)getInt(kBar0 + i) / 8.0f; sum += c.bar[i]; }
        c.barSum = std::max(1.0f, sum);
        c.wave = get(kWave) * 0.01f; c.click = get(kClick) * 0.01f;
        c.relCoef = std::exp(-1.0f / (0.001f * get(kRelease) * sr_ + 1.0f)); c.percDec = get(kPercDecay); c.percLev = get(kPercLevel) * 0.01f;
        c.vibDepth = get(kVibDepth) * 0.01f; c.vibHz = get(kVibRate);
        for (int i = 0; i < 7; ++i) c.lever[i] = get(kLever0 + i) * 0.01f;
        c.toneHz = get(kTone); c.drive = get(kDrive) * 0.01f; c.rotDepth = get(kRotDepth) * 0.01f; c.touch = get(kTouch) * 0.01f;
        c.transpose = getInt(kTranspose); c.bendRange = (float)getInt(kBendRange); c.driftCt = get(kDrift);
    }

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
                if (!sustain_) for (auto& v : voices_) if (v.held) { v.held = false; v.released = true; }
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
    void panic() { for (auto& v : voices_) { v.released = true; v.held = false; } sustain_ = false; }

    void noteOn(int note, int vel)
    {
        if (vel == 0) { noteOff(note); return; }
        int sounding = 0; for (auto& v : voices_) if (v.active && !v.released) ++sounding;
        int vi = -1, oldest = 0, oldAge = 0x7fffffff;
        for (int i = 0; i < kVoices; ++i)
        {
            if (voices_[i].active && voices_[i].note == note) { vi = i; break; }      // same key again: retrigger in place
            if (!voices_[i].active) { if (vi < 0) vi = i; }
            else if (voices_[i].age < oldAge) { oldAge = voices_[i].age; oldest = i; }
        }
        if (vi < 0) vi = oldest;
        Voice& v = voices_[vi];
        const bool wasActive = v.active;
        v.note = note; v.vel = (float)vel / 127.0f; v.active = true; v.released = false; v.held = false; v.age = ++age_;
        if (!wasActive) { v.env = 0.0f; for (int i = 0; i < kBars; ++i) v.ph[i] = 0.0f; }
        v.drift = cfg_.driftCt > 0.0f ? v.rng.nextBipolar() * cfg_.driftCt : 0.0f;
        v.clickEnv = cfg_.click;
        v.percEnv = (sounding == 0) ? 1.0f : 0.0f;       // single trigger: percussion only on the first key of a phrase
        v.percPh = 0.0f;
    }
    void noteOff(int note)
    {
        for (auto& v : voices_)
            if (v.active && !v.released && !v.held && v.note == note) { if (sustain_) v.held = true; else v.released = true; }
    }

    inline float sineAt(float ph) const
    {
        const float fi = ph * (float)kTabN; const int i0 = (int)fi; const float fr = fi - (float)i0;
        return sine_[i0] + (sine_[i0 + 1] - sine_[i0]) * fr;
    }

    void render(mpc::ProcessContext& ctx, int from, int to)
    {
        float* L = ctx.outputs[0];
        if (from == 0) for (int i = 0; i < ctx.numFrames; ++i) { L[i] = 0; if (ctx.numOutputs > 1) ctx.outputs[1][i] = 0; }
        const Cfg& c = cfg_;
        const float vib = c.vibDepth * (1.0f + 0.0f) * 0.35f + wheel_ * 0.0f;      // semitones at full depth
        const float vibMul = std::exp2((vib * std::sin(6.2831853f * vibPh_)) / 12.0f);
        const float pitchMul = std::exp2((bend_ * c.bendRange + (float)c.transpose) / 12.0f);
        const float percRatio = c.percMode == 1 ? 2.0f : 3.0f;
        const float percK = std::exp(-1.0f / (c.percDec * sr_));
        const float velSc = (1.0f - c.touch);
        for (int vi = 0; vi < kVoices; ++vi)
        {
            Voice& v = voices_[vi];
            if (!v.active) continue;
            const float base = 440.0f * std::exp2(((float)v.note - 69.0f + v.drift * 0.01f) / 12.0f) * pitchMul * vibMul;
            const float velG = velSc + c.touch * v.vel;
            float inc[kBars], gain[kBars];
            for (int b = 0; b < kBars; ++b)
            {
                float f = base * kRatio[b];
                if (c.model == 0 || c.model == 1) { while (f > 7900.0f) f *= 0.5f; }              // divider: the top octave repeats
                else if (c.model == 2) { while (f > 8400.0f) f *= 0.5f; while (f < 32.0f) f *= 2.0f; }   // tonewheel: foldback
                inc[b] = f / sr_; gain[b] = (f > 0.45f * sr_ || c.bar[b] <= 0.0f) ? 0.0f : c.bar[b];
            }
            for (int n = from; n < to; ++n)
            {
                float target = v.released ? 0.0f : 1.0f;
                v.env = v.released ? v.env * c.relCoef : v.env + (target - v.env) * 0.01f * (1.0f + 0.0f) ;   // ~2 ms attack
                if (!v.released && v.env > 0.999f) v.env = 1.0f;
                if (v.released && v.env < 1.0e-4f) { v.active = false; break; }
                float s = 0.0f;
                for (int b = 0; b < kBars; ++b)
                {
                    if (gain[b] <= 0.0f) { v.ph[b] = frac(v.ph[b] + inc[b]); continue; }
                    const float dt = inc[b]; const float ph = v.ph[b];
                    float w;
                    const float sn = sineAt(ph);
                    if (c.model == 3) w = sineAt(frac(ph + 0.12f * sineAt(frac(2.0f * ph)) + 0.08f * c.wave * sineAt(frac(3.0f * ph))));
                    else if (c.model == 2 || c.wave <= 0.001f) w = sn;
                    else
                    {
                        float sh;
                        if (c.model == 0) sh = (ph < 0.5f ? 1.0f : -1.0f) + polyBlep(ph, dt) - polyBlep(frac(ph + 0.5f), dt);
                        else
                        {
                            const float saw = 2.0f * ph - 1.0f - polyBlep(ph, dt);
                            const float pul = 0.5f + (ph < 0.25f ? 1.0f : -1.0f) + polyBlep(ph, dt) - polyBlep(frac(ph + 0.75f), dt);
                            sh = 0.55f * saw + 0.45f * pul;
                        }
                        w = sn + (sh * 0.7f - sn) * c.wave;
                    }
                    s += w * gain[b];
                    v.ph[b] = frac(ph + dt);
                }
                if (c.percMode > 0 && v.percEnv > 1.0e-4f)
                {
                    s += sineAt(v.percPh) * v.percEnv * c.percLev * 2.0f;
                    v.percPh = frac(v.percPh + base * percRatio / sr_); v.percEnv *= percK;
                }
                if (v.clickEnv > 1.0e-4f)
                {
                    s += v.rng.nextBipolar() * v.clickEnv * 3.0f; v.clickEnv *= 0.985f;
                }
                L[n] += s * v.env * velG * kVoiceGain / std::sqrt(c.barSum * 0.35f + 0.4f);
            }
        }
    }

    Voice voices_[kVoices];
    Svf lev_[6], xo_;
    DelayLine rotL_, rotR_;
    Smoother volume_;
    float sine_[kTabN + 1];
    bool sustain_ = false; int held_ = 0;
    float wheel_ = 0, bend_ = 0, sr_ = 44100.0f, toneZ_ = 0.0f, clickHp_ = 0.0f, vibPh_ = 0.0f, hornPh_ = 0.0f, drumPh_ = 0.0f, hornRate_ = 0.0f, drumRate_ = 0.0f; int age_ = 0;
};

MPC_PLUGIN_ENTRY(CjOrgan)
