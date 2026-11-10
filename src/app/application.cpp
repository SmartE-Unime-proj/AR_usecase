#include "app/application.hpp"

#include "capture/v4l2_camera.hpp"
#include "detection/apriltag_detector.hpp"
#include "diagnostics/log.hpp"
#include "hud/hud_window.hpp"
#include "hud/renderer.hpp"

#include <chrono>
#include <cstdio>
#include <thread>

namespace btxr {
namespace {

using namespace std::chrono_literals;

constexpr auto kCameraStallTimeout = 5s;
constexpr auto kFatalDisplayTime = 3s;
constexpr auto kNotificationTime = 4s;
constexpr auto kLowConfidenceLogInterval = 1s;
constexpr auto kStatsInterval = 10s;
constexpr std::size_t kMaxNotifications = 3;

constexpr Color kErrorColor{1.0f, 0.35f, 0.30f, 1.0f};
constexpr Color kWarnColor{1.0f, 0.72f, 0.10f, 1.0f};

TrackerConfig tracker_config(const Config& c) {
    TrackerConfig t;
    t.confirmation_hits = c.detection.confirmation_hits;
    t.confirmation_window = c.detection.confirmation_window;
    t.track_expiry = Millis(c.detection.track_expiry_ms);
    t.lost_grace = Millis(c.detection.lost_grace_ms);
    t.maximum_active = c.detection.maximum_active_markers;
    t.smoothing_alpha = c.detection.position_smoothing_alpha;
    return t;
}

SelectionConfig selection_config(const Config& c) {
    return {Millis(c.selection.switch_delay_ms), c.selection.challenger_improvement_ratio,
            Millis(c.selection.dwell_ms)};
}

void log_mapping(std::string_view event, const MappingConfig& m) {
    log::info("calibration", event,
              {{"scale", m.scale}, {"offset_x", m.offset.x}, {"offset_y", m.offset.y}, {"flip_x", m.flip_x}});
}

} // namespace

Application::Application(Config config, ApplicationOptions options)
    : config_(std::move(config)), options_(options), tracker_(tracker_config(config_)),
      selection_(selection_config(config_)), mapping_(config_.mapping) {
    input_adapters_.push_back(&keyboard_);
}

// Out of line so that the adapter types are complete here.
Application::~Application() {
    renderer_.reset();
    window_.reset();
}

bool Application::initialize() {
    // The camera is initialized before the HUD so that a missing device fails
    // fast without flashing a window (spec 14.4).
    auto camera = V4l2Camera::open(
        {config_.camera.device, config_.camera.width, config_.camera.height, config_.camera.fps});
    if (!camera) {
        log::error("capture", "camera_open_failed",
                   {{"device", config_.camera.device}, {"error", camera.error()}});
        std::fprintf(stderr, "beasttagxr: %s\n", camera.error().c_str());
        return false;
    }
    camera_ = std::move(*camera);
    const CameraFormat& f = camera_->format();
    log::info("capture", "camera_opened",
              {{"device", config_.camera.device},
               {"card", f.card},
               {"driver", f.driver},
               {"pixel_format", f.pixel_format},
               {"width", f.width},
               {"height", f.height},
               {"fps", f.fps},
               {"requested_width", config_.camera.width},
               {"requested_height", config_.camera.height},
               {"requested_fps", config_.camera.fps}});
    if (f.width != config_.camera.width || f.height != config_.camera.height) {
        log::warn("capture", "camera_size_substituted",
                  {{"requested",
                    std::to_string(config_.camera.width) + "x" + std::to_string(config_.camera.height)},
                   {"actual", std::to_string(f.width) + "x" + std::to_string(f.height)}});
    }
    const Rect& roi = config_.camera.roi;
    roi_px_ = {roi.left * f.width, roi.top * f.height, roi.width * f.width, roi.height * f.height};
    char desc[192];
    std::snprintf(desc, sizeof desc, "camera %s %dx%d %s @ %.1f fps, roi %.0fx%.0f+%.0f+%.0f",
                  config_.camera.device.c_str(), f.width, f.height, f.pixel_format.c_str(), f.fps,
                  roi_px_.width, roi_px_.height, roi_px_.left, roi_px_.top);
    camera_description_ = desc;

    auto detector =
        AprilTagDetector::create({config_.site_id, config_.detection.family, config_.detection.threads,
                                  config_.detection.quad_decimate, config_.detection.quad_sigma,
                                  config_.detection.refine_edges, config_.detection.maximum_hamming});
    if (!detector) {
        log::error("detection", "detector_init_failed", {{"error", detector.error()}});
        std::fprintf(stderr, "beasttagxr: %s\n", detector.error().c_str());
        return false;
    }
    detector_ = std::move(*detector);
    log::info("detection", "detector_ready",
              {{"family", config_.detection.family},
               {"threads", config_.detection.threads},
               {"quad_decimate", config_.detection.quad_decimate},
               {"maximum_hamming", config_.detection.maximum_hamming},
               {"minimum_decision_margin", config_.detection.minimum_decision_margin}});

    auto window = HudWindow::create({"BeastTagXR", config_.hud.fullscreen, config_.hud.hide_cursor});
    if (!window) {
        log::error("hud", "window_failed", {{"error", window.error()}});
        std::fprintf(stderr, "beasttagxr: %s\n", window.error().c_str());
        return false;
    }
    window_ = std::move(*window);

    auto renderer = Renderer::create(config_.hud.font, config_.hud.ui_scale);
    if (!renderer) {
        log::error("hud", "renderer_failed", {{"error", renderer.error()}});
        std::fprintf(stderr, "beasttagxr: %s\n", renderer.error().c_str());
        return false;
    }
    renderer_ = std::move(*renderer);
    log::info("hud", "renderer_ready",
              {{"font", renderer_->font_path()},
               {"ui_scale", config_.hud.ui_scale},
               {"display", window_->display_name()}});
    return true;
}

int Application::run() {
    log::info("app", "startup", {{"site_id", config_.site_id}, {"camera", config_.camera.device}});
    if (!initialize()) {
        return 1;
    }
    const TimePoint now = Clock::now();
    last_frame_time_ = now;
    stats_since_ = now;
    if (options_.start_in_calibration) {
        enter_calibration(now);
    }
    loop();
    log_stats(Clock::now(), true);
    log::info("app", "shutdown", {{"exit_code", exit_code_}, {"frames_processed", total_frames_}});
    return exit_code_;
}

void Application::loop() {
    while (!quit_) {
        const TimePoint now = Clock::now();
        if (!window_->pump_events(keyboard_)) {
            log::info("app", "quit_requested");
            break;
        }
        handle_input(now);

        if (fatal_error_) {
            if (now >= fatal_deadline_) {
                exit_code_ = 1;
                break;
            }
        } else {
            poll_camera(now);
        }

        TrackerEvents expiry;
        tracker_.expire(now, expiry);
        log_tracker_events(expiry, false);
        update_selection(now);
        render(now);
        log_stats(now, false);

        if (!window_->has_vsync()) {
            // Without vsync, avoid spinning a core while waiting for frames.
            std::this_thread::sleep_for(5ms);
        }
    }
}

void Application::handle_input(TimePoint now) {
    std::vector<InputEvent> events;
    const InputMode mode = mode_ == AppMode::Hud ? InputMode::Hud : InputMode::Calibration;
    for (InputAdapter* adapter : input_adapters_) {
        adapter->collect(mode, events);
    }
    for (const InputEvent& ev : events) {
        // Events inappropriate for the active mode are ignored (spec 9.1).
        if (const auto* a = std::get_if<InputAction>(&ev); a && mode_ == AppMode::Hud) {
            handle_hud_action(*a, now);
        } else if (const auto* c = std::get_if<CalibrationAction>(&ev); c && mode_ == AppMode::Calibration) {
            handle_calibration_action(*c, now);
        }
    }
}

void Application::handle_hud_action(InputAction action, TimePoint now) {
    log::debug("input", "action", {{"action", to_string(action)}});
    switch (action) {
    case InputAction::Back:
        if (selection_.state().panel_open) {
            selection_.close_panel(now);
            log::info("selection", "panel_closed");
        }
        break;
    case InputAction::EnterCalibration:
        enter_calibration(now);
        break;
    case InputAction::ExitApplication:
        quit_ = true;
        break;
    case InputAction::Refresh:
    case InputAction::NextItem:
    case InputAction::PreviousItem:
    case InputAction::Activate:
        // Device data and actions arrive in later phases.
        break;
    }
}

void Application::enter_calibration(TimePoint now) {
    calibration_.emplace(mapping_);
    mode_ = AppMode::Calibration;
    frame_pending_preview_ = true;
    log_mapping("calibration_started", mapping_);
    notify("Calibration mode", now);
}

void Application::handle_calibration_action(CalibrationAction action, TimePoint now) {
    log::debug("input", "calibration_action", {{"action", to_string(action)}});
    switch (calibration_->apply(action)) {
    case CalibrationOutcome::Continue:
        return;
    case CalibrationOutcome::Accepted: {
        mapping_ = calibration_->working();
        log_mapping("calibration_accepted", mapping_);
        // Persistence is manual: print a fragment for the configuration file.
        std::string fragment = mapping_fragment_json(mapping_);
        std::fprintf(stdout, "%s\n", fragment.c_str());
        std::fflush(stdout);
        notify("Calibration applied (in memory; JSON printed to stdout)", now);
        break;
    }
    case CalibrationOutcome::Cancelled:
        log_mapping("calibration_cancelled", mapping_);
        notify("Calibration cancelled", now);
        break;
    }
    calibration_.reset();
    mode_ = AppMode::Hud;
}

void Application::poll_camera(TimePoint now) {
    auto result = camera_->poll(frame_);
    if (!result) {
        fail("Camera failure: " + result.error(), now);
        return;
    }
    if (*result) {
        last_frame_time_ = now;
        frame_pending_preview_ = true;
        process_frame(now);
    } else if (now - last_frame_time_ > kCameraStallTimeout) {
        fail("Camera stopped delivering frames", now);
    }
}

void Application::process_frame(TimePoint now) {
    const auto t0 = Clock::now();
    std::vector<Observation> observations = detector_->detect(frame_, roi_px_);
    const double detect_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    ++stats_frames_;
    ++total_frames_;
    stats_detect_ms_ += detect_ms;

    std::vector<Observation> accepted;
    accepted.reserve(observations.size());
    for (Observation& o : observations) {
        if (o.decision_margin >= config_.detection.minimum_decision_margin &&
            o.hamming <= config_.detection.maximum_hamming) {
            accepted.push_back(std::move(o));
            continue;
        }
        auto [it, inserted] = low_confidence_logged_.try_emplace(o.id.tag_id, now);
        if (inserted || now - it->second >= kLowConfidenceLogInterval) {
            it->second = now;
            log::info("detection", "low_confidence_detection",
                      {{"site_id", o.id.site_id},
                       {"family", o.id.family},
                       {"tag_id", o.id.tag_id},
                       {"decision_margin", o.decision_margin},
                       {"hamming", o.hamming},
                       {"frame", o.frame_sequence}});
        }
    }

    tracker_.set_retained(selection_.state().selected);
    log_tracker_events(tracker_.update(accepted, roi_px_, now), true);
}

void Application::log_tracker_events(const TrackerEvents& events, bool from_update) {
    for (const MarkerId& id : events.confirmed) {
        const Track* t = tracker_.find(id);
        log::info("detection", "marker_confirmed",
                  {{"site_id", id.site_id},
                   {"family", id.family},
                   {"tag_id", id.tag_id},
                   {"decision_margin", t ? t->decision_margin : 0.0},
                   {"hamming", t ? t->hamming : 0},
                   {"center_x", t ? t->center_px.x : 0.0},
                   {"center_y", t ? t->center_px.y : 0.0}});
    }
    for (const MarkerId& id : events.expired) {
        log::info("detection", "marker_expired",
                  {{"site_id", id.site_id}, {"family", id.family}, {"tag_id", id.tag_id}});
    }
    for (const MarkerId& id : events.displaced) {
        log::info("detection", "marker_displaced",
                  {{"site_id", id.site_id}, {"family", id.family}, {"tag_id", id.tag_id}});
    }
    // Expiry-only calls carry no capacity information. Warn once per episode.
    if (from_update) {
        if (events.capacity_exceeded && !capacity_exceeded_) {
            log::warn(
                "detection", "capacity_exceeded",
                {{"eligible", events.eligible_count}, {"maximum", config_.detection.maximum_active_markers}});
        }
        capacity_exceeded_ = events.capacity_exceeded;
    }
}

void Application::update_selection(TimePoint now) {
    std::vector<SelectionCandidate> candidates;
    for (const Track* t : tracker_.confirmed_tracks()) {
        candidates.push_back({t->id, center_distance(t->center_norm), t->present});
    }
    const std::optional<MarkerId> before = selection_.state().selected;
    const SelectionEvents ev = selection_.update(now, candidates);
    const SelectionState& s = selection_.state();
    tracker_.set_retained(s.selected);

    auto id_fields = [](const MarkerId& id) { return std::tuple{id.site_id, id.family, id.tag_id}; };
    if (ev.cleared && before) {
        auto [site, family, tag] = id_fields(*before);
        log::info("selection", "selection_cleared", {{"site_id", site}, {"family", family}, {"tag_id", tag}});
    }
    if (ev.selection_changed && s.selected) {
        auto [site, family, tag] = id_fields(*s.selected);
        log::info("selection", "selection_changed", {{"site_id", site}, {"family", family}, {"tag_id", tag}});
    }
    if (ev.panel_opened && s.selected) {
        auto [site, family, tag] = id_fields(*s.selected);
        log::info("selection", "panel_opened", {{"site_id", site}, {"family", family}, {"tag_id", tag}});
    }
    if (ev.became_lost && s.selected) {
        auto [site, family, tag] = id_fields(*s.selected);
        log::info("selection", "selection_lost", {{"site_id", site}, {"family", family}, {"tag_id", tag}});
    }
    if (ev.restored && s.selected) {
        auto [site, family, tag] = id_fields(*s.selected);
        log::info("selection", "selection_restored",
                  {{"site_id", site}, {"family", family}, {"tag_id", tag}});
    }
}

void Application::notify(std::string text, TimePoint now, Color color) {
    notifications_.push_back({std::move(text), color, now + kNotificationTime});
    while (notifications_.size() > kMaxNotifications) {
        notifications_.pop_front();
    }
}

void Application::fail(std::string message, TimePoint now) {
    log::error("capture", "camera_failure", {{"error", message}});
    std::fprintf(stderr, "beasttagxr: %s\n", message.c_str());
    fatal_error_ = std::move(message);
    fatal_deadline_ = now + kFatalDisplayTime;
}

void Application::render(TimePoint now) {
    std::erase_if(notifications_, [now](const Notification& n) { return n.expires <= now; });

    int w = 0, h = 0;
    window_->size_in_pixels(w, h);
    if (w <= 0 || h <= 0) {
        return;
    }

    if (mode_ == AppMode::Calibration && frame_pending_preview_ && !frame_.pixels.empty()) {
        renderer_->upload_preview(frame_, roi_px_);
        frame_pending_preview_ = false;
    }

    SceneInputs in;
    in.mode = mode_;
    in.background = config_.hud.background;
    in.mapping = calibration_ ? calibration_->working() : mapping_;
    in.roi_px = roi_px_;
    in.aspect = static_cast<double>(w) / h;
    in.tracks = tracker_.confirmed_tracks();
    in.selection = selection_.state();
    in.camera_description = camera_description_;
    for (const Notification& n : notifications_) {
        in.notifications.push_back({n.text, n.color});
    }
    if (fatal_error_) {
        in.global_status = SceneNotification{*fatal_error_, kErrorColor};
    } else if (now - last_frame_time_ > 1s) {
        in.global_status = SceneNotification{"Waiting for camera frames", kWarnColor};
    }

    renderer_->render(build_scene(in), w, h);
    window_->swap();
}

void Application::log_stats(TimePoint now, bool force) {
    const auto elapsed = now - stats_since_;
    if (!force && elapsed < kStatsInterval) {
        return;
    }
    const double seconds = std::chrono::duration<double>(elapsed).count();
    if (seconds > 0.0) {
        log::debug("app", "pipeline_stats",
                   {{"frames", stats_frames_},
                    {"fps", stats_frames_ / seconds},
                    {"mean_detect_ms", stats_frames_ ? stats_detect_ms_ / stats_frames_ : 0.0},
                    {"confirmed", tracker_.confirmed_tracks().size()}});
    }
    stats_since_ = now;
    stats_frames_ = 0;
    stats_detect_ms_ = 0.0;
}

} // namespace btxr
