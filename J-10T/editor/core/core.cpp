// J-10T editor core: a flat C API around the real J-10T plugin code (the same code that runs on the MPC).
// The editor app loads this as a shared library to play the plugin, read/write every engine parameter,
// and capture patches. MIT (MicroKLONE, Sprocket and Pluto engines).
#include "J10T.cpp"
#include <mutex>
#include <cstdio>

namespace {

struct Core
{
    AEffect* eff = nullptr;
    J10T* p = nullptr;
    std::mutex mu;
    std::vector<VstMidiEvent> pending;
    std::vector<float> outL, outR;
};

VstIntPtr hostCb(AEffect*, VstInt32 opcode, VstInt32, VstIntPtr, void*, float)
{
    return opcode == audioMasterVersion ? 2400 : 0;
}

std::string esc(const std::string& s)
{
    std::string o;
    for (unsigned char c : s)
    {
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c < 0x20) o += ' ';
        else o += (char)c;
    }
    return o;
}

std::string paramJson(int idx, const mpc::Param& pr)
{
    const char* kind = pr.kind == mpc::Param::Kind::Bool ? "bool" : pr.kind == mpc::Param::Kind::Choice ? "choice"
                     : pr.kind == mpc::Param::Kind::Int ? "int" : "float";
    std::string j = "{\"i\":" + std::to_string(idx) + ",\"id\":\"" + esc(pr.id) + "\",\"name\":\"" + esc(pr.name) +
                    "\",\"unit\":\"" + esc(pr.unit) + "\",\"kind\":\"" + kind + "\",\"min\":" + std::to_string(pr.min) +
                    ",\"max\":" + std::to_string(pr.max) + ",\"norm_default\":" + std::to_string(pr.toNormalised(pr.def));
    if (pr.kind == mpc::Param::Kind::Choice)
    {
        j += ",\"choices\":[";
        for (size_t k = 0; k < pr.choices.size(); ++k) j += (k ? ",\"" : "\"") + esc(pr.choices[k]) + "\"";
        j += "]";
    }
    return j + "}";
}

int copyOut(const std::string& s, char* buf, int cap)
{
    if (buf != nullptr && cap > 0)
    {
        const int n = std::min((int)s.size(), cap - 1);
        std::memcpy(buf, s.data(), (size_t)n); buf[n] = 0;
    }
    return (int)s.size();
}

} // namespace

#define API extern "C" __attribute__((visibility("default")))

API void* j10t_create(double sampleRate, int blockSize)
{
    Core* c = new Core();
    c->eff = VSTPluginMain(&hostCb);
    if (c->eff == nullptr) { delete c; return nullptr; }
    c->p = static_cast<J10T*>(c->eff->object);
    c->eff->dispatcher(c->eff, effSetSampleRate, 0, 0, nullptr, (float)sampleRate);
    c->eff->dispatcher(c->eff, effSetBlockSize, 0, blockSize, nullptr, 0.0f);
    c->eff->dispatcher(c->eff, effMainsChanged, 0, 1, nullptr, 0.0f);
    c->outL.assign((size_t)blockSize * 8, 0.0f); c->outR.assign((size_t)blockSize * 8, 0.0f);
    return c;
}

API void j10t_destroy(void* h)
{
    Core* c = static_cast<Core*>(h);
    if (c == nullptr) return;
    c->eff->dispatcher(c->eff, effMainsChanged, 0, 0, nullptr, 0.0f);
    c->eff->dispatcher(c->eff, effClose, 0, 0, nullptr, 0.0f);
    delete c;
}

API void j10t_midi(void* h, int status, int d1, int d2)
{
    Core* c = static_cast<Core*>(h);
    VstMidiEvent e; std::memset(&e, 0, sizeof(e));
    e.type = kVstMidiType; e.byteSize = sizeof(VstMidiEvent);
    e.midiData[0] = (char)status; e.midiData[1] = (char)d1; e.midiData[2] = (char)d2;
    std::lock_guard<std::mutex> g(c->mu);
    if (c->pending.size() < 512) c->pending.push_back(e);
}

API void j10t_process(void* h, float* left, float* right, int n)
{
    Core* c = static_cast<Core*>(h);
    if ((int)c->outL.size() < n) { c->outL.assign((size_t)n, 0.0f); c->outR.assign((size_t)n, 0.0f); }
    {
        std::lock_guard<std::mutex> g(c->mu);
        if (!c->pending.empty())
        {
            std::vector<uint8_t> buf(sizeof(VstEvents) + sizeof(void*) * c->pending.size());
            VstEvents* ev = reinterpret_cast<VstEvents*>(buf.data());
            VstEvent** arr = reinterpret_cast<VstEvent**>(&ev->events[0]);
            ev->numEvents = (VstInt32)c->pending.size();
            for (size_t i = 0; i < c->pending.size(); ++i) arr[i] = reinterpret_cast<VstEvent*>(&c->pending[i]);
            c->eff->dispatcher(c->eff, effProcessEvents, 0, 0, ev, 0.0f);
            c->pending.clear();
        }
    }
    float* outs[2] = {c->outL.data(), c->outR.data()};
    c->eff->processReplacing(c->eff, nullptr, outs, n);
    std::memcpy(left, outs[0], sizeof(float) * (size_t)n);
    std::memcpy(right, outs[1], sizeof(float) * (size_t)n);
}

// ---- engines -------------------------------------------------------------------------------------------
API int j10t_num_engines() { return 7; }
API int j10t_active_engine(void* h) { return static_cast<Core*>(h)->p->targetEngine(); }
API void j10t_set_engine(void* h, int e)   // switches engine and loads that engine's default built-in patch
{
    J10T* p = static_cast<Core*>(h)->p;
    p->set(pEngine, (float)e); p->notifyHostParameterChanged(pEngine);
}
API int j10t_engine_param_count(void* h, int e) { return static_cast<Core*>(h)->p->engineAt(e)->numParams(); }
API int j10t_engine_params_json(void* h, int e, char* buf, int cap)
{
    mpc::Plugin* g = static_cast<Core*>(h)->p->engineAt(e);
    std::string j = "[";
    for (int i = 0; i < g->numParams(); ++i) j += (i ? "," : "") + paramJson(i, g->param(i));
    return copyOut(j + "]", buf, cap);
}
API float j10t_engine_get(void* h, int e, int i) { return static_cast<Core*>(h)->p->engineAt(e)->getNormalised(i); }
API void j10t_engine_set(void* h, int e, int i, float norm) { static_cast<Core*>(h)->p->engineAt(e)->setNormalised(i, norm); }
API int j10t_engine_text(void* h, int e, int i, char* buf, int cap)
{
    return copyOut(static_cast<Core*>(h)->p->engineAt(e)->displayText(i), buf, cap);
}
API int j10t_builtin_count(void* h, int e) { return static_cast<Core*>(h)->p->engineAt(e)->numPrograms(); }
API int j10t_builtin_name(void* h, int e, int i, char* buf, int cap)
{
    return copyOut(static_cast<Core*>(h)->p->engineAt(e)->programName(i), buf, cap);
}
// Load built-in patch i (0-based) of engine e, including its delay/reverb settings, exactly as the MPC does.
API void j10t_load_builtin(void* h, int e, int i)
{
    J10T* p = static_cast<Core*>(h)->p;
    p->set(pEngine, (float)e); p->notifyHostParameterChanged(pEngine);
    p->set(pPatch, (float)(i + 1)); p->notifyHostParameterChanged(pPatch);
}

// ---- J-10T level parameters (volume, delay, reverb, Space) ------------------------------------------------
API int j10t_fx_params_json(void* h, char* buf, int cap)
{
    J10T* p = static_cast<Core*>(h)->p;
    const int idx[] = {pVolume, pMacro0 + 15, pRvSize, pRvDecay, pRvType, pDlyTime, pDlyFb, pDlyMix, pDlySync, pDlyTone, pDlySpread};
    std::string j = "[";
    for (size_t k = 0; k < sizeof(idx) / sizeof(idx[0]); ++k) j += (k ? "," : "") + paramJson(idx[k], p->param(idx[k]));
    return copyOut(j + "]", buf, cap);
}
API float j10t_fx_get(void* h, int i) { return static_cast<Core*>(h)->p->getNormalised(i); }
API void j10t_fx_set(void* h, int i, float norm) { J10T* p = static_cast<Core*>(h)->p; p->setNormalised(i, norm); p->notifyHostParameterChanged(i); }
API int j10t_fx_text(void* h, int i, char* buf, int cap) { return copyOut(static_cast<Core*>(h)->p->displayText(i), buf, cap); }

API int j10t_version() { return 1; }
