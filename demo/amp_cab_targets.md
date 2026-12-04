# Amp and cabinet preset targets, and clean data to fit them to

Date: 2026-11-28. This is the shortlist for the Tone Presets fitter. Each preset will be an original LEPP voicing *fitted to the
sound* of a classic type. We will not use brand names or artwork in the product. Names like "US Clean" and "Brit Crunch" are fine.

## Amps: 12 targets that cover the range

| # | Classic type | Why it is in the set | Our engine settings to start from |
|---|---|---|---|
| 1 | Blackface US clean (Twin Reverb type) | The reference clean: loud, scooped, lots of headroom | clean, `american` tone stack, 6L6, SS rectifier |
| 2 | Small US clean/edge (Deluxe/Princeton type) | Breaks up early; class A-ish, 6V6 | clean/crunch, `princeton`, 6V6, tube rectifier, high sag |
| 3 | Tweed (Bassman type) | Loose, fat breakup | crunch, `american`, low NFB |
| 4 | Brit chime (AC30 type) | Class A, no NFB, top-boost | crunch, `vox`, EL84 → nearest is EL34 (**add an EL84 tube type**), class A |
| 5 | Plexi (1959 Super Lead type) | Classic rock crunch | crunch, `british`, EL34, tube rectifier |
| 6 | JCM800 type | Tighter, more preamp gain | lead, `british`, EL34, SS rectifier |
| 7 | Hot-rodded Brit (modded 800 / Friedman-like) | Modern rock | hi_gain, `british`, more stages |
| 8 | Mesa Mark IIC+ type | Tight lead, the 5-band GEQ "V" | lead, `modern`, GEQ scoop |
| 9 | Dual Rectifier type | Loose low end, thick saturation, sag | hi_gain, `modern`, 6L6, tube rectifier, high sag |
| 10 | 5150 / 6505 type | **Tight metal chug** | hi_gain, `modern`, 6L6, high TIGHT, low sag |
| 11 | Modern high gain (Diezel/Engl type) | Djent and modern metal | hi_gain, extra stages, high presence |
| 12 | Bass amp (SVT type) | Our `bass` model | bass |

Gaps these targets show in the engine:
- an **EL84** tube type (for the AC30 type and small British amps);
- a **cathode-biased class A** setting (no NFB, cathode bias shift).

## Cabinets: 8 targets

| # | Cabinet | Speaker | Our enclosure / speaker |
|---|---|---|---|
| 1 | 2x12 open back, US | Jensen C12N / alnico type | open_back + an alnico voicing |
| 2 | 2x12 open back, Brit | Alnico Blue type | open_back |
| 3 | 1x12 closed | V30 | 1x12 |
| 4 | 4x12 1960A/B | G12M Greenback (25 W) | 4x12 + Greenback voicing |
| 5 | 4x12 1960A/B | G12T-75 | 4x12 |
| 6 | 4x12 oversized (Rectifier type) | V30 | 4x12 + deeper box resonance |
| 7 | 4x12 (5150 type) | Sheffield/G12T-75 type | 4x12 |
| 8 | 8x10 bass | 10" bass drivers | bass_8x10 |

## Clean sample targets: data to fit with (DI in, amp out)

The fitter needs the **same performance as a dry DI and through the real rig**, sample-aligned. These sources have that:

1. **Guitar-TECHS** (QMUL, 2025): DI and a miked amp, time-aligned, plus room mics. This is the best real paired set.
   [arXiv 2501.03720](https://arxiv.org/html/2501.03720v1), [Zenodo](https://zenodo.org/records/14963133)
2. **EGDB / EGDB-PG**: a DI rendered through 5 real amps (EGDB) and 256 plugin tones (EGDB-PG).
   Good for variety; the PG renders are plugins, so use them only as a sanity check.
   [arXiv 2504.07406](https://arxiv.org/html/2504.07406v1), [EGDB paper](https://arxiv.org/pdf/2202.09907)
3. **Schmitz & Embrechts (2018)**: 5 playing styles through amps at **10 gain steps each**. This is ideal for checking that our GAIN knob moves the way a real amp's does.
4. **Amp-Space** (DAFx 2020): a large paired source/processed set for amp modelling.
   [paper](https://dafx2020.mdw.ac.at/proceedings/papers/DAFx20in21_paper_47.pdf)
5. **EG-IPT** (IRCAM, 2025): 19 playing techniques, with the DI recorded alongside a tube amp and cabinet. Useful for palm mutes, pinch harmonics and other edge cases.
   [Zenodo](https://zenodo.org/records/15205644)
6. **NAM / TONE3000 captures**: thousands of real amps, each with a model and often the output .wav of the **standard NAM test signal**.
   Run that same input file through our amp, compare the outputs and fit. This gives the widest variety at the lowest cost. Check each capture's licence before shipping anything fitted to it.
   [TONE3000 iconic amps](https://www.tone3000.com/blog/iconic-guitar-amps-neural-amp-models)
7. **Cabinets**: free raw IRs to fit our parametric cabinet to (magnitude, plus the comb pattern for mic position):
   - the RedWirez Marshall 1960A with G12M Greenbacks (free; 17 mics, many positions);
   - user 1960A IRs on the Fractal forum ([thread](https://forum.fractalaudio.com/threads/free-irs-marshall-1960a-impulse-responses.185657/));
   - the Celestion official IRs (paid, the cleanest speaker-by-speaker reference) ([Celestion](https://celestion.com/?p=9212)).

### Recommended order
1. **Cabinets first:** fit the 8 cabinets to IRs. It's linear, quick, and needs no aligned audio.
2. **Amps:** fit each amp with a cabinet off, or with the IR known.
   - Use NAM test-signal captures (exact same input), then check on Guitar-TECHS / EG-IPT real playing.
   - Use the Schmitz gain-step set to check GAIN behaviour.
3. **The losses we planned:** band levels, harmonic profile against level, and attack and decay. These work without sample alignment where the data has none.

Sources: [Guitar World iconic amps](https://guitarworld.com/gear/10-most-iconic-guitar-amps),
[Thomann: amps that shaped metal](https://www.thomannmusic.com/blog/gear/5-amps-that-shaped-the-sound-of-metal/),
[Celestion Greenback IRs (Thomann)](https://www.thomann.fr/celestion_g12m_greenback_ir_collection.htm).

---

## Names we can sell with (added 2026-11-28)

**No famous amp or cabinet model name is free to use as our own product name.** Twin Reverb, AC30, Plexi, JCM800, Rectifier, 5150, Greenback, V30 and the rest are live trademarks. This is how the whole industry handles it:

1. **Our own names on the product** (the preset and the voicing): for example "US Clean 65", "Brit 30 Top Boost", "Plexi-era Lead".
   Generic words are free: tweed, blackface, plexi-era, top boost, high gain, British, US. The trademark is the brand plus the model.
2. **The real name only in a "based on" note**, with the standard notice. Line 6, IK Multimedia (TONEX) and Audiority all do this:
   *"All product names are trademarks of their respective owners, which are in no way associated or affiliated with LEPP. These names are used solely to identify the products whose tones and sounds were studied during our sound model development."*
   - Line 6: [model gallery notice](https://jp.line6.com/data/6/0a06433914b1a55c24990c43bd/application/pdf)
   - IK Multimedia: [TONEX notice](https://www.ikmultimedia.com/products/tonex/index.php?p=specs)
   - Audiority: [legal page](https://www.audiority.com/?p=13732)
   - Avid Eleven: [the amps](https://cn.avid.com/plugins/eleven-mk-ii/eleven-mk-ii-the-amps)
   - A lawyer should check the final wording before release.
3. **Names that really are free:**
   - Circuit codes and tube or speaker types: 5E3, 5F6-A, AB763, EL84, 6V6, 12AX7, "a 25 W ceramic 12".
   - Open hardware designs released under free licences, under their own names, with credit:
     - [Amp Factory (GPLv3 schematics)](https://github.com/a-wai/ampfactory);
     - [1Wamp](https://hackaday.com/2015/11/30/1wamp-an-open-hardware-guitar-amplifier) (check its licence);
     - [AX84 designs](https://www.cs.cmu.edu/~ehn/ax84).

   We could model one or two of these exactly and *name them*.

## The presets: our names, based on

| Our name (sellable) | Based on (notice only) | Engine (as of today) |
|---|---|---|
| US Clean 65 | Blackface Twin Reverb | clean, american, 6L6, **AB Fixed**, SS rectifier |
| US Deluxe 22 | Deluxe Reverb | crunch, american, **6V6**, AB Fixed, tube rectifier, sag 0.6 |
| Tweed 4x10 | 5F6-A Bassman | crunch, american, 6L6, NFB low, tube rectifier, cab **4x10 Open** + **US Alnico** |
| Brit 30 Top Boost | AC30 | crunch, vox, **EL84**, **AB Cathode**, NFB 0, cab 2x12 + Alnico blue |
| Plexi-era 100 | 1959 Super Lead | crunch, british, EL34, AB Fixed, cab 4x12 + Vintage 25 (Greenback type) |
| Brit 800 | JCM800 2203 | lead, british, EL34, SS rectifier, 4x12 + Scooped 75 |
| Brit Hot-Rod | modded 800 / boutique Brit | hi_gain, british, + stages |
| Cali Lead IIC | Mark IIC+ | lead, modern, GEQ V, 4x12 or 1x12 + **Fierce 30** |
| Cali Rectified | Dual Rectifier | hi_gain, modern, 6L6, tube rectifier, high sag, **4x12 Big** + Fierce 30 |
| Modern 51 | 5150 / 6505 | hi_gain, modern, 6L6, TIGHT high, low sag, 4x12 + Scooped 75 |
| German Hi-Gain | Diezel / Engl type | hi_gain, more stages, KT88 or EL34, high presence |
| US Jazz 12 | Polytone / Roland JC type | clean, Jazz 12 |
| Bass 8x10 | SVT | bass, KT88, 8x10 |

## What was missing, now added to the engine (2026-11-28)

- **EL84 power tube** (TUBES drum, 5th position): small, early, gritty breakup, low output impedance.
- **POWER MODE** (SUPPLY page): AB Fixed / AB Cathode / A Cathode.
  - Cathode bias is modelled: the mean current lifts the cathode over about 25 ms, so the bias goes colder as you dig in. This gives the "squish" and the bloom-and-sag of an AC30 or a small combo. A Cathode also idles at class A.
- **Speakers:**
  - **Fierce 30**: the aggressive 2.5 kHz V30-type peak;
  - **Scooped 75**: the G12T-75 type, scooped low mids and bright;
  - **US Alnico**: the open, sparkly Jensen type.
- **Cabinets:**
  - **4x12 Big**: the oversized, deeper Rectifier-type box with more thump;
  - **1x12 Open**: the small open combo;
  - **4x10 Open**: tweed.

## Still missing (next, ordered by realism gained)

1. Speaker **fitted voicings** for the 9 speakers from IRs (the `amp_bench fitspeaker` path already exists).
2. **Channel/voicing switches** on the head: BRIGHT already exists; MID/DEPTH switches and a **BOOST** (a TS-style front-end push) would help.
3. **Tone stack** for the Rectifier and 5150 types (the existing modern stack is close; fit it).
4. **Varying the mains (50/60 Hz) and B+ voltage** per preset (the B+ part is mostly covered by SAG and B+ TIME).

## Data licence notes (for fitting)

- TONE3000 captures are under its own "T3K" licence, not CC0 ([example capture page](https://www.tone3000.com/tones/vox-36543)). **Use them only to fit and test against; don't ship them.**
- Publishing our *own fitted parameters* is safest when we fit to captures we record ourselves or to research sets that allow it (Guitar-TECHS, EG-IPT: check their licences on Zenodo).

## Factory presets written (2026-11-28)

`tests/tools/make_presets.py` writes them; the names are the real products for now (to be renamed before release).
- **Amps (23):** Fender Twin Reverb, Deluxe Reverb, Princeton Reverb, Bassman 5F6-A; Vox AC30 Top Boost, AC15; Marshall Plexi 1959, JTM45, JCM800 2203, Silver Jubilee; Mesa Mark IIC+, Dual Rectifier; Peavey 5150, EVH 5150III; Soldano SLO-100; Diezel VH4; ENGL Powerball; Friedman BE-100; Orange Rockerverb; Hiwatt DR103; Dumble ODS; Ampeg SVT; Roland JC-120.
- **Cabinets (16):** Twin 2x12, Deluxe 1x12, Bassman 4x10, AC30 2x12 Blue, 1960A Greenback, 1960A G12T-75, 1960AV V30, Rectifier oversized V30, Mesa 1x12, 5150 4x12, Orange PPC412, Hiwatt SE4123, JC-120 2x12, SVT 8x10, plus a condenser and an edge-miked variant.
- **Full rigs (15)** pairing them, and **2 SR presets**.
- These are starting settings from each amp's circuit (tubes, rectifier, feedback, gain stages, stack, class), not fitted to recordings of the real amps yet. The cabinets' V30 and G12T-75 *are* fitted to real IRs.
