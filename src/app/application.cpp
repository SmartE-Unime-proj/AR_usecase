#include "app/application.hpp"

#include "actions/controls.hpp"
#include "actions/uuid.hpp"
#include "capture/v4l2_camera.hpp"
#include "detection/apriltag_detector.hpp"
#include "diagnostics/log.hpp"
#include "hud/hud_window.hpp"
#include "hud/renderer.hpp"
#include "network/endpoint.hpp"
#include "network/http_client.hpp"
#include "network/network_worker.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <random>
#include <thread>
#include <utility>

#ifndef BTXR_VERSION
#define BTXR_VERSION "unknown"
#endif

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
constexpr Color kOkColor{0.30f, 0.85f, 0.40f, 1.0f};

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

std::string_view severity_name(Severity s) {
    switch (s) {
    case Severity::Normal:
        return "normal";
    case Severity::Info:
        return "info";
    case Severity::Warning:
        return "warning";
    case Severity::Critical:
        return "critical";
    case Severity::Unknown:
        break;
    }
    return "unknown";
}

// A fresh idempotency key (spec 11.6). The core formats it; the shell
// supplies the wall clock and the randomness.
std::string new_client_request_id() {
    const auto unix_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::system_clock::now().time_since_epoch())
                             .count();
    std::random_device rd;
    std::array<std::uint8_t, 10> random{};
    for (std::uint8_t& b : random) {
        b = static_cast<std::uint8_t>(rd());
    }
    return format_uuid_v7(static_cast<std::uint64_t>(unix_ms), random);
}

Color completion_color(WriteState state) {
    switch (state) {
    case WriteState::Succeeded:
        return kOkColor;
    case WriteState::Failed:
        return kErrorColor;
    case WriteState::Pending:
    case WriteState::Unknown:
        break;
    }
    return kWarnColor;
}

void log_mapping(std::string_view event, const MappingConfig& m) {
    log::info("calibration", event,
              {{"scale", m.scale},
               {"offset_x", m.offset.x},
               {"offset_y", m.offset.y},
               {"flip_x", m.flip_x},
               {"safe_left", m.safe_area.left},
               {"safe_top", m.safe_area.top},
               {"safe_width", m.safe_area.width},
               {"safe_height", m.safe_area.height}});
}

DirectoryConfig directory_config(const Config& c) {
    DirectoryConfig d;
    // Short IDs come from the configuration until the service has them (D-113).
    for (const auto& [site, tags] : c.network.s4t_markers) {
        for (const auto& [tag, uuid] : tags) {
            d.static_bindings[MarkerId{site, c.detection.family, tag}] = uuid;
        }
    }
    d.lookup_unmapped = c.network.s4t_short_id_lookup;
    d.poll_interval = Millis{c.network.s4t_poll_interval_ms};
    return d;
}

AuthSessionConfig auth_session_config(const Config& c) {
    AuthSessionConfig a;
    a.relogin_margin = Millis{std::int64_t{c.network.keystone.relogin_margin_s} * 1000};
    return a;
}

} // namespace

Application::Application(Config config, ApplicationOptions options)
    : config_(std::move(config)), options_(std::move(options)), tracker_(tracker_config(config_)),
      selection_(selection_config(config_)),
      directory_(directory_config(config_), options_.credentials.has_value()),
      health_(HealthConfig{Millis{config_.network.health_interval_ms}}),
      auth_(auth_session_config(config_), options_.credentials.has_value()), mapping_(config_.mapping),
      camera_feed_(config_.hud.camera_feed) {
    input_adapters_.push_back(&keyboard_);
}

// Out of line so that the adapter types are complete here.
Application::~Application() {
    network_.reset();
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

    auto renderer = Renderer::create(config_.hud.font, config_.hud.fallback_font, config_.hud.ui_scale);
    if (!renderer) {
        log::error("hud", "renderer_failed", {{"error", renderer.error()}});
        std::fprintf(stderr, "beasttagxr: %s\n", renderer.error().c_str());
        return false;
    }
    renderer_ = std::move(*renderer);
    log::info("hud", "renderer_ready",
              {{"font", renderer_->font_path()},
               {"fallback_font", renderer_->fallback_font_path()},
               {"ui_scale", config_.hud.ui_scale},
               {"display", window_->display_name()}});

    return start_network();
}

// The HTTP clients and the worker (spec 11, 12; D-106, D-107).
bool Application::start_network() {
    // Without a token or credentials the HUD runs unauthenticated and sends
    // no requests (spec 12.1).
    if (!options_.credentials.has_value()) {
        log::warn("network", "network_disabled", {{"reason", "no_credentials"}});
        return true;
    }
    auto endpoint = check_transport_policy(config_.network);
    if (!endpoint) {
        // validate() already enforces this; kept as a guard.
        log::error("network", "endpoint_rejected", {{"error", endpoint.error()}});
        return false;
    }
    HttpClientConfig http{*endpoint, config_.network.request_timeout_ms,
                          static_cast<std::size_t>(config_.network.maximum_response_bytes),
                          config_.network.verify_certificate, "BeastTagXR/" BTXR_VERSION};
    auto auth_endpoint = check_auth_url_policy(config_.network);
    if (!auth_endpoint) {
        log::error("network", "endpoint_rejected", {{"error", auth_endpoint.error()}});
        return false;
    }
    HttpClientConfig auth = http;
    auth.endpoint = *auth_endpoint;
    auth.token_header = TokenHeader::None;
    auth.capture_subject_token = true;
    auto auth_client = HttpClient::create(auth, {});
    if (!auth_client) {
        log::error("network", "http_client_failed", {{"error", auth_client.error()}});
        std::fprintf(stderr, "beasttagxr: %s\n", auth_client.error().c_str());
        return false;
    }
    auto client = HttpClient::create(http, {});
    if (!client) {
        log::error("network", "http_client_failed", {{"error", client.error()}});
        std::fprintf(stderr, "beasttagxr: %s\n", client.error().c_str());
        return false;
    }
    // The worker keeps the only copy of the credentials.
    network_ = std::make_unique<NetworkWorker>(std::move(*client), std::move(*auth_client),
                                               std::exchange(options_.credentials, std::nullopt));
    log::info("network", "network_ready",
              {{"base_url", config_.network.base_url},
               {"auth_url", config_.network.auth_url},
               {"development_mode", config_.network.development_mode},
               {"verify_certificate", config_.network.verify_certificate},
               {"request_timeout_ms", config_.network.request_timeout_ms},
               {"mapped_markers", directory_config(config_).static_bindings.size()},
               {"short_id_lookup", config_.network.s4t_short_id_lookup}});
    return true;
}

int Application::run() {
    log::info(
        "app", "startup",
        {{"site_id", config_.site_id}, {"camera", config_.camera.device}, {"camera_feed", camera_feed_}});
    if (!initialize()) {
        return 1;
    }
    const TimePoint now = Clock::now();
    last_frame_time_ = now;
    stats_since_ = now;
    start_time_ = now;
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
        sync_devices(now);
        sync_controls();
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
        // Closing the panel discards every draft and ends the edit lock
        // (spec 8.6, 10.3).
        if (selection_.state().panel_open) {
            const bool drafts = controls_.has_drafts();
            selection_.close_panel(now);
            controls_.reset();
            selection_.hold(false);
            log::info("selection", "panel_closed", {{"drafts_discarded", drafts}});
        }
        break;
    case InputAction::EnterCalibration:
        enter_calibration(now);
        break;
    case InputAction::ToggleCameraFeed:
        camera_feed_ = !camera_feed_;
        frame_pending_preview_ = true;
        log::info("hud", "camera_feed_toggled", {{"enabled", camera_feed_}});
        notify(camera_feed_ ? "Camera feed on" : "Camera feed off", now);
        break;
    case InputAction::ExitApplication:
        quit_ = true;
        break;
    case InputAction::Refresh:
        refresh_selected(now);
        break;
    // The controls belong to the open panel; without one these do nothing.
    case InputAction::NextItem:
        controls_.next();
        break;
    case InputAction::PreviousItem:
        controls_.previous();
        break;
    case InputAction::IncreaseValue:
        adjust_highlighted(+1, false, now);
        break;
    case InputAction::DecreaseValue:
        adjust_highlighted(-1, false, now);
        break;
    case InputAction::IncreaseValueLarge:
        adjust_highlighted(+1, true, now);
        break;
    case InputAction::DecreaseValueLarge:
        adjust_highlighted(-1, true, now);
        break;
    case InputAction::Activate:
        send_draft(now);
        break;
    case InputAction::Withdraw:
        withdraw_highlighted(now);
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

void Application::sync_devices(TimePoint now) {
    if (network_) {
        for (const ApiResult& result : network_->take_results()) {
            handle_result(result, now);
        }
    }
    for (const Track* t : tracker_.confirmed_tracks()) {
        directory_.want(t->id, now);
    }
    // Follows a change on the selected twin until it settles (D-114).
    if (const std::optional<MarkerId>& selected = selection_.state().selected;
        selected && directory_.poll(*selected, now)) {
        log::debug("network", "refresh_requested",
                   {{"site_id", selected->site_id},
                    {"family", selected->family},
                    {"tag_id", selected->tag_id},
                    {"reason", "converging"}});
    }
    submit_requests(now);
}

void Application::submit_requests(TimePoint now) {
    std::vector<ApiRequest> requests;
    if (network_) {
        // A login goes first: the worker is first-in, first-out, so every
        // request queued after it carries the new token.
        if (auto login = auth_.due(now)) {
            requests.push_back(std::move(*login));
        }
        directory_.set_auth(auth_.state()); // due() notices an expired token.
    }
    std::ranges::move(writer_.take_requests(), std::back_inserter(requests));
    std::ranges::move(directory_.take_requests(), std::back_inserter(requests));
    if (network_) {
        if (auto probe = health_.due(now)) {
            requests.push_back(std::move(*probe));
        }
    }
    for (ApiRequest& request : requests) {
        if (request.kind == ApiRequestKind::InvokeAction) {
            log_action_requested(request);
        }
        const std::string path = request_path(request);
        const std::uint64_t id = request.id;
        const std::string_view kind = to_string(request.kind);
        if (network_ && network_->submit(request)) {
            log::debug("network", "request_queued", {{"request_id", id}, {"kind", kind}, {"path", path}});
            continue;
        }
        log::warn("network", "request_rejected",
                  {{"request_id", id},
                   {"kind", kind},
                   {"path", path},
                   {"rejected_total", network_ ? network_->rejected_count() : 0}});
        handle_result(local_failure(request, FailureKind::QueueFull, "Request queue full"), now);
    }
}

void Application::handle_result(const ApiResult& result, TimePoint now) {
    if (result.kind == ApiRequestKind::Health) {
        handle_health_result(result, now);
        return;
    }
    if (result.kind == ApiRequestKind::InvokeAction) {
        handle_action_result(result, now);
        return;
    }
    if (result.kind == ApiRequestKind::Login) {
        handle_login_result(result, now);
        return;
    }
    const DirectoryUpdate update = directory_.apply(result, now);
    const MarkerId& m = result.marker;
    if (const auto* binding = std::get_if<MarkerBinding>(&result.outcome)) {
        log::info("network", "marker_resolved",
                  {{"site_id", m.site_id},
                   {"family", m.family},
                   {"tag_id", m.tag_id},
                   {"device_id", binding->device_id},
                   {"binding_version", binding->binding_version},
                   {"latency_ms", result.latency_ms}});
    } else if (const auto* device = std::get_if<Device>(&result.outcome)) {
        const auto invalid =
            std::ranges::count_if(device->fields, [](const DeviceField& f) { return !f.valid(); });
        log::info("network", "device_loaded",
                  {{"device_id", device->device_id},
                   {"version", device->version},
                   {"name", device->name.value_or("")},
                   {"status_code", device->status.code},
                   {"severity", severity_name(device->status.severity)},
                   {"fields", device->fields.size()},
                   {"invalid_fields", invalid},
                   {"hidden_fields", device->hidden_fields},
                   {"controls", device->controls.size()},
                   {"can_write", device->can_write},
                   {"latency_ms", result.latency_ms}});
        for (const DeviceField& f : device->fields) {
            if (!f.valid()) {
                log::warn("network", "field_invalid",
                          {{"device_id", device->device_id},
                           {"field_id", f.id},
                           {"reason", f.invalid_reason.value_or("")}});
            }
        }
    } else if (const ApiFailure* f = result.failure()) {
        log::warn("network", "request_failed",
                  {{"request_id", result.request_id},
                   {"kind", to_string(result.kind)},
                   {"site_id", m.site_id},
                   {"family", m.family},
                   {"tag_id", m.tag_id},
                   {"device_id", result.device_id},
                   {"failure", to_string(f->kind)},
                   {"http_status", f->http_status},
                   {"message", f->message},
                   {"detail", f->detail},
                   {"transient", f->transient},
                   {"latency_ms", result.latency_ms}});
    }

    if (update.stale) {
        log::debug("network", "stale_result_ignored", {{"request_id", result.request_id}});
    }
    handle_auth_update(update, result, now);
    if (update.refresh_failed) {
        const ApiFailure* f = result.failure();
        notify("Refresh failed: " + (f ? f->message : std::string("unknown error")), now, kWarnColor);
    }
}

// Only state changes are logged at info level, so a service that stays down
// does not flood the log with one warning per probe.
void Application::handle_health_result(const ApiResult& result, TimePoint now) {
    const ServerState before = health_.state(now, directory_.auth());
    health_.apply(result, now);
    const ApiFailure* f = result.failure();
    if (f && f->kind == FailureKind::Unauthenticated) {
        // The directory owns authentication: a probe's 401 hides device data
        // and stops requests like any other 401 (spec 12.2).
        handle_auth_update(directory_.apply(result, now), result, now);
    }
    const ServerState after = health_.state(now, directory_.auth());
    const bool changed = after != before;
    log::write(changed ? log::Level::Info : log::Level::Debug, "network",
               changed ? "server_state_changed" : "health_checked",
               {{"request_id", result.request_id},
                {"state", to_string(after)},
                {"failure", f ? to_string(f->kind) : ""},
                {"http_status", f ? f->http_status : result.http_status},
                {"detail", f ? f->detail : ""},
                {"latency_ms", result.latency_ms}});
}

// Audit record (spec 19.2), then the result for the user, then a refresh:
// the twin changed or may have changed.
void Application::handle_action_result(const ApiResult& result, TimePoint now) {
    const std::string requested_at =
        action_sent_at_.contains(result.request_id) ? action_sent_at_[result.request_id] : std::string();
    action_sent_at_.erase(result.request_id);
    const std::optional<WriteCompletion> c = writer_.apply(result, now);
    if (!c) {
        log::debug("network", "stale_result_ignored", {{"request_id", result.request_id}});
        return;
    }
    const ApiFailure* f = result.failure();
    const ActionInvocation& inv = c->invocation;
    log::write(c->state == WriteState::Succeeded ? log::Level::Info : log::Level::Warn, "action",
               "action_completed",
               {{"request_id", result.request_id},
                {"subject", options_.token_subject},
                {"device_id", inv.device_id},
                {"device_name", c->device_name},
                {"operation", inv.withdraw() ? "withdraw" : "set"},
                {"property", inv.property},
                {"value", inv.value ? format_value(*inv.value, "") : ""},
                {"client_request_id", inv.client_request_id},
                {"site_id", inv.marker.site_id},
                {"family", inv.marker.family},
                {"tag_id", inv.marker.tag_id},
                {"device_version", inv.device_version},
                {"requested_at", requested_at},
                {"outcome", to_string(c->state)},
                {"http_status", f ? f->http_status : result.http_status},
                {"correlation_id", c->correlation_id},
                {"failure", f ? to_string(f->kind) : ""},
                {"detail", f ? f->detail : ""},
                {"latency_ms", result.latency_ms}});

    // An accepted write drops its draft, unless the draft has moved on since
    // (spec 10.3). After a failure the draft stays, so Enter repeats it.
    if (c->state == WriteState::Succeeded && inv.value && controls_.device_id() == inv.device_id) {
        if (const FieldValue* draft = controls_.draft(inv.property);
            draft && same_value(*draft, *inv.value)) {
            controls_.drop_draft(inv.property);
            selection_.hold(controls_.has_drafts());
        }
    }
    if (f && f->kind == FailureKind::Unauthenticated) {
        handle_auth_update(directory_.apply(result, now), result, now);
        if (directory_.auth() != AuthState::Rejected) {
            notify(c->device_name + ": " + inv.label + " - not sent, logging in again", now, kWarnColor);
        }
        return;
    }
    // Names the original twin, which may no longer be selected (spec 11.7).
    notify(c->device_name + ": " + inv.label + " - " + c->text(), now, completion_color(c->state));
    if (directory_.refresh(inv.marker, now)) {
        log::info("network", "refresh_requested",
                  {{"site_id", inv.marker.site_id},
                   {"family", inv.marker.family},
                   {"tag_id", inv.marker.tag_id},
                   {"reason", "action_completed"}});
        submit_requests(now);
    }
}

// The open panel's live twin and its highlighted control. Writes also need
// the tag in view (`needs_present`); editing a draft does not.
std::optional<Application::SelectedTwin> Application::selected_twin(TimePoint now, bool needs_present) {
    const SelectionState& s = selection_.state();
    const std::optional<std::size_t> index = controls_.highlighted();
    if (!s.selected || !s.panel_open || !index) {
        return std::nullopt;
    }
    const DeviceView view = directory_.view(*s.selected);
    if (view.state != DeviceViewState::Live || *index >= view.device->controls.size()) {
        return std::nullopt;
    }
    if (needs_present && s.lost) {
        notify("Tag lost: not sent", now, kWarnColor);
        return std::nullopt;
    }
    return SelectedTwin{*s.selected, view.device, &view.device->controls[*index]};
}

// Left/Right (spec 10.2): edit the highlighted control's draft. Any draft
// holds the selection (spec 8.6).
void Application::adjust_highlighted(int direction, bool large, TimePoint now) {
    const auto twin = selected_twin(now, false);
    if (!twin) {
        return;
    }
    const Edit e = controls_.adjust(*twin->device, direction, large);
    if (e.outcome == EditOutcome::ReadOnlyTwin || e.outcome == EditOutcome::NotEditable) {
        notify(twin->control->label + ": " + e.reason, now, kWarnColor);
    }
    selection_.hold(controls_.has_drafts());
}

// Explicit activation only (spec 8.3, 10.3): Enter sends the highlighted
// control's draft. Without a draft it does nothing.
void Application::send_draft(TimePoint now) {
    const auto twin = selected_twin(now, false);
    if (!twin || !controls_.draft(twin->control->property)) {
        return;
    }
    const FieldValue value = *controls_.draft(twin->control->property);
    if (selection_.state().lost) {
        notify("Tag lost: not sent", now, kWarnColor);
        return;
    }
    const Submission sub =
        writer_.set(twin->marker, *twin->device, *twin->control, value, new_client_request_id(), now);
    switch (sub.result) {
    case SubmitResult::Busy:
        notify(twin->control->label + ": still waiting for the last request", now, kWarnColor);
        return;
    case SubmitResult::Refused:
        notify(twin->control->label + ": " + sub.reason, now, kWarnColor);
        return;
    case SubmitResult::Retried:
        notify("Retrying with the same request id", now, kWarnColor);
        break;
    case SubmitResult::Sent:
        break;
    }
    submit_requests(now);
}

// Delete (spec 10.3): withdraw the highlighted control's desired value.
void Application::withdraw_highlighted(TimePoint now) {
    const auto twin = selected_twin(now, true);
    if (!twin) {
        return;
    }
    const Submission sub =
        writer_.withdraw(twin->marker, *twin->device, *twin->control, new_client_request_id(), now);
    switch (sub.result) {
    case SubmitResult::Busy:
        notify(twin->control->label + ": still waiting for the last request", now, kWarnColor);
        return;
    case SubmitResult::Refused:
        notify(twin->control->label + ": " + sub.reason, now, kWarnColor);
        return;
    case SubmitResult::Retried:
        notify("Retrying with the same request id", now, kWarnColor);
        break;
    case SubmitResult::Sent:
        break;
    }
    controls_.drop_draft(twin->control->property);
    selection_.hold(controls_.has_drafts());
    submit_requests(now);
}

void Application::log_action_requested(const ApiRequest& request) {
    if (!request.invocation) {
        return;
    }
    const ActionInvocation& inv = *request.invocation;
    const DeviceView view = directory_.view(inv.marker);
    std::string requested_at = log::utc_timestamp();
    log::info("action", "action_requested",
              {{"request_id", request.id},
               {"subject", options_.token_subject},
               {"device_id", inv.device_id},
               {"device_name", view.device ? view.device->name.value_or("") : ""},
               {"operation", inv.withdraw() ? "withdraw" : "set"},
               {"property", inv.property},
               {"value", inv.value ? format_value(*inv.value, "") : ""},
               {"client_request_id", inv.client_request_id},
               {"site_id", inv.marker.site_id},
               {"family", inv.marker.family},
               {"tag_id", inv.marker.tag_id},
               {"device_version", inv.device_version},
               {"requested_at", requested_at}});
    action_sent_at_[request.id] = std::move(requested_at);
}

// Follows the open panel's twin; drafts go when the panel or the twin does
// (spec 10.3), and their presence is the edit lock (spec 8.6).
void Application::sync_controls() {
    const SelectionState& s = selection_.state();
    const DeviceView view = s.selected && s.panel_open ? directory_.view(*s.selected) : DeviceView{};
    if (view.state != DeviceViewState::Live) {
        if (controls_.has_drafts()) {
            log::info("selection", "drafts_discarded", {{"device_id", controls_.device_id().value_or("")}});
        }
        controls_.reset();
    } else {
        controls_.sync(*view.device);
    }
    selection_.hold(controls_.has_drafts());
}

// Keystone login results (D-107). Only the login's outcome and its
// non-secret token details are logged.
void Application::handle_login_result(const ApiResult& result, TimePoint now) {
    if (!auth_.apply(result, now)) {
        log::debug("network", "stale_result_ignored", {{"request_id", result.request_id}});
        return;
    }
    const bool first = options_.token_subject.empty();
    directory_.set_auth(auth_.state());
    if (const auto* login = std::get_if<LoginResult>(&result.outcome)) {
        options_.token_subject = login->user_name;
        std::string roles;
        for (const std::string& r : login->roles) {
            roles += (roles.empty() ? "" : ",") + r;
        }
        log::info("auth", "login_succeeded",
                  {{"user", login->user_name},
                   {"project_id", login->project_id},
                   {"roles", roles},
                   {"expires_at", login->expires_at},
                   {"lifetime_s", login->lifetime_s},
                   {"latency_ms", result.latency_ms}});
        if (first) {
            notify("Logged in as " + login->user_name, now, kOkColor);
        }
        return;
    }
    const ApiFailure* f = result.failure();
    if (auth_.state() == AuthState::Rejected) {
        report_auth_rejected(result, now);
        return;
    }
    log::warn("auth", "login_failed",
              {{"failure", f ? to_string(f->kind) : ""},
               {"http_status", f ? f->http_status : result.http_status},
               {"message", f ? f->message : ""},
               {"detail", f ? f->detail : ""},
               {"latency_ms", result.latency_ms}});
}

// A 401 from the Twin API: the AuthSession decides whether to log in again
// (D-107).
void Application::handle_auth_update(const DirectoryUpdate& update, const ApiResult& result, TimePoint now) {
    if (!update.auth_lost) {
        return;
    }
    const bool rejected = auth_.unauthenticated(now);
    directory_.set_auth(auth_.state());
    if (rejected) {
        report_auth_rejected(result, now);
    } else {
        log::warn("auth", "token_rejected", {{"request_id", result.request_id}, {"action", "login_again"}});
    }
}

void Application::report_auth_rejected(const ApiResult& result, TimePoint now) {
    const ApiFailure* f = result.failure();
    log::error("auth", "authentication_rejected", {{"http_status", f ? f->http_status : 0}});
    notify(result.kind == ApiRequestKind::Login ? "Login rejected: device data hidden"
                                                : "Authentication rejected: device data hidden",
           now, kErrorColor);
}

void Application::refresh_selected(TimePoint now) {
    const auto& selected = selection_.state().selected;
    if (!selected) {
        return;
    }
    if (!directory_.refresh(*selected, now)) {
        switch (directory_.auth()) {
        case AuthState::Missing:
            notify("No credentials: device data unavailable", now, kWarnColor);
            break;
        case AuthState::Authenticating:
            notify("Logging in: try again shortly", now, kWarnColor);
            break;
        case AuthState::Rejected:
        case AuthState::Active:
            notify("Authentication rejected: restart required", now, kWarnColor);
            break;
        }
        return;
    }
    log::info("network", "refresh_requested",
              {{"site_id", selected->site_id}, {"family", selected->family}, {"tag_id", selected->tag_id}});
    notify("Refreshing tag " + std::to_string(selected->tag_id), now);
    submit_requests(now);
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

    if ((mode_ == AppMode::Calibration || camera_feed_) && frame_pending_preview_ && !frame_.pixels.empty()) {
        renderer_->upload_preview(frame_, roi_px_);
        frame_pending_preview_ = false;
    }

    SceneInputs in;
    in.mode = mode_;
    in.background = config_.hud.background;
    in.mapping = calibration_ ? calibration_->working() : mapping_;
    in.calibration_target = calibration_ ? calibration_->target() : CalibrationTarget::Mapping;
    in.roi_px = roi_px_;
    in.aspect = static_cast<double>(w) / h;
    in.tracks = tracker_.confirmed_tracks();
    in.selection = selection_.state();
    in.auth = directory_.auth();
    in.controls = &controls_;
    if (in.selection.selected) {
        const DeviceView view = directory_.view(*in.selection.selected);
        if (view.state == DeviceViewState::Live) {
            for (const DeviceControl& c : view.device->controls) {
                if (auto w = writer_.view(view.device_id, c.property, now)) {
                    in.writes.emplace(c.property, std::move(*w));
                }
            }
        }
    }
    in.server = health_.state(now, in.auth);
    in.frames_fresh = !fatal_error_ && now - last_frame_time_ <= 1s;
    in.show_center_marker = config_.hud.show_center_marker;
    in.show_safe_area = config_.hud.show_safe_area;
    in.camera_feed = camera_feed_;
    in.camera_feed_brightness = config_.hud.camera_feed_brightness;
    in.time_s = std::chrono::duration<double>(now - start_time_).count();
    for (const Track* t : in.tracks) {
        in.devices.emplace(t->id, directory_.view(t->id));
    }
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
