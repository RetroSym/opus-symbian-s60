#!/bin/sh
# PC test of voicefile/voicefile.c against ffmpeg (needs gcc, libopus, ffmpeg).
set -e
D=$(cd "$(dirname "$0")" && pwd); N=$D/..
for t in gcc ffmpeg python3; do command -v $t >/dev/null || { echo "voicefile: no $t, skipped"; exit 0; }; done
[ -f /usr/include/opus/opus.h ] || { echo "voicefile: no libopus, skipped"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I/usr/include/opus -I"$N" "$N/voicefile.c" "$D/main.c" -lopus -o "$T/vf"
python3 -I "$D/check.py" "$T"
