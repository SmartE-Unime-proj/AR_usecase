#include "hud/renderer.hpp"

#include "hud/text_renderer.hpp"

#include <epoxy/gl.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <tuple>
#include <vector>

namespace btxr {
namespace {

constexpr const char* kColorVertex = R"(#version 330 core
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec4 a_color;
uniform vec2 u_viewport;
out vec4 v_color;
void main() {
    gl_Position = vec4(a_pos.x / u_viewport.x * 2.0 - 1.0, 1.0 - a_pos.y / u_viewport.y * 2.0, 0.0, 1.0);
    v_color = a_color;
}
)";

constexpr const char* kColorFragment = R"(#version 330 core
in vec4 v_color;
out vec4 frag;
void main() { frag = v_color; }
)";

constexpr const char* kTextureVertex = R"(#version 330 core
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;
uniform vec2 u_viewport;
out vec2 v_uv;
void main() {
    gl_Position = vec4(a_pos.x / u_viewport.x * 2.0 - 1.0, 1.0 - a_pos.y / u_viewport.y * 2.0, 0.0, 1.0);
    v_uv = a_uv;
}
)";

constexpr const char* kTextureFragment = R"(#version 330 core
in vec2 v_uv;
uniform sampler2D u_tex;
uniform vec4 u_tint;
uniform int u_gray;
out vec4 frag;
void main() {
    vec4 t = texture(u_tex, v_uv);
    if (u_gray == 1) t = vec4(t.rrr, 1.0);
    frag = t * u_tint;
}
)";

constexpr Color kWhite{1.0f, 1.0f, 1.0f, 1.0f};
constexpr Color kDim{0.70f, 0.70f, 0.72f, 1.0f};
constexpr Color kPanelBackground{0.07f, 0.07f, 0.09f, 0.94f};
constexpr Color kBackdrop{0.0f, 0.0f, 0.0f, 0.70f};
constexpr Color kLostColor{1.00f, 0.72f, 0.10f, 1.0f};
// Unsent drafts (spec 10.1): distinct from every status colour.
constexpr Color kDraftColor{0.40f, 0.85f, 1.00f, 1.0f};
constexpr Color kHighlight{1.0f, 1.0f, 1.0f, 0.14f};

struct ColorVertex {
    float x, y;
    float r, g, b, a;
};

enum class Align { Left, Center, Right };

std::expected<GLuint, std::string> compile(GLenum type, const char* source) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(shader, sizeof log, nullptr, log);
        glDeleteShader(shader);
        return std::unexpected(std::string("shader compilation failed: ") + log);
    }
    return shader;
}

std::expected<GLuint, std::string> link(const char* vs_src, const char* fs_src) {
    auto vs = compile(GL_VERTEX_SHADER, vs_src);
    if (!vs)
        return std::unexpected(vs.error());
    auto fs = compile(GL_FRAGMENT_SHADER, fs_src);
    if (!fs) {
        glDeleteShader(*vs);
        return std::unexpected(fs.error());
    }
    GLuint program = glCreateProgram();
    glAttachShader(program, *vs);
    glAttachShader(program, *fs);
    glLinkProgram(program);
    glDeleteShader(*vs);
    glDeleteShader(*fs);
    GLint ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(program, sizeof log, nullptr, log);
        glDeleteProgram(program);
        return std::unexpected(std::string("shader link failed: ") + log);
    }
    return program;
}

} // namespace

struct Renderer::Impl {
    std::unique_ptr<TextRenderer> text;
    double ui_scale = 1.0;

    GLuint color_program = 0, texture_program = 0;
    GLuint color_vao = 0, color_vbo = 0, texture_vao = 0, texture_vbo = 0;
    GLint color_viewport = -1, texture_viewport = -1, texture_tint = -1, texture_gray = -1,
          texture_sampler = -1;

    GLuint preview_texture = 0;
    int preview_width = 0, preview_height = 0;

    std::vector<ColorVertex> batch;
    float width = 1.0f, height = 1.0f;
    float unit = 1.0f; // One thousandth of the display height, times ui_scale.
    int font_height = 0;

    ~Impl() {
        text.reset();
        glDeleteTextures(1, &preview_texture);
        glDeleteBuffers(1, &color_vbo);
        glDeleteBuffers(1, &texture_vbo);
        glDeleteVertexArrays(1, &color_vao);
        glDeleteVertexArrays(1, &texture_vao);
        glDeleteProgram(color_program);
        glDeleteProgram(texture_program);
    }

    float u(double v) const { return static_cast<float>(v) * unit; }
    float px_x(double x) const { return static_cast<float>(x) * width; }
    float px_y(double y) const { return static_cast<float>(y) * height; }
    Vec2 px(Vec2 hud) const { return {hud.x * width, hud.y * height}; }

    // ---- geometry batching --------------------------------------------------

    void vertex(Vec2 p, Color c) {
        batch.push_back({static_cast<float>(p.x), static_cast<float>(p.y), c.r, c.g, c.b, c.a});
    }

    void triangle(Vec2 a, Vec2 b, Vec2 c, Color color) {
        vertex(a, color);
        vertex(b, color);
        vertex(c, color);
    }

    void quad(Vec2 a, Vec2 b, Vec2 c, Vec2 d, Color color) {
        triangle(a, b, c, color);
        triangle(a, c, d, color);
    }

    void rect(double x, double y, double w, double h, Color color) {
        quad({x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}, color);
    }

    void rect_outline(double x, double y, double w, double h, double t, Color color) {
        rect(x, y, w, t, color);
        rect(x, y + h - t, w, t, color);
        rect(x, y + t, t, h - 2 * t, color);
        rect(x + w - t, y + t, t, h - 2 * t, color);
    }

    void line(Vec2 a, Vec2 b, double w, Color color) {
        Vec2 d = b - a;
        double len = length(d);
        if (len < 1e-3)
            return;
        Vec2 n{-d.y / len * w / 2, d.x / len * w / 2};
        quad(a + n, b + n, b - n, a - n, color);
    }

    // Annulus sector; angles in radians, clockwise on screen (y down).
    void arc(Vec2 c, double radius, double thickness, double start, double sweep, Color color) {
        const int segments =
            std::max(8, static_cast<int>(std::ceil(std::abs(sweep) / (2 * std::numbers::pi) * 72)));
        const double r0 = radius - thickness / 2, r1 = radius + thickness / 2;
        for (int i = 0; i < segments; ++i) {
            double a0 = start + sweep * i / segments;
            double a1 = start + sweep * (i + 1) / segments;
            Vec2 d0{std::cos(a0), std::sin(a0)}, d1{std::cos(a1), std::sin(a1)};
            quad(c + d0 * r0, c + d0 * r1, c + d1 * r1, c + d1 * r0, color);
        }
    }

    void ring(Vec2 c, double radius, double thickness, Color color) {
        arc(c, radius, thickness, 0.0, 2 * std::numbers::pi, color);
    }

    void disc(Vec2 c, double radius, Color color) {
        arc(c, radius / 2, radius, 0.0, 2 * std::numbers::pi, color);
    }

    void dashed_ring(Vec2 c, double radius, double thickness, Color color) {
        constexpr int dashes = 12;
        const double step = 2 * std::numbers::pi / dashes;
        for (int i = 0; i < dashes; ++i) {
            arc(c, radius, thickness, i * step, step * 0.55, color);
        }
    }

    void flush() {
        if (batch.empty())
            return;
        glUseProgram(color_program);
        glUniform2f(color_viewport, width, height);
        glBindVertexArray(color_vao);
        glBindBuffer(GL_ARRAY_BUFFER, color_vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(batch.size() * sizeof(ColorVertex)),
                     batch.data(), GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(batch.size()));
        batch.clear();
    }

    // ---- textures -------------------------------------------------------

    void textured_quad(GLuint tex, double x, double y, double w, double h, Color tint, bool gray,
                       bool mirrored) {
        flush();
        const float u0 = mirrored ? 1.0f : 0.0f, u1 = mirrored ? 0.0f : 1.0f;
        const float x0 = static_cast<float>(x), y0 = static_cast<float>(y);
        const float x1 = static_cast<float>(x + w), y1 = static_cast<float>(y + h);
        const float verts[] = {
            x0, y0, u0, 0.0f, x1, y0, u1, 0.0f, x1, y1, u1, 1.0f,
            x0, y0, u0, 0.0f, x1, y1, u1, 1.0f, x0, y1, u0, 1.0f,
        };
        glUseProgram(texture_program);
        glUniform2f(texture_viewport, width, height);
        glUniform4f(texture_tint, tint.r, tint.g, tint.b, tint.a);
        glUniform1i(texture_gray, gray ? 1 : 0);
        glUniform1i(texture_sampler, 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex);
        glBindVertexArray(texture_vao);
        glBindBuffer(GL_ARRAY_BUFFER, texture_vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof verts, verts, GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }

    // Draws text with its top edge at y. Returns the drawn size.
    Vec2 text_at(FontRole role, std::string_view s, double x, double y, Color color,
                 Align align = Align::Left) {
        TextTexture t = text->get(role, s);
        if (!t.texture)
            return {0, 0};
        double left = align == Align::Left ? x : align == Align::Center ? x - t.width / 2.0 : x - t.width;
        textured_quad(t.texture, std::round(left), std::round(y), t.width, t.height, color, false, false);
        return {static_cast<double>(t.width), static_cast<double>(t.height)};
    }

    Vec2 measure(FontRole role, std::string_view s) {
        TextTexture t = text->get(role, s);
        return {static_cast<double>(t.width), static_cast<double>(t.height)};
    }

    // ---- layout ---------------------------------------------------------

    void resize(int w, int h) {
        width = static_cast<float>(std::max(w, 1));
        height = static_cast<float>(std::max(h, 1));
        unit = static_cast<float>(height / 1000.0 * ui_scale);
        if (h != font_height) {
            font_height = h;
            text->set_sizes(u(22), u(28), u(38));
        }
    }

    double ring_radius() const { return u(26); }

    struct ControlRow {
        double y, h; // Relative to the panel top.
    };

    struct FieldRow {
        double y, h;  // Relative to the panel top.
        bool wrapped; // The value is on its own line.
    };

    struct PanelLayout {
        double x, y, w, h;
        double column_w = 0;          // Width of one field column.
        std::vector<FieldRow> fields; // Per field.
        double more_fields_y = 0;     // "+N more".
        double controls_header_y = 0; // "Controls", the note and the position.
        std::vector<ControlRow> controls;
        double hint_y = 0;
        double footer_y = 0;
    };

    double panel_pad() const { return u(22); }
    // Horizontal space taken by padding and the accent bar.
    double panel_chrome() const { return 2 * panel_pad() + u(6); }
    double field_gap() const { return u(24); }
    double column_gap() const { return u(40); }
    // Control rows: inner padding, and the column for the scroll marks.
    double control_pad() const { return u(6); }

    // The panel grows with its content up to 90 % of the display width;
    // field cells that still do not fit put the value on the next line.
    PanelLayout panel_layout(const ScenePanel& p, const Rect& safe) {
        const double columns = p.two_columns ? 2.0 : 1.0;
        double content = u(660) - panel_chrome();
        auto widen = [&](double w) { content = std::max(content, w); };
        widen(measure(FontRole::Title, p.title).x);
        widen(measure(FontRole::Small, p.identity).x);
        widen(measure(FontRole::Body, p.status).x);
        if (!p.footer.empty())
            widen(measure(FontRole::Small, p.footer).x);
        if (!p.hint.empty())
            widen(measure(FontRole::Small, p.hint).x);
        for (const SceneField& f : p.fields) {
            const double cell =
                measure(FontRole::Body, f.label).x + field_gap() + measure(FontRole::Body, f.value).x;
            widen(cell * columns + (columns - 1) * column_gap());
        }
        for (const SceneControl& c : p.controls) {
            widen(measure(FontRole::Body, c.label).x + field_gap() + measure(FontRole::Body, c.value).x +
                  2 * control_pad());
            widen(measure(FontRole::Small, c.detail).x + 2 * control_pad());
        }
        PanelLayout l;
        l.w = std::min<double>(content + panel_chrome(), width * 0.9);
        const double available = l.w - panel_chrome();
        l.column_w = (available - (columns - 1) * column_gap()) / columns;

        double h = panel_pad();
        h += measure(FontRole::Title, p.title).y + u(4);
        h += measure(FontRole::Small, p.identity).y + u(12);
        h += measure(FontRole::Body, p.status).y + u(12);
        // Fields fill rows left to right; a row is as tall as its tallest cell.
        for (std::size_t i = 0; i < p.fields.size(); i += static_cast<std::size_t>(columns)) {
            double row_h = 0;
            const std::size_t end = std::min(p.fields.size(), i + static_cast<std::size_t>(columns));
            for (std::size_t k = i; k < end; ++k) {
                const Vec2 label = measure(FontRole::Body, p.fields[k].label);
                const Vec2 value = measure(FontRole::Body, p.fields[k].value);
                const bool wrap = label.x + field_gap() + value.x > l.column_w;
                l.fields.push_back({h, 0, wrap});
                row_h = std::max(row_h, wrap ? label.y + value.y : std::max(label.y, value.y));
            }
            for (std::size_t k = i; k < end; ++k) {
                l.fields[k].h = row_h;
            }
            h += row_h + u(4);
        }
        if (!p.more_fields.empty()) {
            l.more_fields_y = h;
            h += measure(FontRole::Small, p.more_fields).y + u(4);
        }
        if (!p.controls.empty()) {
            h += u(10);
            l.controls_header_y = h;
            h += measure(FontRole::Small, "Controls").y + u(4);
            for (const SceneControl& c : p.controls) {
                double row = 2 * control_pad() + measure(FontRole::Body, c.label).y;
                if (!c.detail.empty()) {
                    row += measure(FontRole::Small, c.detail).y;
                }
                l.controls.push_back({h, row});
                h += row + u(4);
            }
            if (p.more_below) {
                h += u(14); // Room for the mark below the list.
            }
            if (!p.hint.empty()) {
                l.hint_y = h;
                h += measure(FontRole::Small, p.hint).y + u(4);
            }
        }
        if (!p.footer.empty()) {
            l.footer_y = h + u(8);
            h += u(8) + measure(FontRole::Small, p.footer).y;
        }
        h += panel_pad();
        l.h = h;
        l.x = (width - l.w) / 2.0;
        l.y = px_y(safe.top) + u(8);
        return l;
    }

    // ---- scene parts ----------------------------------------------------

    void draw_preview(const ScenePreview& p) {
        if (!preview_texture)
            return;
        Vec2 tl = px({p.hud_rect.left, p.hud_rect.top});
        textured_quad(preview_texture, tl.x, tl.y, p.hud_rect.width * width, p.hud_rect.height * height,
                      {p.brightness, p.brightness, p.brightness, 1.0f}, true, p.mirrored);
    }

    void draw_safe_area(const Scene& s) {
        const double x = px_x(s.safe_area.left), y = px_y(s.safe_area.top);
        const double w = s.safe_area.width * width, h = s.safe_area.height * height;
        const double t = u(2);
        const Color color = kDim.with_alpha(0.35f);
        switch (s.safe_area_style) {
        case SafeAreaStyle::Hidden:
            return;
        case SafeAreaStyle::Outline:
            rect_outline(x, y, w, h, t, color);
            break;
        case SafeAreaStyle::Corners: {
            // L-shaped brackets mark the boundary without boxing in the view.
            const double arm = std::min({static_cast<double>(u(30)), w / 2, h / 2});
            for (const auto [cx, cy, sx, sy] :
                 {std::tuple{x, y, 1.0, 1.0}, std::tuple{x + w, y, -1.0, 1.0},
                  std::tuple{x, y + h, 1.0, -1.0}, std::tuple{x + w, y + h, -1.0, -1.0}}) {
                // Each arm extends inward from the corner.
                rect(sx > 0 ? cx : cx - arm, sy > 0 ? cy : cy - t, arm, t, color);
                rect(sx > 0 ? cx : cx - t, sy > 0 ? cy : cy - arm, t, arm, color);
            }
            break;
        }
        }
        flush();
    }

    // An open plus: faint enough to ignore, precise enough to aim with.
    void draw_center_marker(Vec2 position) {
        const Vec2 c = px(position);
        const double gap = u(6), arm = u(14), t = u(2);
        const Color color = kDim.with_alpha(0.85f);
        rect(c.x - gap - arm, c.y - t / 2, arm, t, color);
        rect(c.x + gap, c.y - t / 2, arm, t, color);
        rect(c.x - t / 2, c.y - gap - arm, t, arm, color);
        rect(c.x - t / 2, c.y + gap, t, arm, color);
        flush();
    }

    void draw_ring(const SceneRing& r) {
        const Vec2 c = px(r.position);
        const double radius = ring_radius();
        const Color color = r.lost ? r.color.with_alpha(0.6f) : r.color;
        if (r.lost) {
            dashed_ring(c, radius, u(r.selected ? 6 : 4), color);
        } else {
            ring(c, radius, u(r.selected ? 6 : 4), color);
        }
        if (r.selected) {
            ring(c, radius + u(9), u(2), kWhite.with_alpha(0.85f));
        }
        if (r.locked) {
            // A small padlock at the upper right: the edit lock (spec 8.6).
            const Vec2 at{c.x + radius * 0.85, c.y - radius * 0.85};
            const double bw = u(16), bh = u(12);
            arc({at.x, at.y - bh / 2}, u(5), u(3), std::numbers::pi, std::numbers::pi, kDraftColor);
            rect(at.x - bw / 2, at.y - bh / 2, bw, bh, kDraftColor);
        }
        double label_offset = radius + u(12);
        if (r.dwell_progress) {
            const double arc_radius = radius + u(18);
            ring(c, arc_radius, u(5), kWhite.with_alpha(0.18f));
            arc(c, arc_radius, u(5), -std::numbers::pi / 2, 2 * std::numbers::pi * *r.dwell_progress, kWhite);
            label_offset = arc_radius + u(8);
        }
        flush();
        if (r.warning) {
            // Unavailable device data: a neutral ring with a warning mark.
            const Vec2 size = measure(FontRole::Body, "!");
            text_at(FontRole::Body, "!", c.x, c.y - size.y / 2, kLostColor, Align::Center);
        }
        std::string label = r.lost ? r.label + "  LOST" : r.label;
        text_at(FontRole::Small, label, c.x, c.y + label_offset, r.lost ? kLostColor : kWhite, Align::Center);
    }

    void draw_arrow(const SceneArrow& a) {
        const Vec2 tip = px(a.position);
        const Vec2 dir{std::cos(a.angle_rad), std::sin(a.angle_rad)};
        const Vec2 perp{-dir.y, dir.x};
        const Color color = a.lost ? a.color.with_alpha(0.6f) : a.color;
        auto arrow = [&](double size, Color c) {
            Vec2 base = tip - dir * size;
            triangle(tip, base + perp * (size * 0.55), base - perp * (size * 0.55), c);
        };
        if (a.selected)
            arrow(u(40), kWhite.with_alpha(0.85f));
        arrow(u(32), color);
        flush();
        const Vec2 label_pos = tip - dir * u(60);
        const Vec2 size = measure(FontRole::Small, a.label);
        text_at(FontRole::Small, a.label, label_pos.x, label_pos.y - size.y / 2, a.lost ? kLostColor : kWhite,
                Align::Center);
    }

    // A small upward or downward triangle centred on (x, y).
    void scroll_mark(double x, double y, bool up, Color color) {
        const double w = u(9), h = u(7);
        const double tip = up ? y - h / 2 : y + h / 2;
        const double base = up ? y + h / 2 : y - h / 2;
        triangle({x, tip}, {x - w, base}, {x + w, base}, color);
    }

    void draw_panel_background(const ScenePanel& p, const PanelLayout& l) {
        rect(l.x, l.y, l.w, l.h, kPanelBackground);
        rect(l.x, l.y, u(6), l.h, p.accent);
        // Highlighted control: a filled band; a draft: a bar in the draft colour.
        const double left = l.x + panel_pad() + u(6) - control_pad();
        const double w = l.w - 2 * panel_pad() - u(6) + 2 * control_pad();
        for (std::size_t i = 0; i < p.controls.size() && i < l.controls.size(); ++i) {
            const ControlRow& r = l.controls[i];
            if (p.controls[i].highlighted) {
                rect(left, l.y + r.y, w, r.h, kHighlight);
            }
            if (p.controls[i].draft) {
                rect(left, l.y + r.y, u(4), r.h, kDraftColor);
            }
        }
        if (!l.controls.empty()) {
            const double mark_x = l.x + l.w - panel_pad() - u(9);
            if (p.more_above) {
                scroll_mark(mark_x, l.y + l.controls.front().y - u(10), true, kDim);
            }
            if (p.more_below) {
                scroll_mark(mark_x, l.y + l.controls.back().y + l.controls.back().h + u(11), false, kDim);
            }
        }
        if (p.lost) {
            rect_outline(l.x, l.y, l.w, l.h, u(2), kLostColor.with_alpha(0.8f));
        }
        flush();
    }

    void draw_panel_text(const ScenePanel& p, const PanelLayout& l) {
        const double pad = panel_pad();
        const double left = l.x + pad + u(6);
        const double right = l.x + l.w - pad;
        double y = l.y + pad;
        y += text_at(FontRole::Title, p.title, left, y, kWhite).y + u(4);
        y += text_at(FontRole::Small, p.identity, left, y, kDim).y + u(12);
        text_at(FontRole::Body, p.status, left, y, p.lost ? kLostColor : p.accent);
        const std::size_t columns = p.two_columns ? 2 : 1;
        for (std::size_t i = 0; i < p.fields.size() && i < l.fields.size(); ++i) {
            const SceneField& f = p.fields[i];
            const FieldRow& r = l.fields[i];
            const double cell_left = left + static_cast<double>(i % columns) * (l.column_w + column_gap());
            const double cell_right = cell_left + l.column_w;
            const double top = l.y + r.y;
            const Color label_color = f.alarm ? kLostColor : kDim;
            const Color value_color = f.invalid || f.alarm ? kLostColor : kWhite;
            const double h1 = text_at(FontRole::Body, f.label, cell_left, top, label_color).y;
            text_at(FontRole::Body, f.value, cell_right, r.wrapped ? top + h1 : top, value_color,
                    Align::Right);
        }
        if (!p.more_fields.empty()) {
            text_at(FontRole::Small, p.more_fields, left, l.y + l.more_fields_y, kDim);
        }
        if (!p.controls.empty()) {
            const double header = l.y + l.controls_header_y;
            const double title_w = text_at(FontRole::Small, "Controls", left, header, kDim).x;
            if (!p.controls_note.empty()) {
                text_at(FontRole::Small, p.controls_note, left + title_w + u(16), header, kLostColor);
            }
            if (!p.controls_position.empty()) {
                text_at(FontRole::Small, p.controls_position, right - u(30), header, kDim, Align::Right);
            }
        }
        for (std::size_t i = 0; i < p.controls.size() && i < l.controls.size(); ++i) {
            const SceneControl& c = p.controls[i];
            const double top = l.y + l.controls[i].y + control_pad();
            const float alpha = c.editable ? 1.0f : 0.55f;
            const Color value_color = c.draft     ? kDraftColor
                                      : c.invalid ? kLostColor
                                                  : kWhite.with_alpha(alpha);
            const double label_h = text_at(FontRole::Body, c.label, left, top, kWhite.with_alpha(alpha)).y;
            text_at(FontRole::Body, c.value, right, top, value_color, Align::Right);
            if (!c.detail.empty()) {
                text_at(FontRole::Small, c.detail, left, top + label_h, c.detail_color);
            }
        }
        if (!p.hint.empty()) {
            text_at(FontRole::Small, p.hint, left, l.y + l.hint_y, kDim);
        }
        if (!p.footer.empty()) {
            text_at(FontRole::Small, p.footer, left, l.y + l.footer_y, kDim.with_alpha(0.8f));
        }
    }

    void draw_backdropped(FontRole role, const std::string& s, double x, double y, Color color, Align align) {
        Vec2 size = measure(role, s);
        if (size.x <= 0)
            return;
        const double m = u(8);
        double left = align == Align::Left ? x : align == Align::Center ? x - size.x / 2 : x - size.x;
        rect(left - m, y - m / 2, size.x + 2 * m, size.y + m, kBackdrop);
        flush();
        text_at(role, s, x, y, color, align);
    }

    void draw_overlays(const Scene& s) {
        double y = px_y(s.safe_area.top) + u(8);
        double x = px_x(s.safe_area.left) + u(8);
        if (s.heartbeat) {
            // Vertically centered on the first diagnostics line.
            const double r = u(7);
            const double line_h = measure(FontRole::Small, "Ag").y;
            const Vec2 c{x + r, y + std::max(line_h, 2 * r) / 2};
            disc(c, r + u(3), kBackdrop);
            disc(c, r, s.heartbeat->color.with_alpha(static_cast<float>(s.heartbeat->intensity)));
            flush();
            x += 2 * r + u(16);
        }
        for (const std::string& line : s.info_lines) {
            draw_backdropped(FontRole::Small, line, x, y, kWhite, Align::Left);
            y += measure(FontRole::Small, line).y + u(10);
        }

        double ny = px_y(s.safe_area.bottom()) - u(8);
        for (auto it = s.notifications.rbegin(); it != s.notifications.rend(); ++it) {
            ny -= measure(FontRole::Body, it->text).y;
            draw_backdropped(FontRole::Body, it->text, width / 2.0, ny, it->color, Align::Center);
            ny -= u(16);
        }

        if (s.connection_status) {
            draw_backdropped(FontRole::Body, s.connection_status->text, px_x(s.safe_area.right()) - u(8),
                             px_y(s.safe_area.top) + u(8), s.connection_status->color, Align::Right);
        }

        if (s.global_status) {
            const Vec2 size = measure(FontRole::Title, s.global_status->text);
            draw_backdropped(FontRole::Title, s.global_status->text, width / 2.0, height / 2.0 - size.y / 2,
                             s.global_status->color, Align::Center);
        }
    }
};

std::expected<std::unique_ptr<Renderer>, std::string>
Renderer::create(const std::string& font_path, const std::string& fallback_font_path, double ui_scale) {
    auto impl = std::make_unique<Impl>();
    impl->ui_scale = ui_scale;

    auto text = TextRenderer::create(font_path, fallback_font_path);
    if (!text)
        return std::unexpected(text.error());
    impl->text = std::move(*text);

    auto color_program = link(kColorVertex, kColorFragment);
    if (!color_program)
        return std::unexpected(color_program.error());
    impl->color_program = *color_program;
    auto texture_program = link(kTextureVertex, kTextureFragment);
    if (!texture_program)
        return std::unexpected(texture_program.error());
    impl->texture_program = *texture_program;

    impl->color_viewport = glGetUniformLocation(impl->color_program, "u_viewport");
    impl->texture_viewport = glGetUniformLocation(impl->texture_program, "u_viewport");
    impl->texture_tint = glGetUniformLocation(impl->texture_program, "u_tint");
    impl->texture_gray = glGetUniformLocation(impl->texture_program, "u_gray");
    impl->texture_sampler = glGetUniformLocation(impl->texture_program, "u_tex");

    glGenVertexArrays(1, &impl->color_vao);
    glGenBuffers(1, &impl->color_vbo);
    glBindVertexArray(impl->color_vao);
    glBindBuffer(GL_ARRAY_BUFFER, impl->color_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(ColorVertex), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(ColorVertex),
                          reinterpret_cast<void*>(offsetof(ColorVertex, r)));

    glGenVertexArrays(1, &impl->texture_vao);
    glGenBuffers(1, &impl->texture_vbo);
    glBindVertexArray(impl->texture_vao);
    glBindBuffer(GL_ARRAY_BUFFER, impl->texture_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                          reinterpret_cast<void*>(2 * sizeof(float)));
    glBindVertexArray(0);

    return std::unique_ptr<Renderer>(new Renderer(std::move(impl)));
}

Renderer::Renderer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Renderer::~Renderer() = default;

const std::string& Renderer::font_path() const {
    return impl_->text->font_path();
}

const std::string& Renderer::fallback_font_path() const {
    return impl_->text->fallback_font_path();
}

void Renderer::upload_preview(const GrayFrame& frame, const Rect& roi_px) {
    const int x0 = std::clamp(static_cast<int>(roi_px.left), 0, frame.width);
    const int y0 = std::clamp(static_cast<int>(roi_px.top), 0, frame.height);
    const int w = std::clamp(static_cast<int>(roi_px.width), 0, frame.width - x0);
    const int h = std::clamp(static_cast<int>(roi_px.height), 0, frame.height - y0);
    if (w <= 0 || h <= 0 || frame.pixels.empty())
        return;

    Impl& m = *impl_;
    if (!m.preview_texture) {
        glGenTextures(1, &m.preview_texture);
    }
    glBindTexture(GL_TEXTURE_2D, m.preview_texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, frame.width);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, x0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, y0);
    if (w != m.preview_width || h != m.preview_height) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, frame.pixels.data());
        m.preview_width = w;
        m.preview_height = h;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RED, GL_UNSIGNED_BYTE, frame.pixels.data());
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

void Renderer::render(const Scene& s, int width_px, int height_px) {
    Impl& m = *impl_;
    m.resize(width_px, height_px);

    glViewport(0, 0, static_cast<GLsizei>(m.width), static_cast<GLsizei>(m.height));
    glClearColor(s.background.r, s.background.g, s.background.b, s.background.a);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // 1. Background diagnostics (preview in calibration only), the safe-area
    // boundary, and the center marker.
    if (s.preview) {
        m.draw_preview(*s.preview);
    }
    m.draw_safe_area(s);
    if (s.center_marker) {
        m.draw_center_marker(*s.center_marker);
    }

    std::optional<Impl::PanelLayout> panel;
    if (s.panel) {
        panel = m.panel_layout(*s.panel, s.safe_area);
    }

    // 2. Leader line, starting at the ring edge, ending at the panel center.
    if (panel && s.leader_from) {
        const Vec2 from = m.px(*s.leader_from);
        const Vec2 to{panel->x + panel->w / 2, panel->y + panel->h / 2};
        const Vec2 d = to - from;
        const double len = length(d);
        if (len > m.ring_radius()) {
            const Vec2 start = from + d * (m.ring_radius() / len);
            m.line(start, to, m.u(3), kWhite.with_alpha(0.7f));
            m.flush();
        }
    }

    // 3. Marker rings and arrows.
    for (const SceneRing& r : s.rings)
        m.draw_ring(r);
    for (const SceneArrow& a : s.arrows)
        m.draw_arrow(a);

    // 4-5. Panel background, then text.
    if (panel) {
        m.draw_panel_background(*s.panel, *panel);
        m.draw_panel_text(*s.panel, *panel);
    }

    // 6. Diagnostics, notifications, and global status.
    m.draw_overlays(s);
    m.flush();
    m.text->end_frame();
}

} // namespace btxr
