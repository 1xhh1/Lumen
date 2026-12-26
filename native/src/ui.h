#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <string>
#include <vector>
#include "theme.h"

struct Rect {
    float l = 0, t = 0, r = 0, b = 0;
    float w() const { return r - l; }
    float h() const { return b - t; }
    bool contains(float x, float y) const { return x >= l && x < r && y >= t && y < b; }
    Rect inset(float dx, float dy) const { return {l + dx, t + dy, r - dx, b - dy}; }
    static Rect xywh(float x, float y, float w, float h) { return {x, y, x + w, y + h}; }
};

enum class TextAlign { Left, Center, Right };
enum class FontWeight { Regular = 400, SemiBold = 600, Bold = 700 };

class Ui {
public:
    bool init(HWND hwnd);
    void shutdown();
    void resize(UINT pixel_width, UINT pixel_height, float dpi);
    void set_theme(const Theme* theme);
    bool begin();
    void end();

    float width() const { return width_; }
    float height() const { return height_; }
    float dpi() const { return dpi_; }

    void push_clip(const Rect& r);
    void pop_clip();
    void fill_rect(const Rect& r, D2D1_COLOR_F c, float radius = 0.0f);
    void stroke_rect(const Rect& r, D2D1_COLOR_F c, float width = 1.0f, float radius = 0.0f);
    void fill_circle(float cx, float cy, float r, D2D1_COLOR_F c);
    void fill_ellipse(float cx, float cy, float rx, float ry, D2D1_COLOR_F c);
    void draw_line(float x1, float y1, float x2, float y2, D2D1_COLOR_F c, float width = 1.0f);
    // Gradient vertical/horizontal fallback: solid mix of two colours.
    void fill_rect_vgrad(const Rect& r, D2D1_COLOR_F top, D2D1_COLOR_F bottom, float radius = 0.0f);
    // Horizontal two-stop gradient (Pulse list selection: accent beside the
    // indicator fading toward the row's right edge).
    void fill_rect_hgradient(const Rect& r, D2D1_COLOR_F left, D2D1_COLOR_F right, float radius = 0.0f);

    float measure_text(const std::wstring& text, float size, FontWeight weight);
    Rect draw_text(const Rect& r, const std::wstring& text, float size, D2D1_COLOR_F c,
                   FontWeight weight = FontWeight::Regular, TextAlign align = TextAlign::Left,
                   bool ellipsis = true, bool vcenter = true, bool mono = false);
    // Draws a run of alternating normal/highlight segments (search marks).
    void draw_highlight_text(const Rect& r, const std::wstring& text, const std::vector<int>& hits,
                             float size, D2D1_COLOR_F normal, D2D1_COLOR_F highlight, FontWeight weight,
                             bool mono, bool ellipsis, TextAlign align = TextAlign::Left);

    void draw_icon(const char* name, const Rect& r, D2D1_COLOR_F c, float opacity = 1.0f, bool filled = false);
    // Raw SVG path geometry (design viewBox units) fitted into `box`.
    void draw_path_geometry(const std::string& path_data, float viewbox, const Rect& box, D2D1_COLOR_F fill,
                            D2D1_COLOR_F stroke, float stroke_width = 0.0f);

private:
    ID2D1Factory* factory_ = nullptr;
    IDWriteFactory* dwrite_ = nullptr;
    ID2D1HwndRenderTarget* rt_ = nullptr;
    ID2D1SolidColorBrush* brush_ = nullptr;
    ID2D1StrokeStyle* round_stroke_ = nullptr;
    ID2D1PathGeometry* clip_geo_ = nullptr; // unused placeholder
    HWND hwnd_ = nullptr;
    float width_ = 0, height_ = 0, dpi_ = 96.0f;
    UINT pending_w_ = 0, pending_h_ = 0;
    UINT rt_w_ = 0, rt_h_ = 0;
    float rt_dpi_ = 0.0f;
    const Theme* theme_ = nullptr;
    int clip_depth_ = 0;

    struct FormatEntry {
        float size;
        int weight;
        bool mono;
        bool ellipsis;
        IDWriteTextFormat* format;
    };
    std::vector<FormatEntry> formats_;
    IDWriteTextFormat* get_format(float size, FontWeight weight, bool mono, bool ellipsis);
    std::vector<std::wstring> text_keepalive_;
};
