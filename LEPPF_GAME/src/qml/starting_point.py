import json
import subprocess
import sys
import os
import functools

# ---------------------------
# NEW: APPLY GPU PREFERENCE BEFORE QT BOOTS
# ---------------------------
def apply_gpu_preference():
    try:
        with open("gpu_config.json", "r") as f:
            config = json.load(f)
            if "gpu_index" not in config:
                return

            idx = config["gpu_index"]
            idx_str = str(idx)

            # 1. Identify the GPU using WMI (Windows)
            gpu_name = "Unknown"
            is_windows = sys.platform == "win32"

            if is_windows:
                try:
                    wmi_out = subprocess.check_output(
                        ['wmic', 'path', 'win32_VideoController', 'get', 'name'],
                        creationflags=subprocess.CREATE_NO_WINDOW
                    ).decode('utf-8').strip().split('\n')[1:]
                    gpus = [line.strip() for line in wmi_out if line.strip()]
                    gpu_name = gpus[idx].lower() if idx < len(gpus) else "unknown"
                except:
                    pass
            else:
                # Basic Linux GPU detection placeholder
                gpu_name = "linux_device"

            print(f"👉 System detected: {gpu_name.upper()} at Index {idx}")

            # 2. Logic: Default (Intel/AMD Integrated) vs Dedicated (NVIDIA/AMD Discrete)
            is_integrated = any(x in gpu_name for x in ["intel", "uhd", "iris", "radeon graphics"])

            if is_integrated:
                print("👉 Using Integrated GPU: Forcing OpenGL for maximum shader compatibility.")
                os.environ["QSG_RHI_BACKEND"] = "opengl"
            else:
                print("👉 Using Dedicated GPU: Forcing High-Performance Backend.")

                if is_windows:
                    # On Windows, we use Direct3D (The "Valorant" engine)
                    # We remove the OpenGL force so Qt can use its native D3D engine
                    if "QSG_RHI_BACKEND" in os.environ:
                        del os.environ["QSG_RHI_BACKEND"]

                    # Direct3D Indexing (Note: Often NVIDIA is 0 in DXGI even if 1 in WMI)
                    os.environ["QT_D3D_ADAPTER_INDEX"] = idx_str
                    os.environ["QT_D3D12_ADAPTER_INDEX"] = idx_str
                else:
                    # On Linux, we use Vulkan + NVIDIA Prime Offload
                    os.environ["QSG_RHI_BACKEND"] = "vulkan"
                    os.environ["QT_VK_PHYSICAL_DEVICE_INDEX"] = idx_str
                    if "nvidia" in gpu_name:
                        os.environ["__NV_PRIME_RENDER_OFFLOAD"] = "1"
                        os.environ["__GLX_VENDOR_LIBRARY_NAME"] = "nvidia"

            # 3. Chromium acceleration (WebEngine)
            os.environ[
                "QTWEBENGINE_CHROMIUM_FLAGS"] = "--ignore-gpu-blocklist --enable-gpu-rasterization --enable-webgl"

    except FileNotFoundError:
        print("👉 No config found. Defaulting to OpenGL.")
        os.environ["QSG_RHI_BACKEND"] = "opengl"

apply_gpu_preference()
# ---------------------------
# ENV: MAXIMUM QT DEBUG
# ---------------------------
os.environ["QT_DEBUG_PLUGINS"] = "1"
os.environ["QML_IMPORT_TRACE"] = "1"
os.environ["QT_LOGGING_RULES"] = (
    "qt.qml.imports=true;"
    "qt.qml.plugin=true;"
    "qt.qml.engine=true;"
    "qt.core.plugin.loader=true"
)

# Qt bin (only needed if Qt not already in PATH)
qt_bin = r"C:\Qt\6.10.1\mingw_64\bin"
os.environ["PATH"] = qt_bin + ";" + os.environ.get("PATH", "")

# ---------------------------
# Qt imports
# ---------------------------
# NOTE: QApplication (not QGuiApplication) — needed because backend opens QFileDialog
# from python_backend.loadMidi(). QApplication is a subclass of QGuiApplication so all
# QML / QtQuick functionality still works.
from PySide6.QtWidgets import QApplication
from PySide6.QtQml import QQmlApplicationEngine
from PySide6.QtCore import qInstallMessageHandler, QUrl, QObject, Property

from python_backend import PianoBackend
from qml_logger import qml_logger
from PySide6.QtQml import qmlRegisterType

# ---------------------------
# MAIN
# ---------------------------
if __name__ == "__main__":

    os.environ["QT_QUICK_CONTROLS_STYLE"] = "Fusion"
    os.environ["QML_XHR_ALLOW_FILE_READ"] = "1"

    # ── PERFORMANCE FLAGS (must be set BEFORE QApplication is created) ──
    # 1. Force the modern D3D11 RHI backend on Windows — fastest, lowest CPU,
    #    well-supported by NVIDIA/AMD/Intel. Avoids OpenGL/ANGLE fallback paths.
    os.environ.setdefault("QSG_RHI_BACKEND", "d3d11")
    # 2. Threaded scene-graph renderer — Qt's default but make it explicit so
    #    nothing downstream can flip it to the slow "basic" loop.
    os.environ.setdefault("QSG_RENDER_LOOP", "threaded")
    # 3. Honour the monitor's vblank (smoothest visuals; required for stable
    #    frame pacing during screen capture).
    os.environ.setdefault("QSG_NO_VSYNC", "0")
    # 4. Drop a few CPU‑saver flags: skip costly distance-field tweaks for text,
    #    skip the diagnostic frame timing (we can re-enable for profiling).
    os.environ.setdefault("QT_LOGGING_RULES", "qt.scenegraph.time*=false")

    # Uncomment ONE of these temporarily when you want to investigate perf:
    # os.environ["QSG_RENDER_TIMING"]      = "1"   # print frame times
    # os.environ["QSG_VISUALIZE"]          = "overdraw"   # heatmap of overdraw
    # os.environ["QSG_VISUALIZE"]          = "batches"    # batch boundaries

    app = QApplication(sys.argv)
    # 1. Load your JSON
    with open("TRANSFORMATIONS/shaders.json", "r") as f:
        shader_data = json.load(f)




    engine = QQmlApplicationEngine()

    # ---------------------------
    # 🔥 CORRECT IMPORT PATH 🔥
    # ---------------------------
    soundengine_use_this = os.path.join(
        os.path.dirname(__file__),
        "SoundEngine",
        "build_msvc",
        # "Desktop_Qt_6_10_1_MinGW_64_bit-Release",
        "Release",
    )

    print("👉 Adding QML import path:", soundengine_use_this)

    engine.addImportPath((soundengine_use_this))

    print("QML import paths:")
    for p in engine.importPathList():
        print("  ", p)

    print("\nSoundEngine folder contents:")
    print(os.listdir(os.path.join(soundengine_use_this)))

    # ---------------------------
    # Python backend (irrelevant to plugin loading)
    # ---------------------------
    piano_backend = PianoBackend(engine)
    engine.rootContext().setContextProperty("backend", piano_backend)

    # ---------------------------
    # QML logger (VERY important)
    # ---------------------------
    qInstallMessageHandler(functools.partial(qml_logger, forward_func=None))

    # ---------------------------
    # Load QML
    # ---------------------------
    qml_path = os.path.join(os.path.dirname(__file__), "Main.qml") #"MidiEditor.qml")
    print("👉 Loading QML:", qml_path)

    engine.load(QUrl.fromLocalFile(qml_path))

    if not engine.rootObjects():
        print("❌ QML failed to load")
        sys.exit(-1)

    print("✅ QML loaded successfully")
    sys.exit(app.exec())


