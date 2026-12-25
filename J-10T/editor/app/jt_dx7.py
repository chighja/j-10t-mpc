#!/usr/bin/env python3
"""Imports classic 6-operator FM voice banks (DX7-style SysEx, .syx) into the J-T Editor library as Hexa patches.

    python3 jt_dx7.py bank1.syx [bank2.syx ...]

Each file becomes one bank (named after the file) in the libraries of J-10T, J-11T and J-12T. 32-voice bulk dumps (with or
without the SysEx header) and single-voice dumps are understood. Close the J-T Editor first. The libraries are backed up.
Every voice is read parameter for parameter; loudness is set per patch so banks play at a similar level. MIT.
"""
import ctypes as C, json, math, os, shutil, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import jt_editor as J

HEXA = J.ENGINES.index("Hexa")
LOGP = {"tone", "etime", "mdec", "catk", "cdec", "crel", "lrate", "phrate", "phctr", "chspd"}
FLD = ["lvl", "mode", "crs", "fin", "det", "r1", "r2", "r3", "r4", "l1", "l2", "l3", "l4", "vs", "ams", "rs", "bp", "ld", "rd", "lc", "rc"]


def _packed(b):
    ops = []
    for k in range(6):                                   # packed order: operator 6 first
        o = b[k * 17:(k + 1) * 17]
        ops.append(dict(r1=o[0], r2=o[1], r3=o[2], r4=o[3], l1=o[4], l2=o[5], l3=o[6], l4=o[7], bp=o[8], ld=o[9], rd=o[10],
                        lc=o[11] & 3, rc=(o[11] >> 2) & 3, rs=o[12] & 7, det=((o[12] >> 3) & 15) - 7, ams=o[13] & 3, vs=(o[13] >> 2) & 7,
                        lvl=o[14], mode=o[15] & 1, crs=(o[15] >> 1) & 31, fin=o[16]))
    ops.reverse()
    lf = dict(speed=b[112], delay=b[113], pmd=b[114], amd=b[115], sync=b[116] & 1, wave=min(5, (b[116] >> 1) & 7), pms=(b[116] >> 4) & 7)
    return dict(name=bytes(x & 0x7f for x in b[118:128]).decode("ascii", "replace").strip() or "Voice", alg=(b[110] & 31) + 1, fb=b[111] & 7,
                trans=max(-24, min(24, b[117] - 24)), ops=ops, peg=(list(b[102:106]), list(b[106:110])), lfo=lf)


def _unpacked(b):
    ops = []
    for k in range(6):
        o = b[k * 21:(k + 1) * 21]
        ops.append(dict(r1=o[0], r2=o[1], r3=o[2], r4=o[3], l1=o[4], l2=o[5], l3=o[6], l4=o[7], bp=o[8], ld=o[9], rd=o[10], lc=o[11] & 3, rc=o[12] & 3,
                        rs=o[13] & 7, ams=o[14] & 3, vs=o[15] & 7, lvl=o[16], mode=o[17] & 1, crs=o[18] & 31, fin=o[19], det=(o[20] & 15) - 7))
    ops.reverse()
    lf = dict(speed=b[137], delay=b[138], pmd=b[139], amd=b[140], sync=b[141] & 1, wave=min(5, b[142] & 7), pms=b[143] & 7)
    return dict(name=bytes(x & 0x7f for x in b[145:155]).decode("ascii", "replace").strip() or "Voice", alg=(b[134] & 31) + 1, fb=b[135] & 7,
                trans=max(-24, min(24, b[144] - 24)), ops=ops, peg=(list(b[126:130]), list(b[130:134])), lfo=lf)


def parse_syx(data):
    out = []; i = 0; n = len(data)
    while i < n:
        if data[i] == 0xF0 and i + 6 <= n and data[i + 1] == 0x43:
            fmt = data[i + 3]; cnt = (data[i + 4] << 7) | data[i + 5]; body = data[i + 6:i + 6 + cnt]
            if fmt == 9 and cnt == 4096 and len(body) == 4096:
                out += [_packed(body[v * 128:(v + 1) * 128]) for v in range(32)]
            elif fmt == 0 and cnt == 155 and len(body) == 155:
                out.append(_unpacked(body))
            e = data.find(b"\xf7", i + 1); i = (e + 1) if e >= 0 else n
        else:
            i += 1
    if not out and n == 4096: out = [_packed(data[v * 128:(v + 1) * 128]) for v in range(32)]
    return out


def lfo_hz(speed): return 0.062 + 49.5 * (speed / 99.0) ** 2


def to_params(v):
    p = {"alg": v["alg"], "fb": v["fb"], "trans": v["trans"]}
    for i, o in enumerate(v["ops"], 1):
        for k in FLD: p["o%d%s" % (i, k)] = o[k]
    r, l = v["peg"]
    for i in range(4): p["per%d" % (i + 1)] = r[i]; p["pel%d" % (i + 1)] = l[i]
    lf = v["lfo"]
    p.update(lshp=lf["wave"], lrate=max(0.06, min(50.0, lfo_hz(lf["speed"]))), ldelay=lf["delay"], lpmd=lf["pmd"], lamd=lf["amd"], lsync=lf["sync"], pms=lf["pms"])
    return p


class Tools:
    def __init__(self, core):
        self.core = core; self.L = core.L; self.h = core.h
        self.meta = core.engine_params(HEXA); self.byid = {m["id"]: m for m in self.meta}
        self.fxm = core.fx_params()

    def norm(self, pid, val):
        m = self.byid[pid]; lo, hi = m["min"], m["max"]
        if m["kind"] == "choice": return max(0.0, min(1.0, val / max(1, hi)))
        val = max(lo, min(hi, float(val)))
        if pid in LOGP: return math.log(val / lo) / math.log(hi / lo)
        return (val - lo) / (hi - lo) if hi > lo else 0.0

    def vector(self, params):
        vec = [float(m["norm_default"]) for m in self.meta]
        for k, val in params.items(): vec[self.byid[k]["i"]] = self.norm(k, val)
        return vec

    def apply(self, params):
        L, h = self.L, self.h
        L.j10t_set_engine(h, HEXA)
        for i, x in enumerate(self.vector(params)): L.j10t_engine_set(h, HEXA, i, float(x))

    def peak(self, params, vol):
        p = dict(params); p["vol"] = vol; self.apply(p)
        L, h = self.L, self.h
        n = 256; bl = (C.c_float * n)(); br = (C.c_float * n)(); pk = 0.0
        for nt in (48, 55, 60, 64): L.j10t_midi(h, 0x90, nt, 100)
        for b in range(int(5.0 * 48000 / n)):
            if b == int(4.2 * 48000 / n):
                for nt in (48, 55, 60, 64): L.j10t_midi(h, 0x80, nt, 0)
            L.j10t_process(h, bl, br, n); pk = max(pk, max(abs(x) for x in bl[:]))
        L.j10t_midi(h, 0xB0, 123, 0)
        for _ in range(150): L.j10t_process(h, bl, br, n)
        return pk

    def calibrate(self, params, target=0.30):
        pk = self.peak(params, -3.0)
        if pk < 1e-3: return -3.0, pk
        return round(max(-40.0, min(24.0, -3.0 + 20 * math.log10(target / pk))), 1), pk

    def snap(self, params, vol):
        p = dict(params); p["vol"] = vol
        self.L.j10t_set_engine(self.h, HEXA); self.L.j10t_load_builtin(self.h, HEXA, 0)
        fx = {str(m["i"]): round(self.L.j10t_fx_get(self.h, m["i"]), 6) for m in self.fxm}
        return {"engine": HEXA, "params": [round(x, 6) for x in self.vector(p)], "fx": fx}


def valid(v):
    lim = dict(lvl=(0, 99), crs=(0, 31), fin=(0, 99), det=(-7, 7), r1=(0, 99), r2=(0, 99), r3=(0, 99), r4=(0, 99), l1=(0, 99), l2=(0, 99), l3=(0, 99), l4=(0, 99))
    return all(lo <= o[k] <= hi for o in v["ops"] for k, (lo, hi) in lim.items()) and 1 <= v["alg"] <= 32


def build_bank(tools, path):
    voices = parse_syx(open(path, "rb").read())
    patches, seen, skipped = [], {}, 0
    for v in voices:
        if not valid(v): skipped += 1; continue
        p = to_params(v); vol, pk = tools.calibrate(p)
        name = (v["name"] or "Voice")[:22]; seen[name] = seen.get(name, 0) + 1
        if seen[name] > 1: name = "%s %d" % (name[:19], seen[name])
        if pk < 1e-3: name = name[:14] + " (silent?)"
        patches.append({"name": name, "snap": tools.snap(p, vol), "base": "Hexa"})
    return patches, skipped


def add_bank(bank_name, patches):
    for plug in J.PLUGINS:
        path = os.path.join(J.LIB_DIR, plug + ".json")
        if os.path.exists(path): shutil.copy(path, path + ".bak-" + time.strftime("%Y%m%d-%H%M%S"))
        lib = J.Library(plug); d = lib.data
        if any(b.get("name") == bank_name for b in d["banks"]): print("  %s: a bank named '%s' already exists, skipped" % (plug, bank_name)); continue
        if len(d["banks"]) >= J.MAX_BANKS: print("  %s: the library already has %d banks, skipped" % (plug, J.MAX_BANKS)); continue
        ids = []
        for p in patches:
            pid = d["next_id"]; d["next_id"] += 1
            d["patches"].append({"id": pid, "name": p["name"], "snap": json.loads(json.dumps(p["snap"])), "base": p["base"]}); ids.append(pid)
        d["banks"].append({"name": bank_name, "patches": ids[:J.MAX_SLOTS]})
        lib.save(); print("  %s: added %d patches as bank '%s'" % (plug, len(ids), bank_name))


def main(files):
    core = J.Core(J.find_lib(), 48000, 256); tools = Tools(core)
    for f in files:
        name = os.path.splitext(os.path.basename(f))[0].replace("_", " ")[:24]
        print("Reading", f)
        patches, skipped = build_bank(tools, f)
        if not patches: print("  no 6-operator voices found in this file"); continue
        print("  %d voices%s" % (len(patches), ("; %d skipped (values out of range)" % skipped) if skipped else ""))
        add_bank(name, patches)


if __name__ == "__main__":
    if len(sys.argv) < 2: print(__doc__); sys.exit(1)
    main(sys.argv[1:])
