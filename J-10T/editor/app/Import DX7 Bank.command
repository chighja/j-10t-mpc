#!/bin/bash
# Double-click: pick one or more DX7 SysEx (.syx) files; each becomes a bank of Hexa patches in your J-T library.
cd "$(dirname "$0")" || exit 1
osascript -e 'display dialog "Close the J-T Editor first (if it is open), then click Continue and pick your .syx files." buttons {"Cancel","Continue"} default button "Continue"' >/dev/null 2>&1 || exit 0
FILES=$(osascript -e 'set fl to choose file with prompt "Pick DX7 .syx bank files" with multiple selections allowed
set out to ""
repeat with f in fl
set out to out & POSIX path of f & linefeed
end repeat
return out' 2>/dev/null)
[ -n "$FILES" ] || exit 0
xattr -dr com.apple.quarantine . 2>/dev/null
for f in lib/mac-*/libj10tcore.dylib; do codesign --force --sign - "$f" >/dev/null 2>&1; done
IFS=$'\n'; set -- $FILES; unset IFS
python3 jt_dx7.py "$@"
echo; read -p "Done. Press Return to close"
