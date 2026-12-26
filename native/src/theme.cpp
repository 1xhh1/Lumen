#include "theme.h"

#include <algorithm>
#include <cmath>

D2D1_COLOR_F with_alpha(D2D1_COLOR_F colour, double alpha) {
    colour.a = (float)alpha;
    return colour;
}

D2D1_COLOR_F mix_color(D2D1_COLOR_F a, D2D1_COLOR_F b, double t) {
    D2D1_COLOR_F out;
    out.r = (float)(a.r + (b.r - a.r) * t);
    out.g = (float)(a.g + (b.g - a.g) * t);
    out.b = (float)(a.b + (b.b - a.b) * t);
    out.a = 1.0f;
    return out;
}

D2D1_COLOR_F hex_color(unsigned rgb, double alpha) {
    return D2D1::ColorF(((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f,
                        (rgb & 0xFF) / 255.0f, (float)alpha);
}

namespace {

struct Hsv {
    float h, s, v;
};

Hsv rgb_to_hsv(D2D1_COLOR_F c) {
    float mx = std::max({c.r, c.g, c.b});
    float mn = std::min({c.r, c.g, c.b});
    float d = mx - mn;
    float h = 0.0f;
    float s = mx == 0.0f ? 0.0f : d / mx;
    if (d == 0.0f) h = 0.0f;
    else if (mx == c.r) h = std::fmod((c.g - c.b) / d + 6.0f, 6.0f);
    else if (mx == c.g) h = (c.b - c.r) / d + 2.0f;
    else h = (c.r - c.g) / d + 4.0f;
    return {h * 60.0f, s, mx};
}

D2D1_COLOR_F hsv_to_rgb(float h, float s, float v) {
    float c = v * s;
    float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    D2D1_COLOR_F r{0, 0, 0, 1};
    if (h < 60.0f) { r.r = c; r.g = x; r.b = 0; }
    else if (h < 120.0f) { r.r = x; r.g = c; r.b = 0; }
    else if (h < 180.0f) { r.r = 0; r.g = c; r.b = x; }
    else if (h < 240.0f) { r.r = 0; r.g = x; r.b = c; }
    else if (h < 300.0f) { r.r = x; r.g = 0; r.b = c; }
    else { r.r = c; r.g = 0; r.b = x; }
    r.r += m; r.g += m; r.b += m;
    r.a = 1.0f;
    return r;
}

D2D1_COLOR_F auto_accent_text(D2D1_COLOR_F accent) {
    float y = 0.2126f * accent.r + 0.7152f * accent.g + 0.0722f * accent.b;
    return y < 0.5f ? hex_color(0xFFFFFF) : hex_color(0x000000);
}

} // namespace

D2D1_COLOR_F accent_for_id(const std::string& id) {
    if (id == "green") return hex_color(0x0F6B52);
    if (id == "purple") return hex_color(0x6D4AC4);
    if (id == "orange") return hex_color(0xC45A12);
    if (id == "rose") return hex_color(0xC22B4A);
    return hex_color(0x0067C0);
}

Theme make_theme(bool dark, const std::string& accent_id) {
    Theme t;
    t.dark = dark;
    t.accent_id = accent_id;
    t.accent = accent_for_id(accent_id);

    // Pulse derives hover/pressed by lifting and lowering the accent value.
    Hsv hsv = rgb_to_hsv(t.accent);
    t.accent_hover = hsv_to_rgb(hsv.h, std::max(0.0f, hsv.s * 0.95f), std::min(1.0f, hsv.v * 1.12f));
    t.accent_pressed = hsv_to_rgb(hsv.h, hsv.s, std::max(0.0f, hsv.v * 0.85f));
    t.accent_text = auto_accent_text(t.accent);
    t.danger = hex_color(0xC42B1C);
    t.danger_hover = with_alpha(hex_color(0xC42B1C), 0.85);

    if (dark) {
        t.success = hex_color(0x6CCB5F);
        t.warning = hex_color(0xFCE100);
        t.info = hex_color(0x60CDFF);
        t.danger_ink = with_alpha(hex_color(0xFF99A4), 0.95);

        t.bg = hex_color(0x1A1A1A);
        t.text = hex_color(0xFFFFFF);
        t.text_secondary = with_alpha(hex_color(0xFFFFFF), 0.6063);
        t.text_disabled = with_alpha(hex_color(0xFFFFFF), 0.40);

        t.fill_hover = with_alpha(hex_color(0xFFFFFF), 0.08);
        t.fill_pressed = with_alpha(hex_color(0xFFFFFF), 0.06);
        t.fill_selected = with_alpha(t.accent, 0.15);

        t.fill_input = with_alpha(hex_color(0xFFFFFF), 0.0605);
        t.fill_input_hover = with_alpha(hex_color(0xFFFFFF), 0.0837);
        t.fill_input_focus = hex_color(0x1E1E1E);
        t.fill_input_disabled = with_alpha(hex_color(0xFFFFFF), 0.0419);

        t.stroke_card = with_alpha(hex_color(0xFFFFFF), 0.045);
        t.stroke_divider = with_alpha(hex_color(0xFFFFFF), 0.06);
        t.stroke_input_bottom = with_alpha(hex_color(0xFFFFFF), 0.5442);

        t.surface_flyout = hex_color(0x2B2B2B);
        t.surface_title = hex_color(0x1A1A1A);
        t.surface_sheet = hex_color(0x202020);
        t.surface_card = hex_color(0x272727);

        t.header_bg = hex_color(0x1E1E1E);
        t.tab_bg = t.surface_title;
        t.tab_active_bg = t.surface_sheet;
        t.address_bg = hex_color(0x2D2D2D);
        t.status_bg = t.surface_sheet;
        t.scrollbar_thumb = with_alpha(hex_color(0xFFFFFF), 0.35);
        t.icon_folder = hex_color(0xFFCD70);
        t.icon_file = hex_color(0x78B0E8);

        D2D1_COLOR_F lifted = mix_color(t.accent, hex_color(0xFFFFFF), 0.25);
        t.list_selected_start = mix_color(t.surface_card, lifted, 0.45);
        t.list_selected_end = mix_color(t.surface_card, lifted, 0.12);
        t.list_selected_outline = mix_color(t.accent, hex_color(0xFFFFFF), 0.35);
        t.accent_subtle = with_alpha(t.accent, 0.16);
        t.accent_ink = mix_color(t.accent, hex_color(0xFFFFFF), 0.35);
    } else {
        t.success = hex_color(0x0F7B0F);
        t.warning = hex_color(0x9D5D00);
        t.info = hex_color(0x005FB8);
        t.danger_ink = hex_color(0xC42B1C);

        t.bg = hex_color(0xF3F5F1);
        t.text = hex_color(0x303B50);
        t.text_secondary = hex_color(0x66748A);
        t.text_disabled = hex_color(0x929CAE);

        t.fill_hover = with_alpha(hex_color(0x527D70), 0.055);
        t.fill_pressed = with_alpha(hex_color(0x527D70), 0.09);
        t.fill_selected = with_alpha(t.accent, 0.095);

        t.fill_input = with_alpha(hex_color(0xFFFFFF), 0.90);
        t.fill_input_hover = hex_color(0xFFFFFF);
        t.fill_input_focus = hex_color(0xFFFFFF);
        t.fill_input_disabled = with_alpha(hex_color(0xF2F5F0), 0.65);

        t.stroke_card = hex_color(0xDCE3D9);
        t.stroke_divider = hex_color(0xE5EAE3);
        t.stroke_input_bottom = with_alpha(hex_color(0xA6B5A9), 0.65);

        t.surface_flyout = hex_color(0xFFFFFF);
        t.surface_title = hex_color(0xF1F3EE);
        t.surface_sheet = hex_color(0xF7F8F4);
        t.surface_card = hex_color(0xFFFFFF);

        t.header_bg = hex_color(0xF7F8F4);
        t.tab_bg = t.surface_title;
        t.tab_active_bg = t.surface_sheet;
        t.address_bg = hex_color(0xFFFFFF);
        t.status_bg = t.surface_sheet;
        t.scrollbar_thumb = with_alpha(hex_color(0x9BAF9E), 0.48);
        t.icon_folder = hex_color(0xBCA270);
        t.icon_file = hex_color(0x839FC4);

        t.list_selected_start = mix_color(t.surface_card, t.accent, 0.28);
        t.list_selected_end = mix_color(t.surface_card, t.accent, 0.07);
        t.list_selected_outline = t.accent;
        t.accent_subtle = with_alpha(t.accent, 0.10);
        t.accent_ink = t.accent;
    }
    return t;
}
