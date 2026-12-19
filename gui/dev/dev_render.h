// dev_render.h
// Part of ancora_dev.cpp: a frame of the panel into a picture.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

bool save_png(IWICImagingFactory* wic, IWICBitmap* bmp, UINT W, UINT H, const std::wstring& out) {
    IWICStream* st = nullptr;
    wic->CreateStream(&st);
    if (FAILED(st->InitializeFromFilename(out.c_str(), GENERIC_WRITE))) return false;
    IWICBitmapEncoder* enc = nullptr;
    wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc);
    enc->Initialize(st, WICBitmapEncoderNoCache);
    IWICBitmapFrameEncode* fr = nullptr;
    enc->CreateNewFrame(&fr, nullptr);
    fr->Initialize(nullptr);
    fr->SetSize(W, H);
    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppPBGRA;
    fr->SetPixelFormat(&pf);
    fr->WriteSource(bmp, nullptr);
    fr->Commit();
    enc->Commit();
    fr->Release(); enc->Release(); st->Release();
    return true;
}

// --kbd: render the key hints for another keyboard layout (a KLID such as 00000407,
// German). Active for this thread only; a layout the user did not have is unloaded again.
struct KbdOverride {
    HKL hkl = nullptr;
    bool loaded = false;
    explicit KbdOverride(const std::wstring& klid) {
        if (klid.empty()) return;
        HKL before[64];
        int n = GetKeyboardLayoutList(64, before);
        hkl = LoadKeyboardLayoutW(klid.c_str(), KLF_NOTELLSHELL);
        if (!hkl) return;
        loaded = std::find(before, before + n, hkl) == before + n;
        ActivateKeyboardLayout(hkl, 0);
    }
    ~KbdOverride() { if (loaded) UnloadKeyboardLayout(hkl); }
};

// one frame of the panel into a bitmap at dpi (96: a pixel per layout unit); also
// lays out the focus regions, as a frame on screen does
HRESULT draw_frame(IWICBitmap* bmp, float dpi) {
    ID2D1RenderTarget* rt = nullptr;
    HRESULT hr = g.d2d->CreateWicBitmapRenderTarget(bmp, D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                                                        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                                                        dpi, dpi), &rt);
    if (FAILED(hr)) return hr;
    ID2D1SolidColorBrush* keep = g.br;
    rt->CreateSolidColorBrush(rgb(kText), &g.br);
    rt->BeginDraw();
    draw(rt);
    hr = rt->EndDraw();
    g.br->Release();
    g.br = keep;
    rt->Release();
    return hr;
}

// text that did not fit in the frames drawn since it was last emptied
std::vector<std::wstring> g_overflow;
void list_overflow(const std::wstring& s, float need, float have) {
    wchar_t buf[48];
    swprintf(buf, 48, L"  (needs %.0f, has %.0f)", need, have);
    if (g_overflow.size() < 200) g_overflow.push_back(s + buf);
}

// console output is UTF-8, so any script prints
std::string utf8_text(const std::wstring& w) {
    std::string u(WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), u.data(), (int)u.size(), nullptr, nullptr);
    return u;
}
