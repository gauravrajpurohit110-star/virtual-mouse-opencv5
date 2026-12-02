#pragma once

#include "hand_tracker.hpp"
#include "one_euro_filter.hpp"
#include <chrono>
#include <string>
#include <vector>

struct MouseState {
    bool active = false;
    bool left_down = false;
    bool right_down = false;
    bool scrolling = false;
    float norm_x = 0.5f;
    float norm_y = 0.5f;
    std::string left_gesture_toast;
};

class MouseController {
public:
    MouseController();

    // Update target state from detected hands:
    // - Right hand (handedness >= 0.5) controls cursor & clicks/scroll
    // - Left hand (handedness < 0.5) controls Open <-> Closed window minimize/restore
    void update_from_hands(const std::vector<HandResult>& hands, int frame_width, int frame_height);
    void set_hand_lost();

    // Step smoothing & send OS mouse events at display refresh rate (called from 120Hz cursor thread)
    void tick(double dt_seconds);

    void set_paused(bool paused);
    bool is_paused() const { return paused_; }
    MouseState state() const { return state_; }

private:
    enum class LeftPose { Unknown, Open, Closed };

    void process_right_hand(const HandResult& hand, int frame_width, int frame_height);
    void process_left_hand(const HandResult& hand);
    void send_move(double norm_x, double norm_y);
    void send_button(unsigned long flags, int wheel_delta = 0);
    void send_win_shortcut(bool with_shift, unsigned short vk_key);

    OneEuroFilter filter_x_;
    OneEuroFilter filter_y_;

    MouseState state_;
    bool paused_ = false;
    bool prev_left_ = false;
    bool prev_right_ = false;
    double last_scroll_y_ = 0.0;
    bool has_scroll_anchor_ = false;

    LeftPose left_pose_ = LeftPose::Unknown;
    std::chrono::steady_clock::time_point last_left_trigger_{};
    std::chrono::steady_clock::time_point toast_until_{};
};
