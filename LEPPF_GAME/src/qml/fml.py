# import os
#
# def tree(path, prefix=""):
#     """Recursively prints a filtered tree view of the directory."""
#     if not os.path.exists(path):
#         print(f"Path not found: {path}")
#         return
#
#     files = sorted(os.listdir(path))
#     for i, name in enumerate(files):
#         full_path = os.path.join(path, name)
#
#
#
#         connector = "└── " if i == len(files) - 1 else "├── "
#         print(prefix + connector + name)
#
#         if os.path.isdir(full_path):
#             extension = "    " if i == len(files) - 1 else "│   "
#             tree(full_path, prefix + extension)
#
# if __name__ == "__main__":
#     qt_folder = r"C:\Users\james\PycharmProjects\LEPP\new_attempt"
#     print(f"Scanning Qt folder: {qt_folder}\n")
#     tree(qt_folder)


import ctypes
import os
import time
from typing import Dict

# --- CONFIGURATION ---

# 1. Path to your built DLL
# NOTE: This path MUST be correct. Adjust 'Release' if you built 'Debug'.
DLL_PATH = r"C:\Users\james\PycharmProjects\LEPP\AUDIO_ENGINE_CPP\build\Release\AudioEngineCore.dll"

# 2. Path to your folder containing the NPY audio files (e.g., 'C4.npy', 'D4.npy')
SAMPLES_FOLDER = r"C:\Users\james\PycharmProjects\LEPP\real_samples"

# 3. Define the keyboard to note mapping (adjust as needed)
KEYBOARD_MAP: Dict[str, str] = {
    "A": "C4",
    "S": "D4",
    "D": "E4",
    # Add more mappings if you have more notes
}

# --- CTYPES SETUP ---

# 1. Load the DLL
try:
    # Ensure the DLL is loaded correctly
    audio_engine_dll = ctypes.CDLL(DLL_PATH)
    print(f"Successfully loaded DLL: {DLL_PATH}")
except Exception as e:
    print(f"ERROR: Could not load DLL from path: {DLL_PATH}")
    print(f"Please check the path and make sure the DLL exists. Error: {e}")
    exit()

# 2. Define the signatures (prototypes) of the exported functions
# We are calling functions of the static GameEngine class,
# which are often exported directly as C-style functions.

# void GameEngine::init(const std::string& samples_folder, const std::map<std::string, std::string>& keyboard_map)
# NOTE: Ctypes handles complex types like std::map via JSON/Python dictionaries
audio_engine_dll.GameEngine_init.argtypes = [ctypes.c_char_p, ctypes.c_char_p]  # Treat map as JSON string
audio_engine_dll.GameEngine_init.restype = ctypes.c_bool

# void GameEngine::playNote(const std::string& note_name)
audio_engine_dll.GameEngine_playNote.argtypes = [ctypes.c_char_p]
audio_engine_dll.GameEngine_playNote.restype = None

# void GameEngine::stopNote(const std::string& note_name)
audio_engine_dll.GameEngine_stopNote.argtypes = [ctypes.c_char_p]
audio_engine_dll.GameEngine_stopNote.restype = None

# void GameEngine::shutdown()
audio_engine_dll.GameEngine_shutdown.argtypes = []
audio_engine_dll.GameEngine_shutdown.restype = None

# --- CONVERSION HELPERS ---

# Since Ctypes doesn't easily handle std::map<std::string, std::string>,
# we often serialize the map to a JSON string in Python and pass that string
# to a C++ helper function which then deserializes it into an std::map.
# For simplicity here, we will pass the strings directly.
# NOTE: If your C++ signature requires a map, you need a C++ wrapper function
# that accepts simpler C types (like a JSON string) and converts them.
# We'll assume your C++ GameEngine_init takes simple C strings (char*) for both arguments.

import json

json_map = json.dumps(KEYBOARD_MAP)
folder_path_bytes = SAMPLES_FOLDER.encode('utf-8')
map_json_bytes = json_map.encode('utf-8')

# --- INITIALIZATION ---

# Call the C++ initialization function
print("\n--- Initializing C++ Engine ---")
if not audio_engine_dll.GameEngine_init(folder_path_bytes, map_json_bytes):
    print("FATAL ERROR: C++ Engine failed to initialize. Check samples path/NPY loader.")
    audio_engine_dll.GameEngine_shutdown()
    exit()


# --- TESTING ---

def run_note_playback_test(note_name: str, duration: float):
    """Plays a note, holds it, and releases it."""
    note_name_bytes = note_name.encode('utf-8')

    print(f"Playing note {note_name}...")
    audio_engine_dll.GameEngine_playNote(note_name_bytes)

    # Hold the note for the specified duration (simulating key hold)
    time.sleep(duration)

    print(f"Stopping note {note_name}...")
    audio_engine_dll.GameEngine_stopNote(note_name_bytes)

    # Allow time for the Release phase of the ADSR envelope to complete
    time.sleep(1.0)


print("\n--- Testing Playback ---")

# Play a note
run_note_playback_test("C4", 0.5)

# Play another note
run_note_playback_test("D4", 0.7)

# Play a short chord
print("Playing a short chord (C4 and E4)...")
audio_engine_dll.GameEngine_playNote("C4".encode('utf-8'))
audio_engine_dll.GameEngine_playNote("E4".encode('utf-8'))
time.sleep(0.3)
audio_engine_dll.GameEngine_stopNote("C4".encode('utf-8'))
audio_engine_dll.GameEngine_stopNote("E4".encode('utf-8'))
time.sleep(1.0)
print("Chord complete.")

# --- SHUTDOWN ---

print("\n--- Shutting down C++ Engine ---")
audio_engine_dll.GameEngine_shutdown()
print("Shutdown complete. Test finished.")