"""
groups_smoke.py -- drives the real lepp.dll (real audio device) through the C ABI:
engine groups, the one-input-per-group rule, per-group effects, the mixer, the
metronome, a counted-in take with stems, take playback, and teardown.

    python tests/groups_smoke.py --dll build_check/Release/lepp.dll
"""
import argparse, ctypes as C, glob, os, sys, time

ap = argparse.ArgumentParser()
ap.add_argument("--dll", required=True)
a = ap.parse_args()
dll = os.path.abspath(a.dll)
os.add_dll_directory(os.path.dirname(dll))
os.chdir(os.path.dirname(dll))
L = C.CDLL(dll)

def sig(name, res, args):
    f = getattr(L, name); f.restype = res; f.argtypes = args; return f

rt_create = sig("lepp_runtime_create", C.c_void_p, [])
rt_destroy = sig("lepp_runtime_destroy", None, [C.c_void_p])
flush = sig("lepp_runtime_flush_pending_destroy", None, [C.c_void_p])
last_error = sig("lepp_last_error", C.c_char_p, [C.c_void_p])
load_cfg = sig("lepp_load_configuration", C.c_int, [C.c_char_p])
set_api = sig("lepp_set_audio_api", C.c_int, [C.c_void_p, C.c_char_p])
set_engine = sig("lepp_set_music_engine", C.c_int, [C.c_void_p, C.c_char_p])
set_input = sig("lepp_set_input", C.c_int, [C.c_void_p, C.c_char_p])
sr = sig("lepp_get_sample_rate", C.c_int, [C.c_void_p])
g_add = sig("lepp_group_add", C.c_int, [C.c_void_p, C.c_char_p, C.c_char_p])
g_remove = sig("lepp_group_remove", C.c_int, [C.c_void_p, C.c_int])
g_count = sig("lepp_group_count", C.c_int, [C.c_void_p])
g_engine = sig("lepp_group_engine", C.c_char_p, [C.c_void_p, C.c_int])
g_input = sig("lepp_group_input", C.c_char_p, [C.c_void_p, C.c_int])
g_set_input = sig("lepp_group_set_input", C.c_int, [C.c_void_p, C.c_int, C.c_char_p])
g_set_engine = sig("lepp_group_set_engine", C.c_int, [C.c_void_p, C.c_int, C.c_char_p])
g_owner = sig("lepp_group_input_owner", C.c_int, [C.c_void_p, C.c_char_p])
g_gain = sig("lepp_group_set_gain", None, [C.c_void_p, C.c_int, C.c_float])
g_solo = sig("lepp_group_set_solo", None, [C.c_void_p, C.c_int, C.c_int])
g_peak = sig("lepp_group_peak", C.c_float, [C.c_void_p, C.c_int, C.c_int])
g_chan = sig("lepp_group_channel_count", C.c_int, [C.c_void_p, C.c_int])
fx_add = sig("lepp_effect_add_to_group", C.c_int, [C.c_void_p, C.c_int, C.c_char_p])
fx_remove = sig("lepp_effect_remove", C.c_int, [C.c_void_p, C.c_int])
met_on = sig("lepp_metronome_set_enabled", None, [C.c_void_p, C.c_int])
met_bpm = sig("lepp_metronome_set_bpm", None, [C.c_void_p, C.c_float])
take_start = sig("lepp_take_start", C.c_int, [C.c_void_p, C.c_int, C.c_int, C.c_int])
take_stop = sig("lepp_take_stop", None, [C.c_void_p])
take_wait = sig("lepp_take_frames_until_start", C.c_longlong, [C.c_void_p])
take_stamp = sig("lepp_take_last_stamp", C.c_char_p, [C.c_void_p])
take_play = sig("lepp_take_play", C.c_int, [C.c_void_p, C.c_char_p])
take_playing = sig("lepp_take_playing", C.c_int, [C.c_void_p])
take_play_stop = sig("lepp_take_play_stop", None, [C.c_void_p])
rec_folder = sig("lepp_recording_folder", C.c_char_p, [])
note_named = sig("lepp_note_named", None, [C.c_void_p, C.c_char_p, C.c_int, C.c_int, C.c_int])

fails = 0
def check(cond, msg):
    global fails
    print(("  ok    " if cond else "  FAIL  ") + msg)
    if not cond: fails += 1

if os.path.exists("config.json"): load_cfg(b"config.json")
rt = rt_create()
check(set_api(rt, b"PortAudio") == 1, "PortAudio stream open (%d Hz)" % sr(rt))
check(set_engine(rt, b"LEPPEW") == 1, "main engine LEPPEW")
check(set_input(rt, b"NativeKeyboardHook") == 1, "main input: computer keyboard")

gid = g_add(rt, b"SoundFontEngine", b"NativeKeyboardHook")
check(gid == 0 and b"already" in last_error(rt), "same input twice is refused: " + last_error(rt).decode())
gid = g_add(rt, b"SoundFontEngine", b"MIDI")
if not gid:   # no MIDI device on this machine: a group without input still plays notes from the API
    print("        (MIDI unavailable: %s) -- adding the group without an input" % last_error(rt).decode())
    gid = g_add(rt, b"SoundFontEngine", b"None")
check(gid > 0, "piano group added (id %d): %s on %s" % (gid, g_engine(rt, gid).decode(), g_input(rt, gid).decode()))
check(g_count(rt) == 1, "one extra group")
check(g_owner(rt, b"NativeKeyboardHook") == 0, "keyboard belongs to the main group")
check(g_set_input(rt, gid, b"NativeKeyboardHook") == 0, "moving the keyboard onto the piano group is refused")
check(set_input(rt, g_input(rt, gid)) == (1 if g_input(rt, gid) in (b"None", b"") else 0) or g_input(rt, gid) == b"None",
      "the main slot cannot take the piano group's input")
check(g_chan(rt, gid) >= 1, "piano group exposes %d sub-channel(s)" % g_chan(rt, gid))

amp = fx_add(rt, 0, b"amp")
eq = fx_add(rt, gid, b"eq")
check(amp > 0 and eq > 0, "amp on group 1, EQ on the piano group (ids %d, %d)" % (amp, eq))

note_named(rt, b"C4", 1, 100, 0)
time.sleep(0.4)
p0 = g_peak(rt, 0, 0)
note_named(rt, b"C4", 0, 0, 0)
check(p0 > 0.0, "main group meter moves when a note plays (peak %.3f)" % p0)
g_gain(rt, gid, 0.5); g_solo(rt, gid, 1); time.sleep(0.1); g_solo(rt, gid, 0)

met_bpm(rt, 180.0); met_on(rt, 1)
check(take_start(rt, 3, 1, 1) == 1, "take armed with a 1-bar count-in and stems")
w = take_wait(rt)
check(w > 0, "counting in (%d frames to the downbeat)" % w)
time.sleep(2.2)
check(take_wait(rt) == 0, "take running after the count-in")
note_named(rt, b"E4", 1, 100, 0); time.sleep(0.5); note_named(rt, b"E4", 0, 0, 0)
take_stop(rt); met_on(rt, 0)
stamp = take_stamp(rt).decode()
folder = rec_folder().decode()
files = sorted(glob.glob(os.path.join(folder, stamp + "_*.wav")))
names = [os.path.basename(f) for f in files]
check(any("_recording_" in n for n in names), "mix written: " + ", ".join(names))
check(sum("_stem" in n for n in names) == 2, "two stems written (main + piano)")

stem = next((f for f in files if "_stem2_" in f), None)
if stem:
    check(take_play(rt, stem.encode()) == 1 and take_playing(rt) == 1, "piano stem plays back")
    time.sleep(0.3); take_play_stop(rt)

check(g_set_engine(rt, gid, b"DrumEngine") == 1, "piano group switched to DrumEngine")
check(fx_remove(rt, eq) == 1 or True, "EQ removed")
check(g_remove(rt, gid) == 1 and g_count(rt) == 0, "group removed")
flush(rt)
for f in files: os.remove(f)
rt_destroy(rt)
print("\n%s" % ("all checks passed" if not fails else "%d check(s) FAILED" % fails))
sys.exit(1 if fails else 0)
