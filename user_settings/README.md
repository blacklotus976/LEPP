# LEPP user settings (copied from %APPDATA%\LEPP on 2026-12-04)

To use them on another PC, copy the contents of this folder to `%APPDATA%\LEPP\`:

- `amp_presets\` — whole-rig presets (.ini), `amp\`, `cabinet\`, `pedals\` (one pedal each, e.g. the DRUMS engine take-off), `rates\`, `drums\` (kits), and `super\` (the fitted SUPER amps with their locked ranges, `super\cab\` the SUPER cabinets).
- `pedal_colors.ini` — the pedals' colours (if you changed any).
- `eq_presets\`, `audio_api_settings.json` — the EQ presets and the audio device settings.

The measured speaker / mic voicings the amp loads at run time are in `data/speakers/fitted/` (`spk*.txt`, `mic4.txt`): put them in `speakers\` and `mics\` next to `lepp_amp.dll` (the build's `Release\` folder).
