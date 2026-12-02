# Virtual Mouse (OpenCV 5.1.0 + C++17)

Low-latency, Python-free camera virtual mouse tuned for **AMD Ryzen 5 7520U** laptops (15W 4C/8T Zen 2).

## Architecture
- **Thread 1 (Capture):** `cv::VideoCapture` (`CAP_DSHOW`, `640x480`, `BUFFERSIZE=1`) — drops stale frames.
- **Thread 2 (Inference):** OpenCV 5.1.0 DNN (`cv::setNumThreads(3)`) running `palm_detection_mediapipe` + `handpose_estimation_mediapipe` ONNX models with ROI tracking (skips palm detection while hand is locked).
- **Thread 3 (120 Hz Cursor):** One-Euro Filter + Win32 `SendInput` (DPI-aware).

## Gestures & Controls
- **Move Cursor:** Move your hand (middle knuckle `#9` is tracked for stability).
- **Left Click / Drag:** Pinch **Thumb (`#4`) + Index (`#8`)**.
- **Right Click:** Pinch **Thumb (`#4`) + Middle (`#12`)**.
- **Scroll:** Hold **Index + Middle** fingers close together and extended, then move up/down.
- **Keyboard:** `P` to Pause/Resume, `Q` or `ESC` to Quit.

## CLI Flags
```powershell
.\virtual_mouse.exe [--no-preview] [--cam 0] [--threads 3]
```
