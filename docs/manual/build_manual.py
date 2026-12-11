# -*- coding: utf-8 -*-
# Builds LEPP_Manual.html: one self-contained page (no internet), opened by the GUIDE / HELP button.
#   python build_manual.py            (run extract_knobs.py first if the amp table changed; pedals.json comes from LeppPedalsBuiltin.cpp)
import figures, json, html, re, os, sys
sys.path.insert(0, os.path.dirname(__file__))
from content_pedals import P
from content_pedals2 import X
from content_amp import A
from content_pedals3 import Y, DRUM_NOTES, DRUM_REC
H = os.path.dirname(os.path.abspath(__file__))
K = json.load(open(os.path.join(H, 'knobs.json'), encoding='utf8'))
PED = json.load(open(os.path.join(H, 'pedals.json'), encoding='utf8'))
e = html.escape

def fmt(v):
    return ('%g' % v) if v is not None else ''

def slug(s):
    return re.sub(r'[^a-z0-9]+', '-', s.lower().replace('ä', 'ae')).strip('-')

# ── the amp's chapters: (id, title, section groups shown as knob tables, prose) ──
AMP = [
 ("chain", "The signal chain", [], """
<p>LEPP is a whole rig in one plug-in. Your guitar goes through, in order:</p>
<div class="flow"><span>Guitar &amp; cable</span><i>→</i><span>Pedals before the amp</span><i>→</i><span class="hot">Preamp</span><i>→</i><span class="hot">Tone stack</span><i>→</i><span class="hot">Power amp</span><i>⇄</i><span class="hot">Speaker load</span><i>→</i><span>Pedals after the amp</span><i>→</i><span class="cab">Cabinet &amp; mics</span><i>→</i><span>Room, output</span></div>
<p>Everything is modelled from <b>circuit design and physics</b>: tube equations, tone-stack networks, transformer and speaker impedances, cone geometry and microphone acoustics. No neural networks and no stored impulse responses are needed. The only fitted part is the <b>“Inspired by …” presets</b>: knob settings chosen so the circuit lands close to recordings of real amps.</p>
<p>Every knob has a short help line in the plug-in: rest the mouse on it. This manual adds the why and the how.</p>
<div class="note"><b>Tip — the order matters.</b> A drive pedal before the amp pushes the preamp; the same pedal after the amp is just a distortion on a finished sound. Delays and reverbs usually go after. <b>FX ORDER</b> on the cabinet chooses whether the post-amp pedals sit before the cabinet (like an effects loop) or after it (like a studio rack).</div>
"""),
 ("preamp", "Preamp", ["PREAMP"], """
<p>The preamp is where the gain comes from: a cascade of 1–5 triode gain stages, like the 12AX7s in a real head. Each stage is followed by a coupling capacitor (a high-pass) and the next stage's input.</p>
<h4>How a stage is modelled</h4>
<p><b>TUBE = Triode</b> uses the 12AX7's real static curve. Koren's tube equations (2003) give the plate current; the plate load line <code>Vp = B+ − Rp·Ip(Vgk, Vp)</code> is solved by bisection, once, for every input voltage. Grid current (Dempwolf &amp; Zölzer) clamps the positive side through the 68 k grid stopper. The result is lopsided: the grid side clamps hard and the cutoff side rounds off slowly. That gives even harmonics and the “tube” compression. <b>Soft clip</b> is a symmetrical tanh, smoother and more modern.</p>
<p>Both curves are tabulated together with their antiderivatives, so each stage is <b>antiderivative anti-aliased</b> (ADAA, Parker, Zavalishin &amp; Le Bivic 2016): the stage outputs the average of the curve over the sample instead of its value at a point, which suppresses aliasing at the source.</p>
<h4>Why TIGHT matters for metal</h4>
<p>TIGHT sets the first coupling cap's high-pass. Bass that is cut <i>before</i> the distortion never gets amplified into mush, so a low-tuned palm mute stays a percussive “chug”. Bass cut <i>after</i> the distortion (CUT, LOW CUT) only makes the mush quieter. Tight metal amps and the screamer-in-front trick both work this way.</p>
<div class="note"><b>Starting points.</b> Clean: GAIN 2–3, 2 stages. Crunch: GAIN 5, 3 stages. Metal: GAIN 6–8, 4–5 stages, TIGHT 6+, GATE on.</div>
"""),
 ("preampplus", "Feel & noise (PREAMP+)", ["PREAMP+"], """
<p>The FEEL lever holds the things a player <i>feels</i> more than hears: how the amp reacts to the pick.</p>
<p><b>BLOCKING</b> is the most important for metal. When a stage is hit hard its grid conducts and charges the coupling capacitor, which briefly shifts the stage's bias and lowers its gain. In a real amp this makes a palm mute stop dead and the next one start clean. Pushed too far, it is the “farting out” of a cranked amp. 0.8 is a real amp.</p>
<p>The NOISE lever is off by default: a silent amp. Turn it on for the hum (50 or 60 Hz mains with its harmonics), tube hiss in five noise colours, and buzz of a real amp. It is useful for realism in a mix, and also as a check that the gate is set right.</p>
"""),
 ("tonestack", "Tone stack", ["TONE STACK", "STACK PARTS"], """
<p>A real amp's BASS, MIDDLE and TREBLE are three potentiometers in <b>one passive network</b>, so each knob changes what the others do: the famous Fender mid-scoop at noon, and a Marshall's treble and bass fighting each other. LEPP solves that network exactly.</p>
<p>The network is solved symbolically into a 3rd-order transfer function (Yeh &amp; Smith, DAFx-06):</p>
<pre>H(s) = (B1·s + B2·s² + B3·s³) / (1 + A1·s + A2·s² + A3·s³)</pre>
<p>Every coefficient is a polynomial in the three pot positions and the seven parts (R1–R4, C1–C3). Each <b>CIRCUIT</b> setting loads the published part values of one amp family. The filter is then discretised by the bilinear transform and run in double precision.</p>
<p>The <b>PARTS</b> lever exposes the capacitors and the slope resistor as multipliers of stock, like a tech re-voicing an amp. A bigger bass cap gives more low end and a lower mid-scoop.</p>
<p>SCOOP and CUT come after the stack: a parametric mid cut (the metal “V”) and a low trim.</p>
"""),
 ("power", "Power amp", ["POWER AMP"], """
<p>The power amp is a push-pull pair of output tubes, the part that makes a cranked amp compress, sag and bloom. The PHYSICAL model (SUPPLY page) includes:</p>
<ul>
<li><b>Phase inverter</b>: a long-tail pair, slightly unbalanced (PI MISMATCH), splitting the signal for the two tubes.</li>
<li><b>Coupling caps into the power grids</b>. Grid conduction charges them, so a hard hit opens a crossover gap for a moment: <b>bias excursion</b> (BIAS X).</li>
<li><b>The tubes</b>: a measured-shape plate-current law per type (EL34, 6L6, EL84, KT88 …), limited by the screen voltage.</li>
<li><b>Output transformer</b>: core saturation below about 100 Hz (thick, compressed lows when pushed), the primary inductance's low cut and the leakage inductance's top cut.</li>
<li><b>The speaker load</b>. A pentode stage is a current source, so the output voltage follows the speaker's impedance: the resonance bump (bass) and the voice coil's inductive rise (treble).</li>
<li><b>Negative feedback</b> from the speaker back to the phase inverter. PRESENCE and RESONANCE (depth) work by taking highs and lows <i>out of</i> the feedback, so those bands get the amp's full open-loop gain (Aiken).</li>
</ul>
<p>Sources: Macak &amp; Schimmel (DAFx-11), Cohen &amp; Hélie (DAFx-10), Paiva, Pakarinen et al. (EURASIP 2011).</p>
<div class="note"><b>For a tight chug.</b> SAG low, NFB higher, RESONANCE moderate (5–6), WATTS high (a big amp has headroom), DAMPING up. For a loose, saggy classic-rock feel: SAG and RESONANCE up, NFB down, rectifier = tube.</div>
"""),
 ("supply", "Power supply (SUPPLY)", ["SUPPLY"], """
<p>A real amp's supply droops when you play loud, and recovers when you stop. That is <b>sag</b>, and it is a big part of a vintage amp's feel.</p>
<p>The model has the rectifier (a silicon rectifier is stiff; a tube rectifier adds series resistance), the filter capacitor (whose charge time is <b>B+ TIME</b>), the screen node behind a choke, and the ripple: the load current times 100 or 120 Hz.</p>
<p>At SAG 1 with a tube rectifier, B+ drops about 20 % at full power, which costs about 1.5–2 dB of headroom, like a GZ34 or 5U4 supply. <b>VARIAC</b> lowers the mains voltage, the “brown sound” trick: less headroom, earlier and spongier breakup.</p>
"""),
 ("output", "Output stage detail (OUTPUT)", ["OUTPUT"], """
<p>This page shows the internals of the power amp described above: the transformer's corners and resonance, the phase inverter's bandwidth, where PRESENCE acts, how strongly the speaker's impedance pushes back on the amp (SPKR LOAD) and the amp's damping factor.</p>
<p>A low damping factor (little feedback) lets the speaker's resonance through: a bigger bass bump and a looser low end, as on a vintage non-master amp. A high damping factor holds the cone tightly: a modern, tight low end.</p>
"""),
 ("voicing", "Voicing & stages (VOICING, STAGES)", ["VOICING", "STAGES"], """
<p>These two pages are the designer's bench: the values that make one amp sound different from another with the same tubes. They set where the gain pot sits, how the gain is shared between stages, each stage's clean headroom and bias, and where the tone stack sits.</p>
<p>The STAGES page holds the small parts inside each stage:</p>
<ul>
<li><b>Miller capacitance</b>: a triode's grid-to-plate capacitance multiplied by its gain, which rolls off the top of every stage.</li>
<li><b>Cathode bypass caps</b>: a boost above CATH Hz. Low values give a fat stage; high values give a tight one.</li>
<li><b>Treble bleeds</b> and the gain pot's <b>bright cap</b>.</li>
</ul>
<p>The “Inspired by …” presets set these values. You are free to change them; a lever OFF puts that page back to the plain amp's values while remembering yours.</p>
"""),
 ("guitar", "Guitar & cable (GUITAR)", ["GUITAR"], """
<p>A passive pickup is an inductor; the cable is a capacitor; the amp's input is a resistor. Together they form a resonant low-pass whose peak is the pickup's “voice”:</p>
<pre>f_res ≈ 1 / (2π·√(L·C))      L = PICKUP H,  C = CABLE pF</pre>
<p>A longer cable (more pF) moves the peak down and the sound darkens. That is why a 10 m cable sounds different from a 3 m one. Set CABLE pF to 0 if you play through a buffer or wireless.</p>
"""),
 ("cabinet", "Cabinet & microphones", ["CABINET", "CAB+"], """
<p>The cabinet is not an impulse response. It is <b>built from geometry and acoustics</b>: a few biquads and short delay taps, a few KB of memory and no FFT, and every knob moves the sound continuously.</p>
<ol>
<li><b>The speaker</b>: a 2nd-order high-pass at its resonance, cone-breakup peaks in the upper mids, and a steep 4th-order roll-off from the voice coil's inductance. Each SPEAKER voicing is fitted to the published response curve of its class.</li>
<li><b>The enclosure</b>: 1, 2, 4 or 8 cones at their real positions. The baffle step means a baffle of width W loses 6 dB below about 115/W Hz. A closed box adds a resonance (thump); an open back cancels bass with the rear wave.</li>
<li><b>The microphone's place.</b> Every cone is a source at its own distance rᵢ: a delay (rᵢ − r_min)/c and a level r_min/rᵢ. Summed, these are the 4x12's comb filter, which moves as you move the mic. A piston cone radiates <code>2·J₁(ka·sinθ)/(ka·sinθ)</code> at an angle θ off axis, so highs fall away off axis. That one law gives both POSITION (cap = on axis, bright; edge = 45–70° off, darker) and ANGLE.</li>
<li><b>Distance and proximity.</b> A directional mic close to a source boosts bass by <code>√(1 + (β·c / (2π·f·r))²)</code>, about +10 dB at 100 Hz at 5 cm for a cardioid and more for a ribbon. Far away the boost goes and the room arrives: floor, ceiling and walls placed by the image-source method (Allen &amp; Berkley 1979).</li>
<li><b>The mic itself</b>: dynamic (presence peak), condenser (flat and detailed) or ribbon (smooth, dark top, figure-8).</li>
<li><b>A second mic</b>: its own type, distance and angle. BLEND sums the two, and their time difference is the phase interaction engineers listen for (AUTO ALIGN removes it). STEREO puts one mic on each side.</li>
</ol>
<p>The mid-band level (300 Hz–3 kHz RMS) is held at unity whatever you choose, so changing a mic changes the colour, not the loudness. With CAB MODE you can also load your own IR files, or blend them with the model.</p>
<div class="note"><b>Classic metal mic setup.</b> SM57-style dynamic, POSITION halfway between cap and edge, DISTANCE 2–5 cm, ANGLE 0–15°. Add a ribbon at 20–30 cm for body, LEVEL 2 at 0.5, AUTO ALIGN on.</div>
"""),
]

QUICK = """<section id="quick" class="sec"><h2>Quick start: a good sound fast</h2>
<ol>
<li><b>Start from a preset.</b> The TONE PRESETS panel loads complete amp, cabinet and pedal settings. The presets named <i>Inspired by …</i> are fitted to recordings of real rigs: begin there and change one thing at a time.</li>
<li><b>Set the input first.</b> Play your hardest and check how hard you are hitting the amp. Too low and every amp sounds thin and clean; too high and every amp sounds the same. Every gain knob after that assumes a sensible input.</li>
<li><b>Gain, then EQ, then cabinet.</b> Find the amount of distortion you want, then shape it with the tone stack, then pick speaker and microphone. The cabinet changes the tone more than any EQ knob; try a second mic position before reaching for the GEQ.</li>
<li><b>Use DEPTH.</b> Depth 1 shows the main knobs; 2 and 3 open the deeper levers. Most good sounds need only depth 1.</li>
<li><b>Pedals: drag one from the menu onto the board</b>, before the amp (drive, wah, compressor, octave, filters) or after it (modulation, delay, reverb). Every pedal page below has <i>Starting points</i>: dial one in, then move a single knob to hear what it does.</li>
<li><b>Match levels when comparing.</b> Louder always sounds better. Switch a pedal on and off and set its LEVEL so the jump is the one you want, before judging its tone.</li>
<li><b>Find anything with Ctrl+F.</b> Every control in the plug-in has its own entry here, under its on-screen name.</li>
</ol></section>"""

EXTRA = [
 ("aa", "Anti-aliasing & sound quality", """
<p>Distortion creates new harmonics. Above half the sample rate they cannot exist, so they <b>fold back</b> as inharmonic, metallic tones: aliasing. This is the main difference between a cheap digital distortion and a convincing one. LEPP fights it in three ways:</p>
<ol>
<li><b>ADAA</b>: every waveshaper outputs the curve's average across the sample step, <code>y = (F(x[n]) − F(x[n−1])) / (x[n] − x[n−1])</code>. Aliases are suppressed at the source, at almost no CPU cost.</li>
<li><b>Oversampling</b>: the nonlinear parts run at 2–8× the rate. Steep half-band filters (about 100 dB stop band, minimum phase, almost no added delay) take the result back down.</li>
<li><b>Rate needs per part</b>: each pedal declares the rate it needs (for example 88.2 kHz). Only the parts that need more, such as a clipper or the tape's bias, run faster inside.</li>
</ol>
<p><b>ANTI-ALIAS</b> on the power amp chooses HQ (the cleanest top end) or FAST (about half the CPU). The difference is audible mainly on very high gain with bright settings.</p>
"""),
 ("sr", "The rate unit (SR)", """
<p>The vintage digital box at the top right shows and sets <b>the sample rate every pedal runs at</b>.</p>
<ul>
<li><b>Left screen</b>: IN / OUT (the plug-in's rate), then every pedal that is on with its rate. That is its own default (AUTO) or your choice. Use &lt; &gt; to change it, ^ v to move, ENTER to apply, CANCEL to undo, and RESET TO DEFAULTS to go back.</li>
<li><b>Right screen</b>: the chain drawn as a circuit. Each chip is coloured by what its rate costs in converters:
 <span class="chip g">grey</span> nothing happens, <span class="chip gr">green</span> free or shared, <span class="chip y">yellow</span> a converter on each side, <span class="chip r">red</span> converters that reordering would remove.</li>
</ul>
<h4>How conversion works</h4>
<p>A pedal never converts its own rate. The amp converts around it, or around a run of neighbouring pedals at the same rate, so that run pays for one conversion. Going up by a power of two uses the minimum-phase half-band IIR cascade (about 100 dB, almost no delay). Other ratios (3×, 5×, 6×) use a polyphase Kaiser-windowed sinc FIR. Going down by M makes the pedal cheaper and darker, with M samples of delay.</p>
<p><b>When to touch it.</b> Raise a distortion pedal's rate if its top end sounds grainy. Lower a reverb's rate to save CPU, since a reverb tail rarely needs 96 kHz. Rate settings are saved with the project, and as presets in the TONE PRESETS unit's SR tab.</p>
"""),
 ("presets", "TONE PRESETS (the preset unit)", """
<p>The dark-blue unit with the backlit screen holds every preset. Each preset is an <code>.ini</code> file in <code>%APPDATA%\\LEPP\\amp_presets</code>, so you can copy, back up and share them.</p>
<table class="t"><tr><th>Tab</th><th>What a preset there holds</th></tr>
<tr><td>ALL</td><td>A whole rig: amp, cabinet, every pedal, their order and rates.</td></tr>
<tr><td>PEDALS</td><td>One pedal's settings (“DRUMS – name”). Applying one changes only that pedal, and puts it on the board if it isn't there.</td></tr>
<tr><td>AMP / CAB</td><td>Only the head, or only the cabinet and mics. Mix any amp with any cabinet.</td></tr>
<tr><td>DELETED</td><td>Presets deleted in the last 30 days, newest first, with the days left. OK brings one back to its list.</td></tr>
<tr><td>SR</td><td>Rate-unit settings.</td></tr>
<tr><td>TUNE</td><td>Reserved for a future tuning tool; empty for now.</td></tr>
</table>
<ul>
<li><b>FREEZE</b> (row 0) stores what is loaded now as a new preset.</li>
<li><b>The red button</b> deletes the selected preset after a confirm. It is kept in DELETED for 30 days.</li>
<li>Lists have no length limit: only the names on screen are loaded, and a preset's settings are read only when you <b>apply</b> it. Names that don't fit scroll sideways.</li>
</ul>
<h4>The “Inspired by …” presets</h4>
<p>These are plain presets: one value per knob, with each section switched on or off. Our fitter chose them so the circuit lands close to recordings of the real amp at one setting. The distance is measured with an audible-loss metric, and the fitted presets land at about one real knob-step of difference. They are a <b>starting point</b>: turn any knob from there and the amp behaves like an amp. Amp, cabinet and amp+cabinet pairs are fitted separately. Product names identify the inspiration only; LEPP is not affiliated with those manufacturers.</p>
"""),
 ("cpu", "CPU & compatibility", """
<p>The DSP has two builds inside one plug-in: an AVX2/FMA core and a plain x64 core. The plug-in checks your processor at start-up and picks the right one, so it never crashes on an older CPU. Both cores produce the same sound: tested at under 0.02 dB difference across clean, crunch, high-gain, 2-mic and room settings.</p>
<p>Ways to save CPU:</p>
<ul>
<li>ANTI-ALIAS = FAST.</li>
<li>Lower the rates of reverbs and delays on the rate unit.</li>
<li>Use the plain power amp (PHYSICAL off).</li>
<li>Switch unused section levers OFF.</li>
<li>Use a single microphone.</li>
</ul>
"""),
 ("refs", "References", """
<ul class="refs">
<li>D. T. Yeh, J. O. Smith — Discretization of the ’59 Fender Bassman Tone Stack, DAFx-06.</li>
<li>N. Koren — Improved vacuum tube models for SPICE simulations, 2003.</li>
<li>K. Dempwolf, U. Zölzer — A physically-motivated triode model for circuit simulations, DAFx-11.</li>
<li>J. Parker, V. Zavalishin, E. Le Bivic — Reducing the aliasing of nonlinear waveshaping using continuous-time convolution, DAFx-16.</li>
<li>J. Macak, J. Schimmel — Real-time guitar tube amplifier simulation using an approximation of differential equations, DAFx-10/11.</li>
<li>I. Cohen, T. Hélie — Real-time simulation of a guitar power amplifier, DAFx-10.</li>
<li>R. C. D. Paiva, J. Pakarinen et al. — Real-time audio transformer emulation for virtual tube amplifiers, EURASIP 2011.</li>
<li>D. T. Yeh, J. S. Abel, J. O. Smith — Automated physical modeling of nonlinear audio circuits (DK method), IEEE TASLP 2010.</li>
<li>M. Holters, U. Zölzer — Physical modelling of a wah-wah effect pedal as a case study for application of the nodal DK method, DAFx-11.</li>
<li>J. B. Allen, D. A. Berkley — Image method for efficiently simulating small-room acoustics, JASA 1979.</li>
<li>J. Dattorro — Effect Design, Parts 1 &amp; 2, JAES 1997.</li>
<li>J. Abel, D. Berners, S. Costello, J. O. Smith — Spring reverb emulation using dispersive allpass filters, AES 121, 2006.</li>
<li>J. Chowdhury — Real-time physical modelling for analog tape machines, DAFx-19.</li>
<li>C. Raffel, J. O. Smith — Practical modeling of bucket-brigade device circuits, DAFx-10.</li>
<li>F. Eichas, M. Fink, M. Holters, U. Zölzer — Physical modeling of the MXR Phase 90, DAFx-14.</li>
<li>D. Giannoulis, M. Massberg, J. D. Reiss — Digital dynamic range compressor design, JAES 2012.</li>
<li>J. Laroche, M. Dolson — New phase-vocoder techniques for pitch-shifting, harmonizing and other exotic effects, WASPAA 1999.</li>
<li>K. Karplus, A. Strong — Digital synthesis of plucked-string and drum timbres, CMJ 1983; D. Jaffe, J. O. Smith 1983.</li>
<li>P. Cook — Physically informed sonic modeling (PhISEM), CMJ 1997.</li>
<li>K. van den Doel — Physically based models for liquid sounds, ACM TAP 2005; Miklavcic, Zita, Arvidsson, DAFx-04.</li>
<li>V. Zavalishin — The Art of VA Filter Design.</li>
<li>A. de Cheveigné, H. Kawahara — YIN, a fundamental frequency estimator, JASA 2002.</li>
</ul>
"""),
]


CAT_ORDER = ["DYNAMICS", "DRIVE", "FILTER", "PITCH", "MODULATION", "DELAY & SPACE", "TEXTURE", "MATH", "UTILITY", "CHRISTMAS"]
CAT_WORDS = {
 "DYNAMICS": "Pedals that control level over time: compressors, gates, swells. They usually go first.",
 "DRIVE": "Pedals that add gain and distortion, or push the amp harder. Before the amp.",
 "FILTER": "Pedals that sweep or shape the frequency content: wahs, envelope filters, voice and body simulators.",
 "PITCH": "Pedals that move notes or add new ones: octaves, shifters, harmonisers, undertones.",
 "MODULATION": "Pedals that move something periodically: pitch (chorus, vibrato), phase (phaser, flanger), level (tremolo) or position (pan, rotary).",
 "DELAY & SPACE": "Echoes, reverbs and rooms. Usually after the amp.",
 "TEXTURE": "Pedals that cut, freeze, scatter or resonate the sound, plus the rain.",
 "MATH": "Original LEPP pedals built on one mathematical idea each: series, polynomials, complex maps, chaos.",
 "UTILITY": "Tuner, volume, looper, drums and their controls.",
 "CHRISTMAS": "The seasonal set: bells, sleigh, crooner harmonies, snowfall and frost.",
}

SWITCH_KEYS = ["sec_feel", "sec_noise", "sec_supply", "sec_output", "sec_voicing", "sec_stages", "sec_guitar", "sec_stack", "sec_cabplus"]
MAIN_SWITCHES = ["amp_bypass", "ampstage_bypass", "preamp_bypass", "eq_bypass", "power_bypass", "bright_bypass", "cab_on"]

def rng_of(lo, hi, opts, kind):
    if kind == 'SWITCH': return 'On / Off'
    if opts: return ' · '.join(opts)
    if kind == 'GROUP' or lo is None: return ''
    return '%s to %s' % (fmt(lo), fmt(hi))

def entry(label, rng, what, more, n=None):
    return ('<div class="kv"><div class="kh"><span class="kl">%s%s</span><span class="kr">%s</span></div><div class="kw">%s</div>%s</div>'
            % (('<span class="num">%d</span>' % n) if n else '', e(label), e(rng), e(what), ('<div class="km">%s</div>' % e(more)) if more else ''))

def amp_entries(groups, skip=()):
    out = []
    for k in K:
        if k['group'] not in groups or k['key'] in skip: continue
        what, more = A.get(k['key'], (k['help'] or '', ''))
        r = k['range']
        kind = 'SWITCH' if (k['key'].startswith('sec_') or k['key'].endswith('_bypass') or k['key'] == 'cab_on') else 'KNOB'
        if k['key'] in ('stack_c1', 'stack_c2', 'stack_c3', 'stack_r4'): rr = '× stock'
        else: rr = rng_of(r[0] if r else None, r[1] if r else None, k['opts'], kind)
        out.append(entry(k['label'], rr, what, more))
    return '<div class="knobs">' + ''.join(out) + '</div>' if out else ''

def switches_chapter():
    lab = {k['key']: k['label'] for k in K}
    rows = ''.join('<tr><td class="kn">%s</td><td>%s</td><td>%s</td></tr>' % (e(lab.get(s, s)), e(A[s][0]), e(A[s][1])) for s in SWITCH_KEYS)
    main = ''.join('<tr><td class="kn">%s</td><td>%s</td><td>%s</td></tr>' % (e(lab.get(s, s)), e(A[s][0]), e(A[s][1])) for s in MAIN_SWITCHES)
    return """
<p>The amp has two kinds of switches.</p>
<p><b>Block switches</b> take a whole part of the rig in or out of the signal path, like the footswitches and bypass toggles of real gear.</p>
<table class="t"><tr><th>Switch</th><th>What it does</th><th>Details</th></tr>%s</table>
<p><b>Section switches</b> (the levers at the head of each page) decide whether the deeper controls on that page are used.</p>
<ul>
<li><b>OFF</b>: the page's controls go to the plain amp's values and are greyed out. The amp still sounds complete and correct.</li>
<li><b>ON</b>: your settings on that page take effect.</li>
<li>What you set is never lost: switching a lever OFF and ON again brings your values back.</li>
</ul>
<p>This lets you work from simple to detailed: start with every lever OFF, set the main knobs, then turn on one lever at a time and hear what it adds.</p>
<table class="t"><tr><th>Lever</th><th>What turning it on gives you</th><th>When it is OFF</th></tr>%s</table>
<div class="note"><b>Presets and levers.</b> A preset stores each lever's position together with the values on its page, so loading a preset restores both.</div>
""" % (main, rows)

FIG_REPORT = []

def numbered(label, n):
    return '<span class="num">%d</span>' % n if n else ''

def pedal_page(p, w, w2):
    more = w2.get('more', {})
    kn = w.get('knobs', {}); dup = {kk: list(v) for kk, v in w.get('dup', {}).items()}
    fig = figures.load(p['id'])
    order = {}
    if fig:
        for c in fig['controls']:
            if c['key'] not in order: order[c['key']] = len(order) + 1
        known = {c['key'] for c in p['controls']}
        extra = [k for k in order if k not in known]; absent = [c['key'] for c in p['controls'] if c['key'] not in order]
        if extra or absent: FIG_REPORT.append((p['name'], extra, absent))
    texts = {}
    for c in p['controls']:
        lab = c['label']
        if lab in dup and dup[lab]: txt = dup[lab].pop(0)
        else: txt = kn.get(lab) or c.get('note') or ''
        if c['kind'] == 'SWITCH' and txt == 'On / off.': txt = 'Switches the pedal on or off. Off, the sound passes through untouched.'
        texts[c['key']] = txt
    ctrls = sorted(p['controls'], key=lambda c: order.get(c['key'], 999))
    ents = []
    for c in ctrls:
        n = order.get(c['key'])
        lab = c['label']
        if fig and any(f['key'] == c['key'] and f['kind'] == 'f' for f in fig['controls']): lab = lab + ' (footswitch)'
        ents.append(entry(lab, rng_of(c['lo'], c['hi'], c['opts'], c['kind']), texts[c['key']], more.get(c['label'], ''), n))
    figh = figures.figure_html(fig, order, ('The %s as it appears in the plug-in. Each number matches a control below.' if order else 'The %s as it appears in the plug-in. It has its own screen and buttons, explained below.') % p['name'], e) if fig else ''
    meta = ''
    if w2.get('insp'): meta += '<div class="meta"><span>Inspired by</span>%s</div>' % e(w2['insp'])
    if w2.get('use'): meta += '<div class="meta"><span>On the board</span>%s</div>' % e(w2['use'])
    rec = ''
    if w2.get('rec'):
        rec = '<div class="rec"><div class="rech">Starting points</div>%s</div>' % ''.join('<div class="ri"><b>%s</b> — %s</div>' % (e(a), e(b)) for a, b in w2['rec'])
    return ('<section id="p-%s" class="sec pedal"><div class="ph"><h3>%s</h3><span class="pc">%s</span></div><p class="intro">%s</p>%s<div class="pfig">%s<div class="pfk"><h5>Controls</h5><div class="knobs">%s</div></div></div>%s%s</section>'
            % (slug(p['name']), e(p['name']), e(p['cat'].title()), e(w.get('intro', '')), meta, figh, ''.join(ents),
               ('<h5>How it works</h5><p class="dsp">%s</p>' % e(w['dsp'])) if w.get('dsp') else '', rec))

KLAB = {k['key']: k for k in K}

def panel_fig(name, caption):
    d = figures.load(name)
    if not d: return ''
    order = {}
    for c in d['controls']:
        if c['key'] not in order: order[c['key']] = len(order) + 1
    rows = []
    for c in d['controls']:
        if order.get(c['key']) is None or any(r[0] == c['key'] for r in rows): continue
        what = A.get(c['key'], (KLAB.get(c['key'], {}).get('help') or '', ''))[0]
        rows.append((c['key'], order[c['key']], c['label'], what))
    leg = ''.join('<div class="kv"><div class="kh"><span class="kl"><span class="num">%d</span>%s</span></div><div class="kw">%s</div></div>' % (n, e(l), e(w)) for _, n, l, w in rows)
    return '<div class="panelmap">%s<div class="knobs pleg">%s</div></div>' % (figures.figure_html(d, order, caption, e), leg)

def main():
    toc = []; body = []
    toc.append(('Getting started', [('quick', 'Quick start: a good sound fast'), ('chain', 'The signal chain'), ('switches', 'Switches and section levers')]))
    body.append(QUICK)
    toc.append(('The amp', [(a[0], a[1]) for a in AMP[1:-1]]))
    toc.append(('The cabinet', [('cabinet', 'Cabinet & microphones')]))
    skip = set(SWITCH_KEYS) | set(MAIN_SWITCHES)
    for i, (cid, title, groups, prose) in enumerate(AMP):
        if cid == 'cabinet': prose = ''.join(panel_fig(n, c) for n, c in (('cab1', 'The cabinet at depth 1.'), ('cab2', 'Depth 2.'), ('cab3', 'Depth 3: every control.'))) + prose
        body.append('<section id="%s" class="sec"><h2>%s</h2>%s%s</section>' % (cid, e(title), prose,
                    ('<h5>Controls</h5>' + amp_entries(groups, skip)) if groups else ''))
        if i == 0:
            body.append('<section id="switches" class="sec"><h2>Switches and section levers</h2>%s</section>' % switches_chapter())
            g = ''.join(panel_fig(n, c) for n, c in (('head1', 'The amp head at depth 1: the main knobs.'), ('head2', 'Depth 2: the deeper amp pages open.'), ('head3', 'Depth 3: every lever.')))
            if g:
                toc[0][1].append(('glance', 'The amp head, numbered'))
                body.append('<section id="glance" class="sec"><h2>The amp head, numbered</h2><p>The head as it appears in the plug-in. The DEPTH buttons (1, 2, 3) show more of it; each picture is one depth. Every number is explained next to it, and in full in the chapters that follow.</p>%s</section>' % g)
    peds = sorted(PED, key=lambda p: (CAT_ORDER.index(p['cat']) if p['cat'] in CAT_ORDER else 99))
    cats = []
    for p in peds:
        if p['cat'] not in cats: cats.append(p['cat'])
    body.append('<section id="pedals" class="sec"><h2>The pedals</h2><p>There are %d pedals. Drag one from the menu on the left onto the board, before or after the amp. Each page below gives the pedal’s idea and inspiration, where it belongs on the board, how it works inside, every control, and a few starting points.</p><div class="cats">%s</div></section>'
                % (len(peds), ''.join('<a class="catchip" href="#cat-%s">%s</a>' % (slug(c), e(c.title())) for c in cats)))
    missing = []
    for c in cats:
        items = [p for p in peds if p['cat'] == c]
        toc.append(('Pedals · ' + c.title(), [('p-' + slug(p['name']), p['name']) for p in items]))
        body.append('<div class="cathead" id="cat-%s"><h2>%s</h2><p>%s</p></div>' % (slug(c), e(c.title()), e(CAT_WORDS.get(c, ''))))
        for p in items:
            w = P.get(p['name']); w2 = dict(X.get(p['name'], {}))
            y3 = Y.get(p['name'], {}); m = dict(y3.get('more', {}))
            if p['name'] == 'DRUMS':
                m.update({c['label']: DRUM_NOTES[c['label']] for c in p['controls'] if c['label'] in DRUM_NOTES}); y3 = dict(y3, rec=DRUM_REC)
            m.update(w2.get('more', {})); w2['more'] = m
            if not w2.get('rec') and y3.get('rec'): w2['rec'] = y3['rec']
            if not w: missing.append(p['name']); w = {}
            body.append(pedal_page(p, w, w2))
    toc.append(('System', [(t[0], t[1]) for t in EXTRA]))
    for cid, title, prose in EXTRA:
        body.append('<section id="%s" class="sec"><h2>%s</h2>%s</section>' % (cid, e(title), prose))
    tochtml = ''.join('<div class="tg"><div class="tgh">%s</div>%s</div>' % (e(g), ''.join('<a href="#%s">%s</a>' % (i, e(t)) for i, t in items)) for g, items in toc)
    pk = {c['key'] for p in PED for c in p['controls']}
    nk = sum(1 for k in K if k['key'] not in pk) + sum(len(p['controls']) for p in PED)
    page = TEMPLATE.replace('%TOC%', tochtml).replace('%BODY%', '\n'.join(body)).replace('%NK%', str(nk)).replace('%NP%', str(len(PED)))
    out = os.path.join(H, 'LEPP_Manual.html')
    open(out, 'w', encoding='utf8').write(page)
    noamp = [k['key'] for k in K if k['key'] not in pk and k['key'] not in A]
    print('figure mismatches:', FIG_REPORT)
    print('wrote', out, len(page), 'bytes;', nk, 'controls; pedals without words:', missing, '; amp keys without words:', noamp)

TEMPLATE = r"""<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><title>LEPP Manual</title>
<meta name="viewport" content="width=device-width,initial-scale=1">
<style>
:root{--bg:#f6f4ef;--paper:#fffdf8;--ink:#23221f;--dim:#6b675f;--rule:#e2ddd2;--acc:#8a3b12;--acc2:#2f5d7c;--code:#f0ece3;--side:#efebe3}
:root.dark{--bg:#15161a;--paper:#1b1d22;--ink:#e6e2d8;--dim:#9a968d;--rule:#2d3038;--acc:#e0a36e;--acc2:#8fbcdc;--code:#23262d;--side:#191b20}
*{box-sizing:border-box}html{scroll-padding-top:16px}
body{margin:0;background:var(--bg);color:var(--ink);font:16.5px/1.65 Georgia,"Times New Roman",serif}
aside{position:fixed;inset:0 auto 0 0;width:290px;background:var(--side);border-right:1px solid var(--rule);display:flex;flex-direction:column;font-family:"Segoe UI",system-ui,sans-serif}
.brand{padding:24px 22px 6px;font-size:13px;letter-spacing:.18em;color:var(--dim);text-transform:uppercase}.brand b{display:block;font:600 22px Georgia,serif;letter-spacing:.02em;color:var(--ink);text-transform:none;margin-bottom:2px}
.tools{display:flex;gap:8px;margin:12px 18px}
#q{flex:1;padding:8px 10px;border-radius:6px;border:1px solid var(--rule);background:var(--paper);color:var(--ink);font-size:14px;outline:none}#q:focus{border-color:var(--acc)}
#mode{border:1px solid var(--rule);background:var(--paper);color:var(--dim);border-radius:6px;padding:0 10px;cursor:pointer;font-size:13px}
nav{overflow:auto;padding:4px 10px 40px;flex:1}
.tg{margin:6px 0 10px}.tgh{font-size:11px;letter-spacing:.14em;text-transform:uppercase;color:var(--dim);padding:6px 10px 2px}
nav a{display:block;padding:3px 10px 3px 12px;border-left:2px solid transparent;color:var(--ink);text-decoration:none;font-size:14px}
nav a:hover{color:var(--acc)}nav a.on{border-left-color:var(--acc);color:var(--acc)}
main{margin-left:290px;padding:44px 60px 140px}.col{max-width:860px;margin:0 auto}
.hero{border-bottom:1px solid var(--rule);padding-bottom:22px;margin-bottom:8px}
.hero .over{font:12px "Segoe UI";letter-spacing:.2em;text-transform:uppercase;color:var(--acc)}
.hero h1{font-weight:400;font-size:44px;line-height:1.1;margin:8px 0 12px}.hero p{color:var(--dim);margin:0 0 6px}
.howto{display:grid;grid-template-columns:repeat(3,1fr);gap:14px;margin:20px 0 4px;font:14px/1.5 "Segoe UI",sans-serif}
.howto div{border:1px solid var(--rule);background:var(--paper);border-radius:6px;padding:12px 14px}.howto b{display:block;color:var(--acc);font-weight:600;margin-bottom:2px}
h2{font-weight:400;font-size:30px;line-height:1.2;margin:60px 0 12px;padding-bottom:8px;border-bottom:1px solid var(--rule)}
h3{font-weight:400;font-size:24px;margin:0}
h4{font:600 13px "Segoe UI",sans-serif;letter-spacing:.1em;text-transform:uppercase;color:var(--acc);margin:26px 0 4px}
h5{font:600 12px "Segoe UI",sans-serif;letter-spacing:.14em;text-transform:uppercase;color:var(--dim);margin:22px 0 8px}
.cathead{margin-top:70px}.cathead h2{margin:0 0 4px;border:none;color:var(--acc2)}.cathead p{color:var(--dim);margin:0 0 8px;border-bottom:1px solid var(--rule);padding-bottom:12px}
.pedal{background:var(--paper);border:1px solid var(--rule);border-radius:8px;padding:24px 28px 14px;margin:22px 0}
.ph{display:flex;align-items:baseline;justify-content:space-between;gap:12px}.pc{font:11px "Segoe UI";letter-spacing:.14em;text-transform:uppercase;color:var(--dim)}
.intro{font-size:17.5px;margin:6px 0 12px}
.meta{display:grid;grid-template-columns:120px 1fr;gap:12px;font:14.5px/1.5 "Segoe UI",sans-serif;padding:6px 0;border-top:1px solid var(--rule)}.meta span{color:var(--dim);font-size:12px;letter-spacing:.08em;text-transform:uppercase;padding-top:2px}
.dsp{font-size:15.5px;color:var(--ink);margin:0}
.knobs{border-top:1px solid var(--rule)}
.fig{margin:6px 0 10px}.figw{position:relative;line-height:0}.figw img{width:100%;height:auto;border-radius:6px;display:block}
.figw svg{position:absolute;inset:0;width:100%;height:100%;pointer-events:none}
.figw .ring{fill:none;stroke:#ffd34d;stroke-width:2.4;opacity:.95}
.figw .badge circle{fill:#ffd34d;stroke:#1a1a1a;stroke-width:1.5}.figw .badge text{font:700 13px "Segoe UI",sans-serif;text-anchor:middle;fill:#111}
figcaption{font:12px "Segoe UI";color:var(--dim);margin-top:6px;line-height:1.4}
.num{display:inline-flex;align-items:center;justify-content:center;min-width:20px;height:20px;border-radius:10px;background:#ffd34d;color:#111;font:700 11.5px "Segoe UI",sans-serif;margin-right:9px;vertical-align:1px;border:1px solid #1a1a1a}
.panelmap{margin:18px 0 30px}.panelmap .fig{max-width:100%!important}.pleg{columns:2 300px;column-gap:34px}.pleg .kv{padding:6px 0;break-inside:avoid}
.pfig{display:grid;grid-template-columns:minmax(0,300px) 1fr;gap:26px;align-items:start}.pfig .fig{position:sticky;top:14px}
@media (max-width:980px){.pfig{grid-template-columns:1fr}.pfig .fig{position:static;max-width:340px!important}}

.kv{padding:10px 0 11px;border-bottom:1px solid var(--rule)}
.kh{display:flex;justify-content:space-between;gap:16px;align-items:baseline}
.kl{font:700 13px "Segoe UI",sans-serif;letter-spacing:.06em;color:var(--acc)}.kr{font:12px Consolas,monospace;color:var(--dim);text-align:right}
.kw{font:15px/1.55 "Segoe UI",sans-serif;margin-top:2px}.km{font-size:14.5px;color:var(--dim);margin-top:4px;padding-left:12px;border-left:2px solid var(--rule)}
.rec{margin:16px 0 6px;font:14.5px "Segoe UI",sans-serif}.rech{font-size:12px;letter-spacing:.14em;text-transform:uppercase;color:var(--dim);margin-bottom:6px}.ri{padding:3px 0}.ri b{color:var(--acc2)}
.t{width:100%;border-collapse:collapse;margin:12px 0;font:14.5px/1.5 "Segoe UI",sans-serif}.t th{text-align:left;font-size:11px;letter-spacing:.12em;text-transform:uppercase;color:var(--dim);border-bottom:1px solid var(--ink);padding:6px 8px}
.t td{border-bottom:1px solid var(--rule);padding:8px;vertical-align:top}.kn{font-weight:700;color:var(--acc);white-space:nowrap;font-size:13px;letter-spacing:.05em}
pre,code{font-family:Consolas,monospace;background:var(--code);border-radius:4px}code{padding:1px 5px;font-size:.9em}pre{padding:12px 16px;overflow:auto;font-size:14px}
.note{border-left:3px solid var(--acc);background:var(--paper);padding:12px 16px;margin:18px 0;font:15px/1.55 "Segoe UI",sans-serif}
.flow{display:flex;flex-wrap:wrap;align-items:center;gap:6px;margin:18px 0;font:14px "Segoe UI",sans-serif}
.flow span{padding:6px 10px;border:1px solid var(--rule);background:var(--paper);border-radius:4px}.flow span.hot{border-color:var(--acc);color:var(--acc)}.flow span.cab{border-color:var(--acc2);color:var(--acc2)}.flow i{color:var(--dim);font-style:normal}
.cats{display:flex;flex-wrap:wrap;gap:8px;font-family:"Segoe UI",sans-serif}.catchip{padding:5px 12px;border:1px solid var(--rule);background:var(--paper);color:var(--ink);border-radius:4px;text-decoration:none;font-size:14px}.catchip:hover{border-color:var(--acc);color:var(--acc)}
.chip{padding:0 7px;border-radius:3px;font:12px "Segoe UI";color:#111}.chip.g{background:#aaa}.chip.gr{background:#7c7}.chip.y{background:#ec5}.chip.r{background:#e06a5f}
.refs li{margin:5px 0;font-size:15px}
.hide{display:none!important}
#top{position:fixed;right:22px;bottom:22px;border:1px solid var(--rule);background:var(--paper);color:var(--dim);border-radius:6px;padding:6px 12px;text-decoration:none;font:13px "Segoe UI"}
@media(max-width:900px){aside{position:static;width:auto}main{margin:0;padding:20px}.howto{grid-template-columns:1fr}}
@media print{aside,#top{display:none}main{margin:0}.pedal{break-inside:avoid}}
</style></head><body>
<aside><div class="brand"><b>LEPP</b>Amp, cabinet &amp; pedals</div>
<div class="tools"><input id="q" placeholder="Search  ( / )" autocomplete="off"><button id="mode" title="Light / dark">&#9681;</button></div>
<nav id="toc">%TOC%</nav></aside>
<main><div class="col">
<header class="hero"><div class="over">User manual</div><h1>LEPP amp, cabinet and pedals</h1>
<p>This manual covers every switch and knob of the amp, the cabinet and all %NP% pedals (%NK% controls in total). Each control is described in two layers: first <b>what it does</b>, in plain words; then, where it helps, <b>how it works</b> inside.</p>
<div class="howto"><div><b>Find a control</b>Press <code>/</code> and type its name. The page filters down to it.</div><div><b>Browse</b>Use the contents on the left, or the category list in <i>The pedals</i>.</div><div><b>In the plug-in</b>Rest the mouse on any knob for its one-line help.</div></div></header>
%BODY%
</div></main><a id="top" href="#">Top &#8593;</a>
<script>
const R=document.documentElement,q=document.getElementById('q'),secs=[...document.querySelectorAll('.sec,.cathead')],links=[...document.querySelectorAll('#toc a')];
if(matchMedia('(prefers-color-scheme: dark)').matches)R.classList.add('dark');
document.getElementById('mode').onclick=()=>R.classList.toggle('dark');
document.addEventListener('keydown',ev=>{if(document.activeElement!==q&&!ev.ctrlKey&&!ev.altKey&&!ev.metaKey){const h=innerHeight*0.88;
 if(ev.key==='PageDown'||(ev.key===' '&&!ev.shiftKey)){ev.preventDefault();scrollBy(0,h);return}
 if(ev.key==='PageUp'||(ev.key===' '&&ev.shiftKey)){ev.preventDefault();scrollBy(0,-h);return}}
if(ev.key==='/'&&!ev.ctrlKey&&document.activeElement!==q){ev.preventDefault();q.focus()}if(ev.key==='Escape'&&document.activeElement===q){q.value='';filt();q.blur()}});
function filt(){const s=q.value.trim().toLowerCase();
 document.querySelectorAll('.sec').forEach(x=>{const head=(x.querySelector('h2,h3')||{}).textContent||'';const hit=!s||x.textContent.toLowerCase().includes(s);x.classList.toggle('hide',!hit);
  const all=!s||head.toLowerCase().includes(s);x.querySelectorAll('.kv,.t tr').forEach((r,i)=>r.classList.toggle('hide',!all&&!r.textContent.toLowerCase().includes(s)&&!(r.tagName==='TR'&&!r.querySelector('td'))))});
 document.querySelectorAll('.cathead').forEach(h=>{let n=h.nextElementSibling,any=false;while(n&&n.classList.contains('pedal')){if(!n.classList.contains('hide'))any=true;n=n.nextElementSibling}h.classList.toggle('hide',!!s&&!any)});
 links.forEach(a=>{const t=document.getElementById(a.getAttribute('href').slice(1));a.classList.toggle('hide',!!t&&t.classList.contains('hide'))});
 document.querySelectorAll('.tg').forEach(g=>g.classList.toggle('hide',!g.querySelector('a:not(.hide)')));}
q.addEventListener('input',filt);
const targets=links.map(a=>document.getElementById(a.getAttribute('href').slice(1))).filter(Boolean);
let ticking=false;function spy(){ticking=false;let cur=null;for(const t of targets){if(t.classList.contains('hide'))continue;if(t.getBoundingClientRect().top<140)cur=t;else break}
 links.forEach(a=>a.classList.toggle('on',!!cur&&a.getAttribute('href')==='#'+cur.id));const on=document.querySelector('#toc a.on'),nav=document.getElementById('toc');if(on){const o=on.offsetTop-nav.offsetTop;if(o<nav.scrollTop+40||o>nav.scrollTop+nav.clientHeight-60)nav.scrollTop=o-nav.clientHeight/3}}
addEventListener('scroll',()=>{if(!ticking){ticking=true;requestAnimationFrame(spy)}});spy();
</script></body></html>"""

if __name__ == '__main__':
    main()
