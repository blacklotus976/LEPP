#!/bin/sh
# fits every mapped amp preset to its capture, 6 at a time. Run from build/Release.
export P="$APPDATA/LEPP/amp_presets/amp"; export O=../../data/presets_fitted
while IFS='|' read -r name cap; do printf '%s\0%s\0' "$name" "$cap"; done < $O/map.txt |
  xargs -0 -n 2 -P 6 sh -c 'python ../../tests/tools/fit_amp.py . "$P/$0.json" "../../data/amps/$1" "$O/$0.json" 220 > "$O/$0.log" 2>&1'
