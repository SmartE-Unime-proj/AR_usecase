#pragma once

// V4L2 capture of packed YUV422 frames (spec 14). Frames are dequeued without
// blocking and only the newest frame is retained (spec 15.4).

#include "capture/frame.hpp"

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <vector>

namespace btxr {

struct CameraRequest {
    std::string device;
    int width = 0;
    int height = 0;
    int fps = 0;
};

struct CameraMode {
    std::string pixel_format;  // "YUYV", "UYVY", "YVYU" or "VYUY"
    int width = 0;
    int height = 0;
    std::vector<double> frame_rates;  // Empty when the driver does not enumerate them.
    bool stepwise = false;            // Any size up to width x height may be requested.
};

struct CameraFormat {
    std::string pixel_format;
    int width = 0;
    int height = 0;
    double fps = 0.0;  // 0 when unknown.
    std::string card;
    std::string driver;
};

class V4l2Camera {
public:
    // Opens the device, negotiates a YUV422 mode and starts streaming.
    static std::expected<std::unique_ptr<V4l2Camera>, std::string> open(const CameraRequest& request);

    // Enumerates YUV422 modes without starting capture.
    static std::expected<std::vector<CameraMode>, std::string> list_modes(const std::string& device);

    ~V4l2Camera();
    V4l2Camera(const V4l2Camera&) = delete;
    V4l2Camera& operator=(const V4l2Camera&) = delete;

    // Drains all completed buffers and converts the newest one into `out`.
    // Returns true when a new frame was written, false when none is ready,
    // and an error when the device has failed.
    std::expected<bool, std::string> poll(GrayFrame& out);

    const CameraFormat& format() const { return format_; }

private:
    struct Buffer {
        void* start = nullptr;
        std::size_t length = 0;
    };

    V4l2Camera() = default;

    int fd_ = -1;
    bool streaming_ = false;
    std::vector<Buffer> buffers_;
    CameraFormat format_;
    std::uint32_t fourcc_ = 0;
    std::uint32_t bytes_per_line_ = 0;
    std::uint64_t sequence_ = 0;
};

} // namespace btxr
