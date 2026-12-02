#include "hand_tracker.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <opencv2/imgproc.hpp>

namespace {
constexpr int kPalmInputSize = 192;
constexpr int kHandInputSize = 224;
constexpr float kPi = 3.14159265358979323846f;

cv::Mat make_rotation_matrix_2d(cv::Point2f center, double angle_deg) {
    const double rad = angle_deg * (static_cast<double>(kPi) / 180.0);
    const double alpha = std::cos(rad);
    const double beta = std::sin(rad);
    cv::Mat m(2, 3, CV_64F);
    m.at<double>(0, 0) = alpha;
    m.at<double>(0, 1) = beta;
    m.at<double>(0, 2) = (1.0 - alpha) * center.x - beta * center.y;
    m.at<double>(1, 0) = -beta;
    m.at<double>(1, 1) = alpha;
    m.at<double>(1, 2) = beta * center.x + (1.0 - alpha) * center.y;
    return m;
}

float rect_iou(const cv::Rect2f& a, const cv::Rect2f& b) {
    const float x1 = std::max(a.x, b.x);
    const float y1 = std::max(a.y, b.y);
    const float x2 = std::min(a.x + a.width, b.x + b.width);
    const float y2 = std::min(a.y + a.height, b.y + b.height);
    if (x2 <= x1 || y2 <= y1) return 0.0f;
    const float inter = (x2 - x1) * (y2 - y1);
    const float uni = a.area() + b.area() - inter;
    return uni > 1e-5f ? (inter / uni) : 0.0f;
}

cv::Mat make_nhwc_blob(const cv::Mat& rgb_f32) {
    CV_Assert(rgb_f32.type() == CV_32FC3 && rgb_f32.isContinuous());
    int sizes[4] = {1, rgb_f32.rows, rgb_f32.cols, 3};
    cv::Mat blob(4, sizes, CV_32F);
    std::memcpy(blob.ptr<float>(),
                rgb_f32.ptr<float>(),
                static_cast<size_t>(rgb_f32.rows) * rgb_f32.cols * 3 * sizeof(float));
    return blob;
}
} // namespace

HandTracker::HandTracker(const std::string& palm_model_path,
                         const std::string& hand_model_path,
                         float palm_score_thresh,
                         float hand_conf_thresh)
    : palm_score_thresh_(palm_score_thresh),
      hand_conf_thresh_(hand_conf_thresh) {
    palm_net_ = cv::dnn::readNetFromONNX(palm_model_path);
    palm_net_.setPreferableBackend(cv::dnn::DNN_BACKEND_OPENCV);

    hand_net_ = cv::dnn::readNetFromONNX(hand_model_path);
    hand_net_.setPreferableBackend(cv::dnn::DNN_BACKEND_OPENCV);

    init_anchors();
}

void HandTracker::init_anchors() {
    anchors_.clear();
    anchors_.reserve(2016);

    // 24x24 grid, 2 anchors per cell = 1152
    for (int y = 0; y < 24; ++y) {
        const float cy = (y + 0.5f) / 24.0f;
        for (int x = 0; x < 24; ++x) {
            const float cx = (x + 0.5f) / 24.0f;
            anchors_.emplace_back(cx, cy);
            anchors_.emplace_back(cx, cy);
        }
    }
    // 12x12 grid, 6 anchors per cell = 864
    for (int y = 0; y < 12; ++y) {
        const float cy = (y + 0.5f) / 12.0f;
        for (int x = 0; x < 12; ++x) {
            const float cx = (x + 0.5f) / 12.0f;
            for (int k = 0; k < 6; ++k) {
                anchors_.emplace_back(cx, cy);
            }
        }
    }
}

std::vector<HandResult> HandTracker::update(const cv::Mat& bgr_frame) {
    std::vector<HandResult> results;
    if (bgr_frame.empty()) {
        return results;
    }

    ++frame_counter_;

    // Fast path: track existing hands via their previous ROIs
    for (const auto& prev : prev_hands_) {
        PalmCandidate tracked_palm = palm_from_hand(prev);
        HandResult res;
        if (estimate_hand(bgr_frame, tracked_palm, res)) {
            // Avoid duplicate tracking of the exact same hand
            bool dup = false;
            for (const auto& existing : results) {
                if (rect_iou(existing.bbox, res.bbox) > 0.35f) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                results.push_back(std::move(res));
            }
        }
    }

    // Run palm detection when 0 hands are tracked, or every 10 frames when < 2 hands are tracked
    if (results.empty() || (results.size() < 2 && (frame_counter_ % 10 == 0))) {
        auto palms = detect_palms(bgr_frame, 2);
        for (const auto& palm : palms) {
            if (results.size() >= 2) break;
            bool overlaps = false;
            for (const auto& existing : results) {
                if (rect_iou(existing.bbox, palm.bbox) > 0.25f) {
                    overlaps = true;
                    break;
                }
            }
            if (overlaps) continue;

            HandResult res;
            if (estimate_hand(bgr_frame, palm, res)) {
                results.push_back(std::move(res));
            }
        }
    }

    prev_hands_ = results;
    return results;
}

std::vector<HandTracker::PalmCandidate> HandTracker::detect_palms(const cv::Mat& bgr_frame, int max_hands) {
    std::vector<PalmCandidate> palms;
    const float h = static_cast<float>(bgr_frame.rows);
    const float w = static_cast<float>(bgr_frame.cols);
    const float ratio = std::min(kPalmInputSize / h, kPalmInputSize / w);

    const int new_w = static_cast<int>(w * ratio);
    const int new_h = static_cast<int>(h * ratio);

    cv::Mat resized;
    cv::resize(bgr_frame, resized, cv::Size(new_w, new_h), 0, 0, cv::INTER_LINEAR);

    const int pad_w = kPalmInputSize - new_w;
    const int pad_h = kPalmInputSize - new_h;
    const int left = pad_w / 2;
    const int top = pad_h / 2;

    cv::Mat padded;
    cv::copyMakeBorder(resized, padded, top, pad_h - top, left, pad_w - left,
                       cv::BORDER_CONSTANT, cv::Scalar(0, 0, 0));

    cv::Mat rgb, rgb_f32;
    cv::cvtColor(padded, rgb, cv::COLOR_BGR2RGB);
    rgb.convertTo(rgb_f32, CV_32FC3, 1.0 / 255.0);

    cv::Mat input_blob = make_nhwc_blob(rgb_f32);
    palm_net_.setInput(input_blob);

    std::vector<cv::Mat> outputs;
    palm_net_.forward(outputs, palm_net_.getUnconnectedOutLayersNames());
    if (outputs.size() < 2) {
        return palms;
    }

    // Identify regressors [1, 2016, 18] and classifiers [1, 2016, 1]
    const cv::Mat* reg_mat = &outputs[0];
    const cv::Mat* cls_mat = &outputs[1];
    if (reg_mat->total() < cls_mat->total()) {
        std::swap(reg_mat, cls_mat);
    }

    const int num_anchors = static_cast<int>(anchors_.size());
    if (cls_mat->total() < static_cast<size_t>(num_anchors) ||
        reg_mat->total() < static_cast<size_t>(num_anchors * 18)) {
        return palms;
    }

    const float* reg_ptr = reg_mat->ptr<float>();
    const float* cls_ptr = cls_mat->ptr<float>();

    const float scale = std::max(w, h);
    const float pad_bias_x = left / ratio;
    const float pad_bias_y = top / ratio;

    std::vector<cv::Rect2d> boxes;
    std::vector<float> scores;
    std::vector<int> candidate_indices;

    for (int i = 0; i < num_anchors; ++i) {
        const float raw_score = std::clamp(cls_ptr[i], -30.0f, 30.0f);
        const float score = 1.0f / (1.0f + std::exp(-raw_score));
        if (score < palm_score_thresh_) {
            continue;
        }

        const float* r = reg_ptr + i * 18;
        const float cx = (r[0] / kPalmInputSize + anchors_[i].x) * scale - pad_bias_x;
        const float cy = (r[1] / kPalmInputSize + anchors_[i].y) * scale - pad_bias_y;
        const float bw = (r[2] / kPalmInputSize) * scale;
        const float bh = (r[3] / kPalmInputSize) * scale;

        boxes.emplace_back(cx - bw * 0.5f, cy - bh * 0.5f, bw, bh);
        scores.push_back(score);
        candidate_indices.push_back(i);
    }

    if (boxes.empty()) {
        return palms;
    }

    std::vector<int> keep;
    cv::dnn::NMSBoxes(boxes, scores, palm_score_thresh_, 0.3f, keep);
    if (keep.empty()) {
        return palms;
    }

    std::sort(keep.begin(), keep.end(), [&](int a, int b) {
        return scores[a] > scores[b];
    });

    const int count = std::min(max_hands, static_cast<int>(keep.size()));
    for (int idx = 0; idx < count; ++idx) {
        const int k = keep[idx];
        const int anchor_idx = candidate_indices[k];
        const float* r = reg_ptr + anchor_idx * 18;
        const auto& b = boxes[k];

        PalmCandidate palm;
        palm.bbox = cv::Rect2f(static_cast<float>(b.x), static_cast<float>(b.y),
                               static_cast<float>(b.width), static_cast<float>(b.height));
        palm.score = scores[k];

        for (int j = 0; j < 7; ++j) {
            const float lx = (r[4 + j * 2] / kPalmInputSize + anchors_[anchor_idx].x) * scale - pad_bias_x;
            const float ly = (r[4 + j * 2 + 1] / kPalmInputSize + anchors_[anchor_idx].y) * scale - pad_bias_y;
            palm.landmarks[j] = cv::Point2f(lx, ly);
        }
        palms.push_back(std::move(palm));
    }

    return palms;
}

cv::Mat HandTracker::crop_and_pad(const cv::Mat& image,
                                  cv::Point2f& tl,
                                  cv::Point2f& br,
                                  bool for_rotation,
                                  cv::Point2f& out_bias) const {
    const cv::Point2f wh = br - tl;
    const float shift_y = for_rotation ? 0.0f : -0.4f;
    const float enlarge = for_rotation ? 4.0f : 3.0f;

    tl.y += wh.y * shift_y;
    br.y += wh.y * shift_y;

    const cv::Point2f center = (tl + br) * 0.5f;
    const cv::Point2f half_size = (br - tl) * (enlarge * 0.5f);

    tl = center - half_size;
    br = center + half_size;

    const int x1 = std::clamp(static_cast<int>(tl.x), 0, image.cols);
    const int y1 = std::clamp(static_cast<int>(tl.y), 0, image.rows);
    const int x2 = std::clamp(static_cast<int>(br.x), 0, image.cols);
    const int y2 = std::clamp(static_cast<int>(br.y), 0, image.rows);

    tl = cv::Point2f(static_cast<float>(x1), static_cast<float>(y1));
    br = cv::Point2f(static_cast<float>(x2), static_cast<float>(y2));

    if (x2 <= x1 || y2 <= y1) {
        return cv::Mat();
    }

    cv::Mat cropped = image(cv::Rect(x1, y1, x2 - x1, y2 - y1));
    const int side_len = for_rotation
        ? static_cast<int>(std::hypot(static_cast<float>(cropped.cols), static_cast<float>(cropped.rows)))
        : std::max(cropped.cols, cropped.rows);

    if (side_len <= 0) {
        return cv::Mat();
    }

    const int pad_h = std::max(0, side_len - cropped.rows);
    const int pad_w = std::max(0, side_len - cropped.cols);
    const int left = pad_w / 2;
    const int top = pad_h / 2;

    cv::Mat padded;
    cv::copyMakeBorder(cropped, padded, top, pad_h - top, left, pad_w - left,
                       cv::BORDER_CONSTANT, cv::Scalar(0, 0, 0));

    out_bias = cv::Point2f(static_cast<float>(x1 - left), static_cast<float>(y1 - top));
    return padded;
}

bool HandTracker::estimate_hand(const cv::Mat& bgr_frame,
                                const PalmCandidate& palm,
                                HandResult& out_hand) {
    cv::Point2f tl(palm.bbox.x, palm.bbox.y);
    cv::Point2f br(palm.bbox.x + palm.bbox.width, palm.bbox.y + palm.bbox.height);
    cv::Point2f pad_bias(0.0f, 0.0f);

    cv::Mat pre_crop = crop_and_pad(bgr_frame, tl, br, true, pad_bias);
    if (pre_crop.empty()) {
        return false;
    }

    cv::Mat rgb_crop;
    cv::cvtColor(pre_crop, rgb_crop, cv::COLOR_BGR2RGB);

    const cv::Point2f p1 = palm.landmarks[0] - pad_bias; // wrist
    const cv::Point2f p2 = palm.landmarks[2] - pad_bias; // middle MCP

    float radians = kPi * 0.5f - std::atan2(-(p2.y - p1.y), p2.x - p1.x);
    radians = radians - 2.0f * kPi * std::floor((radians + kPi) / (2.0f * kPi));
    const double angle_deg = radians * (180.0 / kPi);

    const cv::Point2f center_palm = ((tl - pad_bias) + (br - pad_bias)) * 0.5f;
    cv::Mat rot_mat = make_rotation_matrix_2d(center_palm, angle_deg);

    cv::Mat rotated_img;
    cv::warpAffine(rgb_crop, rotated_img, rot_mat, rgb_crop.size());

    // Transform the 7 palm landmarks into rotated image coordinates
    const double* rm = rot_mat.ptr<double>();
    cv::Point2f rot_tl(1e9f, 1e9f), rot_br(-1e9f, -1e9f);
    for (int i = 0; i < 7; ++i) {
        const cv::Point2f pt = palm.landmarks[i] - pad_bias;
        const float rx = static_cast<float>(rm[0] * pt.x + rm[1] * pt.y + rm[2]);
        const float ry = static_cast<float>(rm[3] * pt.x + rm[4] * pt.y + rm[5]);
        rot_tl.x = std::min(rot_tl.x, rx);
        rot_tl.y = std::min(rot_tl.y, ry);
        rot_br.x = std::max(rot_br.x, rx);
        rot_br.y = std::max(rot_br.y, ry);
    }

    cv::Point2f unused_bias;
    cv::Mat hand_crop = crop_and_pad(rotated_img, rot_tl, rot_br, false, unused_bias);
    if (hand_crop.empty()) {
        return false;
    }

    cv::Mat resized, f32_img;
    cv::resize(hand_crop, resized, cv::Size(kHandInputSize, kHandInputSize), 0, 0, cv::INTER_AREA);
    resized.convertTo(f32_img, CV_32FC3, 1.0 / 255.0);

    cv::Mat input_blob = make_nhwc_blob(f32_img);
    hand_net_.setInput(input_blob);

    std::vector<cv::Mat> outputs;
    hand_net_.forward(outputs, hand_net_.getUnconnectedOutLayersNames());
    if (outputs.size() < 3) {
        return false;
    }

    // outputs: [0]=landmarks (1,63), [1]=conf (1,1), [2]=handedness (1,1), [3]=world (1,63)
    const float conf = outputs[1].ptr<float>()[0];
    if (conf < hand_conf_thresh_) {
        return false;
    }

    const float handedness = outputs[2].ptr<float>()[0];
    const float* lm_ptr = outputs[0].ptr<float>();

    const cv::Point2f wh_rot = rot_br - rot_tl;
    const float scale_factor = std::max(wh_rot.x, wh_rot.y) / static_cast<float>(kHandInputSize);

    // Inverse rotation for landmarks
    cv::Mat coords_rot = make_rotation_matrix_2d(cv::Point2f(0.0f, 0.0f), angle_deg);
    const double* crm = coords_rot.ptr<double>();

    // Inverse of rot_mat to map rotated crop center back to pre_crop coords
    const double r00 = rm[0], r01 = rm[1], t0 = rm[2];
    const double r10 = rm[3], r11 = rm[4], t1 = rm[5];
    const double inv_t0 = -(r00 * t0 + r10 * t1);
    const double inv_t1 = -(r01 * t0 + r11 * t1);

    const cv::Point2f rot_center = (rot_tl + rot_br) * 0.5f;
    const float orig_cx = static_cast<float>(r00 * rot_center.x + r10 * rot_center.y + inv_t0);
    const float orig_cy = static_cast<float>(r01 * rot_center.x + r11 * rot_center.y + inv_t1);

    float min_x = 1e9f, min_y = 1e9f, max_x = -1e9f, max_y = -1e9f;
    for (int i = 0; i < 21; ++i) {
        const float lx = (lm_ptr[i * 3] - kHandInputSize * 0.5f) * scale_factor;
        const float ly = (lm_ptr[i * 3 + 1] - kHandInputSize * 0.5f) * scale_factor;
        const float lz = lm_ptr[i * 3 + 2] * scale_factor;

        const float rx = static_cast<float>(lx * crm[0] + ly * crm[3]);
        const float ry = static_cast<float>(lx * crm[1] + ly * crm[4]);

        const float fx = rx + orig_cx + pad_bias.x;
        const float fy = ry + orig_cy + pad_bias.y;

        out_hand.landmarks[i] = cv::Point3f(fx, fy, lz);
        min_x = std::min(min_x, fx);
        min_y = std::min(min_y, fy);
        max_x = std::max(max_x, fx);
        max_y = std::max(max_y, fy);
    }

    // Shift & enlarge hand bbox for next-frame tracking
    const float bw = max_x - min_x;
    const float bh = max_y - min_y;
    const float cx = (min_x + max_x) * 0.5f;
    const float cy = (min_y + max_y) * 0.5f - 0.1f * bh;
    const float new_w = bw * 1.65f;
    const float new_h = bh * 1.65f;

    out_hand.bbox = cv::Rect2f(cx - new_w * 0.5f, cy - new_h * 0.5f, new_w, new_h);
    out_hand.confidence = conf;
    out_hand.handedness = handedness;
    out_hand.detected = true;

    return true;
}

HandTracker::PalmCandidate HandTracker::palm_from_hand(const HandResult& hand) const {
    PalmCandidate palm;
    palm.bbox = hand.bbox;
    palm.score = hand.confidence;
    constexpr int ids[7] = {0, 5, 9, 13, 17, 1, 2};
    for (int i = 0; i < 7; ++i) {
        const auto& pt = hand.landmarks[ids[i]];
        palm.landmarks[i] = cv::Point2f(pt.x, pt.y);
    }
    return palm;
}
