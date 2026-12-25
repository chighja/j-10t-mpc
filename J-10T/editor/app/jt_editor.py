#!/usr/bin/env python3
"""J-T Editor: play, edit and save patches for J-10T, J-11T and J-12T on your Mac. Runs a small local web app.

Audio comes from the same J-10T code that runs on the MPC. Patches, banks and settings live in ~/J-T-Editor-Library/.
Changed banks are baked into the plugins, rebuilt in the background and can be sent to the MPC.
MIT (it loads the J-10T core: MicroKLONE, Sprocket and Pluto engines).
"""
import copy, argparse, ctypes as C, json, os, platform, sys, threading, time, webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
LIB_DIR = os.path.expanduser("~/J-T-Editor-Library")
OLD_PATCH_FILE = os.path.expanduser("~/J-10T-Editor-Library/patches.json")
PLUGINS = ["J-10T", "J-11T", "J-12T"]
COLORS = {"J-10T": "#ff8200", "J-11T": "#00ff18", "J-12T": "#009fff"}
HUE_SHIFT = {"J-10T": 0.0, "J-11T": 95.0, "J-12T": 172.0}
MAX_BANKS, MAX_SLOTS = 16, 128
ENGINES = ["MicroKLONE", "Sprocket", "Pluto", "Prism", "Hexa", "CJ-90", "CJ-Organ"]


def find_lib():
    if sys.platform == "darwin":
        sub = "mac-arm64" if platform.machine().lower() in ("arm64", "aarch64") else "mac-x86_64"
        return os.path.join(HERE, "lib", sub, "libj10tcore.dylib")
    return os.path.join(HERE, "lib", "linux", "libj10tcore.so")


class Core:
    """Thin ctypes wrapper over the J-10T core library."""
    def __init__(self, path, sample_rate, block):
        L = self.L = C.CDLL(path)
        V, I, F, S = C.c_void_p, C.c_int, C.c_float, C.c_char_p
        sigs = {
            "j10t_create": ([C.c_double, I], V), "j10t_destroy": ([V], None),
            "j10t_process": ([V, V, V, I], None), "j10t_midi": ([V, I, I, I], None),
            "j10t_active_engine": ([V], I), "j10t_set_engine": ([V, I], None),
            "j10t_engine_param_count": ([V, I], I), "j10t_engine_params_json": ([V, I, S, I], I),
            "j10t_engine_get": ([V, I, I], F), "j10t_engine_set": ([V, I, I, F], None),
            "j10t_engine_text": ([V, I, I, S, I], I), "j10t_builtin_count": ([V, I], I),
            "j10t_builtin_name": ([V, I, I, S, I], I), "j10t_load_builtin": ([V, I, I], None),
            "j10t_fx_params_json": ([V, S, I], I), "j10t_fx_get": ([V, I], F), "j10t_fx_set": ([V, I, F], None),
            "j10t_fx_text": ([V, I, S, I], I),
        }
        for name, (args, res) in sigs.items():
            f = getattr(L, name); f.argtypes = args; f.restype = res
        L.j10t_create.restype = V
        self.h = L.j10t_create(float(sample_rate), int(block))
        self.lock = threading.Lock()   # serialises edits from the web threads; the audio thread never takes it
        self.sr = sample_rate

    def _str(self, fn, *args, cap=1 << 20):
        buf = C.create_string_buffer(cap)
        n = fn(self.h, *args, buf, cap)
        return buf.value.decode("utf-8", "replace") if n >= 0 else ""

    def engine_params(self, e): return json.loads(self._str(self.L.j10t_engine_params_json, e))
    def fx_params(self): return json.loads(self._str(self.L.j10t_fx_params_json))
    def engine_text(self, e, i): return self._str(self.L.j10t_engine_text, e, i, cap=256)
    def fx_text(self, i): return self._str(self.L.j10t_fx_text, i, cap=256)
    def builtin_name(self, e, i): return self._str(self.L.j10t_builtin_name, e, i, cap=256)


PRISM_WT_PARAMS = (5, 12, 17)      # o1wt, o2wt, o3wt in Prism's parameter list


class Library:
    """One plugin's patches and banks, saved as one JSON file (J-10T.json, J-11T.json, J-12T.json)."""
    def __init__(self, pid):
        self.pid = pid
        self.path = os.path.join(LIB_DIR, pid + ".json")
        self.lock = threading.Lock()
        self.data = {"version": 4, "next_id": 1, "patches": [], "banks": [], "aliases": {}}
        os.makedirs(LIB_DIR, exist_ok=True)
        if os.path.exists(self.path):
            with open(self.path) as f: self.data = json.load(f)
        elif pid == "J-10T" and os.path.exists(OLD_PATCH_FILE):
            with open(OLD_PATCH_FILE) as f: self.data = json.load(f)      # from the first editor; the old file stays as it is
        self.normalize()

    def normalize(self):
        d = self.data
        d.setdefault("next_id", 1); d.setdefault("patches", []); d.setdefault("aliases", {})
        if d.get("version", 1) < 3:
            # Version 3: the Galileo (2) and Druid (3) engines were removed and index 2 is now Pluto, so patches saved
            # for the old engines cannot be loaded any more. They are kept in "retired" (not lost, not shown, not baked).
            keep = []; d.setdefault("retired", [])
            for p in d["patches"]:
                (d["retired"] if int(p.get("snap", {}).get("engine", 0)) >= 2 else keep).append(p)
            d["patches"] = keep
            d["aliases"] = {k: v for k, v in d["aliases"].items() if k.split(":")[0] in ("0", "1")}
            d["migrated_from_v2"] = len(d["retired"])
        if d.get("version", 1) == 3:
            # Version 4: Prism grew from 16 to 32 wavetables, so the stored wave choice (index / (count - 1)) of its three
            # oscillators is rescaled; the same waves stay selected.
            for p in d["patches"]:
                sn = p.get("snap", {})
                if int(sn.get("engine", 0)) == 3 and len(sn.get("params", [])) == 100:
                    for i in PRISM_WT_PARAMS: sn["params"][i] = round(sn["params"][i] * 15.0 / 31.0, 6)
        d["version"] = 4
        if "banks" not in d:
            d["banks"] = [{"name": "Bank A", "patches": list(d.get("performance", []))}]
        d.pop("performance", None)
        valid = {p["id"] for p in d["patches"]}
        banks = []
        for i, b in enumerate(d["banks"][:MAX_BANKS]):
            banks.append({"name": (b.get("name") or "Bank %s" % chr(65 + i))[:24], "patches": [x for x in b.get("patches", []) if x in valid][:MAX_SLOTS]})
        d["banks"] = banks or [{"name": "Bank A", "patches": []}]

    def save(self):
        tmp = self.path + ".tmp"
        with open(tmp, "w") as f: json.dump(self.data, f, indent=1)
        os.replace(tmp, self.path)
        bk = os.path.join(LIB_DIR, "backup-%s-%s.json" % (self.pid, time.strftime("%Y%m%d")))
        if not os.path.exists(bk):
            with open(bk, "w") as f: json.dump(self.data, f)

    def find(self, pid):
        for p in self.data["patches"]:
            if p["id"] == pid: return p
        return None


def load_settings():
    try:
        with open(os.path.join(LIB_DIR, "settings.json")) as f: return json.load(f)
    except Exception:
        return {}


def save_settings(d):
    os.makedirs(LIB_DIR, exist_ok=True)
    with open(os.path.join(LIB_DIR, "settings.json"), "w") as f: json.dump(d, f, indent=1)


class App:
    def __init__(self, core):
        self.core = core
        self.libs = {p: Library(p) for p in PLUGINS}
        self.settings = load_settings()
        self.pid = self.settings.get("active") if self.settings.get("active") in PLUGINS else "J-10T"
        self.engine = 0
        self.seq = 0
        self.bank_msb = self.bank_lsb = 0
        self.builder = None
        self.current = {"kind": "builtin", "engine": 0, "index": 0, "id": None, "name": "", "dirty": False}
        self.fx_meta = core.fx_params()
        self.eng_meta = [core.engine_params(e) for e in range(len(ENGINES))]
        self.builtin = [[core.builtin_name(e, i) for i in range(core.L.j10t_builtin_count(core.h, e))] for e in range(len(ENGINES))]
        self.load_builtin(0, 0)

    @property
    def lib(self): return self.libs[self.pid]

    def changed(self, pid=None):
        """A plugin's library changed: its baked programs may need rebuilding."""
        if self.builder: self.builder.touch(pid or self.pid)

    def get_data(self, pid):
        with self.libs[pid].lock: return copy.deepcopy(self.libs[pid].data)

    def switch_plugin(self, pid):
        if pid not in PLUGINS: return False
        self.pid = pid; self.settings["active"] = pid; save_settings(self.settings)
        c = self.current
        if c["kind"] == "user":       # the sound stays loaded; it can be saved into this plugin with Save as new
            self.current = {"kind": "builtin", "engine": c["engine"], "index": None, "id": None, "name": c["name"], "dirty": True, "scratch": True}
        return True

    # --- snapshots ---------------------------------------------------------------------------------------
    def snapshot(self):
        c = self.core; e = self.engine
        return {"engine": e,
                "params": [round(c.L.j10t_engine_get(c.h, e, i), 6) for i in range(len(self.eng_meta[e]))],
                "fx": {str(m["i"]): round(c.L.j10t_fx_get(c.h, m["i"]), 6) for m in self.fx_meta}}

    def apply(self, snap):
        c = self.core; e = int(snap["engine"])
        c.L.j10t_set_engine(c.h, e); self.engine = e
        n = len(self.eng_meta[e])
        for i, v in enumerate(snap["params"][:n]): c.L.j10t_engine_set(c.h, e, i, float(v))
        for k, v in snap["fx"].items(): c.L.j10t_fx_set(c.h, int(k), float(v))

    def load_builtin(self, e, i):
        with self.core.lock:
            c = self.core; c.L.j10t_load_builtin(c.h, e, i); self.engine = e
            self.current = {"kind": "builtin", "engine": e, "index": i, "id": None, "name": self.alias_of(e, i) or self.builtin[e][i], "dirty": False}
            self.seq += 1

    def load_user(self, pid):
        p = self.lib.find(pid)
        if p is None: return False
        with self.core.lock:
            self.apply(p["snap"])
            self.current = {"kind": "user", "engine": p["snap"]["engine"], "index": None, "id": pid, "name": p["name"], "dirty": False}
            self.seq += 1
        return True

    # --- state for the UI ------------------------------------------------------------------------------------
    def state(self):
        c = self.core; e = self.engine; n = len(self.eng_meta[e])
        vals = [c.L.j10t_engine_get(c.h, e, i) for i in range(n)]
        texts = [c.engine_text(e, i) for i in range(n)]
        fx = {str(m["i"]): [c.L.j10t_fx_get(c.h, m["i"]), c.fx_text(m["i"])] for m in self.fx_meta}
        return {"engine": e, "values": vals, "texts": texts, "fx": fx, "current": self.current, "plugin": self.pid, "seq": self.seq}

    def alias_of(self, e, i):
        return (self.lib.data.get("aliases") or {}).get("%d:%d" % (e, i))

    def rename_patch(self, pid, name):
        name = (name or "").strip()
        with self.lib.lock:
            p = self.lib.find(pid)
            if p is None or not name: return False
            p["name"] = name; self.lib.save()
        if self.current.get("id") == pid: self.current["name"] = name
        self.changed()
        return True

    def set_alias(self, e, i, name):
        """Your own display name for a stock patch (editor only; empty name restores the stock name)."""
        name = (name or "").strip()
        with self.lib.lock:
            al = self.lib.data.setdefault("aliases", {})
            if name and name != self.builtin[e][i]: al["%d:%d" % (e, i)] = name
            else: al.pop("%d:%d" % (e, i), None)
            self.lib.save()
        c = self.current
        if c["kind"] == "builtin" and c["engine"] == e and c["index"] == i: c["name"] = self.alias_of(e, i) or self.builtin[e][i]

    def library_view(self):
        d = self.lib.data
        return {"aliases": d.get("aliases", {}), "patches": [{"id": p["id"], "name": p["name"], "engine": p["snap"]["engine"], "base": p.get("base", "")} for p in d["patches"]],
                "banks": [{"name": b["name"], "ids": b["patches"]} for b in d["banks"]]}

    def save_patch(self, name, as_new):
        name = (name or "").strip() or "Untitled"
        snap = self.snapshot()
        with self.lib.lock:
            cur = self.current
            base = cur["name"] if cur["kind"] == "builtin" else (self.lib.find(cur["id"]) or {}).get("base", "")
            if cur["kind"] == "user" and not as_new and self.lib.find(cur["id"]):
                p = self.lib.find(cur["id"]); p["name"] = name; p["snap"] = snap
            else:
                p = {"id": self.lib.data["next_id"], "name": name, "snap": snap, "base": base}
                self.lib.data["next_id"] += 1; self.lib.data["patches"].append(p)
            self.lib.save()
        self.current = {"kind": "user", "engine": snap["engine"], "index": None, "id": p["id"], "name": name, "dirty": False}
        self.changed()
        return p["id"]

    def delete_patch(self, pid):
        with self.lib.lock:
            d = self.lib.data
            d["patches"] = [p for p in d["patches"] if p["id"] != pid]
            for b in d["banks"]: b["patches"] = [x for x in b["patches"] if x != pid]
            self.lib.save()
        self.changed()

    def set_banks(self, banks):
        """banks: [{"name": str, "ids": [patch ids]}]. Replaces the bank structure (reorder, add, remove, move, rename)."""
        with self.lib.lock:
            valid = {p["id"] for p in self.lib.data["patches"]}
            out = []
            for i, b in enumerate(banks[:MAX_BANKS]):
                ids, seen = [], set()
                for x in b.get("ids", []):
                    if x in valid and x not in seen: ids.append(x); seen.add(x)
                out.append({"name": (str(b.get("name", "")).strip() or "Bank %s" % chr(65 + i))[:24], "patches": ids[:MAX_SLOTS]})
            self.lib.data["banks"] = out or [{"name": "Bank A", "patches": []}]
            self.lib.save()
        self.changed()

    def program_change(self, bank, n):
        banks = self.lib.data["banks"]
        if 0 <= bank < len(banks) and 0 <= n < len(banks[bank]["patches"]): self.load_user(banks[bank]["patches"][n])


def make_handler(app, ui_dir, audio_info):
    class H(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"
        def log_message(self, *a): pass
        def _send(self, obj, code=200, ctype="application/json"):
            body = obj if isinstance(obj, bytes) else json.dumps(obj).encode()
            self.send_response(code); self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body))); self.send_header("Cache-Control", "no-store"); self.end_headers()
            self.wfile.write(body)
        def _full(self, extra=None):
            d = {**app.state(), "library": app.library_view()}
            if extra: d.update(extra)
            return d
        def do_GET(self):
            if self.path in ("/", "/index.html"):
                with open(os.path.join(ui_dir, "index.html"), "rb") as f: return self._send(f.read(), ctype="text/html; charset=utf-8")
            if self.path == "/favicon.ico": return self._send(b"", 204, "image/x-icon")
            if self.path == "/api/meta":
                return self._send({"engines": ENGINES, "engine_params": app.eng_meta, "fx_params": app.fx_meta,
                                   "builtin": app.builtin, "audio": audio_info, "max_slots": MAX_SLOTS, "max_banks": MAX_BANKS,
                                   "plugins": [{"id": p, "color": COLORS[p], "hue": HUE_SHIFT[p]} for p in PLUGINS],
                                   "settings": {"address": app.settings.get("address", "10.0.0.87"), "drive": app.settings.get("drive", "2")}})
            if self.path == "/api/midi": return self._send({"midi": audio_info.get("midi", []), "error": audio_info.get("midi_error", ""), "backend": audio_info.get("midi_backend", "")})
            if self.path == "/api/state": return self._send(self._full())
            if self.path == "/api/status":
                return self._send({"seq": app.seq, "current": app.current, "engine": app.engine, "plugin": app.pid,
                                   "build": app.builder.view() if app.builder else None})
            self._send({"error": "not found"}, 404)
        def do_POST(self):
            n = int(self.headers.get("Content-Length", "0") or 0)
            q = json.loads(self.rfile.read(n) or b"{}") if n else {}
            c = app.core; p = self.path
            try:
                if p == "/api/param":
                    e = app.engine; c.L.j10t_engine_set(c.h, e, q["i"], q["v"]); app.current["dirty"] = True
                    return self._send({"v": c.L.j10t_engine_get(c.h, e, q["i"]), "text": c.engine_text(e, q["i"])})
                if p == "/api/fx":
                    c.L.j10t_fx_set(c.h, q["i"], q["v"]); app.current["dirty"] = True
                    return self._send({"v": c.L.j10t_fx_get(c.h, q["i"]), "text": c.fx_text(q["i"])})
                if p == "/api/load_builtin": app.load_builtin(q["engine"], q["index"]); return self._send(self._full())
                if p == "/api/load_user":
                    ok = app.load_user(q["id"]); return self._send(self._full({"ok": ok}))
                if p == "/api/set_engine":
                    app.load_builtin(q["engine"], 0); return self._send(self._full())
                if p == "/api/plugin":
                    ok = app.switch_plugin(q["id"]); return self._send(self._full({"ok": ok}))
                if p == "/api/save":
                    pid = app.save_patch(q.get("name"), bool(q.get("as_new"))); return self._send(self._full({"id": pid}))
                if p == "/api/rename":
                    ok = app.rename_patch(q["id"], q["name"]); return self._send(self._full({"ok": ok}))
                if p == "/api/alias":
                    app.set_alias(q["engine"], q["index"], q["name"]); return self._send(self._full())
                if p == "/api/delete": app.delete_patch(q["id"]); return self._send({"library": app.library_view()})
                if p == "/api/banks": app.set_banks(q["banks"]); return self._send({"library": app.library_view()})
                if p == "/api/build_now":
                    if app.builder: app.builder.touch_all(0.1)
                    return self._send({})
                if p == "/api/send":
                    app.settings["address"] = str(q.get("address", "10.0.0.87")).strip(); app.settings["drive"] = str(q.get("drive", "2")).strip(); save_settings(app.settings)
                    ok, msg = app.builder.send([x for x in q.get("plugins", []) if x in PLUGINS], app.settings["address"], app.settings["drive"])
                    return self._send({"ok": ok, "error": msg})
                if p == "/api/note":
                    c.L.j10t_midi(c.h, (0x90 if q["on"] else 0x80) | 0, int(q["note"]), int(q.get("vel", 100)) if q["on"] else 0)
                    return self._send({})
                if p == "/api/panic":
                    for ch in range(1): c.L.j10t_midi(c.h, 0xB0 | ch, 123, 0)
                    return self._send({})
            except Exception as ex:   # keep the app alive; the UI shows the message
                return self._send({"error": str(ex)}, 500)
            self._send({"error": "not found"}, 404)
    return H


def parse_midi_bytes(data, out):
    """Splits raw MIDI bytes into messages (handles running status; skips real-time and system messages)."""
    i, n, status = 0, len(data), 0
    while i < n:
        b = data[i]
        if b >= 0xF8: i += 1; continue                    # real-time (clock etc.)
        if b == 0xF0:                                     # sysex: skip to the end
            while i < n and data[i] != 0xF7: i += 1
            i += 1; continue
        if b >= 0xF0: status = 0; i += 1; continue
        if b >= 0x80: status = b; i += 1; continue
        if not status: i += 1; continue
        need = 1 if (status & 0xF0) in (0xC0, 0xD0) else 2
        if i + need > n: break
        out.append([status] + list(data[i:i + need])); i += need


def coremidi_loop(handle, info):
    """Direct CoreMIDI input (macOS only, no extra packages). Connects to every MIDI source, rescanning every 2 s."""
    CM = C.CDLL("/System/Library/Frameworks/CoreMIDI.framework/CoreMIDI")
    CF = C.CDLL("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")
    V, U32 = C.c_void_p, C.c_uint32
    CF.CFStringCreateWithCString.restype = V; CF.CFStringCreateWithCString.argtypes = [V, C.c_char_p, U32]
    CF.CFStringGetCString.restype = C.c_bool; CF.CFStringGetCString.argtypes = [V, C.c_char_p, C.c_long, U32]
    CF.CFRelease.argtypes = [V]
    CM.MIDIClientCreate.argtypes = [V, V, V, C.POINTER(U32)]; CM.MIDIClientCreate.restype = C.c_int32
    READPROC = C.CFUNCTYPE(None, V, V, V)
    CM.MIDIInputPortCreate.argtypes = [U32, V, READPROC, V, C.POINTER(U32)]; CM.MIDIInputPortCreate.restype = C.c_int32
    CM.MIDIGetNumberOfSources.restype = C.c_ulong
    CM.MIDIGetSource.argtypes = [C.c_ulong]; CM.MIDIGetSource.restype = U32
    CM.MIDIPortConnectSource.argtypes = [U32, U32, V]; CM.MIDIPortConnectSource.restype = C.c_int32
    CM.MIDIObjectGetStringProperty.argtypes = [U32, V, C.POINTER(V)]; CM.MIDIObjectGetStringProperty.restype = C.c_int32
    kName = V.in_dll(CM, "kMIDIPropertyDisplayName")
    UTF8 = 0x08000100
    arm = platform.machine().lower() in ("arm64", "aarch64")

    def on_read(pktlist, _ref, _src):
        try:
            num = U32.from_address(pktlist).value; addr = pktlist + 4
            for _ in range(num):
                length = C.c_uint16.from_address(addr + 8).value
                msgs = []; parse_midi_bytes(C.string_at(addr + 10, length), msgs)
                for m in msgs: handle(m)
                addr += 10 + length
                if arm: addr = (addr + 3) & ~3
        except Exception as ex:
            info["midi_error"] = "MIDI read error: %s" % ex
    keep = READPROC(on_read)                              # must stay referenced

    client = U32(0); name = CF.CFStringCreateWithCString(None, b"J-T Editor", UTF8)
    rc = CM.MIDIClientCreate(name, None, None, C.byref(client))
    if rc: raise RuntimeError("MIDIClientCreate failed (%d)" % rc)
    port = U32(0); pname = CF.CFStringCreateWithCString(None, b"Input", UTF8)
    rc = CM.MIDIInputPortCreate(client.value, pname, keep, None, C.byref(port))
    if rc: raise RuntimeError("MIDIInputPortCreate failed (%d)" % rc)

    connected = {}
    while True:
        try:
            names = {}
            for i in range(CM.MIDIGetNumberOfSources()):
                src = CM.MIDIGetSource(i); sref = V(0)
                label = "MIDI source %d" % i
                if src and CM.MIDIObjectGetStringProperty(src, kName, C.byref(sref)) == 0 and sref.value:
                    buf = C.create_string_buffer(256)
                    if CF.CFStringGetCString(sref.value, buf, 256, UTF8): label = buf.value.decode("utf-8", "replace")
                    CF.CFRelease(sref)
                names[src] = label
                if src not in connected:
                    if CM.MIDIPortConnectSource(port.value, src, None) == 0: connected[src] = label
            for src in list(connected):
                if src not in names: connected.pop(src)
            info["midi"] = sorted(connected.values()); info["midi_error"] = ""
        except Exception as ex:
            info["midi_error"] = "MIDI error: %s" % ex
        time.sleep(2)


def start_midi(app, core, info):
    """Watches for MIDI input devices every 2 seconds (so plugging one in later works), using python-rtmidi, or
    pygame's PortMidi if python-rtmidi is not installed. Status goes to info['midi'] / info['midi_error'] for the UI."""
    info["midi"] = []; info["midi_error"] = ""

    def handle(msg):
        if not msg: return
        st = msg[0]
        if st >= 0xF0: return
        if (st & 0xF0) == 0xB0 and len(msg) >= 3 and msg[1] in (0, 32):      # bank select: same rule as the plugin (higher of CC0 / CC32)
            if msg[1] == 0: app.bank_msb = msg[2]
            else: app.bank_lsb = msg[2]
            return
        if (st & 0xF0) == 0xC0 and len(msg) > 1: app.program_change(max(app.bank_msb, app.bank_lsb), msg[1]); return
        if len(msg) >= 3: core.L.j10t_midi(core.h, st, msg[1], msg[2])
        elif len(msg) == 2: core.L.j10t_midi(core.h, st, msg[1], 0)

    backend = None
    if sys.platform == "darwin":
        def run():
            try: coremidi_loop(handle, info)
            except Exception as ex: info["midi_error"] = "CoreMIDI could not start: %s" % ex
        info["midi_backend"] = "coremidi"; threading.Thread(target=run, daemon=True).start(); return
    try:
        import rtmidi; backend = "rtmidi"
    except Exception as ex:
        err_rt = str(ex)
        try:
            import pygame.midi as pm; backend = "pygame"
        except Exception as ex2:
            info["midi_error"] = "No MIDI library installed (python-rtmidi: %s)" % err_rt; return
    info["midi_backend"] = backend

    if backend == "rtmidi":
        open_ports = {}
        def loop():
            while True:
                try:
                    probe = rtmidi.MidiIn(); names = probe.get_ports(); del probe
                    for n in list(open_ports):
                        if n not in names:
                            try: open_ports.pop(n).close_port()
                            except Exception: pass
                    for idx, n in enumerate(names):
                        if n in open_ports: continue
                        if "through" in n.lower(): continue
                        m = rtmidi.MidiIn(); m.open_port(idx)
                        m.set_callback(lambda ev, _d: handle(ev[0])); open_ports[n] = m
                    info["midi"] = list(open_ports); info["midi_error"] = ""
                except Exception as ex:
                    info["midi_error"] = "MIDI error: %s" % ex
                time.sleep(2)
        threading.Thread(target=loop, daemon=True).start()
    else:
        def loop():
            pm.init(); ports = {}; idle = 0
            while True:
                try:
                    if not ports:
                        idle += 1
                        if idle % 3 == 0: pm.quit(); pm.init()    # rescan for newly plugged-in devices
                        for i in range(pm.get_count()):
                            _, name, is_in, _, _ = pm.get_device_info(i)
                            if is_in and name.decode() not in ports and b"through" not in name.lower():
                                ports[name.decode()] = pm.Input(i)
                    for n, inp in list(ports.items()):
                        while inp.poll():
                            for ev in inp.read(64): handle(ev[0][:3])
                    info["midi"] = list(ports); info["midi_error"] = ""
                except Exception as ex:
                    info["midi_error"] = "MIDI error: %s" % ex
                    ports.clear()
                time.sleep(0.002 if ports else 2)
        threading.Thread(target=loop, daemon=True).start()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8710)
    ap.add_argument("--no-audio", action="store_true", help="run without sound (testing)")
    ap.add_argument("--no-browser", action="store_true")
    ap.add_argument("--lib", default=None)
    a = ap.parse_args()

    stream = None; audio_info = {"device": "none", "rate": 48000, "midi": []}
    sr, block = 48000, 256
    if not a.no_audio:
        import sounddevice as sd
        dev = sd.query_devices(kind="output"); sr = int(dev["default_samplerate"]); audio_info.update(device=dev["name"], rate=sr)
    core = Core(a.lib or find_lib(), sr, block)
    app = App(core)
    import jt_build
    sdk = os.path.join(HERE, "sdk")
    app.builder = jt_build.Builder(sdk, os.path.join(LIB_DIR, "build-state.json"), app.get_data, [len(m) for m in app.eng_meta], PLUGINS)
    app.builder.touch_all(1.0)          # makes sure all three plugins are built and up to date

    if not a.no_audio:
        import numpy as np
        L = np.zeros(block * 4, np.float32); R = np.zeros(block * 4, np.float32)
        def cb(outdata, frames, tinfo, status):
            if frames > len(L):
                outdata[:] = 0; return
            core.L.j10t_process(core.h, L.ctypes.data, R.ctypes.data, frames)
            outdata[:, 0] = L[:frames]; outdata[:, 1] = R[:frames]
        stream = sd.OutputStream(samplerate=sr, channels=2, dtype="float32", blocksize=block, latency="low", callback=cb)
        stream.start()
        start_midi(app, core, audio_info)

    srv = ThreadingHTTPServer(("127.0.0.1", a.port), make_handler(app, os.path.join(HERE, "ui"), audio_info))
    url = "http://127.0.0.1:%d/" % a.port
    print("J-T Editor running at", url, "- close this window to quit.")
    print("Audio:", audio_info["device"], "@", sr, "Hz   MIDI in:", audio_info["midi"] or "none found")
    if not a.no_browser: threading.Timer(0.6, lambda: webbrowser.open(url)).start()
    try: srv.serve_forever()
    except KeyboardInterrupt: pass
    if stream: stream.stop()


if __name__ == "__main__":
    main()
