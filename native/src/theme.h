#pragma once
#include <d2d1.h>
#include <string>

// Pulse's accent palette choices (the first one is the default).
inline constexpr const char* kAccentIds[] = {"blue", "green", "purple", "orange", "rose"};
inline constexpr int kAccentCount = 5;

// Win11 Fluent tokens matching Pulse (jimmgreen/pulse, FluentTokens.h):
// surface hierarchy, control fills, strokes and geometry, resolved per theme.
struct Theme {
    bool dark = false;
    std::string accent_id = "blue";

    D2D1_COLOR_F bg;                      // window background behind everything
    D2D1_COLOR_F text;
    D2D1_COLOR_F text_secondary;
    D2D1_COLOR_F text_disabled;

    D2D1_COLOR_F fill_hover;              // rows, buttons and chips under the pointer
    D2D1_COLOR_F fill_pressed;
    D2D1_COLOR_F fill_selected;           // selected sidebar rows and segments
    D2D1_COLOR_F list_selected_start;     // selection gradient beside the indicator
    D2D1_COLOR_F list_selected_end;       // ... fading toward the row's right edge
    D2D1_COLOR_F list_selected_outline;

    D2D1_COLOR_F fill_input;
    D2D1_COLOR_F fill_input_hover;
    D2D1_COLOR_F fill_input_focus;
    D2D1_COLOR_F fill_input_disabled;

    D2D1_COLOR_F stroke_card;
    D2D1_COLOR_F stroke_divider;
    D2D1_COLOR_F stroke_input_bottom;

    D2D1_COLOR_F surface_title;           // title bar strip
    D2D1_COLOR_F surface_sheet;           // toolbar, sidebar and status bar sheet
    D2D1_COLOR_F surface_card;            // panes, details and dialogs
    D2D1_COLOR_F surface_flyout;          // menus and flyouts

    D2D1_COLOR_F accent;
    D2D1_COLOR_F accent_hover;
    D2D1_COLOR_F accent_pressed;
    D2D1_COLOR_F accent_text;
    D2D1_COLOR_F accent_subtle;
    D2D1_COLOR_F accent_ink;              // accent as text/icon ink (lifted on dark)

    D2D1_COLOR_F danger;                  // close-button / destructive button fill
    D2D1_COLOR_F danger_hover;
    D2D1_COLOR_F danger_ink;              // destructive icons and error text
    D2D1_COLOR_F success;
    D2D1_COLOR_F warning;
    D2D1_COLOR_F info;

    D2D1_COLOR_F scrollbar_thumb;
    D2D1_COLOR_F header_bg;
    D2D1_COLOR_F tab_bg;
    D2D1_COLOR_F tab_active_bg;
    D2D1_COLOR_F address_bg;
    D2D1_COLOR_F status_bg;
    D2D1_COLOR_F icon_folder;
    D2D1_COLOR_F icon_file;

    // Geometry tokens in DIPs at 100% scale.
    float radius_window = 12.0f;
    float radius_flyout = 12.0f;
    float radius_control = 8.0f;
    float titlebar_height = 48.0f;
    float toolbar_height = 40.0f;
    float statusbar_height = 24.0f;
    float sidebar_width = 224.0f;
    float row_list = 28.0f;
    float row_menu = 36.0f;
    float focus_ring = 2.0f;
};

D2D1_COLOR_F with_alpha(D2D1_COLOR_F colour, double alpha);
D2D1_COLOR_F mix_color(D2D1_COLOR_F a, D2D1_COLOR_F b, double t);
D2D1_COLOR_F hex_color(unsigned rgb, double alpha = 1.0);
D2D1_COLOR_F accent_for_id(const std::string& id);
Theme make_theme(bool dark, const std::string& accent_id);
