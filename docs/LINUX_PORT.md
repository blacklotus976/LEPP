# LEPP on Linux (Solus): notes for a future port

Not part of the Windows build. Facts checked on 2026-11-13; things marked
**unverified** must be tested on the machine first.

## 1. Can Solus build and run "generic Linux C++"?
Yes. Solus is an ordinary 64-bit Linux distribution: GCC/Clang, CMake and
ALSA/PipeWire are in its package manager (`eopkg`). A program built on Solus
(or with the same glibc or older) runs there. Practical tips for an old,
low-RAM machine:
- build with few parallel jobs (`cmake --build . -j2`) or it may run out of RAM;
- or build on a stronger Linux box / container with an *older* glibc and copy
  the binaries over (a binary built against a newer glibc will not start);
- release builds only (debug builds of LEPP are several times bigger).

## 2. What in LEPP is Windows-only today (must be ported)
| Part | Windows today | Linux replacement |
|---|---|---|
| Audio output | WASAPI, ASIO, PortAudio | **ALSA** (lowest level) or **PipeWire/JACK** (pro-audio servers). PortAudio also runs on Linux. |
| Guitar input | WASAPI capture, ASIO | ALSA capture (same device as output for one clock) |
| Device change notifications | IMMNotificationClient | ALSA hotplug / udev, or PipeWire events |
| Settings panels | Win32 (GDI) windows | raylib (already used by Studio) or ImGui |
| File dialogs, folder picker | Windows shell | a raylib/ImGui file browser, or `zenity` |
| VST3 | Windows .vst3 bundles | Linux .vst3 bundles (the SDK is cross-platform; plugins must ship a Linux build -- most commercial amp sims do not) |
| Media Foundation (MP3 export) | Windows | LAME or libsndfile/ffmpeg |

Portable already: the DSP (engines, amp, EQ, converters, limiter, takes),
raylib screens, dr_wav, most of the SDK.

## 3. The ESI UGM192 on Linux
- USB ids (from the Windows driver on this PC): **vendor 0x2573 (ESI), product 0x001C**.
  The Windows driver INF also lists a Savitech chip (0x262A), so the UGM is
  very likely built on a Savitech USB-audio chip.
- **No ESI Linux driver exists, and none is needed**: the UGM192 is recognised by
  Linux's standard USB-audio driver (`snd-usb-audio`) as its own ALSA card
  (`/proc/asound/UGM192`). Seen in PiPedal issue #79 (Raspberry Pi, 2023), and a
  Thomann reviewer runs it on a Raspberry Pi 5.
- Its native sample format is **S24_3LE** (24-bit in 3 bytes). PiPedal's "metallic
  distortion" with the UGM was a bug in decoding exactly that format (fixed in
  PiPedal 1.0.19). LEPP's Linux input must decode S24_3LE correctly (the
  Windows code already does: CardInput / GuitarInputCaptureMode, 24-bit packed).
- **Unverified**: which rates (44.1-192 kHz) and buffer sizes the UGM accepts under
  ALSA on Solus, and whether its "direct monitor" works without ESI's panel.
  First test on the machine: `aplay -l`, `arecord -l`,
  `cat /proc/asound/UGM192/stream0`, then `arecord -D hw:UGM192 -f S24_3LE -r 48000 -c 2 test.wav`.

## 4. "Faster, our own driver?" -- what actually decides speed on USB
- The UGM is a **USB 2.0 High-Speed** device (480 Mbit/s). Audio uses *isochronous*
  transfers: the bus reserves a slot every **125 microseconds** (one "microframe")
  for the device -- delivery is regular by design.
- Bandwidth is not the limit: 192 kHz x 2 channels x 3 bytes = 1.15 MB/s, about
  2% of USB 2.0. A faster bus would not make audio faster.
- What sets the **delay** is buffering: how many microframes are packed per
  transfer (the kernel's URB size) and the ALSA period/buffer sizes we ask for.
  Smaller = less delay, but a CPU hiccup then causes a dropout (xrun = a crack).
- Writing our own kernel driver would not beat `snd-usb-audio` (maintained by the
  Linux audio developers, already low-latency). The fast path is **using ALSA
  directly** (hw: device, no mixer), with small periods and a real-time thread.

### Planned speed options for the Linux build (experimental)
| Option | Setting | Delay (48 kHz) | Risk |
|---|---|---|---|
| Safe | period 256, 3 periods | ~16 ms | very low |
| Normal | period 128, 2 periods | ~5 ms | low on most PCs |
| Fast | period 64, 2 periods | ~2.7 ms | dropouts on an old/low-RAM machine under load |
| Extreme | period 32, 2 periods | ~1.3 ms | needs a real-time kernel; likely cracks on old hardware |

Extra levers (all reversible, none can damage the card -- the worst case is
cracks/dropouts or a device that needs re-plugging):
- `snd-usb-audio` module options (e.g. `lowlatency=1`, the default on recent kernels);
- a low-latency or real-time kernel, and real-time priority for LEPP's audio
  thread (`rtprio` in `/etc/security/limits.conf`, or PipeWire's RT module);
- CPU governor "performance" while playing;
- plug the UGM straight into the PC (not a hub), on its own USB controller if possible.

## 5. Order of work (when we start)
1. On the Solus box: the four ALSA test commands above; record which rates and
   formats work.
2. An `AlsaAPI` (output) + `AlsaGuitarInput` (capture), both on the UGM for one clock,
   with the S24_3LE decoder and the speed options above.
3. Port the settings panels to raylib; a file/folder picker.
4. Build the Linux targets in CMake behind `if(UNIX)` so the Windows build is untouched.
