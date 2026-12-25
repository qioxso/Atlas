#include "interface.h"
#include <algorithm>
#include <format>
#include <cmath>

namespace atlas {
namespace {
constexpr Color Bar = 0x10131f, Panel = 0x131724, Edge = 0x292e40, Field = 0x0d101c, Text = 0xf1f2fc,
                Label = 0xc2c7db, Muted = 0x9199b2, Accent = 0x927aff, Pale = 0xb5a3ff, Hover = 0x252a3e,
                Primary = 0x7558ec;
constexpr float BarHeight = 68, FooterHeight = 48, PanelWidth = 344;
Rect row(float l, float r, float y, float h) {
    return {l, y - h / 2, r, y + h / 2};
}
bool inside(Rect r, Point p) {
    return p.x >= r.left && p.y >= r.top && p.x < r.right && p.y < r.bottom;
}
std::wstring integer(unsigned n) {
    std::wstring t = std::to_wstring(n);
    for (int i = int(t.size()) - 3; i > 0; i -= 3) t.insert(i, 1, L',');
    return t;
}
void tick(Graphics& g, float x, float y, Color c) {
    g.line({x - 4, y}, {x - 1, y + 3}, c, 1.7f);
    g.line({x - 1.5f, y + 3.5f}, {x + 4.5f, y - 3}, c, 1.7f);
}
void crosshair(Graphics& g, Point p, Color color) {
    g.circle(p, 6, color, 1.3f);
    for (float k : {-1.f, 1.f}) {
        g.line({p.x + 4 * k, p.y}, {p.x + 9 * k, p.y}, color, 1.3f);
        g.line({p.x, p.y + 4 * k}, {p.x, p.y + 9 * k}, color, 1.3f);
    }
}
void refresh(Graphics& g, float x, float y, float r, Color color) {
    Point prev{x - r, y};
    for (int i = 1; i <= 22; ++i) {
        float t = 3.14159265f - i * 0.241f;
        Point pt{x + r * std::cos(t), y + r * std::sin(t)};
        g.line(prev, pt, color, 1.6f);
        prev = pt;
    }
    g.line({x - r, y + 0.8f}, {x - r - 0.56f * r, y - 0.5f * r}, color, 1.6f);
    g.line({x - r - 0.6f, y + 0.6f}, {x - 0.30f * r, y - 0.4f * r}, color, 1.6f);
}
void brand(Graphics& g, float y) {
    float x = 40;
    g.circle({x, y}, 12, Accent, 2.6f);
    g.circle({x, y}, 3.6f, 0xffc88d);
    for (int i = 0; i < 8; ++i) {
        float t = i * 0.78539816f;
        Point p{x + 12 * std::cos(t), y + 12 * std::sin(t)};
        g.circle(p, 4.2f, Bar);
        g.circle(p, i % 2 ? 2.5f : 3.5f, i % 2 ? Pale : (i % 4 ? Accent : 0xff97bc));
    }
    g.text(row(70, 203, y - 1, 40), L"Root Atlas", 23, Text, Left, true);
    g.line({211, y - 11}, {211, y + 11}, 0x383d52);
    g.text(row(231, 430, y, 35), L"多项式根分形", 15, Label);
}
void heading(Graphics& g, int index, float x, float y, const wchar_t* name) {
    if (index == 0) {
        for (int i = 0; i < 3; ++i) {
            float cy = y + (i - 1) * 6, cx = x + (i == 1 ? 3.f : -3.f);
            g.line({x - 9, cy}, {x + 9, cy}, Pale, 1.6f);
            g.circle({cx, cy}, 2.4f, Panel);
            g.circle({cx, cy}, 2.4f, Pale, 1.5f);
        }
    } else if (index == 1) {
        g.stroke({x - 6, y - 6, x + 6, y + 6}, Pale, 2, 1, 1.6f);
        g.box({x - 2.3f, y - 2.3f, x + 2.3f, y + 2.3f}, Pale, 0.7f);
        for (float d : {-3.f, 3.f})
            for (float i : {-1.f, 1.f}) {
                g.line({x + d, y + 6 * i}, {x + d, y + 10 * i}, Pale, 1.5f);
                g.line({x + 6 * i, y + d}, {x + 10 * i, y + d}, Pale, 1.5f);
            }
    } else {
        g.circle({x, y}, 4.8f, Pale, 1.6f);
        for (int i = 0; i < 8; ++i) {
            float a = float(i) * 0.78539816f;
            float u = std::cos(a), v = std::sin(a);
            g.line({x + 7 * u, y + 7 * v}, {x + 10 * u, y + 10 * v}, Pale, 1.6f);
        }
    }
    g.text(row(x + 21, x + 170, y, 30), name, 16, Text, Left, true);
}
} // namespace

void overlay(Graphics& g, const View& v, Appearance look, float dpi, float top) {
    float w = v.width / dpi, h = v.height / dpi;
    double s = v.scale() / dpi;
    double ox = 0.5 * w - v.x * s, oy = 0.5 * h + v.y * s;
    g.clip({0, top, w, top + h});
    struct Tick {
        float x, y;
        std::wstring label;
    };
    std::vector<Tick> ticks;
    if (look.grid) {
        double target = std::max(68.0, 9 * (3 + std::log10(s))) / s;
        double unit = std::pow(10.0, std::floor(std::log10(target)));
        double step = (target <= unit ? 1 : target <= unit * 2 ? 2 : target <= unit * 5 ? 5 : 10) * unit;
        int precision = std::clamp(int(std::ceil(-std::log10(step))), 0, 10);
        auto label = [&](long long i) { return std::format(L"{:.{}f}", i * step, precision); };
        double gap = step * s;
        auto firstX = static_cast<long long>(std::floor(-ox / gap));
        auto firstY = static_cast<long long>(std::floor((oy - h) / gap));
        for (long long i = firstX; i <= firstX + w / gap + 1; ++i) {
            float x = float(std::round(ox + i * gap)) + 0.5f;
            g.line({x, top}, {x, top + h}, 0x8894bf, 1, 0.115f);
            g.line({x, top + h - 5}, {x, top + h}, Muted, 1, 0.65f);
            if (x > 30 && x < w - 24) ticks.push_back({x, top + h - 17, label(i)});
        }
        for (long long i = firstY; i <= firstY + h / gap + 1; ++i) {
            float y = float(std::round(oy - i * gap)) + 0.5f + top;
            g.line({0, y}, {w, y}, 0x8894bf, 1, 0.115f);
            g.line({0, y}, {5, y}, Muted, 1, 0.65f);
            if (y > top + 12 && y < top + h - 34) ticks.push_back({0, y, label(i)});
        }
    }
    if (look.axes) {
        float x = float(std::floor(ox)) + 0.5f, y = top + float(std::floor(oy)) + 0.5f;
        Color c = 0x9aa4c6;
        if (x >= 0 && x < w) {
            g.line({x, top}, {x, top + h}, c, 1, 0.37f);
            float labelY = top > 0 && (x < 387 || x > w - 186) ? top + 10 : top + 19;
            g.text(row(x + 8, x + 38, labelY, 20), L"Im", 14, c, Left, true, true);
        }
        if (y >= top && y < top + h) {
            g.line({0, y}, {w, y}, c, 1, 0.37f);
            g.text(row(w - 40, w - 13, y - 15, 24), L"Re", 14, c, Right, true, true);
        }
    }
    if (look.circle) {
        // Local chords remain accurate even at magnifications where the full
        // ellipse's center is outside Direct2D's reliable coordinate range.
        if (s < 20000)
            g.circle({float(ox), top + float(oy)}, float(s), 0xe3eaff, 1.25f, 0.48f);
        else {
            double angle = std::atan2(h / 2 - oy, w / 2 - ox);
            double half = std::min(3.142, 2 * std::hypot(w, h) / s);
            auto point = [&](double a) {
                return Point{float(ox + std::cos(a) * s), top + float(oy + std::sin(a) * s)};
            };
            double dt = std::sqrt(0.8 / s);
            for (double t = angle - half; t < angle + half; t += dt)
                g.line(point(t), point(t + dt), 0xe3eaff, 1.25f, 0.48f);
        }
    }
    // Draw the labels last to keep axes and grid lines out of the digits.
    for (const auto& tick : ticks) {
        float half = float(tick.label.size()) * 3.35f + 3;
        float cx = tick.x == 0 ? 7 + half : tick.x;
        Rect rect = row(cx - half, cx + half, tick.y, 16);
        g.box(rect, Background, 3, 0.85f);
        g.text(rect, tick.label, 12, Muted, Center, false, true);
    }
    g.unclip();
}

Range range(Id id) {
    switch (id) {
    case Id::Degree:
        return {1, 24, 1};
    case Id::Samples:
        return {5000, 500000, 1000};
    case Id::Exposure:
        return {0.05, 5, 0.05};
    case Id::Gamma:
        return {0.25, 2.5, 0.01};
    default:
        return {-3, 3, 0.05};
    }
}
double Interface::get(Id id) const {
    switch (id) {
    case Id::Degree:
        return params.degree;
    case Id::A:
        return params.a;
    case Id::B:
        return params.b;
    case Id::Samples:
        return params.samples;
    case Id::Exposure:
        return look.exposure;
    case Id::Gamma:
        return look.gamma;
    default:
        return 0;
    }
}
bool Interface::set(Id id, double value) {
    if (!std::isfinite(value)) return false;
    double old = get(id);
    auto limits = range(id);
    if (id != Id::A && id != Id::B)
        value = std::clamp(value, limits.min, limits.max);
    else if (std::abs(value) > 1e50 || (value != 0 && std::abs(value) < 1e-50))
        return false;
    switch (id) {
    case Id::Degree:
        params.degree = int(std::round(value));
        break;
    case Id::A:
        params.a = value;
        break;
    case Id::B:
        params.b = value;
        break;
    case Id::Samples:
        params.samples = unsigned(std::round(value));
        break;
    case Id::Exposure:
        look.exposure = value;
        break;
    case Id::Gamma:
        look.gamma = value;
        break;
    default:
        return false;
    }
    return old != get(id);
}
std::wstring Interface::numeric(Id id, bool precise) const {
    double v = get(id);
    if (id == Id::Samples && !precise) return integer(params.samples);
    if (precise || id == Id::Degree) return std::format(L"{}", v);
    auto str = std::format(L"{:.2f}", v);
    if (std::abs(std::round(v * 100) - v * 100) > 1e-9 || (std::abs(v) < 0.01 && v != 0) || str.size() > 8)
        return std::format(L"{:.4g}", v);
    return str;
}
Hit Interface::hit(Point p) const {
    for (auto it = controls.rbegin(); it != controls.rend(); ++it)
        if (inside(it->rect, p)) return *it;
    return {};
}
bool Interface::control(Id id, Rect r, bool field) {
    controls.push_back({id, r, field});
    return inside(r, mouse) && (!menu || id >= Id::Color0);
}
void Interface::resize(int w, int h, float scale) {
    width = w;
    height = h;
    // Keep all controls accessible even on small, high-DPI work areas.
    dpi = std::clamp(std::min(w / 915.f, h / 624.f), 0.5f, scale);
    top = int(std::round(BarHeight * dpi));
    view.width = std::max(1, w - int(std::round(PanelWidth * dpi)));
    view.height = std::max(1, h - top - int(std::round(FooterHeight * dpi)));
}
void Interface::render(Graphics& g) {
    controls.clear();
    g.resize(width, height);
    g.begin(view, 0, top, dpi, look);
    overlay(g, view, look, dpi, top / dpi);
    hud(g);
    bar(g);
    panel(g);
    g.end();
}
void Interface::bar(Graphics& g) {
    float w = width / dpi, y = top / (2 * dpi);
    g.box({0, 0, w, y * 2}, Bar);
    g.line({0, 2 * y - .5f}, {w, 2 * y - .5f}, Edge);
    brand(g, y);
    Rect home = row(w - 283, w - 165, y, 36), save = row(w - 152, w - 24, y, 36);
    g.box(home, control(Id::Home, home) ? Hover : Panel, 7);
    g.stroke(home, 0x363b50, 7);
    refresh(g, home.left + 23, y, 6.5f, Label);
    g.text(row(home.left + 39, home.right, y, 26), L"重置视图", 14, Text);
    g.box(save, control(Id::Export, save) ? 0x886aff : Primary, 7);
    float x = save.left + 23;
    if (exporting) {
        g.box({x - 5, y - 5, x + 5, y + 5}, Text, 1.5f);
    } else {
        g.line({x, y - 8}, {x, y + 2}, Text, 1.6f);
        g.line({x - 5, y - 2}, {x + 0.5f, y + 3}, Text, 1.6f);
        g.line({x - 0.5f, y + 3}, {x + 5, y - 2}, Text, 1.6f);
        g.line({x - 7, y + 7}, {x + 7, y + 7}, Text, 1.6f);
    }
    g.text(row(save.left + 40, save.right, y, 26), exporting ? L"取消导出" : L"导出 PNG", 14, 0xffffff,
           Left, true);
}
void Interface::hud(Graphics& g) {
    float w = view.width / dpi, y = top / dpi, bottom = (view.height + top) / dpi;
    control(Id::Plot, {0, y, w, bottom});
    float cy = y + 37;
    bool complete = progress.done == params.total();
    auto status =
        params.sampled() ? (complete ? L"采样完成" : L"采样中") : (complete ? L"枚举完成" : L"枚举中");
    if (!progress.done) status = L"更新中";
    Color state = complete ? 0x51e4b0 : Accent;
    if (progress.error || progress.failed) {
        state = 0xff9e76;
        status = progress.error ? L"计算失败" : L"部分未收敛";
    }
    std::wstring info =
        complete ? integer(progress.done) + L" 个方程    ·    " + integer(progress.roots) + L" 个根"
                 : std::format(L"{} / {}    {:.0f}%", integer(progress.done), integer(params.total()),
                               100. * progress.done / params.total());
    Rect card = row(20, std::min(386.f, w - 159), cy, 36);
    g.box(card, Bar, 7, .95f);
    g.stroke(card, Edge, 7);
    g.circle({37, cy}, 6, state, 0, 0.11f);
    g.circle({37, cy}, 3.4f, state);
    g.text(row(49, 122, cy, 25), status, 13, Text);
    g.line({125, cy - 7}, {125, cy + 7}, 0x383d52);
    g.text(row(138, card.right - 5, cy, 25), info, info.size() > 31 ? 12.f : 13.f, Label);
    if (!complete)
        g.box({card.left + 5, cy + 16,
               card.left + 5 + (card.right - card.left - 10) * progress.done / params.total(), cy + 18},
              Accent, 1);
    if (progress.zero || progress.failed) {
        std::wstring msg;
        if (progress.zero) msg = L"已跳过零多项式：" + integer(progress.zero);
        if (progress.failed) msg += L"  未收敛：" + integer(progress.failed);
        g.text(row(24, 405, cy + 36, 26), msg, 12, Muted);
    }
    float x = w - 154;
    g.box(row(x, w - 20, cy, 36), Bar, 7, .95f);
    g.stroke(row(x, w - 20, cy, 36), Edge, 7);
    for (int i = 0; i < 3; ++i) {
        Rect r = row(x + (i == 0   ? 1.f
                          : i == 1 ? 34.f
                                   : 100.f),
                     x + (i == 0   ? 34.f
                          : i == 1 ? 100.f
                                   : 133.f),
                     cy, 34);
        if (control(i == 0 ? Id::Minus : i == 1 ? Id::Zoom : Id::Plus, r)) g.box(r, Hover, 6);
        float cx = (r.left + r.right) * 0.5f;
        if (i == 1) {
            auto pct = view.zoom > 999 ? std::format(L"{:.0f}×", view.zoom)
                                       : std::format(L"{:.0f}%", view.zoom * 100);
            g.text(r, pct, pct.size() > 6 ? 12.f : 14.f, Text, Center, false, true);
        } else {
            g.line({cx - 5, cy}, {cx + 5, cy}, Text, 1.5f);
            if (i == 2) g.line({cx, cy - 5}, {cx, cy + 5}, Text, 1.5f);
        }
    }
    g.box({0, bottom, w, height / dpi}, Bar);
    g.line({0, bottom + .5f}, {w, bottom + .5f}, Edge);
    cy = (bottom + height / dpi) * .5f;
    crosshair(g, {28, cy}, Muted);
    auto z = view.at(mouse.x * dpi, mouse.y * dpi - top);
    int decimals = std::clamp(4 + int(std::log10(view.zoom)), 4, 10);
    if (inside({0, y, w, bottom}, mouse)) {
        auto coords = std::format(L"{:.{}f} {} {:.{}f}i", z.re, decimals, z.im < 0 ? L"−" : L"+",
                                  std::abs(z.im), decimals);
        g.text(row(48, w - 274, cy, 24), coords, 15, Label, Left, false, true);
    } else
        g.text(row(48, w - 274, cy, 24), L"滚轮缩放  ·  左键拖动平移", 13, Muted);
    auto toggle = [&](float pos, Id id, const wchar_t* name, bool on) {
        bool hover = control(id, row(pos - 6, pos + 72, cy, 30));
        Rect r = row(pos, pos + 15, cy, 15);
        if (on) {
            g.box(r, hover ? Accent : Primary, 4);
            tick(g, pos + 7.5f, cy, Text);
        } else
            g.stroke(r, hover ? Accent : Muted, 4);
        g.text(row(pos + 23, pos + 76, cy, 24), name, 13, hover ? Text : Label);
    };
    toggle(w - 265, Id::Circle, L"单位圆", look.circle);
    toggle(w - 174, Id::Axes, L"坐标轴", look.axes);
    toggle(w - 83, Id::Grid, L"网格", look.grid);
    if (!notice.empty()) {
        Rect r = row(w / 2 - 157, w / 2 + 157, bottom - 56, 38);
        g.box(r, Hover, 8);
        g.stroke(r, 0x4d5270, 8);
        g.text(r, notice, 14, Text, Center);
    }
}
void Interface::panel(Graphics& g) {
    float x = view.width / dpi, y = top / dpi, w = width / dpi, h = height / dpi;
    float l = x + 24, r = w - 24, m = (l + r) / 2;
    g.box({x, y, w, h}, Panel);
    g.line({x + .5f, y}, {x + .5f, h}, Edge);
    float unit = std::min(56.f, (h - y) / 15.6f);
    float buttonH = std::min(37.f, unit * .85f);
    auto at = [&](float i) { return std::round(y + unit * i); };
    auto rule = [&](float i) {
        float py = at(i) + .5f;
        g.line({l, py}, {r, py}, Edge);
    };
    auto option = [&](Id id, Rect rect, const wchar_t* label, bool selected) {
        bool hover = control(id, rect);
        g.box(rect, selected ? 0x302855 : hover ? Hover : Field, 6);
        g.stroke(rect, selected ? Accent : 0x32374b, 6, selected ? 0.85f : 1.f);
        g.text(rect, label, 14, selected ? 0xd2c5ff : Label, Center, selected);
    };
    auto slider = [&](Id id, float py, const wchar_t* name, bool enabled = true) {
        float left = l + 68, right = r - (id == Id::Samples ? 102 : 86);
        g.text(row(l, left, py, 26), name, 14, enabled ? Label : 0x666c82);
        Range limits = range(id);
        float fraction = float(std::clamp((get(id) - limits.min) / (limits.max - limits.min), 0., 1.));
        float pos = left + (right - left) * fraction;
        bool hover = enabled && control(id, row(left - 7, right + 7, py, 29));
        g.box(row(left, right, py, 4), 0x343a50, 2);
        g.box(row(left, pos, py, 4), enabled ? Accent : 0x464965, 2);
        if (hover || active == id) g.circle({pos, py}, 11, Accent, 0, 0.2f);
        g.circle({pos, py}, 6.5f, enabled ? Accent : 0x585d75);
        if (enabled) g.circle({pos, py}, 4.3f, Text);
        Rect rect = row(right + 15, r, py, std::min(32.f, buttonH));
        bool over = enabled && control(id, rect, true);
        g.box(rect, Field, 6);
        g.stroke(rect, over || editing == id ? Accent : Edge, 6);
        if (editing != id) {
            auto value = numeric(id);
            g.text(rect, value, value.size() > 8 ? 12.f : 15.f, enabled ? Text : Muted, Center, false,
                   true);
        }
    };
    heading(g, 0, l + 9, at(.73f), L"多项式参数");
    option(Id::Littlewood, row(l, m - 5, at(1.73f), buttonH), L"Littlewood",
           params.a == 1 && params.b == -1);
    option(Id::Newman, row(m + 5, r, at(1.73f), buttonH), L"Newman", params.a == 0 && params.b == 1);
    slider(Id::Degree, at(2.83f), L"次数  n");
    slider(Id::A, at(3.83f), L"系数  a");
    slider(Id::B, at(4.83f), L"系数  b");
    float py = at(5.83f);
    bool over = control(Id::Monic, row(l, r, py, 32));
    g.text(row(l, r, py, 30), L"固定首项", 14, Label);
    g.text(row(l + 69, r, py, 30), L"cₙ = 1", 15, Muted, Left, false, true);
    g.box(row(r - 38, r, py, 21), params.monic ? Primary : over ? 0x525b75 : 0x363d53, 11);
    g.circle({r - (params.monic ? 10.5f : 27.5f), py}, 7.6f, Text);
    rule(6.54f);
    heading(g, 1, l + 9, at(7.28f), L"求根计算");
    py = at(7.28f);
    over = control(Id::Refresh, row(r - 86, r, py, 30));
    refresh(g, r - 72, py, 5.8f, over ? Text : Pale);
    g.text(row(r - 60, r, py, 26), L"重新计算", 13, over ? Text : Pale, Right);
    py = at(8.28f);
    g.box(row(l, r, py, buttonH + 4), Field, 7);
    for (int i = 0; i < 3; ++i) {
        Rect rect = row(l + 3 + i * (r - l - 6) / 3, l + 3 + (i + 1) * (r - l - 6) / 3, py, buttonH - 2);
        bool selected = int(params.mode) == i;
        bool hover = control(Id(int(Id::Auto) + i), rect);
        if (selected || hover) g.box(rect, selected ? 0x38334f : Hover, 5);
        g.text(rect,
               i == 0   ? L"自动"
               : i == 1 ? L"精确"
                        : L"采样",
               14, selected ? 0xd2c5ff : Muted, Center, selected);
    }
    slider(Id::Samples, at(9.37f), L"采样数", params.sampled());
    g.text(row(l, r, at(10.21f), 24), L"组合总数", 13, Muted);
    g.text(row(l, r, at(10.21f), 24), integer(params.combinations()), 15, Label, Right, false, true);
    rule(10.89f);
    py = at(11.65f);
    heading(g, 2, l + 9, py, L"色彩映射");
    over = control(Id::ResetColors, row(r - 66, r, py, 30));
    g.text(row(r - 65, r, py, 26), L"恢复默认", 13, over ? Text : Pale, Right);
    py = at(12.67f);
    auto paletteItem = [&](int index, float cy) {
        g.text(row(l + 13, l + 70, cy, 26), palettes[index].name, 14, Text);
        g.gradient(row(l + 65, r - 43, cy, 11), palettes[index]);
    };
    Rect dropdown = row(l, r, py, buttonH + 2);
    over = control(Id::Palette, dropdown);
    g.box(dropdown, Field, 7);
    g.stroke(dropdown, over || menu ? Accent : Edge, 7);
    paletteItem(look.palette, py);
    g.line({r - 24, py - 2}, {r - 19, py + 3}, Label, 1.5f);
    g.line({r - 20, py + 3}, {r - 15, py - 2}, Label, 1.5f);
    slider(Id::Exposure, at(13.75f), L"曝光");
    slider(Id::Gamma, at(14.75f), L"伽马  γ");
    if (menu) {
        float start = dropdown.top - 8 - 4 * 38;
        Rect rect{l, start - 4, r, start + 4 * 38 + 4};
        g.box(rect, 0x1f2437, 7);
        g.stroke(rect, 0x464d69, 7);
        for (int i = 0; i < 4; ++i) {
            float cy = start + i * 38 + 19;
            Rect item = row(l + 4, r - 4, cy, 38);
            if (control(Id(int(Id::Color0) + i), item)) g.box(item, 0x343957, 5);
            paletteItem(i, cy);
            if (look.palette == i) tick(g, r - 19, cy, Pale);
        }
    }
}
} // namespace atlas
