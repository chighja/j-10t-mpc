#!/bin/bash
# Double-click to start the J-T Editor. The first run sets itself up (needs internet once, a few minutes).
cd "$(dirname "$0")" || exit 1
xattr -dr com.apple.quarantine . 2>/dev/null
for f in lib/mac-*/libj10tcore.dylib; do codesign --force --sign - "$f" >/dev/null 2>&1; done
fail() { echo "$1"; read -p "Press Return to close"; exit 1; }
[ -x .venv/bin/python ] || { echo "First run: setting up (one time)..."; python3 -m venv .venv || fail "Could not create the Python environment. Is python3 installed?"; .venv/bin/pip install --quiet --upgrade pip >/dev/null 2>&1; }
if ! .venv/bin/python -c "import sounddevice, numpy" 2>/dev/null; then
  .venv/bin/pip install --quiet sounddevice numpy || fail "Could not install the audio libraries (are you online?)."
fi
# The plugin build tools (compiler) the editor uses to bake your banks into the plugins.
if ! .venv/bin/python -c "import ziglang" 2>/dev/null; then
  echo "Installing the plugin compiler (one time, about 70 MB)..."
  .venv/bin/pip install --quiet ziglang || echo "Could not install the compiler: builds will not work until this succeeds (are you online?)."
fi
# Unpack the SDK bundle when it is new or changed.
if [ -f sdk-bundle.zip ]; then
  STAMP="$(stat -f '%m-%z' sdk-bundle.zip 2>/dev/null)"
  if [ ! -f sdk/.stamp ] || [ "$(cat sdk/.stamp)" != "$STAMP" ]; then
    echo "Unpacking the plugin build tools..."
    rm -rf sdk; unzip -oq sdk-bundle.zip && echo "$STAMP" > sdk/.stamp
  fi
fi
exec .venv/bin/python jt_editor.py
