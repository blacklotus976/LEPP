import json
import platform
import subprocess
import tempfile
import threading # <--- Ensure this is imported
import time

import psutil
from PySide6.QtCore import QObject, Slot, Signal, Property, QTimer, QUrl
import numpy as np
import sounddevice as sd
import queue
import threading
import os

from PySide6.QtQml import QQmlComponent, QQmlEngine
from PySide6.QtQuick import QQuickItem
from PySide6.QtWidgets import QFileDialog

import SETTINGS
import configuration
from Note import Note
from MidiFileParser import MidiToFallingNotes

class PianoBackend(QObject):
    configUpdatedSignal = Signal()  # notify QML when config changes
    fallingNotesUpdatedSignal = Signal()  # notify QML when falling notes are loaded
    systemStatsUpdated = Signal(str)
    noteEvent       = Signal(str, bool)
    midiLoadedChanged = Signal()
    playingChanged  = Signal()
    mutedChanged    = Signal()
    def __init__(self, engine): # Add engine here
        super().__init__()

        self._notes = []
        self._timers = []
        self._midi_loaded = False
        # ---- MIDI playback state (transport + mute) ----
        self._playing       = False     # bound to QML Play/Pause button text
        self._muted         = False     # if True, audio is suppressed (visuals still play)
        self._play_started_at = 0.0     # monotonic time when current segment started
        self._play_position   = 0.0     # accumulated seconds played at last pause


        self.engine = engine  # Store it!
        self._qmlFallingNotes = []  # QML sees this
        self._backendFallingNotes = []
        self.note_event_queue = queue.Queue()
        self.audio_lock = threading.Lock()
        self.active_notes = {}
        self.MAX_POLYPHONY = 64

        # Load configuration once
        self.load_config()

        # Audio stream
        self.stream = sd.OutputStream(
            samplerate=44100,
            channels=1,
            blocksize=2048,
            callback=self._audio_callback,
            dtype="float32",
        )
        self.stream.start()

        self.auto_play_timer = None
        self.auto_play_index = 0

    @Slot()
    def loadMidi(self):
        path, _ = QFileDialog.getOpenFileName(
            None, "Load MIDI", "",
            "MIDI / MusicXML (*.mid *.xml *.mxl *.musicxml)"
        )
        if not path:
            return
        # MidiToFallingNotes requires key + colour config (same call as loadMidiFile)
        parser = MidiToFallingNotes(
            white_keys=self.config['WHITE_KEYS'],
            black_keys=[k for k in self.config['BLACK_KEYS'] if k != ""],
            white_colour=self.config['LARGE_KEYS_COLOUR'],
            black_colour=self.config['SMALL_KEYS_COLOUR'],
            missed_colour=self.config['MISSED_FALLING_NOTES_COLOUR'],
            hit_colour=self.config['HIT_FALLING_NOTES_COLOUR'],
        )
        self._notes = parser.parse(path)
        self._midi_loaded = True
        self.midiLoadedChanged.emit()
        print(f"Loaded {len(self._notes)} notes from {path}")

    # ─── MIDI transport ──────────────────────────────────────────────
    def _fire_note(self, name, on):
        """One source of truth for firing a note: visual signal always, audio only if not muted."""
        self.noteEvent.emit(name, on)
        if not self._muted:
            try:
                if on: self.note_on(name)
                else:  self.note_off(name)
            except Exception as e:
                print(f"audio note_{'on' if on else 'off'}({name}) failed: {e}")

    def _schedule_from(self, position_sec):
        """Schedule every note whose event time is >= position_sec, offset so it
        fires at the correct wall-clock moment for the current segment."""
        # clear any leftover timers
        for t in self._timers: t.stop()
        self._timers.clear()
        for note in self._notes:
            name = getattr(note, "note_name", None) or getattr(note, "note", None)
            if name is None: continue
            t_on  = note.start_time
            t_off = note.start_time + note.duration
            for tev, on in ((t_on, True), (t_off, False)):
                if tev < position_sec: continue
                delay_ms = int((tev - position_sec) * 1000)
                tm = QTimer(); tm.setSingleShot(True)
                tm.timeout.connect(lambda nm=name, o=on: self._fire_note(nm, o))
                tm.start(delay_ms)
                self._timers.append(tm)

    @Slot()
    def startPlayback(self):
        """Start (or restart from beginning) MIDI playback."""
        self._stop_timers()
        self._play_position   = 0.0
        self._play_started_at = time.monotonic()
        self._schedule_from(0.0)
        if not self._playing:
            self._playing = True
            self.playingChanged.emit()

    @Slot()
    def pausePlayback(self):
        """Pause: silence everything, remember position. Resumable via resumePlayback()."""
        if not self._playing: return
        # how far through the song are we?
        self._play_position += time.monotonic() - self._play_started_at
        self._stop_timers()
        self._silence_active_notes()
        self._playing = False
        self.playingChanged.emit()

    @Slot()
    def resumePlayback(self):
        """Resume from the paused position."""
        if self._playing or not self._notes: return
        self._play_started_at = time.monotonic()
        self._schedule_from(self._play_position)
        self._playing = True
        self.playingChanged.emit()

    @Slot()
    def togglePlayback(self):
        """For a single Play/Pause button: pause if playing, else resume (or start)."""
        if self._playing:
            self.pausePlayback()
        elif self._play_position > 0.0:
            self.resumePlayback()
        else:
            self.startPlayback()

    @Slot()
    def stopPlayback(self):
        """Hard stop: kill timers, silence audio, reset position to start."""
        self._stop_timers()
        self._silence_active_notes()
        self._play_position = 0.0
        if self._playing:
            self._playing = False
            self.playingChanged.emit()

    def _stop_timers(self):
        for t in self._timers: t.stop()
        self._timers.clear()

    def _silence_active_notes(self):
        """Kill any audio notes still ringing so pausing doesn't leave a held chord."""
        try:
            for nm in list(self.active_notes.keys()):
                try: self.note_off(nm)
                except Exception: pass
                self.noteEvent.emit(nm, False)
        except Exception:
            pass

    @Slot(bool)
    def setMuted(self, m):
        """Mute / unmute MIDI playback audio. Visuals continue regardless."""
        m = bool(m)
        if m == self._muted: return
        self._muted = m
        if m:
            self._silence_active_notes()
        self.mutedChanged.emit()

    @Slot()
    def toggleMute(self):
        self.setMuted(not self._muted)

    @Property(bool, notify=midiLoadedChanged)
    def midiLoaded(self):
        return self._midi_loaded

    @Property(bool, notify=playingChanged)
    def playing(self):
        return self._playing

    @Property(bool, notify=mutedChanged)
    def muted(self):
        return self._muted

    def _get_cpu_name(self):
        try:
            return subprocess.check_output(['wmic', 'cpu', 'get', 'Name'],
                                           creationflags=subprocess.CREATE_NO_WINDOW).decode().split('\n')[1].strip()
        except:
            return platform.processor()

    @Slot(int)  # This "opens the door" so QML can talk to this specific function
    def setDefaultGpu(self, index):
        with open("gpu_config.json", "w") as f:
            json.dump({"gpu_index": index}, f)
        print(f"👉 Saved GPU preference: Index {index}")

    def _get_cached_gpu_names(self):
        # We only run this HEAVY command ONCE on boot.
        gpus = []
        try:
            wmi_out = subprocess.check_output(
                ['wmic', 'path', 'win32_VideoController', 'get', 'name'],
                creationflags=subprocess.CREATE_NO_WINDOW
            ).decode('utf-8').strip().split('\n')[1:]
            for line in wmi_out:
                if line.strip(): gpus.append(line.strip())
        except Exception:
            pass
        return gpus

    def _get_intel_gpu_load(self):
        try:
            # WMI uses 'UtilizationPercentage' regardless of system language (English or Greek)
            cmd = 'wmic path Win32_PerfFormattedData_GPUPerformanceCounters_GPUEngine get UtilizationPercentage'
            output = subprocess.check_output(cmd, creationflags=subprocess.CREATE_NO_WINDOW,
                                             timeout=1.0).decode().strip().split('\n')[1:]
            print(output)
            load_sum = 0
            for val in output:
                v = val.strip()
                if v.isdigit():
                    load_sum += int(v)

            # This calculates the sum across engines; we cap it at 100%
            return f"{min(load_sum, 100)}.0%"
        except:
            return "0.0%"

    def _fetch_stats_worker(self):
        # 1. Initialize static names if they don't exist yet (Zero lag)
        if not hasattr(self, "static_cpu_name"):
            self.static_cpu_name = self._get_cpu_name()
            self.static_gpus = self._get_cached_gpu_names()

        stats = {
            "cpu": {
                "name": self.static_cpu_name,
                "load": f"{psutil.cpu_percent(interval=0.1):.1f}%",
                "temp": "N/A"
            },
            "ram": {},
            "gpus": []
        }

        # 2. RAM
        mem = psutil.virtual_memory()
        stats["ram"]["load"] = f"{mem.used / (1024 ** 3):.1f} GB / {mem.total / (1024 ** 3):.1f} GB"
        stats["ram"]["percent"] = f"{mem.percent}%"

        # 3. NVIDIA Stats
        nvidia_stats = {}
        try:
            # We add 'pstate' and 'utilization.memory' to see if the card is even "awake"
            nv_out = subprocess.check_output(
                ['nvidia-smi', '--query-gpu=name,utilization.gpu,temperature.gpu,memory.used,memory.total',
                 '--format=csv,noheader,nounits'],
                creationflags=subprocess.CREATE_NO_WINDOW, timeout=1.5
            ).decode('utf-8').strip().split('\n')
            print(f'[GPU STATS] Raw NVIDIA Output:\n{nv_out}')
            for line in nv_out:
                parts = [p.strip() for p in line.split(',')]
                if len(parts) >= 5:
                    # If load is 0, we check if it's just rounding down from a very small number
                    load_val = parts[1] if parts[1] != "0" else "0.1"
                    nvidia_stats[parts[0]] = {
                        "load": f"{load_val}%",
                        "temp": f"{parts[2]}°C",
                        "vram": f"{float(parts[3]) / 1024:.2f} / {float(parts[4]) / 1024:.2f} GB"
                    }
        except Exception:
            pass

        # 4. Merge Data for QML
        gpu_idx = 0
        for gpu_name in self.static_gpus:
            matched_nv = None
            for nv_key in nvidia_stats.keys():
                if nv_key in gpu_name or gpu_name in nv_key:
                    matched_nv = nvidia_stats[nv_key]
                    break

            if matched_nv:
                stats["gpus"].append({
                    "index": gpu_idx, "name": gpu_name,
                    "load": matched_nv["load"], "temp": matched_nv["temp"], "vram": matched_nv["vram"]
                })
            else:
                # If it's Intel/AMD, use our new PowerShell load scraper!
                stats["gpus"].append({
                    "index": gpu_idx, "name": gpu_name,
                    "load": self._get_intel_gpu_load(), "temp": "N/A", "vram": "Shared"
                })
            gpu_idx += 1

        self.systemStatsUpdated.emit(json.dumps(stats))

        # Unlock the thread so the next one can run
        self._is_fetching_stats = False

    @Slot()
    def requestSystemStats(self):
        # THE FIX: Do not spawn a new thread if the old one is still working!
        if getattr(self, "_is_fetching_stats", False):
            return

        self._is_fetching_stats = True
        threading.Thread(target=self._fetch_stats_worker, daemon=True).start()

    # @Slot(str, dict, result=QQuickItem)
    # def createShader(self, qsb_filename, params):
    #     if not self.engine:
    #         return None
    #
    #     # 1. Start building the QML string
    #     qml_lines = [
    #         "import QtQuick 6.5",
    #         "ShaderEffect {",
    #         "    id: dynamicShader"
    #     ]
    #
    #     # 2. DYNAMICALLY WRITE THE PROPERTIES
    #     # This is what you were missing. We write the 'letters' into the code.
    #     for key, value in params.items():
    #         # Check if it's a number to decide property type
    #         prop_type = "real" if isinstance(value, (int, float)) else "variant"
    #         qml_lines.append(f"    property {prop_type} {key}: {value}")
    #
    #     # 3. Add the standard requirements
    #     qml_lines.append("    property variant source: null")
    #     qml_lines.append("}")
    #
    #     qml_string = "\n".join(qml_lines)
    #
    #     # 4. Compile the custom-written QML
    #     from PySide6.QtQml import QQmlComponent
    #     component = QQmlComponent(self.engine)
    #     component.setData(qml_string.encode("utf-8"), QUrl(""))
    #
    #     shader_item = component.create()
    #
    #     if shader_item:
    #         # 5. Attach the .qsb file
    #         base_path = os.path.dirname(os.path.abspath(__file__))
    #         qsb_path = os.path.join(base_path, "TRANSFORMATIONS", qsb_filename)
    #
    #         shader_item.setProperty("fragmentShader", QUrl.fromLocalFile(qsb_path))
    #
    #         print(f"🚀 Python JIT: Compiled shader with properties: {list(params.keys())}")
    #         return shader_item
    #
    #     print("❌ Python: Compilation failed")
    #     return None

    @Slot(str, dict, result="QVariant")
    def createShader(self, qsb_filename, params):
        print(f"\n[PYTHON] 🔍 JIT START: {qsb_filename}")
        if not self.engine:
            print("[PYTHON] ❌ ERROR: No QML Engine found")
            return None

        base_path = os.path.dirname(os.path.abspath(__file__))
        qsb_path = os.path.join(base_path, "TRANSFORMATIONS", qsb_filename).replace("\\", "/")
        print(f"[PYTHON] 📂 Path: {qsb_path}")

        if not os.path.exists(qsb_path):
            print(f"[PYTHON] ❌ ERROR: .qsb file missing at {qsb_path}")
            return None

        # Generating the dynamic QML string
        qml_string = f"""
    import QtQuick 6.5
    ShaderEffect {{
        property variant source: null
        fragmentShader: "{QUrl.fromLocalFile(qsb_path).toString()}"
    """
        for key, value in params.items():
            val = value if isinstance(value, (int, float)) else f"'{value}'"
            qml_string += f"    property variant {key}: {val}\n"
        qml_string += "}"

        print(f"[PYTHON] 📝 Internal QML Created. Bytes: {len(qml_string)}")

        component = QQmlComponent(self.engine)
        component.setData(qml_string.encode("utf-8"), QUrl(""))

        if component.status() == QQmlComponent.Ready:
            # Crucial: Prevent Python from garbage collecting this blueprint
            component.setParent(self.engine)
            print(f"✅ [PYTHON] Component Ready. Memory Address: {hex(id(component))}")
            QQmlEngine.setObjectOwnership(component, QQmlEngine.CppOwnership)

            print(f"✅ [PYTHON] Handed to C++: {hex(id(component))}")
            return component
        else:
            print(f"❌ [PYTHON] QML ERROR: {component.errorString()}")
            return None

    @Slot(str, dict, result=str)
    def getShaderCode(self, qsb_filename, params):
        base_path = os.path.dirname(os.path.abspath(__file__))
        qsb_path = os.path.join(base_path, "TRANSFORMATIONS", qsb_filename).replace("\\", "/")
        qsb_url = QUrl.fromLocalFile(qsb_path).toString()

        lines = []
        animations = []
        lines.append("import QtQuick 6.5")
        lines.append("ShaderEffect {")
        lines.append("    property Item source: null")
        lines.append(f'    fragmentShader: "{qsb_url}"')

        for key, value in params.items():
            if isinstance(value, dict):
                # 1. We still need the base property so the shader has a variable to bind to
                # We assume 'from' is a safe starting value
                start_val = value.get("from", 0)
                lines.append(f"    property real {key}: {start_val}")

                # 2. Build the NumberAnimation string
                anim_lines = []
                anim_lines.append(f"    NumberAnimation on {key} {{")
                for attr, attr_val in value.items():
                    # Skip the key we use for internal logic if any
                    if attr == "target_property": continue

                    # Format value based on type (bools to lowercase, strings kept as is for QML constants)
                    if isinstance(attr_val, bool):
                        formatted_val = "true" if attr_val else "false"
                    else:
                        formatted_val = str(attr_val)

                    anim_lines.append(f"        {attr}: {formatted_val}")
                anim_lines.append("    }")
                animations.append("\n".join(anim_lines))
            else:
                if isinstance(value, bool):
                    val = "true" if value else "false"
                elif isinstance(value, (int, float)):
                    val = str(float(value))
                else:
                    val = f'"{value}"'
                lines.append(f"    property real {key}: {val}")

        if animations:
            lines.extend(animations)

        lines.append("}")  # exactly one closing brace

        qml_code = "\n".join(lines)
        print(f"[PYTHON] Generated QML:\n{qml_code}")
        return qml_code

    @Slot(str, result=str)
    def writeTempShader(self, qml_code):
        try:
            # Write to a named temp file Qt can load as a real URL
            tmp = tempfile.NamedTemporaryFile(
                mode='w',
                suffix='.qml',
                delete=False,
                dir=os.path.dirname(os.path.abspath(__file__))
            )
            tmp.write(qml_code)
            tmp.close()

            url = QUrl.fromLocalFile(tmp.name).toString()
            print(f"[PYTHON] Temp shader written: {url}")
            return url
        except Exception as e:
            print(f"[PYTHON] ❌ Failed to write temp shader: {e}")
            return ""

    @Slot(str)
    def deleteTempShader(self, url_str):
        try:
            path = QUrl(url_str).toLocalFile()
            if os.path.exists(path):
                os.remove(path)
                print(f"[PYTHON] 🗑️ Deleted temp shader: {path}")
        except Exception as e:
            print(f"[PYTHON] ❌ Failed to delete temp shader: {e}")

    def get_falling_notes_qml(self):
        """Return falling notes as plain dicts for QML."""
        return [
            {
                "note": n.note,
                "key_index": n.key_index,
                "start_time": n.start_time,
                "duration": n.duration,
                "is_black": n.is_black,
                "colour": n.colour,
                "active": True
            }
            for n in self._fallingNotes
        ]

    @Slot()
    def startComputerPlay(self):
        """Automatically play loaded MIDI notes"""
        if not self._backendFallingNotes:
            print("No MIDI loaded")
            return

        if hasattr(self, "_timers"):
            for t in self._timers:
                t.stop()
        self._timers = []

        for note_obj in self._backendFallingNotes:
            # Note ON timer
            t_on = QTimer(self)
            t_on.setSingleShot(True)
            t_on.timeout.connect(lambda n=note_obj.note: self.note_on(n))
            t_on.start(int(note_obj.start_time * 1000))
            self._timers.append(t_on)

            # Note OFF timer
            t_off = QTimer(self)
            t_off.setSingleShot(True)
            t_off.timeout.connect(lambda n=note_obj.note: self.note_off(n))
            t_off.start(int((note_obj.start_time + note_obj.duration) * 1000))
            self._timers.append(t_off)

        print("Computer play started")

    def _playNextNote(self):
        if self.auto_play_index >= len(self.falling_notes):
            self.auto_play_timer.stop()
            return

        note_obj = self.falling_notes[self.auto_play_index]

        # Trigger note_on
        self.note_on(note_obj.note)

        # Schedule note_off after its duration
        duration_ms = int(note_obj.duration * 1000)
        QTimer.singleShot(duration_ms, lambda n=note_obj.note: self.note_off(n))

        self.auto_play_index += 1

    @Slot(str)
    def loadMidiFile(self, midi_path):
        """Load MIDI and create falling notes for backend and QML"""
        # Convert QML file URL to normal path
        if midi_path.startswith("file:///"):
            midi_path = midi_path[8:].replace("/", "\\")  # Windows

        parser = MidiToFallingNotes(
            white_keys=self.config['WHITE_KEYS'],
            black_keys=[k for k in self.config['BLACK_KEYS'] if k != ""],
            white_colour=self.config['LARGE_KEYS_COLOUR'],
            black_colour=self.config['SMALL_KEYS_COLOUR'],
            missed_colour=self.config['MISSED_FALLING_NOTES_COLOUR'],
            hit_colour=self.config['HIT_FALLING_NOTES_COLOUR']
        )

        self._backendFallingNotes = parser.parse(midi_path)
        print("Backend falling notes:", [(n.note, n.start_time, n.duration) for n in self._backendFallingNotes])

        # Convert for QML - cast everything to native Python types
        self._qmlFallingNotes = [
            {
                "note": str(n.note),
                "key_index": int(n.key_index) if n.key_index is not None else -1,
                "start_time": float(n.start_time),
                "duration": float(n.duration),
                "is_black": bool(n.is_black),
                "colour": str(n.colour) if n.colour else "orange",
                "active": True
            }
            for n in self._backendFallingNotes
        ]

        # Check: all numbers are plain Python floats/ints
        for note in self._qmlFallingNotes[:5]:
            print("QML note preview:", note)

        self.fallingNotesUpdatedSignal.emit()

    def load_config(self):
        """Load the whole config dict"""
        self.config = configuration.config.copy()  # make a local copy
        # Fix the sample folder based on audio type
        base_dir = os.path.dirname(os.path.abspath(__file__))
        project_root = os.path.abspath(os.path.join(base_dir, ".."))
        if self.config['AUDIO_TYPE'].lower() == "synthetic":
            self.SAMPLES_FOLDER = os.path.join(project_root, self.config['SYNTH_SAMPLES_FOLDER'])
        else:
            self.SAMPLES_FOLDER = os.path.join(project_root, self.config['REAL_SAMPLES_FOLDER'])
        self.preloaded_samples = {}
        self._load_samples()

    def _load_samples(self):
        keys = self.config['WHITE_KEYS'] + [k for k in self.config['BLACK_KEYS'] if k]
        for note in keys:
            path = os.path.join(self.SAMPLES_FOLDER, f"note_{note}.npy")
            if os.path.exists(path):
                self.preloaded_samples[note] = np.load(path)
            else:
                print(f"Missing sample: {note}")

    def _audio_callback(self, outdata, frames, time_info, status):
        with self.audio_lock:
            mix = np.zeros(frames, dtype=np.float32)
            for note_name, note in list(self.active_notes.items()):
                if note.is_active():
                    chunk = note.get_frames(frames)
                    if len(chunk) < frames:
                        chunk = np.pad(chunk, (0, frames - len(chunk)))
                    mix += chunk
            self.active_notes = {k: v for k, v in self.active_notes.items() if v.is_active()}
            if self.active_notes:
                mix /= max(len(self.active_notes), 1)
            outdata[:] = (mix * 0.3).reshape(-1, 1)

    @Slot(str)
    def note_on(self, note_name):
        with self.audio_lock:
            if note_name in self.active_notes:
                self.active_notes[note_name].reset()
                return
            if len(self.active_notes) >= self.MAX_POLYPHONY:
                oldest = next(iter(self.active_notes))
                self.active_notes[oldest].note_off()
                del self.active_notes[oldest]
            if note_name in self.preloaded_samples:
                self.active_notes[note_name] = Note(note_name=note_name, sample=self.preloaded_samples[note_name])

    @Slot(str)
    def note_off(self, note_name):
        with self.audio_lock:
            if note_name in self.active_notes:
                self.active_notes[note_name].note_off()

    @Slot()
    def showSettings(self):
        from PySide6.QtWidgets import QApplication
        if QApplication.instance() is None:
            print("No QApplication running, cannot show settings.")
            return
        settings_dialog = SETTINGS.SettingsWindow(self.config)
        if settings_dialog.exec_() == 1:  # Accepted
            reload_required, updated_config = settings_dialog.get_return_values()
            if updated_config:
                configuration.update_config_from_dict(updated_config)
                self.load_config()
                self.configUpdatedSignal.emit()

    @Slot()
    def selectMode(self):
        # emit signal to QML if needed
        pass

    @Property('QVariant', notify=configUpdatedSignal)
    def backendConfig(self):
        """Expose the whole config dict to QML"""
        return self.config

    @Property('QVariant', notify=fallingNotesUpdatedSignal)
    def fallingNotes(self):
        """Expose QML-friendly falling notes"""
        return self._qmlFallingNotes

    @fallingNotes.setter
    def fallingNotes(self, value):
        self._qmlFallingNotes = value
        self.fallingNotesUpdatedSignal.emit()