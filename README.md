# Virtual Mouse

A fast, zero-Python camera virtual mouse for **Windows 10/11** and **Linux (Ubuntu, Debian, Kali, Arch, Fedora, etc. — X11 & Wayland)** — control your cursor with your right hand and manage windows with your left hand using just your webcam.

---

## Download & Install

### Windows 10/11 (1-Click Installer)
👉 **[Download VirtualMouseSetup.exe](https://github.com/gauravrajpurohit110-star/virtual-mouse-opencv5/releases/latest/download/VirtualMouseSetup.exe)**

1. Download and run `VirtualMouseSetup.exe` (no admin rights or extra dependencies required).
2. Launch **Virtual Mouse** from your **Desktop** or **Start Menu**.

> *If Windows SmartScreen shows a warning, click **More info → Run anyway**.*

### Linux (Ubuntu / Debian / Kali / Arch / Fedora — 1-Line Install)
Works on both **X11** and **Wayland** (no Python or OpenCV install needed):

```bash
curl -fsSL https://github.com/gauravrajpurohit110-star/virtual-mouse-opencv5/releases/latest/download/virtual-mouse-linux-x64.tar.gz | tar -xz && cd virtual-mouse-linux-x64 && ./install.sh
```

Then run `virtual-mouse` from your terminal or app menu.

---

## Features & Gestures

### Right Hand — Mouse Control
| Gesture | Action |
| :--- | :--- |
| **Move Hand** | Move cursor smoothly across the screen |
| **Pinch Thumb + Index** | Left Click / Drag & Drop |
| **Pinch Thumb + Middle** | Right Click |
| **Index + Middle Together & Up** | Scroll Up / Down |

### Left Hand — Window Management
| Gesture | Action |
| :--- | :--- |
| **All Fingers Open → Closed (Fist)** | Minimize all windows |
| **Closed (Fist) → All Fingers Open** | Restore / Maximize all windows |

### Keyboard Controls
* **`P`** — Pause / Resume
* **`Q`** or **`ESC`** — Quit

---

## Launch Options

```text
virtual_mouse [--no-preview] [--cam 0] [--threads 3]
```

* `--no-preview` — Run in the background without the camera preview window.
* `--cam <index>` — Choose a specific camera if you have multiple webcams.
* `--threads <n>` — Set CPU threads (default `3`).

---

## Troubleshooting

* **Windows — Camera won't open:** Make sure your laptop's physical camera shutter / `Fn + Camera` key is on, and that **Windows Camera Frame Server** (`FrameServer`) isn't disabled in `services.msc`.
* **Linux — Cursor doesn't move after install:** Log out and log back in once (or run `newgrp input`) so `/dev/uinput` permissions take effect.
