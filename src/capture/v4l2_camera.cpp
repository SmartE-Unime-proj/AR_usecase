#include "capture/v4l2_camera.hpp"

#include "diagnostics/log.hpp"

#include <linux/videodev2.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <optional>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace btxr {
namespace {

constexpr int kBufferCount = 4;

// Packed YUV422 layouts, in order of preference. `luma_offset` is the byte
// offset of the first Y sample in each 4-byte macropixel.
struct Yuv422Layout {
    std::uint32_t fourcc;
    const char* name;
    int luma_offset;
};

constexpr Yuv422Layout kLayouts[] = {
    {V4L2_PIX_FMT_YUYV, "YUYV", 0},
    {V4L2_PIX_FMT_UYVY, "UYVY", 1},
    {V4L2_PIX_FMT_YVYU, "YVYU", 0},
    {V4L2_PIX_FMT_VYUY, "VYUY", 1},
};

const Yuv422Layout* find_layout(std::uint32_t fourcc) {
    for (const auto& l : kLayouts) {
        if (l.fourcc == fourcc)
            return &l;
    }
    return nullptr;
}

int xioctl(int fd, unsigned long request, void* arg) {
    int r;
    do {
        r = ::ioctl(fd, request, arg);
    } while (r == -1 && errno == EINTR);
    return r;
}

std::string errno_message(const std::string& what) {
    return what + ": " + std::strerror(errno);
}

struct Size {
    int width;
    int height;
    bool stepwise;
};

std::vector<Size> frame_sizes(int fd, std::uint32_t fourcc) {
    std::vector<Size> sizes;
    v4l2_frmsizeenum fs{};
    fs.pixel_format = fourcc;
    for (fs.index = 0; xioctl(fd, VIDIOC_ENUM_FRAMESIZES, &fs) == 0; ++fs.index) {
        if (fs.type == V4L2_FRMSIZE_TYPE_DISCRETE) {
            sizes.push_back(
                {static_cast<int>(fs.discrete.width), static_cast<int>(fs.discrete.height), false});
        } else {
            // Stepwise or continuous: report the maximum; any requested size
            // is passed to S_FMT, which adjusts it to the nearest supported.
            sizes.push_back(
                {static_cast<int>(fs.stepwise.max_width), static_cast<int>(fs.stepwise.max_height), true});
            break;
        }
    }
    return sizes;
}

std::vector<double> frame_rates(int fd, std::uint32_t fourcc, int width, int height) {
    std::vector<double> rates;
    v4l2_frmivalenum fi{};
    fi.pixel_format = fourcc;
    fi.width = static_cast<std::uint32_t>(width);
    fi.height = static_cast<std::uint32_t>(height);
    for (fi.index = 0; xioctl(fd, VIDIOC_ENUM_FRAMEINTERVALS, &fi) == 0; ++fi.index) {
        if (fi.type == V4L2_FRMIVAL_TYPE_DISCRETE && fi.discrete.numerator != 0) {
            rates.push_back(static_cast<double>(fi.discrete.denominator) / fi.discrete.numerator);
        } else {
            break;
        }
    }
    return rates;
}

std::vector<CameraMode> enumerate_modes(int fd) {
    std::vector<CameraMode> modes;
    v4l2_fmtdesc desc{};
    desc.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    for (desc.index = 0; xioctl(fd, VIDIOC_ENUM_FMT, &desc) == 0; ++desc.index) {
        const Yuv422Layout* layout = find_layout(desc.pixelformat);
        if (!layout)
            continue;
        for (Size s : frame_sizes(fd, desc.pixelformat)) {
            modes.push_back({layout->name, s.width, s.height,
                             frame_rates(fd, desc.pixelformat, s.width, s.height), s.stepwise});
        }
    }
    return modes;
}

std::uint32_t fourcc_of(const std::string& name) {
    for (const auto& l : kLayouts) {
        if (name == l.name)
            return l.fourcc;
    }
    return 0;
}

// Prefers the exact requested size (in layout preference order), otherwise
// the mode whose area is closest to the request.
std::optional<CameraMode> choose_mode(const std::vector<CameraMode>& modes, const CameraRequest& req) {
    if (modes.empty())
        return std::nullopt;
    for (const auto& layout : kLayouts) {
        for (const auto& m : modes) {
            if (m.pixel_format != layout.name)
                continue;
            if (m.width == req.width && m.height == req.height) {
                return m;
            }
            if (m.stepwise) {
                return CameraMode{m.pixel_format, req.width, req.height, {}, true};
            }
        }
    }
    const double want = static_cast<double>(req.width) * req.height;
    auto score = [&](const CameraMode& m) {
        const double area = static_cast<double>(m.width) * m.height;
        return std::tuple{std::abs(area - want), -area};
    };
    return *std::ranges::min_element(modes, {}, score);
}

int open_device(const std::string& path, std::string& error) {
    int fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        error = errno_message("cannot open " + path);
        return -1;
    }
    v4l2_capability cap{};
    if (xioctl(fd, VIDIOC_QUERYCAP, &cap) < 0) {
        error = errno_message(path + " is not a V4L2 device");
        ::close(fd);
        return -1;
    }
    std::uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
    if (!(caps & V4L2_CAP_VIDEO_CAPTURE) || !(caps & V4L2_CAP_STREAMING)) {
        error = path + " does not support streaming video capture";
        ::close(fd);
        return -1;
    }
    return fd;
}

} // namespace

std::expected<std::vector<CameraMode>, std::string> V4l2Camera::list_modes(const std::string& device) {
    std::string error;
    int fd = open_device(device, error);
    if (fd < 0)
        return std::unexpected(error);
    auto modes = enumerate_modes(fd);
    ::close(fd);
    return modes;
}

std::expected<std::unique_ptr<V4l2Camera>, std::string> V4l2Camera::open(const CameraRequest& req) {
    std::unique_ptr<V4l2Camera> cam(new V4l2Camera());
    std::string error;
    cam->fd_ = open_device(req.device, error);
    if (cam->fd_ < 0)
        return std::unexpected(error);
    const int fd = cam->fd_;

    v4l2_capability cap{};
    xioctl(fd, VIDIOC_QUERYCAP, &cap);
    cam->format_.card = reinterpret_cast<const char*>(cap.card);
    cam->format_.driver = reinterpret_cast<const char*>(cap.driver);

    auto mode = choose_mode(enumerate_modes(fd), req);
    if (!mode) {
        return std::unexpected(req.device + " offers no YUV422 capture format");
    }

    v4l2_format fmt{};
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = static_cast<std::uint32_t>(mode->width);
    fmt.fmt.pix.height = static_cast<std::uint32_t>(mode->height);
    fmt.fmt.pix.pixelformat = fourcc_of(mode->pixel_format);
    fmt.fmt.pix.field = V4L2_FIELD_NONE;
    if (xioctl(fd, VIDIOC_S_FMT, &fmt) < 0) {
        return std::unexpected(errno_message("VIDIOC_S_FMT failed"));
    }
    const Yuv422Layout* layout = find_layout(fmt.fmt.pix.pixelformat);
    if (!layout) {
        return std::unexpected("driver did not accept a YUV422 format");
    }
    cam->fourcc_ = fmt.fmt.pix.pixelformat;
    cam->format_.pixel_format = layout->name;
    cam->format_.width = static_cast<int>(fmt.fmt.pix.width);
    cam->format_.height = static_cast<int>(fmt.fmt.pix.height);
    cam->bytes_per_line_ = std::max<std::uint32_t>(fmt.fmt.pix.bytesperline, fmt.fmt.pix.width * 2);

    // Frame rate is best effort; drivers that do not support it keep defaults.
    v4l2_streamparm parm{};
    parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (req.fps > 0) {
        parm.parm.capture.timeperframe.numerator = 1;
        parm.parm.capture.timeperframe.denominator = static_cast<std::uint32_t>(req.fps);
        if (xioctl(fd, VIDIOC_S_PARM, &parm) < 0) {
            log::warn("capture", "frame_rate_not_set",
                      {{"requested_fps", req.fps}, {"error", std::strerror(errno)}});
        }
    }
    parm = {};
    parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(fd, VIDIOC_G_PARM, &parm) == 0 && parm.parm.capture.timeperframe.numerator != 0) {
        cam->format_.fps = static_cast<double>(parm.parm.capture.timeperframe.denominator) /
                           parm.parm.capture.timeperframe.numerator;
    }

    v4l2_requestbuffers rb{};
    rb.count = kBufferCount;
    rb.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    rb.memory = V4L2_MEMORY_MMAP;
    if (xioctl(fd, VIDIOC_REQBUFS, &rb) < 0 || rb.count < 2) {
        return std::unexpected(errno_message("cannot allocate capture buffers"));
    }
    for (std::uint32_t i = 0; i < rb.count; ++i) {
        v4l2_buffer b{};
        b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        b.memory = V4L2_MEMORY_MMAP;
        b.index = i;
        if (xioctl(fd, VIDIOC_QUERYBUF, &b) < 0) {
            return std::unexpected(errno_message("VIDIOC_QUERYBUF failed"));
        }
        void* p = ::mmap(nullptr, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, b.m.offset);
        if (p == MAP_FAILED) {
            return std::unexpected(errno_message("mmap of capture buffer failed"));
        }
        cam->buffers_.push_back({p, b.length});
        if (xioctl(fd, VIDIOC_QBUF, &b) < 0) {
            return std::unexpected(errno_message("VIDIOC_QBUF failed"));
        }
    }

    v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(fd, VIDIOC_STREAMON, &type) < 0) {
        return std::unexpected(errno_message("VIDIOC_STREAMON failed"));
    }
    cam->streaming_ = true;
    return cam;
}

V4l2Camera::~V4l2Camera() {
    if (streaming_) {
        v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        xioctl(fd_, VIDIOC_STREAMOFF, &type);
    }
    for (const Buffer& b : buffers_) {
        ::munmap(b.start, b.length);
    }
    if (fd_ >= 0) {
        ::close(fd_);
    }
}

std::expected<bool, std::string> V4l2Camera::poll(GrayFrame& out) {
    std::optional<v4l2_buffer> newest;
    // Bounded so that a device repeatedly reporting EIO cannot stall the loop.
    for (int attempt = 0; attempt < 4 * kBufferCount; ++attempt) {
        v4l2_buffer b{};
        b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        b.memory = V4L2_MEMORY_MMAP;
        if (xioctl(fd_, VIDIOC_DQBUF, &b) < 0) {
            if (errno == EAGAIN)
                break;
            if (errno == EIO)
                continue; // Transient; the buffer was requeued by the driver.
            return std::unexpected(errno_message("camera capture failed"));
        }
        if (b.flags & V4L2_BUF_FLAG_ERROR) {
            xioctl(fd_, VIDIOC_QBUF, &b);
            continue;
        }
        if (newest) {
            // Superseded: return it to the driver immediately.
            xioctl(fd_, VIDIOC_QBUF, &*newest);
        }
        newest = b;
    }
    if (!newest) {
        return false;
    }

    const int w = format_.width;
    const int h = format_.height;
    const std::size_t needed =
        static_cast<std::size_t>(bytes_per_line_) * (h - 1) + static_cast<std::size_t>(w) * 2;
    const Buffer& buf = buffers_.at(newest->index);
    const bool complete = newest->bytesused >= needed && buf.length >= needed;
    if (complete) {
        const int luma = find_layout(fourcc_)->luma_offset;
        out.width = w;
        out.height = h;
        out.pixels.resize(static_cast<std::size_t>(w) * h);
        const auto* src = static_cast<const std::uint8_t*>(buf.start);
        for (int y = 0; y < h; ++y) {
            const std::uint8_t* row = src + static_cast<std::size_t>(y) * bytes_per_line_ + luma;
            std::uint8_t* dst = out.pixels.data() + static_cast<std::size_t>(y) * w;
            for (int x = 0; x < w; ++x) {
                dst[x] = row[static_cast<std::size_t>(x) * 2];
            }
        }
        out.sequence = ++sequence_;
        // Monotonic V4L2 timestamps share steady_clock's epoch on Linux.
        if ((newest->flags & V4L2_BUF_FLAG_TIMESTAMP_MASK) == V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC) {
            auto ts = std::chrono::seconds(newest->timestamp.tv_sec) +
                      std::chrono::microseconds(newest->timestamp.tv_usec);
            out.capture_time = TimePoint(std::chrono::duration_cast<Clock::duration>(ts));
        } else {
            out.capture_time = Clock::now();
        }
    }
    if (xioctl(fd_, VIDIOC_QBUF, &*newest) < 0) {
        return std::unexpected(errno_message("camera buffer requeue failed"));
    }
    return complete;
}

} // namespace btxr
