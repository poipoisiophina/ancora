// dev_icons.h
// Part of ancora_dev.cpp: the app icon as files.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

// .ico with PNG images at the sizes Windows asks for (Explorer, Settings > Apps,
// taskbar); build_driver.bat embeds it into ancora.exe as resource 1
int write_ico(const std::wstring& out) {
    create_resources();
    const int sizes[6] = {16, 24, 32, 48, 64, 256};
    IWICImagingFactory* wic = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return 1;
    std::vector<std::vector<BYTE>> pngs;
    for (int px : sizes) {
        IWICBitmap* bmp = render_mark(wic, px);
        IStream* mem = nullptr;
        CreateStreamOnHGlobal(nullptr, TRUE, &mem);
        IWICStream* st = nullptr;
        wic->CreateStream(&st);
        st->InitializeFromIStream(mem);
        IWICBitmapEncoder* enc = nullptr;
        wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc);
        enc->Initialize(st, WICBitmapEncoderNoCache);
        IWICBitmapFrameEncode* fr = nullptr;
        enc->CreateNewFrame(&fr, nullptr);
        fr->Initialize(nullptr);
        fr->SetSize(px, px);
        WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;   // PNG stores straight alpha
        fr->SetPixelFormat(&pf);
        IWICFormatConverter* conv = nullptr;
        wic->CreateFormatConverter(&conv);
        conv->Initialize(bmp, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
        fr->WriteSource(conv, nullptr);
        fr->Commit();
        enc->Commit();
        STATSTG stat{};
        mem->Stat(&stat, STATFLAG_NONAME);
        std::vector<BYTE> data((size_t)stat.cbSize.QuadPart);
        LARGE_INTEGER zero{};
        mem->Seek(zero, STREAM_SEEK_SET, nullptr);
        ULONG rd = 0;
        mem->Read(data.data(), (ULONG)data.size(), &rd);
        pngs.push_back(std::move(data));
        conv->Release(); fr->Release(); enc->Release(); st->Release(); mem->Release(); bmp->Release();
    }
    wic->Release();

    // ICONDIR, one ICONDIRENTRY per image, then the PNG data
    std::vector<BYTE> ico;
    auto put16 = [&](uint16_t v) { ico.push_back(v & 255); ico.push_back(v >> 8); };
    auto put32 = [&](uint32_t v) { for (int k = 0; k < 4; ++k) ico.push_back((v >> (8 * k)) & 255); };
    put16(0); put16(1); put16((uint16_t)pngs.size());
    uint32_t offset = 6 + 16 * (uint32_t)pngs.size();
    for (size_t i = 0; i < pngs.size(); ++i) {
        ico.push_back(sizes[i] >= 256 ? 0 : (BYTE)sizes[i]);   // 0 means 256
        ico.push_back(sizes[i] >= 256 ? 0 : (BYTE)sizes[i]);
        ico.push_back(0); ico.push_back(0);                     // no palette, reserved
        put16(1); put16(32);                                    // planes, bits per pixel
        put32((uint32_t)pngs[i].size());
        put32(offset);
        offset += (uint32_t)pngs[i].size();
    }
    for (auto& p : pngs) ico.insert(ico.end(), p.begin(), p.end());
    HANDLE h = CreateFileW(out.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 1;
    DWORD wr = 0;
    WriteFile(h, ico.data(), (DWORD)ico.size(), &wr, nullptr);
    CloseHandle(h);
    return wr == ico.size() ? 0 : 1;
}

int icon_sheet(const std::wstring& out) {
    create_resources();
    const int sizes[4] = {16, 32, 48, 256};
    UINT W = 16 + 32 + 48 + 256 + 50, H = 256;
    IWICImagingFactory* wic = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
    IWICBitmap* sheet = nullptr;
    wic->CreateBitmap(W, H, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &sheet);
    WICRect all{0, 0, (INT)W, (INT)H};
    IWICBitmapLock* lock = nullptr;
    sheet->Lock(&all, WICBitmapLockWrite, &lock);
    UINT stride = 0, size = 0; BYTE* dst = nullptr;
    lock->GetStride(&stride); lock->GetDataPointer(&size, &dst);
    for (UINT y = 0; y < H; ++y)                    // dark grey sheet, like a taskbar
        for (UINT x = 0; x < W; ++x) ((uint32_t*)(dst + y * stride))[x] = 0xFF2B2B2B;
    int ox = 10;
    for (int px : sizes) {
        HICON ic = make_icon(px);
        ICONINFO ii{}; GetIconInfo(ic, &ii);
        std::vector<uint32_t> buf((size_t)px * px);
        BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(bi.bmiHeader); bi.bmiHeader.biWidth = px;
        bi.bmiHeader.biHeight = -px; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        HDC dc = GetDC(nullptr);
        GetDIBits(dc, ii.hbmColor, 0, px, buf.data(), &bi, DIB_RGB_COLORS);
        ReleaseDC(nullptr, dc);
        for (int y = 0; y < px; ++y)
            for (int x = 0; x < px; ++x) {
                uint32_t sp = buf[(size_t)y * px + x], a = sp >> 24;
                uint32_t& d = ((uint32_t*)(dst + (H - px + y) * stride))[ox + x];
                uint32_t r = 0;
                for (int ch = 0; ch < 24; ch += 8)        // premultiplied over the sheet
                    r |= ((((sp >> ch) & 255) + ((d >> ch) & 255) * (255 - a) / 255) & 255) << ch;
                d = 0xFF000000 | r;
            }
        DeleteObject(ii.hbmColor); DeleteObject(ii.hbmMask); DestroyIcon(ic);
        ox += px + 10;
    }
    lock->Release();
    return save_png(wic, sheet, W, H, out) ? 0 : 1;
}
