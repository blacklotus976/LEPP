"""
vst3_e2e.py -- real VST3 plugins through lepp.dll's C API, the way LEPP Control
uses them: load an instrument as the engine, play it (recorded to WAV and
measured), open its editor (a real window, pumped like a GUI host does), close
it with the window's own X, switch back to a built-in engine, then the same for
a VST3 effect.

    python tests/vst3_e2e.py --dll build_new/Release/lepp.dll \
        --instrument "C:/.../Surge XT.vst3" --effect "C:/.../GK Amplification 3 LE.vst3"
"""
import argparse, ctypes as C, ctypes.wintypes as W, glob, os, struct, sys, time, wave

u32 = C.windll.user32
u32.FindWindowA.restype = W.HWND
u32.IsHungAppWindow.argtypes = [W.HWND]
u32.PostMessageA.argtypes = [W.HWND, W.UINT, W.WPARAM, W.LPARAM]
u32.IsWindow.argtypes = [W.HWND]
WM_CLOSE = 0x0010
fails = 0


def check(cond, msg):
    global fails
    print(("  ok   " if cond else "  FAIL ") + msg, flush=True)
    if not cond: fails += 1


def pump(seconds):
    """What a GUI host's main loop does (LEPP Control: glfwPollEvents)."""
    msg = W.MSG()
    end = time.time() + seconds
    while time.time() < end:
        while u32.PeekMessageA(C.byref(msg), None, 0, 0, 1):
            u32.TranslateMessage(C.byref(msg)); u32.DispatchMessageA(C.byref(msg))
        time.sleep(0.01)


def editor_hwnd():
    return u32.FindWindowA(b"LEPP_VST3EditorWindow", None)


def wav_peak(path):
    """Peak of a PCM16 or float32 WAV (the recorder writes float32, which `wave` can't read)."""
    b = open(path, "rb").read()
    pos, fmt, bits, data = 12, 1, 16, b""
    while pos + 8 <= len(b):
        cid, size = b[pos:pos + 4], struct.unpack("<I", b[pos + 4:pos + 8])[0]
        body = b[pos + 8:pos + 8 + size]
        if cid == b"fmt ": fmt, bits = struct.unpack("<H", body[:2])[0], struct.unpack("<H", body[14:16])[0]
        elif cid == b"data": data = body
        pos += 8 + size + (size & 1)
    if fmt == 0xFFFE and bits == 32: fmt = 3   # extensible float
    if bits == 32 and fmt == 3:
        vals = struct.unpack(f"<{len(data)//4}f", data[:len(data)//4*4]); return max((abs(v) for v in vals), default=0.0)
    if bits == 16:
        vals = struct.unpack(f"<{len(data)//2}h", data[:len(data)//2*2]); return max((abs(v) for v in vals), default=0) / 32768.0
    return -1.0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dll", default="build_new/Release/lepp.dll")
    ap.add_argument("--instrument", required=True)
    ap.add_argument("--effect", required=True)
    a = ap.parse_args()
    dll = os.path.abspath(a.dll)
    os.add_dll_directory(os.path.dirname(dll)); os.chdir(os.path.dirname(dll))
    L = C.CDLL(dll)
    V, S, I = C.c_void_p, C.c_char_p, C.c_int
    for n, r, args in [("lepp_runtime_create", V, []), ("lepp_runtime_destroy", None, [V]),
                       ("lepp_runtime_flush_pending_destroy", None, [V]), ("lepp_last_error", S, [V]),
                       ("lepp_load_configuration", I, [S]), ("lepp_set_audio_api", I, [V, S]),
                       ("lepp_set_music_engine", I, [V, S]), ("lepp_set_music_engine_vst3", I, [V, S, S]),
                       ("lepp_current_music_engine", S, [V]), ("lepp_vst3_scan", I, [S, I]),
                       ("lepp_vst3_class_name", S, [I]), ("lepp_note_named", None, [V, S, I, I, I]),
                       ("lepp_component_ui", I, [V, I, I]), ("lepp_effect_add_vst3", I, [V, S, S]),
                       ("lepp_effect_ui", I, [V, I, I]), ("lepp_effect_remove", I, [V, I]),
                       ("lepp_start_recording", I, [V]), ("lepp_stop_recording", None, [V]),
                       ("lepp_recording_folder", S, [])]:
        f = getattr(L, n); f.restype, f.argtypes = r, args
    L.lepp_load_configuration(b"config.json")
    rt = L.lepp_runtime_create()
    check(L.lepp_set_audio_api(rt, b"PortAudio") == 1, "PortAudio running")

    def play_and_measure(label, note=b"note_C4"):
        folder = L.lepp_recording_folder().decode()
        before = set(glob.glob(os.path.join(folder, "**", "*.wav"), recursive=True))
        L.lepp_start_recording(rt)
        L.lepp_note_named(rt, note, 1, 110, 0); pump(0.8)
        L.lepp_note_named(rt, note, 0, 0, 0); pump(0.3)
        L.lepp_stop_recording(rt); pump(0.3)
        new = sorted(set(glob.glob(os.path.join(folder, "**", "*.wav"), recursive=True)) - before, key=os.path.getmtime)
        peak = wav_peak(new[-1]) if new else -1
        check(peak > 0.01, f"{label}: audible (recorded peak {peak:.3f})")

    # ── instrument ──
    inst = a.instrument.encode()
    n = L.lepp_vst3_scan(inst, 1)
    check(n > 0, f"instrument scan: {n} class(es)")
    cls = L.lepp_vst3_class_name(0)
    ok = L.lepp_set_music_engine_vst3(rt, inst, cls)
    check(ok == 1, f"VST3 engine '{cls.decode()}' loaded ({L.lepp_last_error(rt).decode()})")
    play_and_measure("VST3 instrument")
    v = L.lepp_component_ui(rt, 4, 1); pump(1.5)
    h = editor_hwnd()
    check(v == 1 and bool(h), "instrument editor opened (its own window, not the default screen)")
    if h:
        check(not u32.IsHungAppWindow(h), "instrument editor responsive")
        u32.PostMessageA(h, WM_CLOSE, 0, 0); pump(0.8)   # the user's X
        check(not u32.IsWindow(h), "instrument editor closed by its X")
        check(L.lepp_component_ui(rt, 4, 3) == 0, "host sees it closed")
        check(L.lepp_component_ui(rt, 4, 1) == 1, "re-opens"); pump(0.8)
    check(L.lepp_set_music_engine(rt, b"LEPPEW") == 1, "switched back to LEPPEW (editor still open)")
    L.lepp_runtime_flush_pending_destroy(rt); pump(0.5)
    check(not editor_hwnd(), "editor window gone with the engine")
    play_and_measure("LEPPEW after VST3")

    # ── effect ──
    fx = a.effect.encode()
    n = L.lepp_vst3_scan(fx, 2)
    check(n > 0, f"effect scan: {n} class(es)")
    fcls = L.lepp_vst3_class_name(0)
    fid = L.lepp_effect_add_vst3(rt, fx, fcls)
    check(fid > 0, f"VST3 effect '{fcls.decode()}' added ({L.lepp_last_error(rt).decode()})")
    play_and_measure("LEPPEW through the VST3 effect")
    v = L.lepp_effect_ui(rt, fid, 1); pump(2.0)
    h = editor_hwnd()
    check(v == 1 and bool(h), "effect editor opened")
    if h:
        check(not u32.IsHungAppWindow(h), "effect editor responsive (not 'Not Responding')")
        u32.PostMessageA(h, WM_CLOSE, 0, 0); pump(0.8)
        check(not u32.IsWindow(h), "effect editor closed by its X (no freeze)")
        check(L.lepp_effect_ui(rt, fid, 3) == 0, "host sees it closed")
    L.lepp_effect_ui(rt, fid, 1); pump(0.8)
    check(L.lepp_effect_remove(rt, fid) == 1, "effect removed with its editor open"); pump(0.5)
    check(not editor_hwnd(), "effect editor window gone")
    play_and_measure("LEPPEW after removing the effect")

    # ── instrument again + teardown with everything open ──
    check(L.lepp_set_music_engine_vst3(rt, inst, cls) == 1, "VST3 engine re-loaded (module cached)")
    L.lepp_component_ui(rt, 4, 1); pump(0.8)
    L.lepp_runtime_destroy(rt); pump(0.5)
    check(not editor_hwnd(), "teardown with the editor open: clean")
    print(f"\n{'ALL PASS' if not fails else f'{fails} FAILED'}", flush=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
