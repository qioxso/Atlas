#include "graphics.h"
#include <dxgi1_2.h>
#include <wincodec.h>
#include "screenVS.h"
#include "densityPS.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <format>
#include <filesystem>

namespace atlas {
namespace {
struct Tone {
    float cx, cy, sx, sy;
    float ratio, exposure, invGamma, spread;
    D2D1_COLOR_F colors[8];
};
D3D11_TEXTURE2D_DESC texture(int w, int h, DXGI_FORMAT format, UINT bind) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = w;
    desc.Height = h;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = format;
    desc.BindFlags = bind;
    return desc;
}
} // namespace
void check(HRESULT hr) {
    if (FAILED(hr)) throw std::runtime_error(std::format("HRESULT 0x{:08X}", static_cast<unsigned>(hr)));
}
Graphics::Graphics(HWND hwnd) {
    auto create = [&](D3D_DRIVER_TYPE type) {
        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        return D3D11CreateDevice(nullptr, type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, &level, 1,
                                 D3D11_SDK_VERSION, &device, nullptr, &context);
    };
    if (FAILED(create(D3D_DRIVER_TYPE_HARDWARE))) {
        hardware = false;
        check(create(D3D_DRIVER_TYPE_WARP));
    }
    ComPtr<IDXGIDevice> dxgi;
    check(device.As(&dxgi));
    if (hwnd) {
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        check(dxgi->GetAdapter(&adapter));
        check(adapter->GetParent(IID_PPV_ARGS(&factory)));
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        check(factory->CreateSwapChainForHwnd(device.Get(), hwnd, &desc, nullptr, nullptr, &swap));
        factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    }
    ComPtr<ID2D1Factory1> factory;
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
    ComPtr<ID2D1Device> d2d;
    check(factory->CreateDevice(dxgi.Get(), &d2d));
    check(d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &draw));
    check(draw->CreateSolidColorBrush(D2D1::ColorF(0u), &brush));
    draw->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                              reinterpret_cast<IUnknown**>(write.GetAddressOf())));
    check(device->CreateVertexShader(screenVS, sizeof(screenVS), nullptr, &vertex));
    check(device->CreatePixelShader(densityPS, sizeof(densityPS), nullptr, &pixel));
    D3D11_BUFFER_DESC buf{};
    buf.ByteWidth = sizeof(Tone);
    buf.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    check(device->CreateBuffer(&buf, nullptr, &tone));
}
void Graphics::resize(int width, int height) {
    if (w == width && h == height) return;
    draw->SetTarget(nullptr);
    context->ClearState();
    rtv.Reset();
    target.Reset();
    w = width;
    h = height;
    if (swap) {
        check(swap->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0));
        check(swap->GetBuffer(0, IID_PPV_ARGS(&target)));
    } else {
        auto desc = texture(w, h, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET);
        check(device->CreateTexture2D(&desc, nullptr, &target));
    }
    check(device->CreateRenderTargetView(target.Get(), nullptr, &rtv));
    ComPtr<IDXGISurface> surface;
    check(target.As(&surface));
    ComPtr<ID2D1Bitmap1> bitmap;
    auto props =
        D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
    check(draw->CreateBitmapFromDxgiSurface(surface.Get(), &props, &bitmap));
    draw->SetTarget(bitmap.Get());
}
void Graphics::upload(Job& job) {
    const auto& source = job.view;
    const auto& pixels = job.pixels(scratch);
    if (pixels.size() != size_t(source.width) * source.height)
        throw std::runtime_error("Invalid density buffer");
    if (!density || src.width != source.width || src.height != source.height) {
        auto desc = texture(source.width, source.height, DXGI_FORMAT_R32_UINT, D3D11_BIND_SHADER_RESOURCE);
        check(device->CreateTexture2D(&desc, nullptr, density.ReleaseAndGetAddressOf()));
        check(device->CreateShaderResourceView(density.Get(), nullptr, srv.ReleaseAndGetAddressOf()));
    }
    src = source;
    // The texture, its camera and exposure normalization must change together.
    expectedRoots = double(job.data->params.total()) * job.data->params.degree;
    context->UpdateSubresource(density.Get(), 0, nullptr, pixels.data(), src.width * 4, 0);
}
void Graphics::begin(View v, int left, int top, float dpiScale, Appearance look) {
    float clear[] = {0.03f, 0.04f, 0.08f, 1};
    context->ClearRenderTargetView(rtv.Get(), clear);
    context->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
    D3D11_VIEWPORT vp{float(left), float(top), float(v.width), float(v.height), 0, 1};
    context->RSSetViewports(1, &vp);
    Tone data{};
    data.cx = left + v.width * 0.5f;
    data.cy = top + v.height * 0.5f;
    data.sx = float(src.width * 0.5 + (v.x - src.x) * src.scale());
    data.sy = float(src.height * 0.5 + (src.y - v.y) * src.scale());
    data.ratio = float(src.scale() / v.scale());
    // Stabilize the overall exposure across window sizes, sample counts and exports.
    double relative = (src.scale() * src.scale() / 50000.0) * (3240000.0 / std::max(1.0, expectedRoots));
    data.exposure = float(look.exposure * std::clamp(std::pow(relative, 0.63), 0.008, 3.0));
    data.invGamma = float(1 / look.gamma);
    data.spread = float(std::clamp((relative - 4) / 60, 0.0, 1.0));
    for (int i = 0; i < 8; ++i) data.colors[i] = D2D1::ColorF(palettes[look.palette].colors[i]);
    context->UpdateSubresource(tone.Get(), 0, nullptr, &data, 0, 0);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vertex.Get(), nullptr, 0);
    context->PSSetShader(pixel.Get(), nullptr, 0);
    context->PSSetShaderResources(0, 1, srv.GetAddressOf());
    context->PSSetConstantBuffers(0, 1, tone.GetAddressOf());
    if (srv) context->Draw(3, 0);
    ID3D11ShaderResourceView* empty = nullptr;
    context->PSSetShaderResources(0, 1, &empty);
    context->OMSetRenderTargets(0, nullptr, nullptr);
    draw->BeginDraw();
    draw->SetTransform(D2D1::Matrix3x2F::Scale(dpiScale, dpiScale));
}
void Graphics::end() {
    check(draw->EndDraw());
    if (swap) check(swap->Present(1, 0));
}
bool Graphics::savePng(const std::wstring& filename, std::stop_token stop) {
    if (stop.stop_requested()) return false;
    // The encoder releases its stream before the same-directory rename. A failed
    // encode, cancelled export or locked destination must not truncate the original.
    auto targetPath = std::filesystem::absolute(filename);
    wchar_t temporary[MAX_PATH];
    if (!GetTempFileNameW(targetPath.parent_path().c_str(), L"rta", 0, temporary))
        throw std::system_error(GetLastError(), std::system_category());
    try {
        encodePng(temporary);
        if (stop.stop_requested()) {
            DeleteFileW(temporary);
            return false;
        }
        if (!MoveFileExW(temporary, targetPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::system_error(GetLastError(), std::system_category());
        return true;
    } catch (...) {
        DeleteFileW(temporary);
        throw;
    }
}
void Graphics::encodePng(const wchar_t* filename) {
    auto desc = texture(w, h, DXGI_FORMAT_B8G8R8A8_UNORM, 0);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> readback;
    check(device->CreateTexture2D(&desc, nullptr, &readback));
    context->CopyResource(readback.Get(), target.Get());
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    ComPtr<IWICStream> stream;
    check(factory->CreateStream(&stream));
    check(stream->InitializeFromFilename(filename, GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> encoder;
    check(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder));
    check(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    check(encoder->CreateNewFrame(&frame, nullptr));
    check(frame->Initialize(nullptr));
    check(frame->SetSize(w, h));
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&fmt));
    D3D11_MAPPED_SUBRESOURCE pixels{};
    check(context->Map(readback.Get(), 0, D3D11_MAP_READ, 0, &pixels));
    auto hr = frame->WritePixels(h, pixels.RowPitch, h * pixels.RowPitch, static_cast<BYTE*>(pixels.pData));
    context->Unmap(readback.Get(), 0);
    check(hr);
    check(frame->Commit());
    check(encoder->Commit());
}

ID2D1SolidColorBrush* Graphics::ink(Color color, float alpha) {
    brush->SetColor(D2D1::ColorF(color, alpha));
    return brush.Get();
}
void Graphics::box(Rect r, Color color, float radius, float alpha) {
    draw->FillRoundedRectangle({r, radius, radius}, ink(color, alpha));
}
void Graphics::stroke(Rect r, Color color, float radius, float alpha, float width) {
    draw->DrawRoundedRectangle({r, radius, radius}, ink(color, alpha), width);
}
void Graphics::line(Point a, Point b, Color color, float width, float alpha) {
    draw->DrawLine(a, b, ink(color, alpha), width);
}
void Graphics::circle(Point p, float r, Color color, float width, float alpha) {
    if (width > 0)
        draw->DrawEllipse({p, r, r}, ink(color, alpha), width);
    else
        draw->FillEllipse({p, r, r}, ink(color, alpha));
}
void Graphics::gradient(Rect r, const Palette& palette) {
    auto& fill = gradients[&palette];
    if (!fill) {
        D2D1_GRADIENT_STOP stops[8];
        for (int i = 0; i < 8; ++i) stops[i] = {i / 7.f, D2D1::ColorF(palette.colors[i])};
        ComPtr<ID2D1GradientStopCollection> colors;
        check(draw->CreateGradientStopCollection(stops, 8, &colors));
        check(draw->CreateLinearGradientBrush({{r.left, r.top}, {r.right, r.top}}, colors.Get(), &fill));
    }
    fill->SetStartPoint({r.left, r.top});
    fill->SetEndPoint({r.right, r.top});
    draw->FillRoundedRectangle({r, 3, 3}, fill.Get());
}
void Graphics::text(Rect r, const std::wstring& str, float size, Color color, Align align, bool bold,
                    bool mono) {
    auto& font = fonts[{size, bold, mono}];
    if (!font) {
        check(write->CreateTextFormat(mono ? L"Consolas" : L"Microsoft YaHei UI", nullptr,
                                      bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN",
                                      &font));
        font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    font->SetTextAlignment(align);
    draw->DrawText(str.data(), UINT32(str.size()), font.Get(), r, ink(color, 1),
                   D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
void Graphics::clip(Rect r) {
    draw->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);
}
void Graphics::unclip() {
    draw->PopAxisAlignedClip();
}
} // namespace atlas
