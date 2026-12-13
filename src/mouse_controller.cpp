#include "mouse_controller.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <cstring>
#include <iostream>
#endif

#include <algorithm>
#include <cmath>

namespace {
float dist2d(const cv::Point3f& a, const cv::Point3f& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

#ifndef _WIN32
int g_uinput_fd = -1;

void emit_uinput(int fd, uint16_t type, uint16_t code, int32_t value) {
    struct input_event ev{};
    ev.type = type;
    ev.code = code;
    ev.value = value;
    (void)write(fd, &ev, sizeof(ev));
}

void init_uinput() {
    if (g_uinput_fd >= 0) return;
    g_uinput_fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (g_uinput_fd < 0) {
        std::cerr << "Warning: Could not open /dev/uinput (run install.sh or check input group permissions)\n";
        return;
    }

    ioctl(g_uinput_fd, UI_SET_EVBIT, EV_KEY);
    ioctl(g_uinput_fd, UI_SET_KEYBIT, BTN_LEFT);
    ioctl(g_uinput_fd, UI_SET_KEYBIT, BTN_RIGHT);
    ioctl(g_uinput_fd, UI_SET_KEYBIT, KEY_LEFTMETA);
    ioctl(g_uinput_fd, UI_SET_KEYBIT, KEY_LEFTSHIFT);
    ioctl(g_uinput_fd, UI_SET_KEYBIT, KEY_D);

    ioctl(g_uinput_fd, UI_SET_EVBIT, EV_ABS);
    ioctl(g_uinput_fd, UI_SET_ABSBIT, ABS_X);
    ioctl(g_uinput_fd, UI_SET_ABSBIT, ABS_Y);

    ioctl(g_uinput_fd, UI_SET_EVBIT, EV_REL);
    ioctl(g_uinput_fd, UI_SET_RELBIT, REL_WHEEL);

    struct uinput_setup usetup{};
    usetup.id.bustype = BUS_USB;
    usetup.id.vendor = 0x1234;
    usetup.id.product = 0x5678;
    std::snprintf(usetup.name, UINPUT_MAX_NAME_SIZE, "Virtual Mouse (OpenCV 5)");

    struct uinput_abs_setup abs_x{};
    abs_x.code = ABS_X;
    abs_x.absinfo.minimum = 0;
    abs_x.absinfo.maximum = 65535;
    ioctl(g_uinput_fd, UI_ABS_SETUP, &abs_x);

    struct uinput_abs_setup abs_y{};
    abs_y.code = ABS_Y;
    abs_y.absinfo.minimum = 0;
    abs_y.absinfo.maximum = 65535;
    ioctl(g_uinput_fd, UI_ABS_SETUP, &abs_y);

    ioctl(g_uinput_fd, UI_DEV_SETUP, &usetup);
    ioctl(g_uinput_fd, UI_DEV_CREATE);
}
#endif
} // namespace

MouseController::MouseController()
    : filter_x_(1.2, 0.08, 1.0),
      filter_y_(1.2, 0.08, 1.0) {
#ifdef _WIN32
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
#else
    init_uinput();
#endif
}

void MouseController::set_paused(bool paused) {
    paused_ = paused;
    if (paused_) {
        if (prev_left_) {
#ifdef _WIN32
            send_button(MOUSEEVENTF_LEFTUP);
#else
            send_button(0, 0);
#endif
            prev_left_ = false;
        }
        if (prev_right_) {
#ifdef _WIN32
            send_button(MOUSEEVENTF_RIGHTUP);
#else
            send_button(1, 0);
#endif
            prev_right_ = false;
        }
        state_.left_down = false;
        state_.right_down = false;
        state_.scrolling = false;
        has_scroll_anchor_ = false;
    }
}

void MouseController::set_hand_lost() {
    state_.active = false;
    state_.scrolling = false;
    has_scroll_anchor_ = false;
    if (prev_left_) {
#ifdef _WIN32
        send_button(MOUSEEVENTF_LEFTUP);
#else
        send_button(0, 0);
#endif
        prev_left_ = false;
    }
    if (prev_right_) {
#ifdef _WIN32
        send_button(MOUSEEVENTF_RIGHTUP);
#else
        send_button(1, 0);
#endif
        prev_right_ = false;
    }
    state_.left_down = false;
    state_.right_down = false;
}

void MouseController::update_from_hands(const std::vector<HandResult>& hands, int frame_width, int frame_height) {
    if (frame_width <= 0 || frame_height <= 0) {
        set_hand_lost();
        return;
    }

    const HandResult* right_hand = nullptr;
    const HandResult* left_hand = nullptr;

    for (const auto& h : hands) {
        if (!h.detected) continue;
        // MediaPipe handedness assumes unflipped selfie cam; since we flip before inference,
        // handedness < 0.5 is the user's physical Right hand, >= 0.5 is Left hand.
        if (h.handedness < 0.5f) {
            if (!right_hand || h.confidence > right_hand->confidence) {
                right_hand = &h;
            }
        } else {
            if (!left_hand || h.confidence > left_hand->confidence) {
                left_hand = &h;
            }
        }
    }

    if (right_hand) {
        process_right_hand(*right_hand, frame_width, frame_height);
    } else {
        set_hand_lost();
    }

    if (left_hand) {
        process_left_hand(*left_hand);
    } else {
        left_pose_ = LeftPose::Unknown;
    }

    if (std::chrono::steady_clock::now() > toast_until_) {
        state_.left_gesture_toast.clear();
    }
}

void MouseController::process_right_hand(const HandResult& hand, int frame_width, int frame_height) {
    const float palm_len = std::max(15.0f, dist2d(hand.landmarks[0], hand.landmarks[9]));

    const float raw_x = hand.landmarks[9].x / static_cast<float>(frame_width);
    const float raw_y = hand.landmarks[9].y / static_cast<float>(frame_height);

    constexpr float kMarginX = 0.20f;
    constexpr float kMarginY = 0.20f;

    state_.norm_x = std::clamp((raw_x - kMarginX) / (1.0f - 2.0f * kMarginX), 0.0f, 1.0f);
    state_.norm_y = std::clamp((raw_y - kMarginY) / (1.0f - 2.0f * kMarginY), 0.0f, 1.0f);
    state_.active = true;

    const float pinch_left = dist2d(hand.landmarks[4], hand.landmarks[8]) / palm_len;
    const float pinch_right = dist2d(hand.landmarks[4], hand.landmarks[12]) / palm_len;
    const float two_finger = dist2d(hand.landmarks[8], hand.landmarks[12]) / palm_len;

    const bool index_up = hand.landmarks[8].y < hand.landmarks[6].y;
    const bool middle_up = hand.landmarks[12].y < hand.landmarks[10].y;
    state_.scrolling = (two_finger < 0.28f) && index_up && middle_up && (pinch_left > 0.40f);

    if (state_.scrolling) {
        state_.left_down = false;
        state_.right_down = false;
        return;
    }

    if (!state_.left_down && pinch_left < 0.27f) {
        state_.left_down = true;
    } else if (state_.left_down && pinch_left > 0.38f) {
        state_.left_down = false;
    }

    if (!state_.right_down && !state_.left_down && pinch_right < 0.27f) {
        state_.right_down = true;
    } else if (state_.right_down && pinch_right > 0.38f) {
        state_.right_down = false;
    }
}

void MouseController::process_left_hand(const HandResult& hand) {
    const float palm_len = std::max(15.0f, dist2d(hand.landmarks[0], hand.landmarks[9]));

    const float idx_r = dist2d(hand.landmarks[8], hand.landmarks[0]) / palm_len;
    const float mid_r = dist2d(hand.landmarks[12], hand.landmarks[0]) / palm_len;
    const float rng_r = dist2d(hand.landmarks[16], hand.landmarks[0]) / palm_len;
    const float pnk_r = dist2d(hand.landmarks[20], hand.landmarks[0]) / palm_len;
    const float thm_r = dist2d(hand.landmarks[4], hand.landmarks[17]) / palm_len;

    const bool all_open = (idx_r > 1.55f && mid_r > 1.55f && rng_r > 1.50f && pnk_r > 1.35f && thm_r > 0.85f);
    const bool all_closed = (idx_r < 1.15f && mid_r < 1.15f && rng_r < 1.10f && pnk_r < 1.05f);

    LeftPose current_pose = left_pose_;
    if (all_open) {
        current_pose = LeftPose::Open;
    } else if (all_closed) {
        current_pose = LeftPose::Closed;
    } else {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    const bool cooldown_ok = (now - last_left_trigger_) > std::chrono::milliseconds(700);

    if (!paused_ && cooldown_ok) {
        if (left_pose_ == LeftPose::Open && current_pose == LeftPose::Closed) {
            send_win_shortcut(false, 'M');
            last_left_trigger_ = now;
            state_.left_gesture_toast = "MINIMIZE ALL";
            toast_until_ = now + std::chrono::milliseconds(1200);
        } else if (left_pose_ == LeftPose::Closed && current_pose == LeftPose::Open) {
            send_win_shortcut(true, 'M');
            last_left_trigger_ = now;
            state_.left_gesture_toast = "RESTORE ALL";
            toast_until_ = now + std::chrono::milliseconds(1200);
        }
    }

    left_pose_ = current_pose;
}

void MouseController::tick(double dt_seconds) {
    if (paused_ || !state_.active) {
        return;
    }

    const double sx = filter_x_.filter(state_.norm_x, dt_seconds);
    const double sy = filter_y_.filter(state_.norm_y, dt_seconds);

    if (state_.scrolling) {
        if (!has_scroll_anchor_) {
            last_scroll_y_ = sy;
            has_scroll_anchor_ = true;
        } else {
            const double dy = sy - last_scroll_y_;
            if (std::abs(dy) > 0.015) {
#ifdef _WIN32
                const int wheel = static_cast<int>(-dy * 1200.0);
                if (wheel != 0) {
                    send_button(MOUSEEVENTF_WHEEL, wheel);
                    last_scroll_y_ = sy;
                }
#else
                const int wheel = static_cast<int>(-dy * 10.0);
                if (wheel != 0) {
                    send_button(2, wheel);
                    last_scroll_y_ = sy;
                }
#endif
            }
        }
        return;
    }

    has_scroll_anchor_ = false;
    send_move(sx, sy);

    if (state_.left_down != prev_left_) {
#ifdef _WIN32
        send_button(state_.left_down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP);
#else
        send_button(0, state_.left_down ? 1 : 0);
#endif
        prev_left_ = state_.left_down;
    }

    if (state_.right_down != prev_right_) {
#ifdef _WIN32
        send_button(state_.right_down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP);
#else
        send_button(1, state_.right_down ? 1 : 0);
#endif
        prev_right_ = state_.right_down;
    }
}

void MouseController::send_move(double norm_x, double norm_y) {
#ifdef _WIN32
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dx = static_cast<LONG>(std::clamp(norm_x, 0.0, 1.0) * 65535.0);
    input.mi.dy = static_cast<LONG>(std::clamp(norm_y, 0.0, 1.0) * 65535.0);
    input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    SendInput(1, &input, sizeof(INPUT));
#else
    if (g_uinput_fd < 0) return;
    emit_uinput(g_uinput_fd, EV_ABS, ABS_X, static_cast<int32_t>(std::clamp(norm_x, 0.0, 1.0) * 65535.0));
    emit_uinput(g_uinput_fd, EV_ABS, ABS_Y, static_cast<int32_t>(std::clamp(norm_y, 0.0, 1.0) * 65535.0));
    emit_uinput(g_uinput_fd, EV_SYN, SYN_REPORT, 0);
#endif
}

void MouseController::send_button(unsigned long flags, int wheel_delta) {
#ifdef _WIN32
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = flags;
    input.mi.mouseData = static_cast<DWORD>(wheel_delta);
    SendInput(1, &input, sizeof(INPUT));
#else
    if (g_uinput_fd < 0) return;
    if (flags == 0) {
        emit_uinput(g_uinput_fd, EV_KEY, BTN_LEFT, wheel_delta);
    } else if (flags == 1) {
        emit_uinput(g_uinput_fd, EV_KEY, BTN_RIGHT, wheel_delta);
    } else if (flags == 2) {
        emit_uinput(g_uinput_fd, EV_REL, REL_WHEEL, wheel_delta);
    }
    emit_uinput(g_uinput_fd, EV_SYN, SYN_REPORT, 0);
#endif
}

void MouseController::send_win_shortcut(bool with_shift, unsigned short vk_key) {
#ifdef _WIN32
    INPUT inputs[6]{};
    int n = 0;

    inputs[n].type = INPUT_KEYBOARD;
    inputs[n].ki.wVk = VK_LWIN;
    ++n;

    if (with_shift) {
        inputs[n].type = INPUT_KEYBOARD;
        inputs[n].ki.wVk = VK_LSHIFT;
        ++n;
    }

    inputs[n].type = INPUT_KEYBOARD;
    inputs[n].ki.wVk = vk_key;
    ++n;

    inputs[n].type = INPUT_KEYBOARD;
    inputs[n].ki.wVk = vk_key;
    inputs[n].ki.dwFlags = KEYEVENTF_KEYUP;
    ++n;

    if (with_shift) {
        inputs[n].type = INPUT_KEYBOARD;
        inputs[n].ki.wVk = VK_LSHIFT;
        inputs[n].ki.dwFlags = KEYEVENTF_KEYUP;
        ++n;
    }

    inputs[n].type = INPUT_KEYBOARD;
    inputs[n].ki.wVk = VK_LWIN;
    inputs[n].ki.dwFlags = KEYEVENTF_KEYUP;
    ++n;

    SendInput(static_cast<UINT>(n), inputs, sizeof(INPUT));
#else
    (void)with_shift;
    (void)vk_key;
    if (g_uinput_fd < 0) return;
    // Universal Linux Show Desktop / Minimize & Restore shortcut: Super + D
    emit_uinput(g_uinput_fd, EV_KEY, KEY_LEFTMETA, 1);
    emit_uinput(g_uinput_fd, EV_KEY, KEY_D, 1);
    emit_uinput(g_uinput_fd, EV_SYN, SYN_REPORT, 0);
    emit_uinput(g_uinput_fd, EV_KEY, KEY_D, 0);
    emit_uinput(g_uinput_fd, EV_KEY, KEY_LEFTMETA, 0);
    emit_uinput(g_uinput_fd, EV_SYN, SYN_REPORT, 0);
#endif
}
