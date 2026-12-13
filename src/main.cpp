#include "hand_tracker.hpp"
#include "mouse_controller.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <limits.h>
#include <unistd.h>
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

#include <opencv2/highgui.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>

namespace {
std::string resolve_resource_path(const std::string& rel_path) {
    namespace fs = std::filesystem;
    if (fs::exists(rel_path)) {
        return rel_path;
    }
#ifdef _WIN32
    char exe_buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameA(nullptr, exe_buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        fs::path candidate = fs::path(exe_buf).parent_path() / rel_path;
        if (fs::exists(candidate)) {
            return candidate.string();
        }
    }
#else
    char exe_buf[PATH_MAX]{};
    ssize_t len = readlink("/proc/self/exe", exe_buf, sizeof(exe_buf) - 1);
    if (len > 0) {
        exe_buf[len] = '\0';
        fs::path candidate = fs::path(exe_buf).parent_path() / rel_path;
        if (fs::exists(candidate)) {
            return candidate.string();
        }
    }
#endif
    return rel_path;
}

bool is_rgb_color_frame(const cv::Mat& frame) {
    if (frame.empty() || frame.channels() < 3) {
        return false;
    }
    cv::Scalar m = cv::mean(frame);
    return (std::abs(m[0] - m[1]) > 0.5) || (std::abs(m[1] - m[2]) > 0.5);
}

struct SharedFrame {
    std::mutex mtx;
    std::condition_variable cv;
    cv::Mat frame;
    uint64_t seq = 0;
};

struct SharedPreview {
    std::mutex mtx;
    cv::Mat frame;
    std::vector<HandResult> hands;
    MouseState mouse;
    double infer_fps = 0.0;
    uint64_t seq = 0;
};

void draw_overlay(cv::Mat& img, const std::vector<HandResult>& hands, const MouseState& mouse, double fps, bool paused) {
    // Draw active control zone (central 60%)
    const int x1 = static_cast<int>(img.cols * 0.20f);
    const int y1 = static_cast<int>(img.rows * 0.20f);
    const int x2 = static_cast<int>(img.cols * 0.80f);
    const int y2 = static_cast<int>(img.rows * 0.80f);
    cv::rectangle(img, cv::Point(x1, y1), cv::Point(x2, y2), cv::Scalar(80, 80, 80), 1);

    static constexpr int kConnections[20][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 4},
        {0, 5}, {5, 6}, {6, 7}, {7, 8},
        {5, 9}, {9, 10}, {10, 11}, {11, 12},
        {9, 13}, {13, 14}, {14, 15}, {15, 16},
        {13, 17}, {17, 18}, {18, 19}, {19, 20}
    };

    bool has_right = false;
    for (const auto& hand : hands) {
        if (!hand.detected) continue;
        const bool is_right = (hand.handedness < 0.5f);
        if (is_right) has_right = true;

        const cv::Scalar line_color = is_right ? cv::Scalar(0, 220, 120) : cv::Scalar(255, 180, 0);
        for (const auto& edge : kConnections) {
            const auto& a = hand.landmarks[edge[0]];
            const auto& b = hand.landmarks[edge[1]];
            cv::line(img,
                     cv::Point(static_cast<int>(a.x), static_cast<int>(a.y)),
                     cv::Point(static_cast<int>(b.x), static_cast<int>(b.y)),
                     line_color, 2);
        }
        for (int i = 0; i < 21; ++i) {
            const auto& p = hand.landmarks[i];
            const cv::Scalar color = (i == 4 || i == 8 || i == 12)
                ? cv::Scalar(0, 120, 255)
                : cv::Scalar(255, 255, 255);
            cv::circle(img, cv::Point(static_cast<int>(p.x), static_cast<int>(p.y)), 4, color, -1);
        }
        const auto& wrist = hand.landmarks[0];
        cv::putText(img, is_right ? "R (Mouse)" : "L (Win)",
                    cv::Point(static_cast<int>(wrist.x) - 25, static_cast<int>(wrist.y) + 22),
                    cv::FONT_HERSHEY_SIMPLEX, 0.5, line_color, 2);
    }

    std::string status = paused ? "PAUSED [P]" : (has_right ? "R-HAND TRACKING" : "SEARCHING R-HAND");
    if (!paused && mouse.left_down) status += " | L-CLICK";
    if (!paused && mouse.right_down) status += " | R-CLICK";
    if (!paused && mouse.scrolling) status += " | SCROLL";
    if (!paused && !mouse.left_gesture_toast.empty()) status += " | " + mouse.left_gesture_toast;

    char buf[160];
    std::snprintf(buf, sizeof(buf), "FPS: %.1f | %s", fps, status.c_str());
    cv::putText(img, buf, cv::Point(12, 28), cv::FONT_HERSHEY_SIMPLEX, 0.60,
                paused ? cv::Scalar(0, 180, 255) : cv::Scalar(0, 255, 140), 2);
}
} // namespace

int main(int argc, char** argv) {
    int cam_index = 0;
    bool show_preview = true;
    int threads = 3; // Optimal for Ryzen 5 7520U (4C/8T)
    std::string palm_model = "models/palm_detection_mediapipe_2023feb.onnx";
    std::string hand_model = "models/handpose_estimation_mediapipe_2023feb.onnx";

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--no-preview") {
            show_preview = false;
        } else if (arg == "--cam" && i + 1 < argc) {
            cam_index = std::stoi(argv[++i]);
        } else if (arg == "--threads" && i + 1 < argc) {
            threads = std::max(1, std::stoi(argv[++i]));
        } else if (arg == "--palm" && i + 1 < argc) {
            palm_model = argv[++i];
        } else if (arg == "--hand" && i + 1 < argc) {
            hand_model = argv[++i];
        }
    }

    palm_model = resolve_resource_path(palm_model);
    hand_model = resolve_resource_path(hand_model);

#ifdef _WIN32
    _putenv_s("OPENCV_VIDEOIO_MSMF_ENABLE_HW_TRANSFORMS", "0");
#endif
    cv::setNumThreads(threads);

    std::cout << "Starting Virtual Mouse (OpenCV " << CV_VERSION << ", threads=" << threads << ")\n";
    std::cout << "Controls: [P] Pause/Resume | [Q/ESC] Quit\n";

    HandTracker tracker(palm_model, hand_model);
    MouseController mouse;

    cv::VideoCapture cap;
#ifdef _WIN32
    const int backends[] = {cv::CAP_MSMF, cv::CAP_DSHOW, cv::CAP_ANY};
    const char* backend_names[] = {"MSMF", "DSHOW", "ANY"};
    constexpr int num_backends = 3;
#else
    const int backends[] = {cv::CAP_V4L2, cv::CAP_ANY};
    const char* backend_names[] = {"V4L2", "ANY"};
    constexpr int num_backends = 2;
#endif

    int fallback_idx = -1;
    int fallback_backend = -1;

    for (int idx : {cam_index, 0, 1, 2}) {
        if (idx < 0) continue;
        for (int b = 0; b < num_backends; ++b) {
            cv::VideoCapture probe(idx, backends[b]);
            if (!probe.isOpened()) continue;

            cv::Mat test_frame;
            probe.read(test_frame);
            if (fallback_idx < 0) {
                fallback_idx = idx;
                fallback_backend = b;
            }
            // Prefer RGB webcam over grayscale/IR cameras (e.g. Lenovo Yoga Windows Hello IR cam)
            if (is_rgb_color_frame(test_frame)) {
                cap = std::move(probe);
                std::cout << "Opened RGB camera " << idx << " via " << backend_names[b] << "\n";
                break;
            }
        }
        if (cap.isOpened()) break;
    }

    if (!cap.isOpened() && fallback_idx >= 0) {
        cap.open(fallback_idx, backends[fallback_backend]);
        if (cap.isOpened()) {
            std::cout << "Opened camera " << fallback_idx << " via " << backend_names[fallback_backend] << "\n";
        }
    }

    if (!cap.isOpened()) {
        std::cerr << "Error: Could not open any camera\n";
        return 1;
    }

    // Only downscale if camera defaults above 640x480; avoid forcing unsupported FPS on MSMF
    if (cap.get(cv::CAP_PROP_FRAME_WIDTH) > 640.0) {
        cap.set(cv::CAP_PROP_FRAME_WIDTH, 640);
        cap.set(cv::CAP_PROP_FRAME_HEIGHT, 480);
    }

    std::atomic<bool> running{true};
    SharedFrame shared_frame;
    SharedPreview shared_preview;
    std::mutex mouse_mtx;

    // Thread 1: Camera Capture (never queues stale frames)
    std::thread capture_thread([&]() {
        cv::Mat local;
        while (running.load(std::memory_order_relaxed)) {
            if (!cap.read(local) || local.empty()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
            {
                std::lock_guard<std::mutex> lock(shared_frame.mtx);
                std::swap(shared_frame.frame, local);
                shared_frame.seq++;
            }
            shared_frame.cv.notify_one();
        }
    });

    // Thread 2: Hand Tracking Inference
    std::thread infer_thread([&]() {
        uint64_t last_seq = 0;
        cv::Mat work;
        auto last_time = std::chrono::steady_clock::now();
        double smooth_fps = 30.0;

        while (running.load(std::memory_order_relaxed)) {
            {
                std::unique_lock<std::mutex> lock(shared_frame.mtx);
                shared_frame.cv.wait(lock, [&]() {
                    return !running.load(std::memory_order_relaxed) || shared_frame.seq != last_seq;
                });
                if (!running.load(std::memory_order_relaxed)) {
                    break;
                }
                work = shared_frame.frame.clone();
                last_seq = shared_frame.seq;
            }

            // Mirror horizontally before inference so handedness matches user's real Right/Left hand
            cv::flip(work, work, 1);

            const auto hands = tracker.update(work);

            MouseState ms;
            {
                std::lock_guard<std::mutex> lock(mouse_mtx);
                mouse.update_from_hands(hands, work.cols, work.rows);
                ms = mouse.state();
            }

            const auto now = std::chrono::steady_clock::now();
            const double dt = std::chrono::duration<double>(now - last_time).count();
            last_time = now;
            if (dt > 1e-4) {
                smooth_fps = 0.9 * smooth_fps + 0.1 * (1.0 / dt);
            }

            if (show_preview) {
                std::lock_guard<std::mutex> lock(shared_preview.mtx);
                shared_preview.frame = std::move(work);
                shared_preview.hands = hands;
                shared_preview.mouse = ms;
                shared_preview.infer_fps = smooth_fps;
                shared_preview.seq++;
            }
        }
    });

    // Thread 3: 120 Hz Cursor Smoothing & Win32 SendInput
    std::thread cursor_thread([&]() {
        auto last_tick = std::chrono::steady_clock::now();
        while (running.load(std::memory_order_relaxed)) {
            const auto now = std::chrono::steady_clock::now();
            const double dt = std::chrono::duration<double>(now - last_tick).count();
            last_tick = now;

            {
                std::lock_guard<std::mutex> lock(mouse_mtx);
                mouse.tick(dt);
            }
            std::this_thread::sleep_for(std::chrono::microseconds(8333)); // ~120 Hz
        }
    });

    // Main Thread: Optional Preview Window
    if (show_preview) {
        cv::namedWindow("Virtual Mouse (OpenCV 5)", cv::WINDOW_AUTOSIZE);
        uint64_t last_preview_seq = 0;
        cv::Mat disp;
        std::vector<HandResult> hands;
        MouseState ms;
        double fps = 0.0;

        while (running.load(std::memory_order_relaxed)) {
            bool updated = false;
            {
                std::lock_guard<std::mutex> lock(shared_preview.mtx);
                if (shared_preview.seq != last_preview_seq && !shared_preview.frame.empty()) {
                    disp = shared_preview.frame.clone();
                    hands = shared_preview.hands;
                    ms = shared_preview.mouse;
                    fps = shared_preview.infer_fps;
                    last_preview_seq = shared_preview.seq;
                    updated = true;
                }
            }

            if (updated) {
                bool paused = false;
                {
                    std::lock_guard<std::mutex> lock(mouse_mtx);
                    paused = mouse.is_paused();
                }
                draw_overlay(disp, hands, ms, fps, paused);
                cv::imshow("Virtual Mouse (OpenCV 5)", disp);
            }

            const int key = cv::waitKey(10);
            if (key == 27 || key == 'q' || key == 'Q') {
                running.store(false);
                break;
            } else if (key == 'p' || key == 'P') {
                std::lock_guard<std::mutex> lock(mouse_mtx);
                mouse.set_paused(!mouse.is_paused());
            }
        }
        cv::destroyAllWindows();
    } else {
        std::cout << "Running in headless mode. Press Ctrl+C to exit.\n";
        while (running.load(std::memory_order_relaxed)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    shared_frame.cv.notify_all();
    capture_thread.join();
    infer_thread.join();
    cursor_thread.join();
    return 0;
}
