#include "mouse_controller.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>

namespace {
float dist2d(const cv::Point3f& a, const cv::Point3f& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
} // namespace

MouseController::MouseController()
    : filter_x_(1.2, 0.08, 1.0),
      filter_y_(1.2, 0.08, 1.0) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
}

void MouseController::set_paused(bool paused) {
    paused_ = paused;
    if (paused_) {
        if (prev_left_) {
            send_button(MOUSEEVENTF_LEFTUP);
            prev_left_ = false;
        }
        if (prev_right_) {
            send_button(MOUSEEVENTF_RIGHTUP);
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
        send_button(MOUSEEVENTF_LEFTUP);
        prev_left_ = false;
    }
    if (prev_right_) {
        send_button(MOUSEEVENTF_RIGHTUP);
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
    // Palm reference size: wrist (#0) to middle MCP (#9)
    const float palm_len = std::max(15.0f, dist2d(hand.landmarks[0], hand.landmarks[9]));

    // Use middle MCP (#9) as cursor anchor so pinching thumb+index doesn't pull the cursor
    // Frame is already horizontally mirrored before inference
    const float raw_x = hand.landmarks[9].x / static_cast<float>(frame_width);
    const float raw_y = hand.landmarks[9].y / static_cast<float>(frame_height);

    // Map central 60% active box to full screen
    constexpr float kMarginX = 0.20f;
    constexpr float kMarginY = 0.20f;

    state_.norm_x = std::clamp((raw_x - kMarginX) / (1.0f - 2.0f * kMarginX), 0.0f, 1.0f);
    state_.norm_y = std::clamp((raw_y - kMarginY) / (1.0f - 2.0f * kMarginY), 0.0f, 1.0f);
    state_.active = true;

    // Gesture ratios normalized by palm_len
    const float pinch_left = dist2d(hand.landmarks[4], hand.landmarks[8]) / palm_len;
    const float pinch_right = dist2d(hand.landmarks[4], hand.landmarks[12]) / palm_len;
    const float two_finger = dist2d(hand.landmarks[8], hand.landmarks[12]) / palm_len;

    // Scroll gesture: index (#8) and middle (#12) tips close together & extended above PIPs
    const bool index_up = hand.landmarks[8].y < hand.landmarks[6].y;
    const bool middle_up = hand.landmarks[12].y < hand.landmarks[10].y;
    state_.scrolling = (two_finger < 0.28f) && index_up && middle_up && (pinch_left > 0.40f);

    if (state_.scrolling) {
        state_.left_down = false;
        state_.right_down = false;
        return;
    }

    // Hysteresis for Left Click / Drag
    if (!state_.left_down && pinch_left < 0.27f) {
        state_.left_down = true;
    } else if (state_.left_down && pinch_left > 0.38f) {
        state_.left_down = false;
    }

    // Hysteresis for Right Click
    if (!state_.right_down && !state_.left_down && pinch_right < 0.27f) {
        state_.right_down = true;
    } else if (state_.right_down && pinch_right > 0.38f) {
        state_.right_down = false;
    }
}

void MouseController::process_left_hand(const HandResult& hand) {
    const float palm_len = std::max(15.0f, dist2d(hand.landmarks[0], hand.landmarks[9]));

    // Check tip-to-wrist ratios for all 4 fingers (#8, #12, #16, #20) and thumb-to-pinky-MCP (#4 to #17)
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
        return; // In between — keep previous state
    }

    const auto now = std::chrono::steady_clock::now();
    const bool cooldown_ok = (now - last_left_trigger_) > std::chrono::milliseconds(700);

    if (!paused_ && cooldown_ok) {
        if (left_pose_ == LeftPose::Open && current_pose == LeftPose::Closed) {
            // Open -> Closed: Minimize All Windows (Win + M)
            send_win_shortcut(false, 'M');
            last_left_trigger_ = now;
            state_.left_gesture_toast = "MINIMIZE ALL";
            toast_until_ = now + std::chrono::milliseconds(1200);
        } else if (left_pose_ == LeftPose::Closed && current_pose == LeftPose::Open) {
            // Closed -> Open: Restore / Maximize All Windows (Win + Shift + M)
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
                const int wheel = static_cast<int>(-dy * 1200.0);
                if (wheel != 0) {
                    send_button(MOUSEEVENTF_WHEEL, wheel);
                    last_scroll_y_ = sy;
                }
            }
        }
        return;
    }

    has_scroll_anchor_ = false;
    send_move(sx, sy);

    if (state_.left_down != prev_left_) {
        send_button(state_.left_down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP);
        prev_left_ = state_.left_down;
    }

    if (state_.right_down != prev_right_) {
        send_button(state_.right_down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP);
        prev_right_ = state_.right_down;
    }
}

void MouseController::send_move(double norm_x, double norm_y) {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dx = static_cast<LONG>(std::clamp(norm_x, 0.0, 1.0) * 65535.0);
    input.mi.dy = static_cast<LONG>(std::clamp(norm_y, 0.0, 1.0) * 65535.0);
    input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    SendInput(1, &input, sizeof(INPUT));
}

void MouseController::send_button(unsigned long flags, int wheel_delta) {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = flags;
    input.mi.mouseData = static_cast<DWORD>(wheel_delta);
    SendInput(1, &input, sizeof(INPUT));
}

void MouseController::send_win_shortcut(bool with_shift, unsigned short vk_key) {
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
}
