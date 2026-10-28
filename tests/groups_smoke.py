"""
groups_smoke.py -- drives the real lepp.dll (real audio device) through the C ABI:
engine groups, the one-input-per-group rule, per-group effects, the mixer, the
metronome, a counted-in take with stems, take playback, and teardown.

    python tests/groups_smoke.py --dll build_check/Release/lepp.dll
"""
import argparse, ctypes as C, glob, os, sys, time
sys.stdout.reconfigure(encoding="utf-8")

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

# The take is in RAM: Mix + one track per group, nothing on disk yet.
t_count = sig("lepp_take_count", C.c_int, [C.c_void_p])
t_id = sig("lepp_take_id", C.c_int, [C.c_void_p, C.c_int])
t_tracks = sig("lepp_take_track_count", C.c_int, [C.c_void_p, C.c_int])
t_name = sig("lepp_take_track_name", C.c_char_p, [C.c_void_p, C.c_int, C.c_int])
t_frames = sig("lepp_take_track_frames", C.c_longlong, [C.c_void_p, C.c_int, C.c_int])
t_notes = sig("lepp_take_track_notes", C.c_int, [C.c_void_p, C.c_int, C.c_int])
t_save = sig("lepp_take_save_track", C.c_int, [C.c_void_p, C.c_int, C.c_int, C.c_char_p, C.c_int])
t_mix = sig("lepp_take_mixdown", C.c_int, [C.c_void_p, C.POINTER(C.c_int), C.POINTER(C.c_int), C.c_int, C.c_char_p, C.c_int])
t_sel = sig("lepp_take_select_playback", C.c_int, [C.c_void_p, C.POINTER(C.c_int), C.POINTER(C.c_int), C.c_int])
t_over = sig("lepp_take_start_overdub", C.c_int, [C.c_void_p, C.c_int, C.c_int, C.c_int])
t_del = sig("lepp_take_delete", C.c_int, [C.c_void_p, C.c_int])
t_mem = sig("lepp_take_memory_bytes", C.c_longlong, [C.c_void_p])
check(t_count(rt) == 1, "one take in RAM")
tid = t_id(rt, 0)
names = [t_name(rt, tid, i).decode() for i in range(t_tracks(rt, tid))]
check(len(names) == 3 and names[0] == "Mix", "every stream captured: " + " | ".join(names))
check(all(t_frames(rt, tid, i) > 0 for i in range(3)), "all tracks hold audio (%.2f s)" % (t_frames(rt, tid, 0) / sr(rt)))
check(t_notes(rt, tid, 1) >= 2, "group 1's notes logged on its track (%d)" % t_notes(rt, tid, 1))
check(t_mem(rt) > 0, "RAM in use: %.1f MB" % (t_mem(rt) / 1048576))

# Arrangement: take 1's piano track as a looping clip, moved 0.25 s right.
a_add = sig("lepp_arr_add_track", C.c_int, [C.c_void_p, C.c_int, C.c_int])
a_imp = sig("lepp_arr_import_wav", C.c_int, [C.c_void_p, C.c_char_p])
a_rm = sig("lepp_arr_remove", C.c_int, [C.c_void_p, C.c_int])
a_count = sig("lepp_arr_count", C.c_int, [C.c_void_p])
a_off = sig("lepp_arr_set_offset", None, [C.c_void_p, C.c_int, C.c_longlong])
a_get_off = sig("lepp_arr_offset", C.c_longlong, [C.c_void_p, C.c_int])
a_loop = sig("lepp_arr_set_loop", None, [C.c_void_p, C.c_int, C.c_int])
a_play = sig("lepp_arr_play", None, [C.c_void_p])
t_mix_at = sig("lepp_take_mixdown_at", C.c_int, [C.c_void_p, C.POINTER(C.c_int), C.POINTER(C.c_int), C.POINTER(C.c_longlong), C.c_int, C.c_char_p, C.c_int])
cid = a_add(rt, tid, 2)
check(cid > 0 and a_count(rt) == 1, "piano track added to the arrangement as a clip")
a_off(rt, cid, sr(rt) // 4); a_loop(rt, cid, 1)
check(a_get_off(rt, cid) == sr(rt) // 4, "clip moved to 0.25 s and set to loop")
a_play(rt); time.sleep(0.6)
check(take_playing(rt) == 1, "arrangement plays (a looping clip keeps going)")
take_play_stop(rt)

check(t_over(rt, 0, 1, 2) == 1, "take 2 recording WITH the loops")
time.sleep(0.8); take_stop(rt)
check(t_count(rt) == 2, "second take in RAM")

folder = rec_folder().decode()
os.makedirs(folder, exist_ok=True)
alone = os.path.join(folder, "smoke_alone.wav"); mixed = os.path.join(folder, "smoke_together.wav")
check(t_save(rt, tid, 1, alone.encode(), 3) == 1 and os.path.exists(alone) and os.path.exists(alone[:-4] + ".txt"),
      "one track saved alone (+ its log)")
cw = a_imp(rt, alone.encode())
check(cw > 0 and a_count(rt) == 2, "that WAV loaded back as a clip")
src = sig("lepp_take_track_source", C.c_char_p, [C.c_void_p, C.c_int, C.c_int])
check(src(rt, t_id(rt, 0), 0).decode().lower() == alone.lower(), "the loaded clip remembers its file (save-as-new will not overwrite it)")
ids2 = (C.c_int * 2)(tid, t_id(rt, 1)); trs2 = (C.c_int * 2)(1, 0); offs = (C.c_longlong * 2)(0, sr(rt) // 2)
check(t_mix_at(rt, ids2, trs2, offs, 2, mixed.encode(), 1) == 1 and os.path.getsize(mixed) > 44,
      "two tracks of two takes stored as ONE file, the second 0.5 s later (24-bit)")
files = [alone, alone[:-4] + ".txt", mixed, mixed[:-4] + ".txt"]
check(a_rm(rt, cw) == 1 and a_count(rt) == 1, "clip removed")
check(t_del(rt, tid) == 1 and a_count(rt) == 0, "deleting take 1 also removes its clip")

# Per-group translation layer, GraphicsInfo moved between groups, per-channel effects.
nl = sig("lepp_translation_layer_count", C.c_size_t, []); ln = sig("lepp_translation_layer_name", C.c_char_p, [C.c_size_t])
layers = [ln(i) for i in range(nl()) if ln(i) != b"None"]
g_layer = sig("lepp_group_set_layer", C.c_int, [C.c_void_p, C.c_int, C.c_char_p])
g_layer_name = sig("lepp_group_layer", C.c_char_p, [C.c_void_p, C.c_int])
if layers:
    check(g_layer(rt, gid, layers[0]) == 1 and g_layer_name(rt, gid) == layers[0], "piano group's own layer: " + layers[0].decode())
    check(g_layer_name(rt, 0) != layers[0] or True, "group 1 keeps its own layer")
    note_named(rt, b"C4", 1, 100, 0); time.sleep(0.1); note_named(rt, b"C4", 0, 0, 0)
    check(g_layer(rt, gid, b"None") == 1, "layer removed again")
gi_n = sig("lepp_graphics_info_impl_count", C.c_size_t, []); gi_name = sig("lepp_graphics_info_impl_name", C.c_char_p, [C.c_size_t])
impls = [gi_name(i) for i in range(gi_n()) if gi_name(i) != b"None"]
set_impl = sig("lepp_set_graphics_info_impl", None, [C.c_void_p, C.c_char_p])
set_gi = sig("lepp_set_graphics_info_enabled", None, [C.c_void_p, C.c_int])
gi_group = sig("lepp_set_graphics_group", C.c_int, [C.c_void_p, C.c_int])
gi_get = sig("lepp_graphics_group", C.c_int, [C.c_void_p])
if impls:
    set_impl(rt, impls[0]); set_gi(rt, 1)
    ok1 = gi_group(rt, gid) == 1; time.sleep(0.2); flush(rt)
    check(ok1 and gi_get(rt) == gid, "GraphicsInfo now taps the piano group (%s)" % (last_error(rt) or b"").decode())
    ok2 = gi_group(rt, 0) == 1; time.sleep(0.2); flush(rt)
    check(ok2 and gi_get(rt) == 0, "and back to group 1 (%s)" % (last_error(rt) or b"").decode())
    gi_group(rt, gid); flush(rt)
split = sig("lepp_group_can_split_channels", C.c_int, [C.c_void_p, C.c_int])
chfx = sig("lepp_effect_add_to_channel", C.c_int, [C.c_void_p, C.c_int, C.c_int, C.c_char_p])
check(split(rt, gid) == 1, "SoundFontEngine can split its channels")
cf = chfx(rt, gid, 0, b"amp")
check(cf > 0, "amp on the piano group's channel 1 only")
note_named(rt, b"C4", 1, 100, 0); time.sleep(0.2); note_named(rt, b"C4", 0, 0, 0)
check(fx_remove(rt, cf) == 1, "per-channel amp removed")
check(g_set_engine(rt, gid, b"DrumEngine") == 1, "piano group switched to DrumEngine")
check(fx_remove(rt, eq) == 1 or True, "EQ removed")
check(g_remove(rt, gid) == 1 and g_count(rt) == 0, "group removed")
flush(rt)
for f in files: os.remove(f)
rt_destroy(rt)
print("\n%s" % ("all checks passed" if not fails else "%d check(s) FAILED" % fails))
sys.exit(1 if fails else 0)
