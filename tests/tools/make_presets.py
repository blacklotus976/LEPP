# make_presets.py -- writes the factory presets for TONE PRESETS: amps, cabinets, full rigs and rate (SR) presets, named after the
# real products they are based on (the names are placeholders for now: the sellable names come later; see demo/amp_cab_targets.md).
# Each amp preset sets what defines that amp's circuit (tubes, rectifier, feedback, gain stages, tone-stack voicing, class / bias) and
# its classic knob settings; each cabinet preset its box, speaker and a standard close SM57. They are STARTING POINTS from how the
# products are built, not yet fitted to recordings of them.
#   python make_presets.py <presets dir> [<copy dir>]     (presets dir: %APPDATA%\LEPP\amp_presets)
import json, os, sys

# amp_model: clean crunch lead hi_gain bass | tone_model: american british modern twin vox princeton
# tube_type: 0 6L6, 1 EL34, 2 KT88, 3 6V6, 4 EL84 | power_mode: 0 AB fixed, 1 AB cathode, 2 A cathode | rectifier: 0 silicon, 1 tube
def amp(model, tone, tube, pm, rect, drive, bass, mid, treble, presence, resonance, master, sag, nfb, stages, tight, bright=1, watts=1.0, scoop=0, cut=0):
    return {"amp_model": model, "tone_model": tone, "tube_type": tube, "power_mode": pm, "rectifier": rect, "drive": drive, "bass": bass,
            "mid": mid, "treble": treble, "presence": presence, "resonance": resonance, "master": master, "sag": sag,
            "negative_feedback": nfb, "preamp_stages": stages, "tight": tight, "bright_bypass": bright, "power_scale": watts,
            "scoop": scoop, "cut": cut, "power_class": "A" if pm == 2 else "AB"}

AMPS = {
    "Fender Twin Reverb (AB763 blackface)":   amp("clean", "twin", 0, 0, 0, 2.5, 4.0, 4.5, 6.5, 5.0, 5.0, 4.0, 0.15, 0.75, 1, 2.0),
    "Fender Deluxe Reverb (AB763)":           amp("clean", "american", 3, 0, 1, 4.5, 5.0, 5.0, 6.0, 5.0, 5.0, 5.5, 0.55, 0.50, 1, 2.0, watts=0.4),
    "Fender Princeton Reverb":                amp("clean", "princeton", 3, 0, 1, 4.0, 5.5, 5.0, 6.0, 5.0, 5.0, 6.0, 0.60, 0.45, 1, 1.5, watts=0.3),
    "Fender Bassman 5F6-A (tweed)":           amp("crunch", "american", 0, 0, 1, 6.0, 4.5, 6.5, 6.0, 6.0, 5.0, 7.0, 0.50, 0.30, 2, 2.0),
    "Vox AC30 Top Boost":                     amp("crunch", "vox", 4, 1, 1, 5.5, 4.0, 5.0, 7.0, 5.0, 4.5, 6.5, 0.45, 0.00, 2, 2.5, cut=3),
    "Vox AC15 (class A)":                     amp("crunch", "vox", 4, 2, 1, 6.0, 4.5, 5.0, 6.5, 5.0, 4.5, 7.0, 0.50, 0.00, 2, 2.0, watts=0.3, cut=3),
    "Marshall 1959 Super Lead (Plexi)":       amp("crunch", "british", 1, 0, 0, 7.5, 4.0, 7.0, 6.5, 6.0, 5.0, 7.5, 0.30, 0.40, 2, 3.0),
    "Marshall JTM45":                         amp("crunch", "british", 0, 0, 1, 7.0, 5.0, 6.5, 6.0, 5.5, 5.0, 7.0, 0.50, 0.40, 2, 2.5),
    "Marshall JCM800 2203":                   amp("lead", "british", 1, 0, 0, 7.0, 3.0, 7.0, 7.0, 6.0, 5.0, 6.0, 0.25, 0.40, 3, 5.0),
    "Marshall Silver Jubilee 2555":           amp("lead", "british", 1, 0, 0, 7.5, 3.5, 6.5, 6.5, 6.0, 5.5, 6.0, 0.25, 0.40, 3, 5.0),
    "Mesa Boogie Mark IIC+ (lead)":           amp("lead", "modern", 0, 0, 0, 7.0, 2.5, 5.0, 7.5, 5.5, 5.0, 5.5, 0.15, 0.50, 4, 6.0, scoop=4),
    "Mesa Boogie Dual Rectifier (modern)":    amp("hi_gain", "modern", 0, 0, 1, 7.0, 6.0, 4.0, 6.5, 6.0, 6.0, 5.0, 0.60, 0.45, 4, 4.0),
    "Peavey 5150 (lead)":                     amp("hi_gain", "modern", 0, 0, 0, 6.5, 5.5, 5.0, 6.5, 6.0, 6.0, 5.0, 0.15, 0.45, 4, 7.0),
    "EVH 5150III (red channel)":              amp("hi_gain", "modern", 0, 0, 0, 6.0, 5.0, 5.5, 6.0, 5.5, 6.5, 5.0, 0.15, 0.45, 4, 7.5),
    "Soldano SLO-100 (overdrive)":            amp("hi_gain", "british", 0, 0, 0, 7.0, 4.5, 6.5, 6.5, 6.0, 5.0, 5.5, 0.25, 0.45, 4, 5.0),
    "Diezel VH4 (channel 3)":                 amp("hi_gain", "modern", 2, 0, 0, 6.5, 5.0, 6.0, 6.0, 6.0, 6.0, 5.0, 0.15, 0.45, 5, 7.0),
    "ENGL Powerball (lead)":                  amp("hi_gain", "modern", 2, 0, 0, 6.5, 5.5, 5.0, 6.5, 6.5, 6.0, 5.0, 0.15, 0.50, 5, 7.5),
    "Friedman BE-100 (BE channel)":           amp("hi_gain", "british", 1, 0, 0, 6.5, 4.5, 6.5, 6.5, 6.0, 5.5, 6.0, 0.30, 0.40, 4, 5.0),
    "Orange Rockerverb 100 (dirty)":          amp("lead", "british", 1, 0, 0, 6.5, 6.0, 6.5, 5.5, 5.0, 5.5, 6.0, 0.35, 0.35, 3, 4.0),
    "Hiwatt DR103 Custom 100":                amp("crunch", "british", 1, 0, 0, 5.0, 5.0, 6.0, 6.5, 5.5, 5.0, 7.0, 0.10, 0.60, 2, 3.0),
    "Dumble Overdrive Special (OD)":          amp("lead", "american", 0, 0, 0, 6.0, 4.5, 6.0, 6.0, 5.0, 5.0, 5.0, 0.30, 0.55, 3, 3.5),
    "Ampeg SVT (bass)":                       amp("bass", "american", 2, 0, 0, 4.0, 6.0, 5.0, 5.0, 5.0, 5.0, 5.0, 0.20, 0.60, 2, 1.0),
    "Roland JC-120 Jazz Chorus (clean)":      amp("clean", "american", 0, 0, 0, 1.5, 5.0, 5.0, 6.5, 5.0, 5.0, 4.0, 0.00, 1.00, 1, 2.0),
}

# cab_enclosure: 0 1x12, 1 2x12, 2 4x12, 3 open back 2x12, 4 8x10 bass, 5 4x12 big, 6 1x12 open, 7 4x10 open
# cab_speaker: 1 Greenback, 2 G12-65, 3 G12H, 4 Alnico Blue, 5 Redback (jazz/clean), 6 Bass 10, 7 V30, 8 G12T-75, 9 US alnico (Gold)
def cab(enc, spk, mic=0, pos=0.25, dist=3.0, angle=0.0):
    return {"cab_enclosure": enc, "cab_speaker": spk, "mic_type": mic, "mic_pos": pos, "mic_dist": dist, "mic_angle": angle,
            "cabinet_on": 1, "mic2_mode": 0, "room": 0.15}

CABS = {
    "Fender Twin 2x12 open back (Jensen-style)":      cab(3, 9, pos=0.3),
    "Fender Deluxe 1x12 open combo":                  cab(6, 9, pos=0.3),
    "Fender Bassman 4x10 tweed":                      cab(7, 9, pos=0.3),
    "Vox AC30 2x12 Alnico Blue":                      cab(3, 4, pos=0.25),
    "Marshall 1960A 4x12 G12M Greenback":             cab(2, 1, pos=0.25),
    "Marshall 1960A 4x12 G12T-75":                    cab(2, 8, pos=0.25),
    "Marshall 1960AV 4x12 Vintage 30":                cab(2, 7, pos=0.25),
    "Mesa Rectifier 4x12 oversized V30":              cab(5, 7, pos=0.3),
    "Mesa 1x12 closed V30":                           cab(0, 7, pos=0.25),
    "Peavey 5150 4x12 (G12T-75 style)":               cab(2, 8, pos=0.3),
    "Orange PPC412 4x12 V30":                         cab(2, 7, pos=0.3),
    "Hiwatt SE4123 4x12 (G12H style)":                cab(2, 3, pos=0.25),
    "Roland JC-120 2x12 open":                        cab(3, 5, pos=0.3),
    "Ampeg SVT-810E 8x10":                            cab(4, 6, pos=0.2, dist=5.0),
    "Marshall 1960AV 4x12 V30, condenser":            cab(2, 7, mic=3, pos=0.25),
    "Mesa Rectifier 4x12 V30, SM57 at the edge":      cab(5, 7, pos=0.85),
}

RIGS = [
    ("Fender Twin Reverb + 2x12", "Fender Twin Reverb (AB763 blackface)", "Fender Twin 2x12 open back (Jensen-style)"),
    ("Fender Deluxe Reverb combo", "Fender Deluxe Reverb (AB763)", "Fender Deluxe 1x12 open combo"),
    ("Fender Bassman 4x10", "Fender Bassman 5F6-A (tweed)", "Fender Bassman 4x10 tweed"),
    ("Vox AC30 Top Boost combo", "Vox AC30 Top Boost", "Vox AC30 2x12 Alnico Blue"),
    ("Marshall Plexi + 1960A Greenback", "Marshall 1959 Super Lead (Plexi)", "Marshall 1960A 4x12 G12M Greenback"),
    ("Marshall JCM800 + 1960A G12T-75", "Marshall JCM800 2203", "Marshall 1960A 4x12 G12T-75"),
    ("Mesa Mark IIC+ + 1x12 V30", "Mesa Boogie Mark IIC+ (lead)", "Mesa 1x12 closed V30"),
    ("Mesa Dual Rectifier + oversized 4x12", "Mesa Boogie Dual Rectifier (modern)", "Mesa Rectifier 4x12 oversized V30"),
    ("Peavey 5150 + 5150 4x12", "Peavey 5150 (lead)", "Peavey 5150 4x12 (G12T-75 style)"),
    ("Soldano SLO-100 + 1960AV", "Soldano SLO-100 (overdrive)", "Marshall 1960AV 4x12 Vintage 30"),
    ("Diezel VH4 + V30 4x12", "Diezel VH4 (channel 3)", "Orange PPC412 4x12 V30"),
    ("Orange Rockerverb + PPC412", "Orange Rockerverb 100 (dirty)", "Orange PPC412 4x12 V30"),
    ("Hiwatt DR103 + SE4123", "Hiwatt DR103 Custom 100", "Hiwatt SE4123 4x12 (G12H style)"),
    ("Roland JC-120", "Roland JC-120 Jazz Chorus (clean)", "Roland JC-120 2x12 open"),
    ("Ampeg SVT + 8x10", "Ampeg SVT (bass)", "Ampeg SVT-810E 8x10"),
]

SRS = { "SR default (every pedal at its own rate)": {"sr_route": "", "quality": "hq"},
        "SR laptop ECO (half rate, half oversampling)": {"sr_route": "", "quality": "eco"} }

def put(d, name, kv):
    os.makedirs(d, exist_ok=True)
    safe = "".join("_" if c in '\\/:*?"<>|' else c for c in name)[:46].rstrip(" .")
    with open(os.path.join(d, safe + ".json"), "w") as f:
        json.dump({k: str(v) for k, v in kv.items()}, f, indent=2)

def main():
    for root in sys.argv[1:]:
        for n, kv in AMPS.items(): put(os.path.join(root, "amp"), n, kv)
        for n, kv in CABS.items(): put(os.path.join(root, "cabinet"), n, kv)
        for n, kv in SRS.items(): put(os.path.join(root, "rates"), n, kv)
        for n, a, c in RIGS: put(root, n, {**AMPS[a], **CABS[c]})
        print(f"{root}: {len(AMPS)} amps, {len(CABS)} cabinets, {len(RIGS)} full rigs, {len(SRS)} rate presets")

if __name__ == "__main__": main()
