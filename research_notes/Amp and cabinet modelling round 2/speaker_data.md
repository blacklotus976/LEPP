# Guitar speaker and cabinet measured data (for a parametric cab model)

Scope note: about 15 tool calls. Many manufacturer PDFs came back as compressed binary; the text of 4 of them was pulled out locally (Celestion G12M Greenback, G12M Heritage, G12M-65 Creamback, Eminence Swamp Thang 8 ohm). Jensen PDFs gave no text (the specs are images). Eminence.com hit a rate limit (HTTP 429). Anything marked **[EST]** is an engineering estimate from general knowledge, not a sourced measurement. Fit or replace it with your own impedance sweep.

## 1. Thiele-Small / datasheet table per speaker

### Takeaway
Celestion's guitar datasheets give only Fs, Re, sensitivity, frequency range, power and coil size. They do not give Qts/Vas/BL. Eminence and Jensen publish fuller T/S sets. Guitar speakers are high-Q (Jensen alnicos Qts around 2) with Fs of 75–115 Hz.

### Cited Findings
| Speaker | Fs (Hz) | Re (ohm) | Qts | Other | Sens. | Range | Source |
|---|---|---|---|---|---|---|---|
| Celestion G12M Greenback (25 W) | 75 | 6.7 (8 ohm) / 13.1 (16 ohm) | n/p | ceramic 35 oz, 1.75" round Cu coil | 98 dB | 75–5000 Hz | [Celestion datasheet id=899](https://celestion.com/productpdf.php?id=899) |
| Celestion G12M-65 Creamback | 75 | 6.7 / 13.1 | n/p | 65 W, 35 oz ceramic, 1.75" coil | 97 dB | 75–5000 Hz | [Celestion datasheet id=973](https://celestion.com/productpdf.php?id=973) |
| Celestion Heritage G12M (20 W) | page 1 text truncated in extraction | | | | | | [Celestion id=906](https://celestion.com/productpdf.php?id=906) |
| Celestion Vintage 30 | 75 | 7.3 / 12.9 | n/p | 60 W | 100 dB | 70–5000 Hz | search summaries of [Farnell datasheet](https://www.farnell.com/datasheets/2623806.pdf), [Andertons](https://www.Andertons.co.uk/amps/amp-accessories/guitar-amp-speakers/celestion-t3903-12-in-8-ohm-60w-vintage-30-speaker) (not opened directly) |
| Eminence Swamp Thang 8 ohm | 97 (search summary) | 6.92 | 0.53 | Le 0.42 mH, EBP 176, Xmax 0.79 mm, Sd 532.4 cm², 2" Cu coil, 59 oz magnet, 150 W | 102 dB (avg 200 Hz–5 kHz) | 70 Hz–5 kHz | [Eminence spec sheet via pispeakers](https://pispeakers.com/Components/SwampThang-8.pdf) (text extracted); Fs 97 / Vas 41.3 L via [zZounds](https://www.zzounds.com/item--EMNSWAMPTHANG) search summary |
| Swamp Thang 16 ohm ("B") | 113 | 14.7 | n/p | Qms 8.6 | | | [Adam Hall listing](https://www.adamhall.com/shop/pk-en/archiv/2627/swamp-thang-b) (search summary) |
| Eminence Texas Heat 8 ohm | ~79 | | 0.65 | Vas 50.9 L, Xmax 0.8 mm | | | [Amplified Parts](https://www.amplifiedparts.com/node/39898/answer/25881) (search summary) |
| Texas Heat 16 ohm | 91 | | 0.81 | | | | [Eminence](https://eminence.com/products/texas_heat_16) (search summary) |
| Texas Heat 4 ohm | 89 | | 0.68 | | | | [Eminence](https://eminence.com/products/texas_heat_4) (search summary) |
| Jensen P12Q | 90.5 (8 ohm), 90 (16), 85.6 (32) | | 2.03 (8), 2.30 (16) per database | | | | [Jensen spec sheet](https://cdn.shopify.com/s/files/1/0543/2003/8061/files/Specification_Sheet_-_P12Q___Jensen_Loudspeakers.pdf); [loudspeakerdatabase](https://loudspeakerdatabase.com/Jensen/P12Q) |
| Jensen P12R | 80 (8 ohm), 77 (16) | | 2.1 / 2.2 | | | | [Jensen spec sheet](https://cdn.shopify.com/s/files/1/0543/2003/8061/files/Specification_Sheet_-_P12R___Jensen_Loudspeakers.pdf) (search summary) |
| Jensen C12N (4 ohm) | 113 | | 0.82 | | | | [loudspeakerdatabase](https://loudspeakerdatabase.com/Jensen/C12N_4Ω) |
| EV EVM12L | 55 | | 0.232 | Vas 82.9 L (BL/Mms fields empty on that site) | | | [speakerboxlite](https://speakerboxlite.com/subwoofers/evm-12l/specifications) (third party) |

- The Celestion Greenback is described as "voiced with additional broad mid-range attack and restrained top-end", which means no fizz. — [Celestion id=899](https://celestion.com/productpdf.php?id=899)
- Celestion describes the Creamback as having more low-end grunt than the Greenback, a warm vocal mid, crunchy upper mids and sweet highs. — [Celestion id=973](https://celestion.com/productpdf.php?id=973)
- Eminence describes the Swamp Thang as "very powerful, thick and chunky", "touch sensitive", with "awesome bottom end". — [Eminence sheet](https://pispeakers.com/Components/SwampThang-8.pdf)
- An Ascension A30 sheet (Fs 85, Qts 0.69, Vas 37.47 L, BL 13.67) came up in V30 searches. It is a different model, so don't use it for the V30.

### Inferences
- Jensen alnico Qts around 2 means a high, narrow impedance peak (Qms dominates). EVM12L Qts 0.23 means a heavily damped, low peak. This is the biggest difference in amp loading between speaker families.
- For the Celestions, derive Qts/Vas/BL from your own sweep. **[EST]** Typical range: Qts 0.5–1.0, Le 0.5–1 mH.

### Gaps
- Qts/Qes/Qms/Vas/BL/Mms/Xmax not found for any Celestion model (V30, G12H-30/75, G12T-75, G12K-100, Alnico Blue). Celestion doesn't publish them.
- No data was retrieved for G12H Heritage, G12T-75, G12K-100, Alnico Blue or WGS. Ted Weber/WGS pages were not reached.
- The response-chart images (peaks and dips in Hz and dB) could not be read from the PDFs. They are embedded as images.

## 2. Impedance curves of speakers in cabs; enclosure resonances

### Takeaway
Mounting the speaker in a cab raises its resonance. Open-back: V30 roughly 80–90 Hz. Closed-back: about 95–115+ Hz. One measured vintage Marshall 4x12 (G12-65) peaked at 115 Hz. The peak magnitude is several to 20 times nominal.

### Cited Findings
- Measured: a circa-1982 Marshall 4x12 (260 W, G12-65) had its resonant peak at 115 Hz. Method: ~240 ohm series resistor, 10 V-peak sine. No peak ohms given. — [Fractal forum](https://forum.fractalaudio.com/threads/measured-lf-resonant-frequency-of-a-marshall-4x12.31787/)
- Guideline quoted in that thread (Jay Mitchell): a speaker resonance in the cab "between 100 and 120 Hz". — same
- Fractal staff rule: add about 10% to published Fs for a sealed box. There is no simple rule for open-back. The magnitude of the resonance is "several to 20 times the nominal impedance". The only accurate approach is to measure. — [Fractal forum: About Speaker LF Resonance](https://forum.fractalaudio.com/goto/post?id=951631); [Matching cab resonance](https://forum.fractalaudio.com/goto/post?id=977366)
- V30 (Fs 75) lands at about 80–90 Hz open-back and about 95–115 Hz closed-back. — Fractal forum, same threads (summary)
- Marshall 1960A exterior: 770 W x 755 H x 365 D mm, 36.5 kg. Retailers quote 760x830x360. — [Marshall](https://www.marshall.com/au/en/product/1960a-4x12-angled-cabinet), [GAK](https://GAK.co.uk/en/marshall-1960a-4x12-angled-cabinet/4378)

### Inferences / estimates
- **[EST]** Curve shape for a 16 ohm 4x12: minimum about 12–14 ohm near 200–400 Hz; LF peak about 40–100 ohm at 90–120 Hz; inductive rise to about 25–40 ohm by 5 kHz (semi-inductor, Z ∝ f^0.6–0.8 rather than pure Le).
- **[EST]** 1960A internal volume: exterior ≈ 0.77×0.755×0.365 ≈ 212 L gross. After 18 mm walls, the angle and the drivers, about 150–170 L net (closed, sealed back panel).
- **[EST]** Open-back cancellation: a dipole null/high-pass, with corner near c/(2·path) for the front-to-back path. For a Fender 2x12 / AC30 (~0.6–0.7 m effective path) that is about 150–250 Hz, rolling off at 6 dB/oct below. This reflects a known qualitative effect; the specific Hz range is unsourced.
- **[EST]** Cab panel and standing-wave resonances in 4x12s: about 100–300 Hz bumps. The depth mode is ~c/(2·0.33 m) ≈ 520 Hz (closed back).

### Gaps
- No sourced internal volumes or baffle details for the Mesa Rectifier 4x12, Fender 2x12 or AC30. I found no measured impedance plot with ohm values in an accessible form. Aiken Amps pages were not reached.

## 3. Response descriptions from datasheet plots

### Takeaway
The plots could not be read (they are images). The table above gives the stated ranges: 70/75 Hz to 5 kHz for all Celestions and Eminence.

### Cited Findings
- Stated ranges: Greenback/Creamback 75–5000 Hz; V30 70–5000 Hz; Swamp Thang usable 70 Hz–5 kHz. — sources above

### Inferences
- **[EST, widely reported, not verified here]** V30: strong upper-mid presence peak around 2–3 kHz (roughly +5–8 dB), a notch near 1–1.5 kHz, steep fall above 5 kHz. Greenback: smoother, gentler peak around 1.5–2.5 kHz, earlier HF roll-off.

### Gaps
- Peak and dip Hz/dB per speaker need digitising from the datasheet images by hand (the PDFs are saved in the session tool-results folder).

## 4. Power compression and thermal time constants

### Takeaway
I found no sourced figures for guitar speakers in this pass.

### Cited Findings
- None retrieved.

### Inferences
- **[EST]** Copper coil resistance rises about 0.39%/°C. At a 100–150 °C rise, Re climbs 40–60%, which means about 3–4 dB of compression at full rated power. **[EST]** Typical 1.75–2" coils have a coil time constant of about 1–5 s and a magnet/frame time constant of minutes. Model this as a 2-pole thermal RC.

### Gaps
- No measured compression curves for the listed guitar speakers. Possible sources: Klippel papers, and the Weber "speaker break-in/compression" articles.
