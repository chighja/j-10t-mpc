// J-10T (BIG1990): MicroKLONE, Sprocket and Pluto in one instrument.
// One engine plays at a time. Engine and Patch are ordinary parameters; sixteen panel macros control the active
// engine through a per-engine map. MIT.

#include "mpc_plugin.h"
#include "engines/microklone/fx_chain.h"

#include "user_patches.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

mpc::Plugin* make_engine_mk();
mpc::Plugin* make_engine_sp();
mpc::Plugin* make_engine_pl();
mpc::Plugin* make_engine_pr();
mpc::Plugin* make_engine_hx();
mpc::Plugin* make_engine_cj();
mpc::Plugin* make_engine_co();

namespace {

enum P : int { pVolume = 0, pEngine = 1, pPatch = 2, pMacro0 = 3, kMacros = 16,
               pDlyTime = pMacro0 + kMacros, pDlyFb, pDlyTone, pDlyMix, pDlySync, pDlyDiv, pDlySpread, pRvType, pRvSize, pRvDecay, pCount };
// J-10T-level values stored with every baked user program, after the active engine's own parameters.
constexpr int kFxCount = 11;
constexpr float kDivBeats[10] = {0.25f, 0.3333f, 0.5f, 0.6667f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f};
constexpr float kMaxGlide = 0.8f;   // presets never load with a glide above this (engine's own Glide units)
constexpr int kEngines = 7;
const char        kEngineTag[kEngines] = {'K', 'S', 'P', 'R', 'H', 'C', 'O'};

// Macro order: Glide, Osc A, Osc B, Noise, Cutoff, Reso, Env Amt, Color, Atk, Dec, Sus, Rel, LFO Rate, LFO Amt, Chorus, Space.
// Entries are the engine's own parameter index (-1: not available on that engine).
const int kMap[kEngines][kMacros] = {
    /* MicroKLONE */ {2, 15, 16, 17, 19, 20, 21, 23, 29, 30, 31, 32, 34, 41, 82, -1},
    /* Sprocket   */ {2, 9, 13, 18, 21, 22, 23, 19, 29, 30, 31, 32, 34, 36, 53, -1},
    /* Pluto      */ {2, 16, 17, 18, 22, 23, 25, 21, 32, 33, 34, 35, 37, 41, 57, -1},
    /* Prism      */ {2, 9, 16, 22, 28, 29, 32, 6, 40, 41, 42, 43, 53, 55, 99, -1},
    /* Hexa       */ {2, 9, 6, 10, 11, 12, 8, 13, 14, 15, 16, 17, 19, 21, 173, -1},
    /* CJ-90      */ {2, 22, 23, 48, 31, 32, 34, 6, 44, 45, 46, 47, 8, 10, 88, -1},
    /* CJ-Organ   */ {-1, 2, 4, 5, 26, 29, 12, 11, 16, 15, 27, 13, 18, 17, 46, -1},
};

const char* const kShort[kEngines][kMacros] = {
    {"Glide", "Osc1 Lv", "Osc2 Lv", "Noise", "Cutoff", "Reso", "Flt Env", "Drive", "Amp A", "Amp D", "Amp S", "Amp R", "LFO1 Rt", "Vibrato", "Chorus", "Reverb"},
    {"Glide", "Osc1 Lv", "Osc2 Lv", "Noise", "Cutoff", "Emph", "Contour", "Drive", "Amp A", "Amp D", "Amp S", "Amp R", "LFO Rt", "LFO>Flt", "Chorus", "Phaser"},
    {"Glide", "Osc1 Lv", "Osc2 Lv", "Noise", "Cutoff", "Reso", "Flt Env", "HPF", "Amp A", "Amp D", "Amp S", "Amp R", "LFO Rt", "LFO>Flt", "Chorus", "Reverb"},
    {"Glide", "Osc1 Lv", "Osc2 Lv", "Noise", "Cutoff", "Reso", "Flt Env", "Position", "Amp A", "Amp D", "Amp S", "Amp R", "LFO Rt", "LFO>Flt", "Chorus", "Reverb"},
    {"Glide", "Bright", "Feedbk", "Detune", "Tone", "EnvTime", "Vel", "ModDec", "Car A", "Car D", "Car S", "Car R", "LFO Rt", "Vibrato", "Chorus", "Reverb"},
    {"Glide", "Saw I", "Pulse I", "Layer II", "Cutoff", "Reso", "Flt Env", "Bright", "Amp A", "Amp D", "Amp S", "Amp R", "LFO Rt", "Vibrato", "Chorus", "Reverb"},
    {"Glide", "16'", "8'", "4'", "Tone", "Rotary", "Click", "Edge", "Perc Lv", "Perc Dc", "Drive", "Release", "Vib Rt", "Vib Dp", "Chorus", "Reverb"},
};

} // namespace

class J10T : public mpc::Plugin
{
public:
    // Used by the desktop editor (editor/core): direct access to the four engines.
    mpc::Plugin* engineAt(int e) { return eng_[clampEngine(e)].get(); }
    int targetEngine() const { return target_.load(std::memory_order_acquire); }
    J10T() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        eng_[0].reset(make_engine_mk()); eng_[1].reset(make_engine_sp());
        eng_[2].reset(make_engine_pl()); eng_[3].reset(make_engine_pr()); eng_[4].reset(make_engine_hx()); eng_[5].reset(make_engine_cj()); eng_[6].reset(make_engine_co());

        addParam(floatParam("vol", "Volume", -24.0f, 6.0f, 0.0f, "dB", 1));
        addParam(choiceParam("engine", "Engine", {"KLN", "SPR", "PLU", "PRI", "HEX", "CJ9", "ORG"}, 0));
        addParam(intParam("patch", "Patch", 1, kMaxPatch, 1, ""));
        static const char* const names[kMacros] = {"Glide", "Osc A", "Osc B", "Noise", "Cutoff", "Reso", "Env Amt", "Color",
                                                   "Attack", "Decay", "Sustain", "Release", "LFO Rate", "LFO Amt", "Chorus", "Space"};
        for (int m = 0; m < kMacros; ++m)
        {
            char id[16]; std::snprintf(id, sizeof id, "m%02d", m + 1);
            addParam(floatParam(id, names[m], 0.0f, 100.0f, 0.0f, "", 0));
        }
        addParam(logParam("dtime", "Delay Time", 20.0f, 1500.0f, 375.0f, "ms", 0));
        addParam(floatParam("dfb", "Delay Feedback", 0.0f, 95.0f, 35.0f, "%", 0));
        addParam(floatParam("dtone", "Delay Tone", 0.0f, 100.0f, 60.0f, "%", 0));
        addParam(floatParam("dmix", "Delay Mix", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam(choiceParam("dsync", "Delay Sync", {"Free", "Sync"}, 1));
        addParam(choiceParam("ddiv", "Delay Division", {"1/16", "1/8T", "1/8", "1/4T", "1/8.", "1/4", "1/4.", "1/2", "1/2.", "1 bar"}, 2));
        addParam(floatParam("dspread", "Delay Spread", 0.0f, 100.0f, 50.0f, "%", 0));
        addParam(choiceParam("rvtype", "Reverb Type", {"Room", "Hall", "Plate", "Shimmer"}, 1));
        addParam(floatParam("rvsize", "Reverb Size", 0.0f, 100.0f, 60.0f, "%", 0));
        addParam(logParam("rvdec", "Reverb Decay", 0.2f, 20.0f, 2.5f, "s", 1));
        // Built-in programs. First the user's own banked programs (bank-major, so program number = bank start + slot),
        // then one per engine patch (Volume, Engine, Patch; macros follow the patch).
        for (int k = 0; k < kUCount; ++k)
        {
            int b = 0; while (b + 1 < kUBanks && k >= kUBankStart[b + 1]) ++b;
            char nm[40]; std::snprintf(nm, sizeof nm, "%c%03d %s", 'A' + (b % 26), k - kUBankStart[b], kUName[k]);
            nm[24] = 0;
            addProgram(nm, {0.0f, (float)kUEng[k], 1.0f});   // programChanged() then loads the baked values
        }
        for (int e = 0; e < kEngines; ++e)
            for (int i = 0; i < eng_[e]->numPrograms(); ++i)
            {
                std::string n = std::string(1, kEngineTag[e]) + " " + eng_[e]->programName(i);
                if (n.size() > 24) n.resize(24);
                addProgram(n.c_str(), {0.0f, (float)e, (float)(i + 1)});
            }
        loadPatch(0, 0);
        worker_ = std::thread([this] {
            while (!quit_.load(std::memory_order_acquire))
            {
                const int k = pendingUser_.exchange(-1, std::memory_order_acq_rel);
                if (k >= 0) applyUser(k);
                else std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        });
    }

    ~J10T() override { quit_.store(true, std::memory_order_release); if (worker_.joinable()) worker_.join(); }

    void prepare(double sr, int maxBlock) override
    {
        for (auto& e : eng_) { e->internalSetSampleRate(sr); e->internalSetBlockSize(maxBlock); e->prepare(sr, maxBlock); }
        rv_.prepare(sr);
        gain_ = std::pow(10.0f, get(pVolume) / 20.0f);
        sr_ = (float)sr;
        dl_[0].assign((size_t)(sr * 2.0) + 8, 0.0f); dl_[1].assign((size_t)(sr * 2.0) + 8, 0.0f);
        wp_ = 0; dtime_ = 0.375f * (float)sr; lpL_ = lpR_ = 0.0f;
        scratch_[0].assign((size_t)std::max(maxBlock, 64), 0.0f); scratch_[1].assign((size_t)std::max(maxBlock, 64), 0.0f);
    }

    void reset() override
    {
        for (auto& e : eng_) e->reset();
        for (auto& d : dl_) std::fill(d.begin(), d.end(), 0.0f);
        lpL_ = lpR_ = 0.0f;
        rv_.reset();
    }

    void programChanged(int index) override { if (index >= 0 && index < kUCount) applyUser(index); }

    void parameterChanged(int index, float plain) override
    {
        if (busy_) return;
        if (index == pEngine)
        {
            const int e = clampEngine((int)std::lround(plain));
            loadPatch(e, patchIndex(e));
            target_.store(e, std::memory_order_release);
        }
        else if (index == pPatch)
        {
            const int e = clampEngine(getInt(pEngine));
            loadPatch(e, patchIndex(e));
        }
        else if (index == pDlySync) requestDisplayUpdate();
        else if (index >= pMacro0 && index < pDlyTime)
        {
            const int e = clampEngine(getInt(pEngine));
            const int m = kMap[e][index - pMacro0];
            if (m >= 0 && m < eng_[e]->numParams()) eng_[e]->setNormalised(m, macroToEngine(e, index - pMacro0, plain / 100.0f));
        }
    }

    bool formatValue(int index, float plain, std::string& out) override
    {
        const int e = clampEngine(getInt(pEngine));
        if (index == pPatch)
        {
            const int pi = std::min(std::max((int)std::lround(plain), 1), eng_[e]->numPrograms()) - 1;
            out = eng_[e]->programName(pi);
            if (out.size() > 22) out.resize(22);
            return true;
        }
        if (index == pDlyTime && getInt(pDlySync) == 1)
        {
            static const char* const nm[10] = {"1/16", "1/8T", "1/8", "1/4T", "1/8.", "1/4", "1/4.", "1/2", "1/2.", "1 bar"};
            out = nm[std::min(9, std::max(0, (int)(getNormalised(pDlyTime) * 9.999f)))];
            return true;
        }
        if (index == pMacro0 + 15) { out = "Reverb " + std::to_string((int)std::lround(plain)); return true; }
        if (index >= pMacro0 && index < pDlyTime)
        {
            const int m = kMap[e][index - pMacro0];
            if (m < 0 || m >= eng_[e]->numParams()) { out = "--"; return true; }
            std::string v = eng_[e]->displayText(m);
            if (v.size() > 7) v.resize(7);
            out = std::string(kShort[e][index - pMacro0]) + " " + v;
            return true;
        }
        return false;
    }

    void process(mpc::ProcessContext& ctx) override
    {
        const int n = ctx.numFrames;
        // MIDI bank select (CC0 / CC32) + program change pick one of the user's baked programs; the work is done by the
        // worker thread so this stays realtime-safe.
        if (kUCount > 0)
        {
            // Bank select and program change are handled here and not passed on to the engines.
            int kept = 0;
            for (int i = 0; i < ctx.numMidiEvents && kept < (int)midiKeep_.size(); ++i)
            {
                const mpc::MidiEvent& m = ctx.midi[i];
                const uint8_t st = (uint8_t)(m.data[0] & 0xF0);
                if (st == 0xB0 && m.data[1] == 0) bankMsb_ = m.data[2];
                else if (st == 0xB0 && m.data[1] == 32) bankLsb_ = m.data[2];
                else if (st == 0xC0)
                {
                    const int b = std::max(bankMsb_, bankLsb_), pc = m.data[1];
                    if (b < kUBanks && pc < kUBankStart[b + 1] - kUBankStart[b])
                        pendingUser_.store(kUBankStart[b] + pc, std::memory_order_release);
                }
                else midiKeep_[(size_t)kept++] = m;
            }
            ctx.midi = midiKeep_.data(); ctx.numMidiEvents = kept;
        }
        int want = target_.load(std::memory_order_acquire);
        bool swapping = want != active_ && n <= (int)scratch_[0].size();
        if (want != active_ && !swapping) { active_ = want; eng_[active_]->reset(); }   // block larger than scratch: hard swap
        // Outgoing engine: last block, no new notes, fading to silence into scratch buffers.
        if (swapping)
        {
            mpc::ProcessContext oc = ctx;
            float* so[2] = {scratch_[0].data(), scratch_[1].data()};
            for (int c = 0; c < 2; ++c) std::fill(so[c], so[c] + n, 0.0f);
            oc.outputs = so; oc.numMidiEvents = 0;
            mpc::Plugin& old = *eng_[active_];
            old.process(oc);
            const float ot = old.levelTrim();
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < n; ++i) so[c][i] *= ot * (1.0f - (float)i / (float)n);
            old.reset();
            active_ = want;
            eng_[active_]->reset();
        }
        mpc::Plugin& eng = *eng_[active_];
        eng.process(ctx);
        const float trim = eng.levelTrim();
        const float gt = std::pow(10.0f, get(pVolume) / 20.0f);
        for (int c = 0; c < ctx.numOutputs; ++c)
        {
            float* o = ctx.outputs[c];
            if (o == nullptr) continue;
            for (int i = 0; i < n; ++i)
            {
                const float t = (float)i / (float)n;
                const float g = (gain_ + (gt - gain_) * t) * trim;
                o[i] = o[i] * g * (swapping ? t : 1.0f) + (swapping && c < 2 ? scratch_[c][(size_t)i] * g : 0.0f);
            }
        }
        gain_ = gt;
        runDelay(ctx);
        runReverb(ctx);
    }

    // With Sync on, the Delay Time knob picks the note division (1/16 ... 1 bar); the Division parameter is unused.
    int syncDiv() const { return std::min(9, std::max(0, (int)(getNormalised(pDlyTime) * 9.999f))); }

    // Last in the chain: engine modulation (chorus/phaser) > J-10T delay > reverb.
    void runReverb(mpc::ProcessContext& ctx)
    {
        if (ctx.numOutputs < 2) return;
        big::FxParams fp;
        const float mix = get(pMacro0 + 15) * 0.01f;
        fp.rvOn = mix > 0.0005f; fp.rvMix = mix;
        fp.rvType = getInt(pRvType); fp.rvSize = get(pRvSize) * 0.01f; fp.rvDecay = get(pRvDecay);
        rv_.process(ctx.outputs[0], ctx.outputs[1], ctx.numFrames, 120.0, fp);
    }

    void runDelay(mpc::ProcessContext& ctx)
    {
        if (dl_[0].empty() || ctx.numOutputs < 2) return;
        const float mix = get(pDlyMix) * 0.01f;
        const float fb = get(pDlyFb) * 0.01f;
        const float spread = get(pDlySpread) * 0.01f;
        const float tone = get(pDlyTone) * 0.01f;
        float ms = get(pDlyTime);
        if (getInt(pDlySync) == 1)
        {
            const double bpm = (ctx.transport.valid && ctx.transport.bpm > 20.0) ? ctx.transport.bpm : 120.0;
            ms = (float)(60000.0 / bpm * kDivBeats[syncDiv()]);
        }
        const int cap = (int)dl_[0].size() - 4;
        float target = ms * 0.001f * sr_;
        while (target > (float)cap) target *= 0.5f;
        const float lpk = 1.0f - std::exp(-2.0f * 3.14159265f * (1500.0f + tone * tone * 14500.0f) / sr_);
        float* L = ctx.outputs[0]; float* R = ctx.outputs[1];
        for (int i = 0; i < ctx.numFrames; ++i)
        {
            dtime_ += 0.0015f * (target - dtime_);
            const float rp = (float)wp_ - dtime_;
            const int i0 = ((int)std::floor(rp) % (int)dl_[0].size() + (int)dl_[0].size()) % (int)dl_[0].size();
            const int i1 = (i0 + 1) % (int)dl_[0].size();
            const float fr = rp - std::floor(rp);
            const float dL = dl_[0][(size_t)i0] * (1.0f - fr) + dl_[0][(size_t)i1] * fr;
            const float dR = dl_[1][(size_t)i0] * (1.0f - fr) + dl_[1][(size_t)i1] * fr;
            lpL_ += lpk * (dL - lpL_); lpR_ += lpk * (dR - lpR_);
            // ping-pong: spread blends how much of each side's echo feeds the other side
            const float fL = lpL_ * (1.0f - spread) + lpR_ * spread, fR = lpR_ * (1.0f - spread) + lpL_ * spread;
            const float inL = L[i], inR = R[i];
            float wL = inL + fR * fb, wR = inR + fL * fb;
            if (std::fabs(wL) < 1e-20f) wL = 0.0f;
            if (std::fabs(wR) < 1e-20f) wR = 0.0f;
            if (std::fabs(lpL_) < 1e-20f) lpL_ = 0.0f;
            if (std::fabs(lpR_) < 1e-20f) lpR_ = 0.0f;
            dl_[0][(size_t)wp_] = wL;
            dl_[1][(size_t)wp_] = wR;
            L[i] = inL + mix * dL; R[i] = inR + mix * dR;
            if (++wp_ >= (int)dl_[0].size()) wp_ = 0;
        }
    }

    void saveExtraState(std::vector<uint8_t>& out) override
    {
        const int e = clampEngine(getInt(pEngine));
        out.push_back(1); out.push_back((uint8_t)e);
        const uint32_t n = (uint32_t)eng_[e]->numParams();
        for (int i = 0; i < 4; ++i) out.push_back((uint8_t)(n >> (8 * i)));
        for (uint32_t i = 0; i < n; ++i)
        {
            const float f = eng_[e]->getNormalised((int)i);
            uint32_t u; std::memcpy(&u, &f, 4);
            for (int k = 0; k < 4; ++k) out.push_back((uint8_t)(u >> (8 * k)));
        }
    }

    void loadExtraState(const uint8_t* d, size_t size) override
    {
        if (size < 6 || d[0] != 1) return;
        const int e = clampEngine(d[1]);
        uint32_t n = 0; for (int i = 0; i < 4; ++i) n |= (uint32_t)d[2 + i] << (8 * i);
        if (size < 6 + (size_t)n * 4 || (int)n != eng_[e]->numParams()) return;
        busy_ = true;
        for (uint32_t i = 0; i < n; ++i)
        {
            uint32_t u = 0; for (int k = 0; k < 4; ++k) u |= (uint32_t)d[6 + i * 4 + (size_t)k] << (8 * k);
            float f; std::memcpy(&f, &u, 4);
            eng_[e]->setNormalised((int)i, f);
        }
        busy_ = false;
        pushMacros(e);
        target_.store(e, std::memory_order_release);
    }

private:
    static constexpr int kMaxPatch = 180;
    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo info;
        info.name = "J-10T";
        info.vendor = "BIG1990";
        info.uniqueId = MPC_FOURCC('B', 'J', '1', 'T');
        info.version = 1000;
        info.isInstrument = true;
        info.numInputs = 0;
        info.numOutputs = 2;
        info.tailSamples = 6 * 48000;
        return info;
    }
    static int clampEngine(int e) { return e < 0 ? 0 : (e >= kEngines ? kEngines - 1 : e); }
    static float macroToEngine(int, int, float n) { return n; }
    static float engineToMacro(int, int, float n) { return n; }
    int patchIndex(int e) const { return std::min(std::max(getInt(pPatch), 1), eng_[e]->numPrograms()) - 1; }

    void loadPatch(int e, int pi)
    {
        eng_[e]->setProgram(pi);
        // keep every preset's glide at or below kMaxGlide
        if (eng_[e]->numParams() > 2 && eng_[e]->get(2) > kMaxGlide) eng_[e]->set(2, kMaxGlide);
        pushMacros(e);
        importReverb(e);
        importDelay(e);
    }
    // Loads baked user program k (engine, every engine parameter, volume, delay and reverb), exactly as the editor saved it.
    void applyUser(int k)
    {
        if (k < 0 || k >= kUCount) return;
        const int e = clampEngine(kUEng[k]);
        mpc::Plugin& g = *eng_[e];
        const int n = g.numParams();
        if (kUOff[k + 1] - kUOff[k] != n + kFxCount) return;
        const float* d = kUF + kUOff[k];
        const int fx[kFxCount] = {pVolume, pMacro0 + 15, pRvSize, pRvDecay, pRvType, pDlyTime, pDlyFb, pDlyMix, pDlySync, pDlyTone, pDlySpread};
        busy_ = true;
        for (int i = 0; i < n; ++i) g.setNormalised(i, d[i]);
        for (int j = 0; j < kFxCount; ++j) { setNormalised(fx[j], d[n + j]); notifyHostParameterChanged(fx[j]); }
        set(pEngine, (float)e); notifyHostParameterChanged(pEngine);
        busy_ = false;
        pushMacros(e);
        target_.store(e, std::memory_order_release);
    }
    void pushMacros(int e)
    {
        busy_ = true;
        for (int m = 0; m < kMacros - 1; ++m)
        {
            const int ep = kMap[e][m];
            const float v = (ep >= 0 && ep < eng_[e]->numParams()) ? engineToMacro(e, m, eng_[e]->getNormalised(ep)) : 0.0f;
            setNormalised(pMacro0 + m, v);
            notifyHostParameterChanged(pMacro0 + m);
        }
        busy_ = false;
        requestDisplayUpdate();
    }
    // A patch's own delay (MicroKLONE) becomes the J-10T delay; patches without one load with Delay Mix at 0.
    void importDelay(int e)
    {
        mpc::Plugin& g = *eng_[e];
        int on = -1, tm = -1, fb = -1, mx = -1, sy = -1, dv = -1;
        for (int i = 0; i < g.numParams(); ++i)
        {
            const std::string& id = g.param(i).id;
            if (id == "dlon" || id == "fx_dl_on") on = i; else if (id == "dltime" || id == "fx_dl_time") tm = i;
            else if (id == "dlfb" || id == "fx_dl_fb") fb = i; else if (id == "dlmix" || id == "fx_dl_mix") mx = i;
            else if (id == "dlsync") sy = i; else if (id == "dldiv") dv = i;
        }
        float mix = 0, time = 375, feed = 35; int sync = 0; float divN = 0.25f;
        if (on >= 0 && mx >= 0 && g.get(on) > 0.5f)
        {
            mix = 0.0f; // delay stays off by default; the patch's time and feedback still load
            if (tm >= 0) time = g.get(tm);
            if (fb >= 0) feed = g.get(fb);
            if (sy >= 0 && g.get(sy) > 0.5f)
            {
                sync = 1;
                static const char* const nm[10] = {"1/16", "1/8T", "1/8", "1/4T", "1/8.", "1/4", "1/4.", "1/2", "1/2.", "1 bar"};
                const std::string t = dv >= 0 ? g.displayText(dv) : std::string("1/8");
                int idx = 2;
                for (int k = 0; k < 10; ++k) if (t.find(nm[k]) == 0 && (t.size() == std::strlen(nm[k]))) idx = k;
                divN = ((float)idx + 0.5f) / 10.0f;
            }
        }
        busy_ = true;
        set(pDlyMix, std::min(100.0f, mix)); set(pDlyFb, std::min(95.0f, feed)); set(pDlySync, (float)sync);
        if (sync) setNormalised(pDlyTime, divN); else set(pDlyTime, std::min(1500.0f, std::max(20.0f, time)));
        for (int i : {(int)pDlyMix, (int)pDlyFb, (int)pDlySync, (int)pDlyTime}) notifyHostParameterChanged(i);
        busy_ = false;
        requestDisplayUpdate();
    }
    // A patch's own reverb (MicroKLONE) becomes the J-10T reverb settings; Sprocket and Pluto load with it off.
    void importReverb(int e)
    {
        float mix = 0, type = 1, size = 60, dec = 2.5f;
        mpc::Plugin& g = *eng_[e];
        int on = -1, ty = -1, sz = -1, dc = -1, mx = -1;
        for (int i = 0; i < g.numParams(); ++i)
        {
            const std::string& id = g.param(i).id;
            if (id == "rvon" || id == "fx_rv_on") on = i; else if (id == "rvtype" || id == "fx_rv_type") ty = i;
            else if (id == "rvsize" || id == "fx_rv_size") sz = i;
            else if (id == "rvdec" || id == "fx_rv_decay") dc = i; else if (id == "rvmix" || id == "fx_rv_mix") mx = i;
        }
        if (on >= 0 && mx >= 0 && g.get(on) > 0.5f)
        {
            mix = 0.0f; // reverb stays off by default; the patch's type, size and decay still load
            if (ty >= 0) type = g.get(ty);
            if (sz >= 0) size = g.get(sz);
            if (dc >= 0) dec = g.get(dc);
        }
        busy_ = true;
        set(pMacro0 + 15, mix); set(pRvType, type); set(pRvSize, size); set(pRvDecay, dec);
        for (int i : {(int)pMacro0 + 15, (int)pRvType, (int)pRvSize, (int)pRvDecay}) notifyHostParameterChanged(i);
        busy_ = false;
    }

    std::unique_ptr<mpc::Plugin> eng_[kEngines];
    std::atomic<int> target_{0};
    int   active_ = 0;
    std::atomic<bool> busy_{false};
    std::atomic<int> pendingUser_{-1};
    std::atomic<bool> quit_{false};
    std::thread worker_;
    int bankMsb_ = 0, bankLsb_ = 0;
    std::vector<mpc::MidiEvent> midiKeep_ = std::vector<mpc::MidiEvent>(1024);
    float gain_ = 1.0f;
    big::FxChain rv_;
    std::vector<float> scratch_[2], dl_[2];
    int   wp_ = 0;
    float sr_ = 44100.0f, dtime_ = 16000.0f, lpL_ = 0.0f, lpR_ = 0.0f;
};

MPC_PLUGIN_ENTRY(J10T)
