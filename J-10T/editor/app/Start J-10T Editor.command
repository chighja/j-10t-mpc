#!/bin/bash
# Double-click to start the J-10T Editor. The first run sets itself up (needs internet once, about a minute).
cd "$(dirname "$0")" || exit 1
xattr -dr com.apple.quarantine . 2>/dev/null
for f in lib/mac-*/libj10tcore.dylib; do codesign --force --sign - "$f" >/dev/null 2>&1; done
[ -x .venv/bin/python ] || { echo "First run: setting up (one time)..."; python3 -m venv .venv || { echo "Could not create the Python environment. Is python3 installed?"; read -p "Press Return to close"; exit 1; }; .venv/bin/pip install --quiet --upgrade pip >/dev/null 2>&1; }
if ! .venv/bin/python -c "import sounddevice, numpy" 2>/dev/null; then
  .venv/bin/pip install --quiet sounddevice numpy || { echo "Could not install the audio libraries (are you online?)."; read -p "Press Return to close"; exit 1; }
fi
exec .venv/bin/python j10t_editor.py
