#!/usr/bin/env python3
"""Creates plugins/J-11T (green) and plugins/J-12T (blue) as recoloured duplicates of J-10T.
Run from anywhere: python3 plugins/J-10T/variants/make_variants.py"""
import colorsys, json, os, re, shutil, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__))
PLUGINS = os.path.dirname(os.path.dirname(HERE))
SRC = os.path.join(PLUGINS, "J-10T")
VARIANTS = [("J-11T", "BJ11", 95.0, "green"), ("J-12T", "BJ12", 172.0, "blue")]


def rot(argb, delta):
    a = int(argb[0:2], 16); r, g, b = (int(argb[i:i + 2], 16) for i in (2, 4, 6))
    h, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
    r, g, b = (int(round(x * 255)) for x in colorsys.hsv_to_rgb((h + delta / 360.0) % 1.0, s, v))
    return "%02x%02x%02x%02x" % (a, r, g, b)


def walk_colors(o, delta):
    if isinstance(o, dict): return {k: walk_colors(v, delta) for k, v in o.items()}
    if isinstance(o, list): return [walk_colors(v, delta) for v in o]
    if isinstance(o, str) and re.fullmatch(r"[0-9a-fA-F]{8}", o): return rot(o, delta)
    return o


def make(name, uid, delta, label):
    dst = os.path.join(PLUGINS, name)
    keep = {}
    if os.path.isdir(dst): shutil.rmtree(dst)
    shutil.copytree(SRC, dst, ignore=shutil.ignore_patterns("build", "dist", "editor", "variants", "__pycache__"))
    pj = json.load(open(os.path.join(dst, "plugin.json")))
    pj["name"] = name; pj["uid"] = uid
    pj["file32"] = "VST/%s-arm32.so" % name.lower(); pj["file64"] = "VST/%s-arm64.so" % name.lower()
    pj["description"] = pj["description"].replace("J-10T", name)
    json.dump(pj, open(os.path.join(dst, "plugin.json"), "w"), indent=2); open(os.path.join(dst, "plugin.json"), "a").write("\n")
    cpp = os.path.join(dst, "src", "J10T.cpp")
    s = open(cpp).read().replace("J-10T", name)
    s = s.replace("MPC_FOURCC('B', 'J', '1', 'T')", "MPC_FOURCC('%s', '%s', '%s', '%s')" % tuple(uid))
    open(cpp, "w").write(s)
    ui = json.load(open(os.path.join(dst, "ui.json")))
    json.dump(walk_colors(ui, delta), open(os.path.join(dst, "ui.json"), "w"), indent=1)
    subprocess.check_call([sys.executable, os.path.join(HERE, "make_jt.py"), name, str(delta), os.path.join(dst, "assets") + os.sep])
    print("made", dst, label)


if __name__ == "__main__":
    for v in VARIANTS: make(*v)
