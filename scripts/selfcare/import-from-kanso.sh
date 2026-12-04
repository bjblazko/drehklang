#!/usr/bin/env bash
# Copies kanso's guided meditations to a Drehklang card for Self care
# (docs/superpowers/specs/2026-12-04-self-care-design.md):
#   <card>/SelfCare/meditations.txt          the catalogue
#   <card>/SelfCare/<voice>/<lang>/<id>-<nn>.wav   every spoken line, 24 kHz mono
# The clips are kanso's own (tools/meditation there); nothing of them goes
# into this repository. Needs python3 and ffmpeg (a build-time tool only).
#
# Usage: scripts/selfcare/import-from-kanso.sh <kanso dir> <card mount>
set -euo pipefail

if [[ $# -ne 2 ]]; then
  echo "usage: $0 <kanso dir> <card mount>" >&2
  exit 2
fi
kanso=$1
card=$2
here=$(cd "$(dirname "$0")" && pwd)
command -v ffmpeg >/dev/null || { echo "ffmpeg is needed (brew install ffmpeg)" >&2; exit 1; }
[[ -f "$kanso/internal/selfcare/meditations.json" ]] || { echo "no kanso at $kanso" >&2; exit 1; }
[[ -d "$card" ]] || { echo "no card at $card" >&2; exit 1; }

out="$card/SelfCare"
mkdir -p "$out"
python3 "$here/meditations-to-txt.py" "$kanso/internal/selfcare/meditations.json" "$out/meditations.txt"

count=0
for mp3 in "$kanso"/web/static/audio/meditation/*/*/*.mp3; do
  rel=${mp3#"$kanso/web/static/audio/meditation/"}
  wav="$out/${rel%.mp3}.wav"
  mkdir -p "$(dirname "$wav")"
  if [[ ! -f "$wav" || "$mp3" -nt "$wav" ]]; then
    ffmpeg -loglevel error -y -i "$mp3" -ac 1 -ar 24000 -c:a pcm_s16le "$wav"
  fi
  count=$((count + 1))
done
echo "$count clips, $(du -sh "$out" | cut -f1) in $out"
