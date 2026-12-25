#pragma once
#include "graphics.h"

namespace atlas {
enum class Id {
    None,
    Plot,
    Home,
    Export,
    Minus,
    Zoom,
    Plus,
    Axes,
    Circle,
    Grid,
    Littlewood,
    Newman,
    Monic,
    Degree,
    A,
    B,
    Samples,
    Exposure,
    Gamma,
    Auto,
    Exact,
    Sample,
    Refresh,
    Palette,
    ResetColors,
    Color0,
    Color1,
    Color2,
    Color3
};
struct Hit {
    Id id = Id::None;
    Rect rect{};
    bool field = false;
};
struct Progress {
    unsigned done = 0, roots = 0, zero = 0, failed = 0;
    bool error = false;
};
struct Range {
    double min, max, step;
};
Range range(Id id);
void overlay(Graphics& g, const View& view, Appearance look, float dpi, float top);

class Interface {
  public:
    Parameters params;
    Appearance look;
    View view;
    Progress progress;
    float dpi = 1;
    int width = 0, height = 0, top = 0;
    Point mouse{-1, -1};
    Id editing = Id::None, active = Id::None;
    bool menu = false, exporting = false;
    std::wstring notice;
    void resize(int w, int h, float scale);
    void render(Graphics& g);
    Hit hit(Point p) const;
    double get(Id id) const;
    bool set(Id id, double v);
    std::wstring numeric(Id id, bool precise = false) const;

  private:
    std::vector<Hit> controls;
    bool control(Id id, Rect r, bool field = false);
    void bar(Graphics& g);
    void panel(Graphics& g);
    void hud(Graphics& g);
};
} // namespace atlas
