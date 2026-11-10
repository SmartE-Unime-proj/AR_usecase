#include "detection/apriltag_detector.hpp"

#include <apriltag.h>
#include <tag16h5.h>
#include <tag25h9.h>
#include <tag36h11.h>
#include <tagStandard41h12.h>

#include <algorithm>
#include <cmath>

namespace btxr {
namespace {

struct FamilyEntry {
    const char* name;
    apriltag_family_t* (*create)();
    void (*destroy)(apriltag_family_t*);
};

constexpr FamilyEntry kFamilies[] = {
    {"tag36h11", tag36h11_create, tag36h11_destroy},
    {"tag25h9", tag25h9_create, tag25h9_destroy},
    {"tag16h5", tag16h5_create, tag16h5_destroy},
    {"tagStandard41h12", tagStandard41h12_create, tagStandard41h12_destroy},
};

} // namespace

struct AprilTagDetector::Impl {
    std::string site_id;
    const FamilyEntry* entry = nullptr;
    apriltag_family_t* family = nullptr;
    apriltag_detector_t* detector = nullptr;

    ~Impl() {
        if (detector) {
            apriltag_detector_destroy(detector);
        }
        if (family) {
            entry->destroy(family);
        }
    }
};

std::vector<std::string> AprilTagDetector::supported_families() {
    std::vector<std::string> names;
    for (const auto& f : kFamilies)
        names.emplace_back(f.name);
    return names;
}

std::expected<std::unique_ptr<AprilTagDetector>, std::string>
AprilTagDetector::create(const DetectorSettings& s) {
    auto impl = std::make_unique<Impl>();
    impl->site_id = s.site_id;
    for (const auto& f : kFamilies) {
        if (s.family == f.name)
            impl->entry = &f;
    }
    if (!impl->entry) {
        return std::unexpected("unsupported tag family '" + s.family + "'");
    }
    impl->family = impl->entry->create();
    impl->detector = apriltag_detector_create();
    if (!impl->family || !impl->detector) {
        return std::unexpected(std::string("cannot create AprilTag detector"));
    }
    // Correcting more bits costs memory and raises false positives; the
    // library supports at most two.
    apriltag_detector_add_family_bits(impl->detector, impl->family, std::clamp(s.maximum_hamming, 0, 2));
    impl->detector->nthreads = std::max(1, s.threads);
    impl->detector->quad_decimate = static_cast<float>(s.quad_decimate);
    impl->detector->quad_sigma = static_cast<float>(s.quad_sigma);
    impl->detector->refine_edges = s.refine_edges;
    impl->detector->decode_sharpening = 0.25;
    return std::unique_ptr<AprilTagDetector>(new AprilTagDetector(std::move(impl)));
}

AprilTagDetector::AprilTagDetector(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
AprilTagDetector::~AprilTagDetector() = default;

std::vector<Observation> AprilTagDetector::detect(const GrayFrame& frame, const Rect& roi_px) {
    std::vector<Observation> out;
    const int x0 = std::clamp(static_cast<int>(std::floor(roi_px.left)), 0, frame.width);
    const int y0 = std::clamp(static_cast<int>(std::floor(roi_px.top)), 0, frame.height);
    const int x1 = std::clamp(static_cast<int>(std::ceil(roi_px.right())), x0, frame.width);
    const int y1 = std::clamp(static_cast<int>(std::ceil(roi_px.bottom())), y0, frame.height);
    if (x1 - x0 < 16 || y1 - y0 < 16) {
        return out;
    }

    // A view into the ROI; the detector only reads the buffer.
    image_u8_t view{
        .width = x1 - x0,
        .height = y1 - y0,
        .stride = frame.width,
        .buf =
            const_cast<std::uint8_t*>(frame.pixels.data()) + static_cast<std::size_t>(y0) * frame.width + x0,
    };

    zarray_t* detections = apriltag_detector_detect(impl_->detector, &view);
    const int n = zarray_size(detections);
    out.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        apriltag_detection_t* d = nullptr;
        zarray_get(detections, i, &d);
        Observation o;
        o.id = {impl_->site_id, impl_->entry->name, d->id};
        o.center = {d->c[0] + x0, d->c[1] + y0};
        for (int k = 0; k < 4; ++k) {
            o.corners[static_cast<std::size_t>(k)] = {d->p[k][0] + x0, d->p[k][1] + y0};
        }
        o.hamming = d->hamming;
        o.decision_margin = d->decision_margin;
        o.frame_sequence = frame.sequence;
        o.capture_time = frame.capture_time;
        out.push_back(std::move(o));
    }
    apriltag_detections_destroy(detections);
    return out;
}

} // namespace btxr
