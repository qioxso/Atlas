#include "interface.h"
#include <windowsx.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <cerrno>
#include <cwctype>
#include <random>
#include <stdexcept>

namespace atlas {
using namespace std::chrono_literals;
namespace {
constexpr wchar_t ClassName[] = L"RootAtlasWindow";
constexpr UINT CloseEdit = WM_APP + 1, Saved = WM_APP + 2;
enum class ExportResult : WPARAM { Failed, Success, Cancelled };
struct ComScope {
    ComScope() { check(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)); }
    ~ComScope() { CoUninitialize(); }
};
void report(HWND hwnd, const std::exception& e) {
    MessageBoxA(hwnd, e.what(), "Root Atlas", MB_ICONERROR);
}

// Re-bin, shade and encode on a separate thread. The snapshot owns the data
// and camera, so subsequent interaction cannot mix two views in the file.
bool exportPng(std::stop_token stop, std::shared_ptr<Dataset> data, View v, Appearance look, float dpi,
               const std::wstring& path) {
    if (stop.stop_requested()) return false;
    int factor = 2;
    if (v.width > 8192 || v.height > 8192 || double(v.width) * v.height * 4 > 32e6) factor = 1;
    v.width *= factor;
    v.height *= factor;
    dpi *= factor;
    Engine pool(std::clamp(std::thread::hardware_concurrency() / 2, 1u, 12u));
    auto job = pool.start(data, v);
    while (!job->finished()) {
        if (stop.stop_requested()) return false;
        if (job->error) throw std::runtime_error("Export: not enough memory for histogram");
        std::this_thread::sleep_for(10ms);
    }
    Graphics gfx;
    gfx.resize(v.width, v.height);
    gfx.upload(*job);
    gfx.begin(v, 0, 0, dpi, look);
    overlay(gfx, v, look, dpi, 0);
    gfx.end();
    return gfx.savePng(path, stop);
}

class App {
  public:
    HWND hwnd{};
    Interface ui;
    std::unique_ptr<Graphics> gfx;
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT message(UINT, WPARAM, LPARAM);
    void start(bool changed, bool delay);
    void poll();
    void click(Hit h);
    void change(Id id, double v);
    void paint();
    void finishEdit(bool apply);
    void setEdit(Hit h);
    void save();
    void notify(std::wstring text);
    void drag(Point p);
    std::shared_ptr<Dataset> data;
    std::shared_ptr<Job> job;

  private:
    Engine engine;
    std::jthread exporter;
    Hit held;
    Point last;
    HWND edit{};
    HFONT font{};
    HBRUSH dark = CreateSolidBrush(RGB(13, 16, 28));
    inline static WNDPROC editBase{};
    static LRESULT CALLBACK editProc(HWND, UINT, WPARAM, LPARAM);
    ULONGLONG due{}, lastUpload{};
    bool tracking{};
    void invalidate() { InvalidateRect(hwnd, nullptr, FALSE); }

  public:
    ~App() { DeleteObject(dark); }
};
void App::start(bool changed, bool delay) {
    if (job && !job->error && job->view == ui.view && data->params == ui.params) return;
    engine.cancel();
    job.reset();
    if (changed) data = std::make_shared<Dataset>(ui.params);
    // Keep the previous GPU image during a drag instead of replacing it with a
    // black 1x1 texture. This also lets us reuse the full-size GPU allocation.
    ui.progress = {};
    lastUpload = GetTickCount64();
    due = lastUpload + (delay ? (changed ? 35 : 55) : 0);
    SetTimer(hwnd, 1, 16, nullptr);
    invalidate();
}
void App::poll() {
    auto now = GetTickCount64();
    if (!job) {
        if (now < due) return;
        job = engine.start(data, ui.view);
    }
    unsigned done = job->done.load();
    if (job->error) {
        ui.progress.error = true;
        KillTimer(hwnd, 1);
        invalidate();
        return;
    }
    bool complete = done == ui.params.total();
    if (!done || done == ui.progress.done || (!complete && now - lastUpload < 65)) return;
    gfx->upload(*job);
    ui.progress = {done, job->roots, job->zero, job->failed};
    lastUpload = now;
    if (complete) KillTimer(hwnd, 1);
    invalidate();
}
void App::notify(std::wstring text) {
    ui.notice = std::move(text);
    SetTimer(hwnd, 2, 3000, nullptr);
    invalidate();
}
void App::save() {
    if (ui.exporting) {
        exporter.request_stop();
        return;
    }
    wchar_t file[4096] = L"Root Atlas.png";
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = hwnd;
    dialog.lpstrFilter = L"PNG 图片 (*.png)\0*.png\0\0";
    dialog.lpstrFile = file;
    dialog.nMaxFile = DWORD(std::size(file));
    dialog.lpstrDefExt = L"png";
    dialog.lpstrTitle = L"导出高分辨率 PNG";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&dialog)) return;
    ui.exporting = true;
    exporter = std::jthread([owner = hwnd, source = data, v = ui.view, look = ui.look, scale = ui.dpi,
                             filename = std::wstring(file)](std::stop_token stop) {
        ExportResult result;
        try {
            ComScope com;
            result = exportPng(stop, source, v, look, scale, filename) ? ExportResult::Success
                                                                       : ExportResult::Cancelled;
        } catch (...) {
            result = ExportResult::Failed;
        }
        PostMessage(owner, Saved, static_cast<WPARAM>(result), 0);
    });
    invalidate();
}
void App::change(Id id, double v) {
    if (!ui.set(id, v)) return;
    if (id == Id::Exposure || id == Id::Gamma)
        invalidate();
    else
        start(true, true);
}
LRESULT CALLBACK App::editProc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN && (wp == VK_RETURN || wp == VK_ESCAPE || wp == VK_TAB)) {
        PostMessage(GetParent(window), CloseEdit, wp != VK_ESCAPE, reinterpret_cast<LPARAM>(window));
        return 0;
    }
    if (msg == WM_KILLFOCUS)
        PostMessage(GetParent(window), CloseEdit, TRUE, reinterpret_cast<LPARAM>(window));
    if (msg == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE || wp == VK_TAB)) return 0;
    return CallWindowProc(editBase, window, msg, wp, lp);
}
void App::setEdit(Hit h) {
    ui.editing = h.id;
    auto px = [&](float v) { return int(std::round(v * ui.dpi)); };
    auto value = ui.numeric(h.id, true);
    edit = CreateWindowEx(0, L"EDIT", value.c_str(), WS_CHILD | WS_VISIBLE | ES_CENTER | ES_AUTOHSCROLL,
                          px(h.rect.left + 2), px((h.rect.top + h.rect.bottom) / 2 - 10),
                          px(h.rect.right - h.rect.left - 4), px(21), hwnd, nullptr,
                          GetModuleHandle(nullptr), nullptr);
    font = CreateFont(-px(16), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                      L"Consolas");
    editBase = reinterpret_cast<WNDPROC>(
        SetWindowLongPtr(edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(editProc)));
    SendMessage(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    SendMessage(edit, EM_SETLIMITTEXT, 48, 0);
    SendMessage(edit, EM_SETSEL, 0, -1);
    SetFocus(edit);
    invalidate();
}
void App::finishEdit(bool apply) {
    if (!edit) return;
    wchar_t text[64]{};
    GetWindowText(edit, text, int(std::size(text)));
    Id id = ui.editing;
    ui.editing = Id::None;
    HWND old = edit;
    edit = nullptr;
    SetWindowLongPtr(old, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(editBase));
    DestroyWindow(old);
    DeleteObject(font);
    font = nullptr;
    if (apply) {
        wchar_t* end;
        errno = 0;
        double value = std::wcstod(text, &end);
        bool bad = end == text || errno == ERANGE || !std::isfinite(value);
        while (*end && iswspace(*end)) ++end;
        if (bad || *end)
            notify(L"请输入有效数字");
        else if ((id == Id::A || id == Id::B) && value != 0 &&
                 (std::abs(value) < 1e-50 || std::abs(value) > 1e50))
            notify(L"非零系数的绝对值范围为 1e-50 至 1e50");
        else
            change(id, value);
    }
    invalidate();
}
void App::click(Hit h) {
    if (ui.menu) {
        ui.menu = false;
        if (h.id >= Id::Color0) ui.look.palette = int(h.id) - int(Id::Color0);
        invalidate();
        return;
    }
    if (h.field) {
        setEdit(h);
        return;
    }
    if ((h.id >= Id::Degree && h.id <= Id::Gamma) || h.id == Id::Plot) {
        SetCapture(hwnd);
        held = h;
        ui.active = h.id;
        last = ui.mouse;
        drag(last);
        return;
    }
    auto& p = ui.params;
    auto& v = ui.view;
    switch (h.id) {
    case Id::Home:
    case Id::Zoom:
        v.x = v.y = 0;
        v.zoom = 1;
        start(false, false);
        break;
    case Id::Export:
        save();
        break;
    case Id::Minus:
    case Id::Plus:
        v.zoomAt(v.width * .5, v.height * .5, h.id == Id::Plus ? 1.25 : 0.8);
        start(false, true);
        break;
    case Id::Axes:
        ui.look.axes = !ui.look.axes;
        break;
    case Id::Circle:
        ui.look.circle = !ui.look.circle;
        break;
    case Id::Grid:
        ui.look.grid = !ui.look.grid;
        break;
    case Id::Littlewood:
        p.a = 1;
        p.b = -1;
        start(true, false);
        break;
    case Id::Newman:
        p.a = 0;
        p.b = 1;
        start(true, false);
        break;
    case Id::Monic:
        p.monic = !p.monic;
        start(true, false);
        break;
    case Id::Auto:
    case Id::Sample:
    case Id::Exact:
        p.mode = Mode(int(h.id) - int(Id::Auto));
        start(true, false);
        break;
    case Id::Refresh:
        ++p.seed;
        start(true, false);
        break;
    case Id::Palette:
        ui.menu = true;
        break;
    case Id::ResetColors:
        ui.look.palette = 0;
        ui.look.exposure = 1;
        ui.look.gamma = Appearance{}.gamma;
        break;
    default:
        break;
    }
    invalidate();
}
void App::drag(Point pt) {
    if (held.id == Id::Plot) {
        if (pt.x == last.x && pt.y == last.y) return;
        ui.view.x -= (pt.x - last.x) * ui.dpi / ui.view.scale();
        ui.view.y += (pt.y - last.y) * ui.dpi / ui.view.scale();
        last = pt;
        start(false, true);
    } else if (held.id != Id::None) {
        auto limits = range(held.id);
        double u =
            std::clamp((pt.x - held.rect.left - 7) / (held.rect.right - held.rect.left - 14), 0.f, 1.f);
        double val = limits.min + (limits.max - limits.min) * u;
        double snapped = std::round(val / limits.step) * limits.step;
        change(held.id, std::round(100 * snapped) / 100);
    }
    invalidate();
}
void App::paint() {
    PAINTSTRUCT paint{};
    BeginPaint(hwnd, &paint);
    if (gfx && ui.width > 0 && ui.height > 0 && !IsIconic(hwnd)) ui.render(*gfx);
    EndPaint(hwnd, &paint);
}
LRESULT CALLBACK App::proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto app = static_cast<App*>(reinterpret_cast<CREATESTRUCT*>(lp)->lpCreateParams);
        app->hwnd = window;
        SetWindowLongPtr(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    auto self = reinterpret_cast<App*>(GetWindowLongPtr(window, GWLP_USERDATA));
    if (!self) return DefWindowProc(window, msg, wp, lp);
    try {
        return self->message(msg, wp, lp);
    } catch (const std::exception& e) {
        self->gfx.reset();
        report(window, e);
        PostQuitMessage(1);
        return msg == WM_CREATE ? -1 : 0;
    }
}
LRESULT App::message(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        BOOL darkMode = TRUE;
        DwmSetWindowAttribute(hwnd, 20, &darkMode, sizeof(darkMode));
        gfx = std::make_unique<Graphics>(hwnd);
        ui.params.seed = std::random_device{}();
        RECT r;
        GetClientRect(hwnd, &r);
        ui.resize(r.right, r.bottom, GetDpiForWindow(hwnd) / 96.f);
        start(true, false);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        float dpi = GetDpiForWindow(hwnd) / 96.f;
        MONITORINFO info{sizeof(MONITORINFO)};
        if (GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info)) {
            auto area = info.rcWork;
            dpi = std::min({dpi, (area.right - area.left) / 940.f, (area.bottom - area.top) / 674.f});
        }
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {LONG(940 * dpi), LONG(674 * dpi)};
        return 0;
    }
    case WM_DPICHANGED: {
        auto r = reinterpret_cast<RECT*>(lp);
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE:
        if (gfx && wp != SIZE_MINIMIZED && LOWORD(lp) && HIWORD(lp)) {
            finishEdit(true);
            ui.resize(LOWORD(lp), HIWORD(lp), GetDpiForWindow(hwnd) / 96.f);
            start(false, true);
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint();
        return 0;
    case WM_TIMER:
        if (wp == 1) poll();
        if (wp == 2) {
            ui.notice.clear();
            KillTimer(hwnd, 2);
            invalidate();
        }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            auto h = ui.hit(ui.mouse);
            auto cursor = h.id == Id::None   ? IDC_ARROW
                          : h.id == Id::Plot ? (held.id == Id::Plot ? IDC_SIZEALL : IDC_CROSS)
                          : h.field          ? IDC_IBEAM
                                             : IDC_HAND;
            SetCursor(LoadCursor(nullptr, cursor));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE:
        if (!tracking) {
            TRACKMOUSEEVENT event{sizeof(event), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&event);
            tracking = true;
        }
        ui.mouse = {GET_X_LPARAM(lp) / ui.dpi, GET_Y_LPARAM(lp) / ui.dpi};
        drag(ui.mouse);
        return 0;
    case WM_MOUSELEAVE:
        tracking = false;
        ui.mouse = {-1, -1};
        invalidate();
        return 0;
    case WM_LBUTTONDOWN: {
        finishEdit(true);
        SetFocus(hwnd);
        ui.mouse = {GET_X_LPARAM(lp) / ui.dpi, GET_Y_LPARAM(lp) / ui.dpi};
        click(ui.hit(ui.mouse));
        return 0;
    }
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd) ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        held = {};
        ui.active = Id::None;
        invalidate();
        return 0;
    case WM_MOUSEWHEEL: {
        if (ui.menu) return 0;
        finishEdit(true);
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &p);
        ui.mouse = {p.x / ui.dpi, p.y / ui.dpi};
        auto h = ui.hit(ui.mouse);
        double ticks = GET_WHEEL_DELTA_WPARAM(wp) / 120.;
        if (h.id == Id::Plot) {
            ui.view.zoomAt(p.x, p.y - ui.top, std::pow(1.2, ticks));
            start(false, true);
        } else if (h.id >= Id::Degree && h.id <= Id::Gamma) {
            auto limits = range(h.id);
            double val = ui.get(h.id) + ticks * limits.step;
            change(h.id, std::clamp(std::round(val * 1e8) * 1e-8, limits.min, limits.max));
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == 'R' || wp == VK_HOME) click({Id::Home});
        if (wp == 'S' && GetKeyState(VK_CONTROL) < 0 && !ui.exporting) save();
        if (wp == VK_ESCAPE) {
            ui.menu = false;
            invalidate();
        }
        return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor(reinterpret_cast<HDC>(wp), RGB(240, 240, 255));
        SetBkColor(reinterpret_cast<HDC>(wp), RGB(13, 16, 28));
        return reinterpret_cast<LRESULT>(dark);
    case CloseEdit:
        if (edit == reinterpret_cast<HWND>(lp)) finishEdit(wp != 0);
        return 0;
    case Saved:
        ui.exporting = false;
        switch (static_cast<ExportResult>(wp)) {
        case ExportResult::Success:
            notify(L"PNG 图片已保存");
            break;
        case ExportResult::Cancelled:
            notify(L"已取消导出");
            break;
        case ExportResult::Failed:
            notify(L"导出失败，请检查路径与可用空间");
            break;
        }
        return 0;
    case WM_DESTROY:
        finishEdit(false);
        exporter.request_stop();
        engine.cancel();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

int renderTest(App& app, const std::filesystem::path& directory) {
    std::ofstream log(directory / L"render-test.log");
    try {
        // Use the actual window's swap chain and application state, without
        // displaying a window or sending input to the desktop during tests.
        auto& ui = app.ui;
        ui.resize(1440, 900, 1);
        ui.params.seed = 0;
        app.start(true, false);
        auto data = app.data;
        ui.render(*app.gfx);
        auto start = std::chrono::steady_clock::now();
        while (ui.progress.done != ui.params.total()) {
            app.poll();
            if (ui.progress.error) throw std::runtime_error("Worker error");
            std::this_thread::sleep_for(5ms);
        }
        auto job = app.job;
        ui.render(*app.gfx);
        log << "Solve + projection: "
            << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                                     start)
                   .count()
            << " ms, " << job->roots << " roots, " << job->failed << " failed\n";
        if (job->failed || job->roots != ui.params.total() * ui.params.degree)
            throw std::runtime_error("Incomplete roots");
        ui.progress = {job->done, job->roots, job->zero, job->failed};
        Graphics gfx;
        log << (gfx.hardware ? "Direct3D 11 hardware\n" : "WARP\n");
        gfx.upload(*job);
        ui.mouse = {714, 344};
        ui.render(gfx);
        gfx.savePng((directory / L"interface.png").wstring());
        app.click({Id::Littlewood});
        app.click({Id::Home});
        if (app.job != job) throw std::runtime_error("Unchanged parameters restarted the job");
        auto count = data->batchesSolved.load();
        const auto destination = (directory / L"export.png").wstring();
        if (!exportPng({}, data, ui.view, ui.look, ui.dpi, destination))
            throw std::runtime_error("Unexpected export cancellation");
        const auto savedSize = std::filesystem::file_size(destination);
        if (savedSize < 500000) throw std::runtime_error("Export lacks density detail");
        std::stop_source cancelled;
        cancelled.request_stop();
        if (gfx.savePng(destination, cancelled.get_token()))
            throw std::runtime_error("Ignored cancellation");
        HANDLE locked = CreateFileW(destination.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (locked == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not lock test file");
        bool rejected = false;
        try {
            gfx.savePng(destination);
        } catch (const std::system_error&) {
            rejected = true;
        }
        CloseHandle(locked);
        if (!rejected || savedSize != std::filesystem::file_size(destination))
            throw std::runtime_error("Failed export damaged the previous file");
        if (ui.hit({700, 300}).id != Id::Plot || ui.hit({1380, 272}).id != Id::A)
            throw std::runtime_error("Hit test error");
        app.change(Id::Gamma, 1.5);
        app.change(Id::Exposure, 0.6);
        app.click({Id::Palette});
        ui.render(*app.gfx);
        app.click({Id::Color1});
        ui.render(*app.gfx);
        if (count != data->batchesSolved || data != app.data || job != app.job || ui.look.palette != 1)
            throw std::runtime_error("A color adjustment changed the dataset");
        app.click({Id::Plus});
        if (ui.view.zoom <= 1 || data != app.data) throw std::runtime_error("Zoom failed");
        app.click({Id::Home});
        if (ui.view.zoom != 1) throw std::runtime_error("Camera reset failed");
        auto coefficient = ui.hit({1380, 272});
        app.click(coefficient);
        HWND input = FindWindowEx(app.hwnd, nullptr, L"EDIT", nullptr);
        if (!input || !SetWindowText(input, L"-0.1234567890123"))
            throw std::runtime_error("Missing numeric editor");
        app.finishEdit(true);
        if (ui.params.a != -0.1234567890123) throw std::runtime_error("Coefficient input lost precision");
        app.change(Id::Degree, 10);
        app.click({Id::Newman});
        app.click({Id::Monic});
        ui.resize(1024, 670, 1);
        ui.render(*app.gfx);
        while (ui.progress.done != ui.params.total()) {
            app.poll();
            if (ui.progress.error) throw std::runtime_error("Projection error");
            std::this_thread::sleep_for(1ms);
        }
        ui.render(*app.gfx);
        if (ui.progress.done != 1024 || ui.progress.roots != 10240 || ui.progress.failed || !job->cancelled)
            throw std::runtime_error("Parameter restart failed");
        gfx.upload(*app.job);
        ui.render(gfx);
        gfx.savePng((directory / L"newman.png").wstring());
        log << "Swap chain, resize, parameter restart, color-only update and export checks passed.\n";
        return 0;
    } catch (const std::exception& e) {
        log << e.what() << '\n';
        return 1;
    }
}
} // namespace
} // namespace atlas

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) try {
    using namespace atlas;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    ComScope com;
    WNDCLASSEX wc{};
    wc.cbSize = sizeof(wc);
    wc.hInstance = instance;
    wc.lpszClassName = ClassName;
    wc.lpfnWndProc = App::proc;
    wc.hIcon = LoadIcon(instance, MAKEINTRESOURCE(1));
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    if (!RegisterClassEx(&wc)) return 1;
    App app;
    RECT area{};
    SystemParametersInfo(SPI_GETWORKAREA, 0, &area, 0);
    auto dpi = GetDpiForSystem();
    int w = std::min<int>(area.right - area.left, MulDiv(1440, dpi, 96));
    int h = std::min<int>(area.bottom - area.top, MulDiv(944, dpi, 96));
    auto hwnd = CreateWindowEx(0, ClassName, L"Root Atlas  ·  多项式根分形",
                               WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, (area.right + area.left - w) / 2,
                               (area.bottom + area.top - h) / 2, w, h, nullptr, nullptr, instance, &app);
    if (!hwnd) return 1;
    if (__argc == 3 && std::wstring_view(__wargv[1]) == L"--test-render") {
        int result = renderTest(app, __wargv[2]);
        DestroyWindow(hwnd);
        return result;
    }
    ShowWindow(hwnd, show);
    MSG msg{};
    while (GetMessage(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return int(msg.wParam);
} catch (const std::exception& error) {
    atlas::report(nullptr, error);
    return 1;
}
