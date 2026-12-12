# Virtual Mouse (OpenCV 5.1.0 + C++17)

A zero-Python, ultra-low-latency camera virtual mouse built with **C++17**, **OpenCV 5.1.0**, and **Win32 `SendInput`** — optimized for thin-and-light Windows laptops (AMD Ryzen 7520U, Lenovo Yoga, etc.).

---

## 1-Click Download & Install (Windows 10/11 x64)

No Python, no OpenCV install, and no VC++ Redistributable required:

👉 **[Download VirtualMouseSetup.exe (Latest Release)](https://github.com/gauravrajpurohit110-star/virtual-mouse-opencv5/releases/latest/download/VirtualMouseSetup.exe)**

1. Click the link above to download `VirtualMouseSetup.exe`.
2. Double-click `VirtualMouseSetup.exe` and follow the installer (installs per-user — no admin rights needed).
3. Launch **Virtual Mouse** from your **Desktop** or **Start Menu**.

> *Note: If Windows SmartScreen shows a warning because the binary isn't code-signed, click **More info → Run anyway**.*

---

## Gestures & Controls

### Right Hand — Mouse Control Only
| Gesture | Action |
| :--- | :--- |
| **Move Hand** | Move cursor (tracks middle knuckle `#9` for steady aim) |
| **Pinch Thumb (`#4`) + Index (`#8`)** | Left Click / Drag & Drop |
| **Pinch Thumb (`#4`) + Middle (`#12`)** | Right Click |
| **Index (`#8`) + Middle (`#12`) Together & Up** | Scroll Up / Down |

### Left Hand — Window Management
| Gesture | Action |
| :--- | :--- |
| **All Fingers Open → Closed (Fist)** | Minimize all windows (`Win + M`) |
| **Closed (Fist) → All Fingers Open** | Restore / Maximize all windows (`Win + Shift + M`) |

### Keyboard Shortcuts
* **`P`** — Pause / Resume mouse & gesture control
* **`Q`** or **`ESC`** — Quit

---

## CLI Options

You can launch `virtual_mouse.exe` from a terminal with optional flags:

```powershell
.\virtual_mouse.exe [--no-preview] [--cam 0] [--threads 3]
```

* `--no-preview`: Headless mode (no camera window, lowest CPU & battery usage).
* `--cam <index>`: Force a specific camera index (by default, it automatically skips grayscale/IR cameras like Lenovo Yoga's Windows Hello IR camera and picks your RGB webcam).
* `--threads <n>`: Number of OpenCV DNN inference threads (default `3`, ideal for 4-core/8-thread laptops).

---

## Architecture (Why It's Smooth)

```text
[Thread 1: Capture] ──(Latest Frame)──> [Thread 2: Inference] ──(Landmarks)──> [Thread 3: 120 Hz Cursor]
  640x480 CAP_MSMF                        OpenCV 5.1.0 DNN                       One-Euro Filter
  BUFFERSIZE = 1                          ROI Tracking (Skips PalmDet)           DPI-Aware SendInput
```

* **Zero Stale Frames:** `BUFFERSIZE = 1` drops old frames instead of queuing lag.
* **ROI Tracking Loop:** Runs full-frame palm detection only when a hand enters the frame; tracks via the previous hand crop on 95%+ of frames.
* **120 Hz Cursor Interpolation:** Smooths out 30 FPS laptop webcams using a **One-Euro Filter** (steady when still, zero rubber-band lag when moving fast).
* **High-DPI & Multi-Laptop Ready:** Per-monitor DPI aware (`DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2`), auto-skips IR cameras, and resolves `.onnx` models relative to the `.exe`.

---

## Troubleshooting

1. **"Could not open any camera" / Windows Camera app shows permission popup:**
   * Ensure **Windows Camera Frame Server** (`FrameServer`) isn't disabled. Run in an **Administrator PowerShell**:
     ```powershell
     Set-Service -Name FrameServer -StartupType Manual
     Start-Service -Name FrameServer
     ```
   * Check your laptop's physical camera shutter or `Fn + Camera` key.
2. **Wrong camera selected on multi-camera laptops:**
   * Run `.\virtual_mouse.exe --cam 1` (or `0`, `2`).

---

## Cloud Build (GitHub Actions)

Binaries and `VirtualMouseSetup.exe` are compiled automatically in the cloud via [`.github/workflows/build-windows.yml`](.github/workflows/build-windows.yml) using **OpenCV 5.1.0** and **MSVC (`/O2 /arch:AVX2`)**.
