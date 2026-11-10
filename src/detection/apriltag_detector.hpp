#pragma once

// Adapter around the AprilTag C library. Raw library structures stay inside
// apriltag_detector.cpp (spec 15.2).

#include "capture/frame.hpp"
#include "model/observation.hpp"

#include <expected>
#include <memory>
#include <string>
#include <vector>

namespace btxr {

struct DetectorSettings {
    std::string site_id;
    std::string family = "tag36h11";
    int threads = 2;
    double quad_decimate = 2.0;
    double quad_sigma = 0.0;
    bool refine_edges = true;
    int maximum_hamming = 1;
};

class AprilTagDetector {
public:
    static std::expected<std::unique_ptr<AprilTagDetector>, std::string>
    create(const DetectorSettings& settings);
    static std::vector<std::string> supported_families();

    ~AprilTagDetector();
    AprilTagDetector(const AprilTagDetector&) = delete;
    AprilTagDetector& operator=(const AprilTagDetector&) = delete;

    // Detects tags inside `roi_px` (clamped to the frame). Returned
    // coordinates are full-frame pixels. No confidence filtering is applied.
    std::vector<Observation> detect(const GrayFrame& frame, const Rect& roi_px);

private:
    struct Impl;
    explicit AprilTagDetector(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace btxr
