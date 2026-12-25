#pragma once
#include "engine.h"
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <map>
#include <stop_token>
#include <string>
#include <tuple>

namespace atlas {
using Microsoft::WRL::ComPtr;
using Point = D2D1_POINT_2F;
using Rect = D2D1_RECT_F;
using Color = unsigned;
using Align = DWRITE_TEXT_ALIGNMENT;
constexpr Align Left = DWRITE_TEXT_ALIGNMENT_LEADING, Center = DWRITE_TEXT_ALIGNMENT_CENTER,
                Right = DWRITE_TEXT_ALIGNMENT_TRAILING;
constexpr Color Background = 0x080b15;
struct Palette {
    const wchar_t* name;
    Color colors[8];
};
inline constexpr Palette palettes[] = {
    {L"星云", {Background, 0x30236b, 0x6543cd, 0x9a68fa, 0xf082cc, 0xff9066, 0xffdb8d, 0xfffbe9}},
    {L"极光", {Background, 0x102861, 0x1253ba, 0x008eea, 0x21c7e1, 0x73f5c1, 0xd8ffad, 0xfaffef}},
    {L"炽焰", {Background, 0x461644, 0x971855, 0xe33342, 0xff6f2c, 0xffb94d, 0xffe696, 0xfffdeb}},
    {L"冰川", {Background, 0x182553, 0x3b48a1, 0x596fee, 0x66abff, 0x7defff, 0xd3faff, 0xffffff}}};
struct Appearance {
    double exposure = 1, gamma = 1;
    int palette = 0;
    bool axes = true, grid = true, circle = true;
};
void check(HRESULT hr);

// All graphics resources are owned and used by one thread. With no window,
// the same pipeline renders to an off-screen texture for high-resolution PNGs.
class Graphics {
  public:
    explicit Graphics(HWND hwnd = nullptr);
    void resize(int width, int height);
    void upload(Job& job);
    void begin(View view, int left, int top, float dpiScale, Appearance look);
    void end();
    bool savePng(const std::wstring& filename, std::stop_token stop = {});
    void box(Rect r, Color color, float radius = 0, float alpha = 1);
    void stroke(Rect r, Color color, float radius = 0, float alpha = 1, float width = 1);
    void line(Point a, Point b, Color color, float width = 1, float alpha = 1);
    void circle(Point p, float r, Color color, float width = 0, float alpha = 1);
    void gradient(Rect r, const Palette& palette);
    void text(Rect r, const std::wstring& str, float size, Color color, Align align = Left,
              bool bold = false, bool mono = false);
    void clip(Rect r);
    void unclip();
    bool hardware = true;

  private:
    int w = 0, h = 0;
    View src;
    double expectedRoots = 1;
    std::vector<uint32_t> scratch;
    std::map<const Palette*, ComPtr<ID2D1LinearGradientBrush>> gradients;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain1> swap;
    ComPtr<ID3D11Texture2D> target, density;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11Buffer> tone;
    ComPtr<ID2D1DeviceContext> draw;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<IDWriteFactory> write;
    std::map<std::tuple<float, bool, bool>, ComPtr<IDWriteTextFormat>> fonts;
    void encodePng(const wchar_t* filename);
    ID2D1SolidColorBrush* ink(Color color, float alpha);
};
} // namespace atlas
