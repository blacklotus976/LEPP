import sys
import os

# 1. GAG ORDER ON MUSIC21: Stop it from searching for MuseScore or building caches
os.environ['MUSIC21_NO_DOT_ENV'] = '1'
os.environ['MUSIC21_SKIP_CLEAR_CACHE'] = '1'

def main():
    if len(sys.argv) < 2:
        print("Usage: mxl_parser.exe <path_to_mxl_file>")
        sys.exit(1)

    mxl_path = sys.argv[1]
    if not os.path.exists(mxl_path):
        print(f"Error: File not found -> {mxl_path}")
        sys.exit(1)

    # 2. DEFERRED IMPORT: Only load the beast if we actually have a file
    try:
        from music21 import converter, environment
        
        # Disable auto-downloads just to be paranoid
        env = environment.UserSettings()
        env['autoDownload'] = 'deny'
    except ImportError:
        print("Error: music21 is not installed in this environment.")
        sys.exit(1)

    try:
        # 3. DO THE WORK AND EXIT IMMEDIATELY
        score = converter.parse(mxl_path)
        midi_path = os.path.splitext(mxl_path)[0] + ".mid"
        score.write('midi', fp=midi_path)
        sys.exit(0)
        
    except Exception as e:
        print(f"Fatal Error parsing MXL: {e}")
        sys.exit(1)

if __name__ == '__main__':
    main()