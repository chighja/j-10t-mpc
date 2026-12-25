#!/usr/bin/env python3
"""Builds app/sdk-bundle.zip: the trimmed SDK (framework, tools, ui-kit, schemas, J-10T/J-11T/J-12T sources) the editor builds with."""
import os, sys, zipfile
HERE = os.path.dirname(os.path.abspath(__file__))
SDK = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
OUT = os.path.join(HERE, "app", "sdk-bundle.zip")
TOP = ["framework", "ui-kit", "schemas"]
SKIP = {"__pycache__", "build", "dist", ".git"}
def add(z, path, arc):
    if os.path.isdir(path):
        for n in sorted(os.listdir(path)):
            if n in SKIP or n.endswith(".pyc") or n == ".DS_Store": continue
            add(z, os.path.join(path, n), arc + "/" + n)
    else: z.write(path, "sdk/" + arc)
with zipfile.ZipFile(OUT, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for t in TOP: add(z, os.path.join(SDK, t), t)
    td = os.path.join(SDK, "tools")
    for n in sorted(os.listdir(td)):
        p = os.path.join(td, n)
        if n in ("docker", "__pycache__") : continue
        if n == "host-sim": add(z, p, "tools/host-sim")
        elif n == "fonts": add(z, p, "tools/fonts")
        elif os.path.isfile(p) and (n.endswith(".py") or n == "exports.map"): z.write(p, "sdk/tools/" + n)
    for pl in ("J-10T", "J-11T", "J-12T"):
        for part in ("src", "assets", "ui.json", "plugin.json", "LICENSE-ju08"): add(z, os.path.join(SDK, "plugins", pl, part), "plugins/%s/%s" % (pl, part))
print(OUT, os.path.getsize(OUT) // 1024, "KB")
