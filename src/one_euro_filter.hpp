#pragma once

#include <cmath>
#include <algorithm>

// One-Euro Filter: adapts cutoff frequency based on signal speed.
// High smoothing when still (removes webcam jitter), low lag when moving fast.
class OneEuroFilter {
public:
    OneEuroFilter(double min_cutoff = 1.0, double beta = 0.05, double d_cutoff = 1.0)
        : min_cutoff_(min_cutoff), beta_(beta), d_cutoff_(d_cutoff) {}

    void reset() { initialized_ = false; }

    double filter(double value, double dt) {
        if (dt <= 1e-6) dt = 1e-3;
        if (!initialized_) {
            x_prev_ = value;
            dx_prev_ = 0.0;
            initialized_ = true;
            return value;
        }

        const double dx = (value - x_prev_) / dt;
        const double edx = low_pass(dx, dx_prev_, alpha(d_cutoff_, dt));
        dx_prev_ = edx;

        const double cutoff = min_cutoff_ + beta_ * std::abs(edx);
        const double filtered = low_pass(value, x_prev_, alpha(cutoff, dt));
        x_prev_ = filtered;
        return filtered;
    }

private:
    static double alpha(double cutoff, double dt) {
        const double tau = 1.0 / (2.0 * 3.14159265358979323846 * cutoff);
        return 1.0 / (1.0 + tau / dt);
    }

    static double low_pass(double x, double prev, double a) {
        return a * x + (1.0 - a) * prev;
    }

    double min_cutoff_;
    double beta_;
    double d_cutoff_;
    bool initialized_ = false;
    double x_prev_ = 0.0;
    double dx_prev_ = 0.0;
};
