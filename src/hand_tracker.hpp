#pragma once

#include <array>
#include <string>
#include <vector>
#include <opencv2/core.hpp>
#include <opencv2/dnn.hpp>

struct HandResult {
    bool detected = false;
    float confidence = 0.0f;
    float handedness = 0.0f; // 0 = left, 1 = right
    cv::Rect2f bbox;
    std::array<cv::Point3f, 21> landmarks; // x, y in image pixels; z relative to wrist
};

class HandTracker {
public:
    HandTracker(const std::string& palm_model_path,
                const std::string& hand_model_path,
                float palm_score_thresh = 0.55f,
                float hand_conf_thresh = 0.75f);

    // Runs palm detection if not locked, otherwise tracks via previous hand ROIs (up to 2 hands).
    std::vector<HandResult> update(const cv::Mat& bgr_frame);

    void reset_tracking() { prev_hands_.clear(); frame_counter_ = 0; }

private:
    struct PalmCandidate {
        cv::Rect2f bbox;
        std::array<cv::Point2f, 7> landmarks;
        float score = 0.0f;
    };

    void init_anchors();
    std::vector<PalmCandidate> detect_palms(const cv::Mat& bgr_frame, int max_hands = 2);
    bool estimate_hand(const cv::Mat& bgr_frame, const PalmCandidate& palm, HandResult& out_hand);
    PalmCandidate palm_from_hand(const HandResult& hand) const;

    cv::Mat crop_and_pad(const cv::Mat& image,
                         cv::Point2f& tl,
                         cv::Point2f& br,
                         bool for_rotation,
                         cv::Point2f& out_bias) const;

    cv::dnn::Net palm_net_;
    cv::dnn::Net hand_net_;
    float palm_score_thresh_;
    float hand_conf_thresh_;

    std::vector<cv::Point2f> anchors_;
    std::vector<HandResult> prev_hands_;
    int frame_counter_ = 0;
};
