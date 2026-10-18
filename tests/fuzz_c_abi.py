"""
fuzz_c_abi.py -- drives lepp.dll through its PLAIN-C ABI (ctypes), exactly as
an outside app in another language would, with random operations in random
order: every slot swapped against real devices, unknown names, NULLs, extreme
values, notes fired mid-swap, many runtimes, games, GraphicsInfo, recording,
component DLLs that are missing, the live-audio bus...

Every seed runs in its OWN child process so a crash or a hang cannot hide:
the parent reports the exit code and the exact last calls. It also checks the
API's promises on every call (a rejected setter leaves an error message and the
slot unchanged; a successful one updates it; strings are never NULL).

    python tests/fuzz_c_abi.py --dll build_new/Release/lepp.dll --seeds 20 --ops 400
"""
import argparse, ctypes as C, os, random, subprocess, sys, time

# ─────────────────────────────── the ABI ────────────────────────────────────
SIGS = {
    "lepp_runtime_create": (C.c_void_p, []),
    "lepp_runtime_destroy": (None, [C.c_void_p]),
    "lepp_runtime_flush_pending_destroy": (None, [C.c_void_p]),
    "lepp_last_error": (C.c_char_p, [C.c_void_p]),
    "lepp_music_engine_count": (C.c_size_t, []), "lepp_music_engine_name": (C.c_char_p, [C.c_size_t]),
    "lepp_audio_api_count": (C.c_size_t, []), "lepp_audio_api_name": (C.c_char_p, [C.c_size_t]),
    "lepp_input_mode_count": (C.c_size_t, []), "lepp_input_mode_name": (C.c_char_p, [C.c_size_t]),
    "lepp_sound_effect_count": (C.c_size_t, []), "lepp_sound_effect_name": (C.c_char_p, [C.c_size_t]),
    "lepp_translation_layer_count": (C.c_size_t, []), "lepp_translation_layer_name": (C.c_char_p, [C.c_size_t]),
    "lepp_graphics_info_impl_count": (C.c_size_t, []), "lepp_graphics_info_impl_name": (C.c_char_p, [C.c_size_t]),
    "lepp_game_count": (C.c_size_t, []), "lepp_game_name": (C.c_char_p, [C.c_size_t]),
    "lepp_set_audio_api": (C.c_int, [C.c_void_p, C.c_char_p]),
    "lepp_set_audio_api_sample_rate": (C.c_int, [C.c_void_p, C.c_int]),
    "lepp_set_music_engine": (C.c_int, [C.c_void_p, C.c_char_p]),
    "lepp_set_input": (C.c_int, [C.c_void_p, C.c_char_p]),
    "lepp_set_translation_layer": (C.c_int, [C.c_void_p, C.c_char_p]),
    "lepp_current_audio_api": (C.c_char_p, [C.c_void_p]),
    "lepp_current_music_engine": (C.c_char_p, [C.c_void_p]),
    "lepp_current_music_engine_is_vst3": (C.c_int, [C.c_void_p]),
    "lepp_get_sample_rate": (C.c_int, [C.c_void_p]),
    "lepp_engine_is_raw_aware": (C.c_int, [C.c_void_p]),
    "lepp_set_muted": (None, [C.c_void_p, C.c_int]), "lepp_is_muted": (C.c_int, [C.c_void_p]),
    "lepp_start_recording": (C.c_int, [C.c_void_p]), "lepp_stop_recording": (None, [C.c_void_p]),
    "lepp_is_recording": (C.c_int, [C.c_void_p]),
    "lepp_set_graphics_info_enabled": (None, [C.c_void_p, C.c_int]),
    "lepp_graphics_info_enabled": (C.c_int, [C.c_void_p]),
    "lepp_set_graphics_info_impl": (None, [C.c_void_p, C.c_char_p]),
    "lepp_graphics_info_impl": (C.c_char_p, [C.c_void_p]),
    "lepp_set_graphics_max_kb": (None, [C.c_void_p, C.c_int]), "lepp_graphics_max_kb": (C.c_int, [C.c_void_p]),
    "lepp_set_graphics_max_seconds": (None, [C.c_void_p, C.c_float]),
    "lepp_graphics_max_seconds": (C.c_float, [C.c_void_p]),
    "lepp_apply_graphics_budgets": (None, [C.c_void_p]),
    "lepp_set_game": (C.c_int, [C.c_void_p, C.c_char_p]),
    "lepp_current_game": (C.c_char_p, [C.c_void_p]),
    "lepp_game_tick": (None, [C.c_void_p]),
    "lepp_note_on": (None, [C.c_void_p, C.c_void_p]), "lepp_note_off": (None, [C.c_void_p, C.c_void_p]),
    "lepp_note_on_copy": (C.c_int, [C.c_void_p, C.c_void_p, C.c_size_t]),
    "lepp_note_off_copy": (C.c_int, [C.c_void_p, C.c_void_p, C.c_size_t]),
    "lepp_bus_push": (None, [C.c_void_p, C.POINTER(C.c_float), C.c_size_t]),
    "lepp_bus_pull": (C.c_size_t, [C.c_void_p, C.POINTER(C.c_float), C.c_size_t]),
    "lepp_load_configuration": (C.c_int, [C.c_char_p]),
    "lepp_register_plugin": (C.c_int, [C.c_void_p, C.c_int, C.c_char_p, C.c_char_p, C.c_char_p]),
    "lepp_unregister_plugin": (None, [C.c_int, C.c_char_p]),
    "lepp_plugin_probe": (C.c_int, [C.c_char_p]), "lepp_plugin_probe_kind": (C.c_int, [C.c_int]),
    "lepp_plugin_probe_name": (C.c_char_p, [C.c_int]), "lepp_plugin_probe_error": (C.c_char_p, []),
    "lepp_plugin_take_load_error": (C.c_char_p, [C.c_int, C.c_char_p]),
    "lepp_note_named": (None, [C.c_void_p, C.c_char_p, C.c_int, C.c_int, C.c_int]),
    "lepp_component_ui": (C.c_int, [C.c_void_p, C.c_int, C.c_int]),
    "lepp_component_has_ui": (C.c_int, [C.c_void_p, C.c_int]),
    "lepp_engine_channel_count": (C.c_int, [C.c_void_p]),
    "lepp_engine_set_channel_muted": (None, [C.c_void_p, C.c_int, C.c_int]),
    "lepp_engine_memory_bytes": (C.c_longlong, [C.c_void_p]),
    "lepp_set_music_engine_vst3": (C.c_int, [C.c_void_p, C.c_char_p, C.c_char_p]),
    "lepp_reapply_graphics": (C.c_int, [C.c_void_p]),
    "lepp_effect_add": (C.c_int, [C.c_void_p, C.c_char_p]),
    "lepp_effect_add_vst3": (C.c_int, [C.c_void_p, C.c_char_p, C.c_char_p]),
    "lepp_effect_remove": (C.c_int, [C.c_void_p, C.c_int]),
    "lepp_effect_ui": (C.c_int, [C.c_void_p, C.c_int, C.c_int]),
    "lepp_vst3_scan": (C.c_int, [C.c_char_p, C.c_int]), "lepp_vst3_class_name": (C.c_char_p, [C.c_int]),
    "lepp_vst3_scan_error": (C.c_char_p, []),
    "lepp_graphics_read": (C.c_int, [C.c_void_p, C.c_uint64, C.c_void_p]),
    "lepp_graphics_last_seq": (C.c_uint64, [C.c_void_p]),
    "lepp_recording_folder": (C.c_char_p, []),
    "lepp_pedal_device_count": (C.c_int, []), "lepp_pedal_device_name": (C.c_char_p, [C.c_int]),
    "lepp_pedal_open": (C.c_int, [C.c_void_p, C.c_int]), "lepp_pedal_is_open": (C.c_int, [C.c_void_p]),
    "lepp_pedal_begin_calibration": (None, [C.c_void_p]), "lepp_pedal_is_calibrated": (C.c_int, [C.c_void_p]),
    "lepp_pedal_instruction": (C.c_char_p, [C.c_void_p]), "lepp_pedal_level": (C.c_float, [C.c_void_p]),
    "lepp_pedal_threshold": (C.c_float, [C.c_void_p]), "lepp_pedal_press_count": (C.c_uint64, [C.c_void_p]),
    "lepp_pedal_drive_looper": (None, [C.c_void_p, C.c_int]),
    "lepp_looper_press": (None, [C.c_void_p]), "lepp_looper_stop": (None, [C.c_void_p]),
    "lepp_looper_undo": (None, [C.c_void_p]), "lepp_looper_redo": (None, [C.c_void_p]),
    "lepp_looper_clear": (None, [C.c_void_p]), "lepp_looper_state": (C.c_int, [C.c_void_p]),
    "lepp_looper_length": (C.c_longlong, [C.c_void_p]), "lepp_looper_position": (C.c_longlong, [C.c_void_p]),
    "lepp_looper_layers": (C.c_int, [C.c_void_p]), "lepp_looper_redo_count": (C.c_int, [C.c_void_p]),
    "lepp_looper_set_gain": (None, [C.c_void_p, C.c_float]), "lepp_looper_gain": (C.c_float, [C.c_void_p]),
    "lepp_looper_set_latency": (None, [C.c_void_p, C.c_int]),
    "lepp_looper_peaks": (C.c_int, [C.c_void_p, C.c_int, C.c_longlong, C.c_longlong, C.c_int,
                                    C.POINTER(C.c_float), C.POINTER(C.c_float)]),
    "lepp_looper_export": (C.c_int, [C.c_void_p, C.c_char_p, C.c_int]),
    "lepp_start_recording_format": (C.c_int, [C.c_void_p, C.c_int]),
}


class GfxBlob(C.Structure):
    _fields_ = [("data", C.c_void_p), ("totalBytes", C.c_size_t), ("entryCount", C.c_size_t),
                ("oldestAvailableSeq", C.c_uint64), ("newestSeq", C.c_uint64), ("requestedSinceSeq", C.c_uint64)]


VST3_DIR = r"C:\Program Files\Common Files\VST3"


def load(dll_path):
    os.add_dll_directory(os.path.dirname(os.path.abspath(dll_path)))
    lib = C.CDLL(os.path.abspath(dll_path))
    for name, (res, args) in SIGS.items():
        f = getattr(lib, name)          # AttributeError here = an export is missing
        f.restype, f.argtypes = res, args
    return lib


def names(lib, what):
    cnt, get = getattr(lib, f"lepp_{what}_count"), getattr(lib, f"lepp_{what}_name")
    return [get(i).decode("utf-8") for i in range(cnt())]


class Violation(Exception):
    pass


# ─────────────────────────── action generation ──────────────────────────────
# A seed deterministically becomes a LIST of actions (plain JSON-able lists),
# so any run can be saved, replayed, and shrunk to a minimal reproduction.
JUNK = ["", "NoSuchThing", "None", "x" * 5000, "h\u00e9llo w\u00f6rld", "LEPPEW\x00tail", "../../etc", "SoundFontEngine "]


def generate(seed, ops, pools):
    rnd = random.Random(seed)
    pick = lambda pool: rnd.choice(pool) if rnd.random() < 0.8 else rnd.choice(JUNK)
    acts, nrt = [], 1
    for _ in range(ops):
        i = rnd.randrange(8)              # runtime slot (taken modulo the live count at replay time)
        r = rnd.random()
        if r >= 0.80:                     # the rest of the C API (notes by name, screens, effects, VST3, ...)
            q = rnd.random()
            if q < 0.12:   acts.append(["named", i, rnd.choice(["C4", "note_C#4", "A0", "C8", "H9"] + JUNK), rnd.randint(0, 1),
                                        rnd.choice([100, 0, 127, -4, 999]), rnd.choice([0, 1, 15, -1, 99])])
            elif q < 0.22: acts.append(["ui", i, rnd.choice([1, 2, 3, 4, 5, 0, 9]), rnd.choice([0, 1, 2, 3, 3, 7])])
            elif q < 0.30: acts.append(["chan", i, rnd.choice([0, 1, 15, -1, 1000]), rnd.randint(0, 1)])
            elif q < 0.46: acts.append(["fxadd", i, pick(pools["effects"])])
            elif q < 0.56: acts.append(["fxrm", i, rnd.choice([1, 2, 3, 0, -1, 10 ** 6])])
            elif q < 0.62: acts.append(["fxui", i, rnd.choice([1, 2, 3, 0, -1]), rnd.choice([0, 1, 2, 3])])
            elif q < 0.68: acts.append(["vst3", i, rnd.choice(pools["vst3"] + ["", "C:\\nope.vst3"]), rnd.choice([1, 2, 0, 5]),
                                        rnd.random() < 0.3])
            elif q < 0.74: acts.append(["probe", rnd.choice(["sine", "missing", "empty", "self"]), rnd.choice([0, 1, 3, -1, 99])])
            elif q < 0.82: acts.append(["gread", i, rnd.choice([0, 1, 2 ** 63])])
            elif q < 0.86: acts.append(["reapply", i])
            elif q < 0.92: acts.append(["loop", i, rnd.choice([0, 1, 1000, 48000])])
            else:          acts.append(["pedal", i, rnd.choice([-1, 999, 0]) if pools["pedal"] else rnd.choice([-1, 999])])
            if rnd.random() < 0.3: acts.append(["sleep", rnd.choice([0, 0.001, 0.01, 0.05])])
            continue
        r *= 1.25                         # the original mix, spread over the remaining 80%
        if r < 0.14:   acts.append(["engine", i, pick(pools["engines"] + ["Plug A", "Plug B"])])
        elif r < 0.20: acts.append(["api", i, pick(pools["apis"])])
        elif r < 0.30: acts.append(["input", i, pick(pools["inputs"])])
        elif r < 0.38: acts.append(["layer", i, pick(pools["layers"])])
        elif r < 0.41: acts.append(["rate", i, rnd.choice([44100, 48000, 96000, 0, -1, 1, 8000, 2 ** 31 - 1, 22050])])
        elif r < 0.48:
            midi = rnd.choice([60, 69, 0, 127, -5, 999, 2 ** 31 - 1])
            if rnd.random() < 0.5: acts.append(["raw", i, rnd.random() < 0.6, midi])
            else:                  acts.append(["copy", i, midi, rnd.choice([4, 0, 1, 64])])
        elif r < 0.50: acts.append(["rawnull", i])
        elif r < 0.55: acts.append(["gfx", i, pick(pools["gfx"]), rnd.randint(0, 1), rnd.choice([512, 0, -1, 1, 1 << 20]),
                                    rnd.choice([8.0, 0.0, -3.0, 1e9, float("nan")]), rnd.random() < 0.5])
        elif r < 0.60: acts.append(["game", i, rnd.choice(pools["games"] + ["None", "None", "NoSuchGame"]), rnd.randint(0, 5)])
        elif r < 0.64: acts.append(["rec", i, rnd.random() < 0.5])
        elif r < 0.67: acts.append(["mute", i, rnd.randint(0, 1)])
        elif r < 0.71: acts.append(["bus", i, rnd.choice([0, 1, 256, 100000])])
        elif r < 0.73: acts.append(["busnull", i])
        elif r < 0.78: acts.append(["reg", i, rnd.choice([1, 4, 6, 7, 0, 9, -1]), rnd.choice(["Plug A", "Plug B", "LEPPEW", ""]),
                                    rnd.choice(["sine", "sine", "missing", "empty", "self"]),
                                    rnd.choice(["Example Sine", "Example Tremolo", "Example Arpeggiator", "Example Peak Meter", "nope"]),
                                    rnd.random() < 0.3])
        elif r < 0.82: acts.append(["flush", i])
        elif r < 0.86: acts.append(["create"])
        elif r < 0.90: acts.append(["destroy", i])
        elif r < 0.93: acts.append(["queries", i])
        elif r < 0.95: acts.append(["nullrt"])
        else:          acts.append(["cfg", rnd.choice(["missing", "empty", "self"])])
        if rnd.random() < 0.3: acts.append(["sleep", rnd.choice([0, 0.001, 0.01, 0.05])])
    return acts


def pools_of(lib, allow_audio_devices):
    return {"engines": names(lib, "music_engine"),
            "apis": names(lib, "audio_api") if allow_audio_devices else ["PortAudio"],
            "inputs": names(lib, "input_mode"), "layers": names(lib, "translation_layer"),
            "gfx": names(lib, "graphics_info_impl"), "games": names(lib, "game"),
            "effects": names(lib, "sound_effect"),
            "vst3": sorted(os.path.join(VST3_DIR, f) for f in os.listdir(VST3_DIR))[:6] if os.path.isdir(VST3_DIR) else [],
            "pedal": allow_audio_devices}   # opening a real capture device only with --audio-devices


# ─────────────────────────────── execution ──────────────────────────────────
def execute(dll, acts, verbose=True):
    lib = load(dll)
    dll_dir = os.path.dirname(dll)
    cfg = os.path.join(dll_dir, "config.json").encode()
    paths = {"sine": os.path.join(dll_dir, "lepp_example_sine.dll"), "missing": "C:\\nope\\missing.dll",
             "empty": "", "self": dll}
    log = (lambda s: print(s, flush=True)) if verbose else (lambda s: None)
    lib.lepp_load_configuration(cfg)
    runtimes = [lib.lepp_runtime_create()]
    violations = 0

    def check(cond, msg):
        nonlocal violations
        if not cond:
            violations += 1
            print(f"  !! VIOLATION: {msg}", flush=True)

    def setter(rt, fn, current_fn, name, label):
        before = current_fn(rt) if current_fn else None
        ok = fn(rt, name.encode("utf-8", "replace"))
        err = lib.lepp_last_error(rt)
        check(err is not None, f"{label}: last_error returned NULL")
        if ok:
            check(err == b"", f"{label}({name[:30]!r}) succeeded but last_error={err!r}")
            if current_fn:
                check(current_fn(rt).decode() == name.split(chr(0))[0], f"{label}: current={current_fn(rt)!r} != {name!r}")
        else:
            check(err not in (None, b""), f"{label}({name[:30]!r}) rejected with an EMPTY last_error")
            if current_fn:
                check(current_fn(rt) == before, f"{label}: rejected but slot changed {before!r} -> {current_fn(rt)!r}")

    for n, a in enumerate(acts):
        kind = a[0]
        log(f"#{n} {a!r}"[:200])
        rt = runtimes[a[1] % len(runtimes)] if len(a) > 1 and isinstance(a[1], int) and kind not in ("destroy",) else None
        if kind == "engine":   setter(rt, lib.lepp_set_music_engine, lib.lepp_current_music_engine, a[2], "set_music_engine")
        elif kind == "api":    setter(rt, lib.lepp_set_audio_api, lib.lepp_current_audio_api, a[2], "set_audio_api")
        elif kind == "input":  setter(rt, lib.lepp_set_input, None, a[2], "set_input")
        elif kind == "layer":  setter(rt, lib.lepp_set_translation_layer, None, a[2], "set_translation_layer")
        elif kind == "rate":
            ok = lib.lepp_set_audio_api_sample_rate(rt, a[2])
            if not 8000 <= a[2] <= 384000: check(not ok, f"sample rate {a[2]} accepted")
        elif kind == "raw":
            payload = (C.c_int * 1)(a[3])
            (lib.lepp_note_on if a[2] else lib.lepp_note_off)(rt, C.cast(payload, C.c_void_p))
        elif kind == "copy":
            payload = (C.c_int * 16)(a[2])
            lib.lepp_note_on_copy(rt, C.cast(payload, C.c_void_p) if a[3] else None, a[3])
        elif kind == "rawnull": lib.lepp_note_on(rt, None); lib.lepp_note_off(rt, None)
        elif kind == "gfx":
            lib.lepp_set_graphics_info_impl(rt, a[2].encode("utf-8", "replace"))
            lib.lepp_set_graphics_info_enabled(rt, a[3])
            lib.lepp_set_graphics_max_kb(rt, a[4]); lib.lepp_set_graphics_max_seconds(rt, a[5])
            lib.lepp_apply_graphics_budgets(rt)
            if a[6]: lib.lepp_set_music_engine(rt, lib.lepp_current_music_engine(rt))
        elif kind == "game":
            lib.lepp_set_game(rt, a[2].encode())
            for _ in range(a[3]): lib.lepp_game_tick(rt)
        elif kind == "rec":    (lib.lepp_start_recording if a[2] else lib.lepp_stop_recording)(rt)
        elif kind == "mute":   lib.lepp_set_muted(rt, a[2])
        elif kind == "bus":
            buf = (C.c_float * max(a[2], 1))()
            lib.lepp_bus_push(rt, buf, a[2]); lib.lepp_bus_pull(rt, buf, a[2])
        elif kind == "busnull": lib.lepp_bus_push(rt, None, 64); lib.lepp_bus_pull(rt, None, 64)
        elif kind == "reg":
            lib.lepp_register_plugin(rt, a[2], a[3].encode(), paths[a[4]].encode(), a[5].encode())
            if a[6]: lib.lepp_unregister_plugin(a[2], a[3].encode())
        elif kind == "flush":  lib.lepp_runtime_flush_pending_destroy(rt)
        elif kind == "create":
            if len(runtimes) < 3: runtimes.append(lib.lepp_runtime_create())
        elif kind == "destroy":
            if len(runtimes) > 1: lib.lepp_runtime_destroy(runtimes.pop(a[1] % len(runtimes)))
        elif kind == "queries":
            for f in ("lepp_current_audio_api", "lepp_current_music_engine", "lepp_graphics_info_impl",
                      "lepp_current_game", "lepp_last_error"):
                check(getattr(lib, f)(rt) is not None, f"{f} returned NULL")
            lib.lepp_get_sample_rate(rt); lib.lepp_engine_is_raw_aware(rt); lib.lepp_is_recording(rt)
        elif kind == "nullrt":
            for f in ("lepp_set_music_engine", "lepp_set_audio_api", "lepp_set_input", "lepp_set_translation_layer", "lepp_set_game"):
                getattr(lib, f)(None, b"LEPPEW")
            lib.lepp_note_on(None, None); lib.lepp_start_recording(None); lib.lepp_runtime_destroy(None)
            for f in ("lepp_reapply_graphics", "lepp_engine_channel_count", "lepp_engine_memory_bytes",
                      "lepp_looper_press", "lepp_looper_clear", "lepp_looper_state", "lepp_pedal_is_open", "lepp_pedal_press_count"):
                getattr(lib, f)(None)
            lib.lepp_component_ui(None, 4, 2); lib.lepp_effect_add(None, b"x"); lib.lepp_effect_ui(None, 1, 2)
            lib.lepp_note_named(None, b"C4", 1, 100, 0); lib.lepp_pedal_open(None, 0)
            check(lib.lepp_pedal_instruction(None) is not None, "pedal_instruction(NULL) returned NULL")
            check(lib.lepp_last_error(None) is not None, "last_error(NULL) returned NULL")
        elif kind == "cfg":
            lib.lepp_load_configuration(paths[a[1]].encode()); lib.lepp_load_configuration(cfg)
        elif kind == "named":
            lib.lepp_note_named(rt, a[2].encode("utf-8", "replace"), a[3], a[4], a[5])
            lib.lepp_note_named(rt, None, 1, 100, 0)
        elif kind == "ui":
            v = lib.lepp_component_ui(rt, a[2], a[3])
            check(v in (-1, 0, 1), f"component_ui returned {v}")
            check((v == -1) == (lib.lepp_component_has_ui(rt, a[2]) == 0), "component_ui / has_ui disagree")
        elif kind == "chan":
            check(lib.lepp_engine_channel_count(rt) >= 0, "negative channel count")
            lib.lepp_engine_set_channel_muted(rt, a[2], a[3]); lib.lepp_engine_memory_bytes(rt)
        elif kind == "fxadd":
            fid = lib.lepp_effect_add(rt, a[2].encode("utf-8", "replace"))
            check((fid > 0) == (lib.lepp_last_error(rt) == b""), f"effect_add id={fid} err={lib.lepp_last_error(rt)!r}")
        elif kind == "fxrm":   lib.lepp_effect_remove(rt, a[2])
        elif kind == "fxui":
            v = lib.lepp_effect_ui(rt, a[2], a[3])
            check(v in (-1, 0, 1), f"effect_ui returned {v}")
        elif kind == "vst3":
            n_cls = lib.lepp_vst3_scan(a[2].encode(), a[3])
            check(lib.lepp_vst3_scan_error() is not None, "vst3_scan_error NULL")
            check(lib.lepp_vst3_class_name(-1) == b"" and lib.lepp_vst3_class_name(10 ** 6) == b"", "vst3 class OOB not empty")
            cls = lib.lepp_vst3_class_name(0) if n_cls > 0 else b"nope"
            if a[4]:
                if a[3] == 1: lib.lepp_set_music_engine_vst3(rt, a[2].encode(), cls)
                else:         lib.lepp_effect_add_vst3(rt, a[2].encode(), cls)
            lib.lepp_set_music_engine_vst3(rt, None, None); lib.lepp_effect_add_vst3(rt, None, cls)
        elif kind == "probe":
            n_c = lib.lepp_plugin_probe(paths[a[1]].encode())
            check((n_c < 0) == (lib.lepp_plugin_probe_error() != b""), f"probe n={n_c} err={lib.lepp_plugin_probe_error()!r}")
            lib.lepp_plugin_probe_kind(a[2])
            check(lib.lepp_plugin_probe_name(a[2]) is not None, "probe_name NULL")
            lib.lepp_plugin_probe(None)
            check(lib.lepp_plugin_take_load_error(a[2], b"Plug A") is not None, "take_load_error NULL")
            lib.lepp_plugin_take_load_error(1, None)
        elif kind == "gread":
            blob = GfxBlob()
            if lib.lepp_graphics_read(rt, a[2], C.byref(blob)):
                check(blob.totalBytes == 0 or blob.data, "graphics blob has bytes but NULL data")
                if blob.totalBytes: C.string_at(blob.data, blob.totalBytes)   # the whole blob must be readable
            lib.lepp_graphics_read(rt, 0, None); lib.lepp_graphics_last_seq(rt)
            check(lib.lepp_recording_folder() is not None, "recording_folder NULL")
        elif kind == "reapply": lib.lepp_reapply_graphics(rt)
        elif kind == "loop":
            n = max(a[2], 1)
            mn = (C.c_float * n)(); mx = (C.c_float * n)()
            for op in (lib.lepp_looper_press, lib.lepp_looper_press, lib.lepp_looper_undo, lib.lepp_looper_redo,
                       lib.lepp_looper_stop, lib.lepp_looper_press):
                op(rt)
            st = lib.lepp_looper_state(rt)
            check(0 <= st <= 4, f"looper state out of range: {st}")
            check(lib.lepp_looper_length(rt) >= 0 and lib.lepp_looper_layers(rt) >= 0, "looper length/layers negative")
            check(lib.lepp_looper_peaks(rt, a[1] % 40 - 4, 0, 48000, n, mn, mx) <= n, "peaks wrote more than asked")
            lib.lepp_looper_peaks(rt, 0, 100, 0, n, mn, mx); lib.lepp_looper_peaks(rt, 0, 0, 100, n, None, None)
            lib.lepp_looper_set_gain(rt, (a[2] % 7) - 1.5); lib.lepp_looper_set_latency(rt, a[2] - 50)
            lib.lepp_looper_export(rt, None, 3); lib.lepp_looper_export(rt, b"", a[1] % 9 - 2)
            lib.lepp_start_recording_format(rt, a[1] % 9 - 2); lib.lepp_stop_recording(rt)
            lib.lepp_looper_clear(rt)
        elif kind == "pedal":
            cnt = lib.lepp_pedal_device_count()
            lib.lepp_pedal_device_name(-1); lib.lepp_pedal_device_name(cnt + 5)
            lib.lepp_pedal_open(rt, a[2])
            lib.lepp_pedal_is_open(rt); lib.lepp_pedal_is_calibrated(rt); lib.lepp_pedal_level(rt)
            lib.lepp_pedal_threshold(rt); lib.lepp_pedal_press_count(rt)
            check(lib.lepp_pedal_instruction(rt) is not None, "pedal_instruction NULL")
        elif kind == "sleep":  time.sleep(a[1])
    log("teardown")
    for rt in runtimes:
        lib.lepp_stop_recording(rt)
        lib.lepp_runtime_destroy(rt)
    print(f"DONE violations={violations}", flush=True)
    return 3 if violations else 0


# ─────────────────────────────── parent ─────────────────────────────────────
def run_child(dll, acts, timeout, verbose=True):
    """Executes an action list in a fresh process. Returns (status, stdout, stderr)."""
    import json, tempfile
    fd, path = tempfile.mkstemp(suffix=".json"); os.close(fd)
    json.dump(acts, open(path, "w"))
    cmd = [sys.executable, os.path.abspath(__file__), "--dll", dll, "--run", path] + ([] if verbose else ["--quiet"])
    env = dict(os.environ, PYTHONIOENCODING="utf-8")
    try:
        p = subprocess.run(cmd, capture_output=True, timeout=timeout, cwd=os.path.dirname(dll), env=env)
        code, out, err = p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")
    except subprocess.TimeoutExpired as e:
        code, out, err = "HANG", (e.stdout or b"").decode("utf-8", "replace"), ""
    finally:
        os.remove(path)
    if code == 0: status = "OK"
    elif code == 3: status = "API-VIOLATION"
    elif code == "HANG": status = "HANG"
    elif code == 1 and "access violation" in err: status = "DLL-CRASH"
    elif code == 1 and "Traceback" in err: status = "FUZZER-BUG"
    else: status = f"DLL-CRASH/{code & 0xffffffff:#x}"
    return status, out, err


def minimize(dll, acts, bad, timeout):
    """Delta debugging: smallest action list that still fails with the same status."""
    fails = lambda seq: run_child(dll, seq, timeout, verbose=False)[0] == bad
    n = 2
    while len(acts) >= 2:
        chunk = max(1, len(acts) // n)
        reduced = False
        for start in range(0, len(acts), chunk):
            trial = acts[:start] + acts[start + chunk:]
            if trial and fails(trial):
                acts, n, reduced = trial, max(n - 1, 2), True
                print(f"   shrunk to {len(acts)} actions", flush=True)
                break
        if not reduced:
            if chunk == 1: break
            n = min(len(acts), n * 2)
    return acts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dll", default=os.path.join(os.path.dirname(__file__), "..", "build_new", "Release", "lepp.dll"))
    ap.add_argument("--seeds", type=int, default=12)
    ap.add_argument("--first-seed", type=int, default=1)
    ap.add_argument("--ops", type=int, default=300)
    ap.add_argument("--timeout", type=float, default=240)
    ap.add_argument("--audio-devices", action="store_true", help="also swap WASAPI/ASIO (not just PortAudio)")
    ap.add_argument("--minimize", action="store_true", help="shrink every failing seed to a minimal reproduction")
    ap.add_argument("--run", help=argparse.SUPPRESS)
    ap.add_argument("--quiet", action="store_true", help=argparse.SUPPRESS)
    a = ap.parse_args()
    dll = os.path.abspath(a.dll)
    if a.run:
        import json
        sys.exit(execute(dll, json.load(open(a.run)), verbose=not a.quiet))

    pools = pools_of(load(dll), a.audio_devices)   # also fails fast if an export is missing
    results = []
    for seed in range(a.first_seed, a.first_seed + a.seeds):
        acts = generate(seed, a.ops, pools)
        t0 = time.time()
        status, out, err = run_child(dll, acts, a.timeout)
        print(f"seed {seed:3d}: {status:18s} {time.time() - t0:6.1f}s", flush=True)
        if status != "OK":
            lines = [l for l in out.splitlines() if l.startswith("#") or "VIOLATION" in l]
            for l in lines[-4:]: print("      " + l[:160])
            if status == "FUZZER-BUG": print("      " + err.strip().splitlines()[-1][:160])
            if a.minimize and status not in ("FUZZER-BUG",):
                small = minimize(dll, acts, status, a.timeout)
                print(f"   MINIMAL REPRO ({len(small)} actions):")
                for x in small: print(f"      {x!r}"[:160])
        results.append(status)
    bad = [r for r in results if r != "OK"]
    print(f"\n{len(results) - len(bad)}/{len(results)} seeds clean" + ("" if not bad else f"  -- {len(bad)} FAILED"))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
