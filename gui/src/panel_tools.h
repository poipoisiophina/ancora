// panel_tools.h
// Part of ancora_panel.cpp: screenshots, icons and the self test.
// Not a header of its own: ancora_panel.cpp includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- png output (screenshot and icon sheet) --------------------------------------------------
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

// ---- screenshot (self test) --------------------------------------------------------------------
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

int screenshot(const std::wstring& out, const std::wstring& page, const std::wstring& lang, const std::wstring& kbd) {
    KbdOverride layout(kbd);
    create_resources();
    g.cfg = read_config(g_ini);
    g.ini_time = file_time(g_ini);   // refresh_slow below must not re-read it and undo --lang
    apply_language(lang.empty() ? lang_setting(g.cfg) : lang);
    g.page = page == L"tune" || page == L"edge" || page == L"tune-idle" ? PAGE_TUNE : page == L"diag" ? PAGE_DIAG
           : page == L"mouse" ? PAGE_MOUSE : page == L"pad" || page == L"pad-buttons" ? PAGE_PAD : page == L"gyro" || page == L"gyro-left" ? PAGE_GYRO : PAGE_STATUS;
    g_upd.installed = upd::parse_version(ancfg::utf8(ANCORA_VERSION));
    // update: the window over the status page, update-rail / update-toast: only the
// rail's offer and the notice; all
    // from the fixed release list
    // update-ready, update-ready-window: the same with that release staged for the next start
    bool ready = page == L"update-ready" || page == L"update-ready-window";
    if (ready) { g_upd.staged = L"v0-2-7-20261218040941"; g_upd.staged_version = staged_version(g_upd.staged); }
    if (ready || page == L"update" || page == L"update-rail" || page == L"update-toast") {
        upd::parse_releases(kFakeReleases, g_upd.rel);
        g_upd.installed = upd::parse_version("0.2.6");
        if (page == L"update" || page == L"update-ready-window") upd_open();
    }
    if (g_fake) {
        g.cfg.enable = true; g.cfg.hand[0] = {true, true, 0.0f, 0}; g.cfg.hand[1] = {true, false, 0.20f, 100};
        g.cfg.center_check = true;   // the pictures show the rest point hints
        {   // the right stick: a deadzone wide toward forward left, and a curve
            float rad[kDzSectors];
            for (int k = 0; k < kDzSectors; ++k) {
                float c = std::fmax(0.0f, std::cos((k - 6) * 3.14159265f / 8));
                rad[k] = 0.05f + 0.15f * c * c;
            }
            g.cfg.hand[1].deadzone_shape = dz_shape_from(rad, 0.20f);
            g.cfg.hand[1].curve = 0.30f;
        }
        g.steamvr = true; g.registered = true;
        uint64_t base = 50000;
        for (int k = 0; k < 60; ++k) {   // two seconds of history at 30 Hz
            fake_state(base + k * 33);
            for (int i = 0; i < 2; ++i) push_trail(i, g_live.snap.hand[i].raw_x, g_live.snap.hand[i].raw_y, g_live.snap.tick_ms);
        }
        g_live.rate[0] = 498; g_live.rate[1] = 501;
        g.log.tables = 5; g.log.generation = 3; g.log.replayed = 27;
        g.log.gen_time = L"20:34:04"; g.log.config_time = L"20:34:04";
        g.log.lines = {L"20:12:31  found IVRDriverInput_005", L"20:12:31  patched 5 input interface table(s)",
                       L"20:34:04  config enable=1 left=1 gate=1 dz=0.00 right=1 gate=0 dz=0.20",
                       L"20:34:04  tracking left /input/joystick/x of Oculus Quest3 (Left Controller)",
                       L"20:34:04  tracking right /input/joystick/x of Oculus Quest3 (Right Controller)",
                       L"20:34:04  logic loaded, generation 3, replayed 27 component(s)"};
        // a finished tune of the drifting left stick
        g_tune.hand = 0;
        float px[12] = {.11f, .15f, .07f, .17f, .12f, .05f, .2f, .09f, .14f, .03f, .17f, .08f};
        float py[12] = {.31f, .37f, .27f, .33f, .4f, .21f, .38f, .35f, .29f, .16f, .41f, .31f};
        for (int k = 0; k < 12; ++k) g_tune.pts.push_back({px[k], py[k]});
        g_tune.result = tune_compute(g_tune.pts, 0, 300, true);
        g_tune.stage = TUNE_REVIEW;
        g_tune.flicks = kFlicks;
        {   // a finished edge measurement of a right stick short toward forward left, saved for the right hand
            Tune keep = g_tune;
            g_tune = Tune{};
            g_tune.hand = 1;
            for (int b = 0; b < kEdgeBins; ++b) {
                float deg = b * 360.0f / kEdgeBins, d = std::fabs(deg - 150.0f);
                if (d > 180) d = 360 - d;
                g_tune.edge.bin[b] = d >= 80 ? 0.999f : 0.65f + 0.349f * d / 80.0f;
            }
            for (int b = 0; b < kEdgeBins; ++b) { g_tune.edge.passes[b] = kEdgePasses; g_tune.edge.start[b] = g_tune.edge.bin[b]; }
            g_tune.edge_result = g_tune.edge.result();
            g_tune.stage = TUNE_EDGE_REVIEW;
            g.cfg.hand[1].edge = g_tune.edge_result;
            if (page != L"edge") g_tune = keep;
            if (page == L"tune-idle") {   // the start of the page with every action on offer
                g_tune = Tune{};
                g_tune.hand = 1;
                g.cfg.hand[1].center = center_clamped(0.44f, -0.17f);
            }
        }
        note(sub(tr(S_note_saved), {{L"what", tr(S_what_right_deadzone)}}));
        g.note_until = ~0ull;
        g.profiles = {"Racing", "Social"};   // the rail's profile button
        g.profile = "Racing";
        g.profile_changed = true;
        if (g.page == PAGE_PAD) {     // two pads, the left stick of the DualSense pushed for the left controller
            static PadListSource fake;
            PadList l;
            l.count = 2;
            strcpy_s(l.id[0], "xinput:0");
            strcpy_s(l.name[0], "Controller (Xbox One For Windows)");
            strcpy_s(l.id[1], "hid:054c:0ce6");
            strcpy_s(l.name[1], "DualSense Wireless Controller");
            l.read[0].connected = l.read[1].connected = true;
            l.read[1].lx = 0.48f;
            l.read[1].ly = 0.66f;
            if (page == L"pad-buttons") {   // its buttons tab, R1 held
                g_padp.tab = 1;
                l.read[1].buttons = pad_bit(PB_R1);
                g.cfg.hand[0].pad_buttons = pad_buttons_parse(0, "x:west,y:north,trigger:r2,grip:r1,menu:home");
            }
            fake.set(l);
            g_pad_src = &fake;
            g.cfg.extras = true;
            g.cfg.hand[0].pad_device = "hid:054c:0ce6";
            g.cfg.hand[0].pad = PAD_LEFT;
            g.cfg.hand[1].pad_device = "xinput:0";
            g.cfg.hand[1].pad = PAD_RIGHT;
            pad_page_tick(base + 60 * 33);
            AncoraHandState& h = g_live.snap.hand[0];
            h.pad = PAD_LEFT;
            h.pad_found = 1;
            h.pad_active = pad_map(g.cfg.pad_deadzone, l.read[1].lx, l.read[1].ly, h.out_x, h.out_y);
            g_live.snap.hand[1].pad = PAD_RIGHT;
            g_live.snap.hand[1].pad_found = 1;
            note(sub(tr(S_note_saved), {{L"what", tr(S_what_left_pad)}}));
            g.note_until = ~0ull;
        }
        if (g.page == PAGE_GYRO) {   // a stick caught at its rim, the controller tilted to the right
            g_gyro_hand = page == L"gyro-left" ? 0 : 1;
            g.cfg.extras = true;
            g.cfg.tilt[g_gyro_hand].on = true;
            AncoraHandState& h = g_live.snap.hand[g_gyro_hand];
            h.raw_x = 0.93f; h.raw_y = -0.36f;
            h.out_x = 0.52f; h.out_y = 0.18f;
            h.touch = 1;
            h.tilt_stick = 2;
            h.stuck_watch = 2;
            h.tilt_limit = 0.61f;
            note(sub(tr(S_note_saved), {{L"what", tr(S_set_tilt)}}));
            g.note_until = ~0ull;
        }
        if (page == L"mouse") {   // the extra pages shown, the knob held up and to the right
            g.cfg.extras = true;
            g_knob.held = true;
            g_knob.x = 0.42f;
            g_knob.y = 0.55f;
            for (AncoraHandState& h : g_live.snap.hand) { h.out_x = g_knob.x; h.out_y = g_knob.y; }
            note(tr(S_note_extras_on));
            g.note_until = ~0ull;
        }
    } else {
        refresh_slow();
        live_poll();
    }
    // the profile sheets over the status page: a typed name, one that breaks the
    // rule, one that is already a profile, and the delete question
    if (page == L"profile-delete") sheet_open_delete(g.profile.empty() ? "Racing" : g.profile);
    if (page.rfind(L"profile-name", 0) == 0) {
        sheet_open_name();
        g_sheet.field.set(page == L"profile-name-bad" ? L"Track [1]" : page == L"profile-name-exists" ? L"racing" : L"Weekend");
        g_sheet.tried = page == L"profile-name-bad";
    }
    UINT W = (UINT)(kW * 1.5f), H = (UINT)(kH * 1.5f);
    IWICImagingFactory* wic = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
    IWICBitmap* bmp = nullptr;
    wic->CreateBitmap(W, H, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp);
    HRESULT hr = draw_frame(bmp, 144);
    bool ok = save_png(wic, bmp, W, H, out);
    std::wprintf(L"screenshot %ls (%ux%u) language %ls draw hr=0x%08lx\n", out.c_str(), W, H,
                 g.lang.info.code.c_str(), (unsigned long)hr);
    if (!g.lang.error.empty()) std::wprintf(L"language error: %ls\n", g.lang.error.c_str());
    {
        std::wstring k = L"keys: " + g.key_tab + L" / " + g.key_enter + L" / " + g.key_esc;
        std::string u(WideCharToMultiByte(CP_UTF8, 0, k.c_str(), (int)k.size(), nullptr, 0, nullptr, nullptr), 0);
        WideCharToMultiByte(CP_UTF8, 0, k.c_str(), (int)k.size(), u.data(), (int)u.size(), nullptr, nullptr);
        std::printf("%s\n", u.c_str());
    }
    for (auto& o : g.overflow) {   // console output is UTF-8, so any script prints
        std::string u(WideCharToMultiByte(CP_UTF8, 0, o.c_str(), (int)o.size(), nullptr, 0, nullptr, nullptr), 0);
        WideCharToMultiByte(CP_UTF8, 0, o.c_str(), (int)o.size(), u.data(), (int)u.size(), nullptr, nullptr);
        std::printf("overflow: %s\n", u.c_str());
    }
    return SUCCEEDED(hr) && ok ? 0 : 1;
}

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

// ---- self test: ini round trip and tune math --------------------------------------------------
// --finish-update: the driver has put a new version in place at its start. A panel of the
// old version that is still open cannot read the new driver's state, so it is closed;
// SteamVR starts the new one itself when auto launch is on, else it is started here, as a
// panel that closes with SteamVR
int finish_update(const std::wstring& root, DWORD old_panel) {
    HWND w = FindWindowW(L"ancora_panel", nullptr);
    DWORD pid = 0;
    if (w) GetWindowThreadProcessId(w, &pid);
    if (old_panel && pid == old_panel) {
        HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pid);
        PostMessageW(w, WM_CLOSE, 1, 0);
        if (p && WaitForSingleObject(p, 3000) != WAIT_OBJECT_0) {
            TerminateProcess(p, 0);
            WaitForSingleObject(p, 1000);
        }
        if (p) CloseHandle(p);
    }
    bool ok = ancfg::add_missing_keys(root + L"\\ancora.ini");
    staged::remove_replaced(root + L"\\ancora.exe");
    if (!old_panel) return ok ? 0 : 1;
    for (int i = 0; i < 100 && !FindWindowW(L"ancora_panel", nullptr); ++i) Sleep(200);
    if (!FindWindowW(L"ancora_panel", nullptr) && svr::process_running(L"vrserver.exe"))
        ShellExecuteW(nullptr, L"open", (root + L"\\ancora.exe").c_str(), L"--steamvr", root.c_str(), SW_HIDE);
    return ok ? 0 : 1;
}

int selftest() {
    setvbuf(stdout, nullptr, _IONBF, 0);   // every line reaches the log, also before a crash
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring p = std::wstring(tmp) + L"ancora_selftest.ini";
    DeleteFileW(p.c_str());
    int fails = 0, count = 0;
    auto check = [&](bool ok, const char* what) {
        ++count;
        std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
        if (!ok) ++fails;
    };

    bool exists = true;
    Config c = read_config(p, &exists);
    check(!exists && !c.enable && c.hand[0].enable && c.hand[1].enable && c.hand[0].touch_gate &&
          c.hand[1].touch_gate && c.hand[0].deadzone == 0 && c.hand[1].deadzone == 0,
          "missing file reads safe defaults (disabled, both sticks set to be corrected)");
    Config d; d.enable = true; d.hand[1] = {true, false, 0.2f, 120};
    write_config_file(p, d);
    c = read_config(p, &exists);
    check(exists && c.enable && c.hand[1].enable && !c.hand[1].touch_gate && std::fabs(c.hand[1].deadzone - 0.2f) < 1e-4 &&
          c.hand[1].average_ms == 120 && c.hand[0].average_ms == 0 &&
          c.hand[0].touch_gate && c.hand[0].deadzone == 0, "full file write and read back, hands independent");
    write_key(p, "right_average_ms", "5000");
    check(read_config(p).hand[1].average_ms == kMaxAverageMs, "out of range average clamps to 300 ms");
    write_key(p, "right_average_ms", "-5");
    check(read_config(p).hand[1].average_ms == 0, "negative average reads as off");
    write_key(p, "left_touch_gate", "0");
    write_deadzone(p, 0, 0.35f);
    c = read_config(p);
    check(!c.hand[0].touch_gate && std::fabs(c.hand[0].deadzone - 0.35f) < 1e-4 &&
          std::fabs(c.hand[1].deadzone - 0.2f) < 1e-4 && c.enable, "left key writes leave right and other keys alone");
    std::string body = read_file(p);
    check(body.find("; master switch") != std::string::npos, "comments survive key writes");
    write_key(p, "right_deadzone", "7");
    check(std::fabs(read_config(p).hand[1].deadzone - 0.95f) < 1e-4, "out of range deadzone clamps to 0.95");
    write_key(p, "right_deadzone", "abc");
    check(read_config(p).hand[1].deadzone == 0.0f, "garbage deadzone reads as 0");
    write_key(p, "right_touch_gate", "1");
    write_key(p, "touch_gate", "0");
    write_key(p, "deadzone", "0.5");
    c = read_config(p);
    check(c.hand[1].touch_gate && c.hand[1].deadzone == 0.0f, "old shared keys touch_gate and deadzone are ignored");
    DeleteFileW(p.c_str());

    // tune math: a stick resting forward, around (0.008, 0.276), peaking at 0.41.
    // It is centered there, and the deadzone only covers the spread around that
    // point: (0, 0.41) is 0.134 of the 0.724 up to the rim, 0.186 -> 0.25
    std::vector<Point> pts = {{0.0f, 0.2f}, {0.05f, 0.3f}, {0.0f, 0.41f}, {-0.03f, 0.25f}, {0.02f, 0.22f}};
    TuneResult r = tune_compute(pts, 0, 100, true);
    check(std::fabs(r.peak - 0.41f) < 1e-3, "tune peak is the largest resting magnitude");
    check(r.centered && std::fabs(r.center.x - 0.008f) < 1e-4 && std::fabs(r.center.y - 0.276f) < 1e-4,
          "tune: a stick resting off center is centered on its average rest point");
    check(std::fabs(r.suggested - 0.25f) < 1e-4, "tune: centered, the deadzone covers the spread around the rest point");
    // resting around 0,0 with a wide spread: no centering, deadzone from the peak
    TuneResult r0 = tune_compute({{0.01f, 0.0f}, {-0.01f, 0.0f}, {0.0f, 0.3f}, {0.0f, -0.3f}}, 0, 100, true);
    check(!r0.centered && std::fabs(r0.suggested - 0.35f) < 1e-4, "tune suggests peak plus margin rounded up to 5 %");
    write_center(p, 1, r.center);
    check(read_config(p).hand[1].center.on && std::fabs(read_config(p).hand[1].center.y - 0.276f) < 1e-3 &&
              !read_config(p).hand[0].center.on,
          "center: ini write and read back per hand");
    write_center(p, 1, CenterOffset{});
    check(!read_config(p).hand[1].center.on, "center: cleared center reads as off");
    // rests at 0,0 on average but drifts forward once: a shaped deadzone, wide forward only
    std::vector<Point> fwd(15, Point{0.0f, -0.02f});
    fwd.push_back({0.0f, 0.3f});
    TuneResult rs = tune_compute(fwd, 0, 100, true);
    check(!rs.centered && rs.shape.on && std::fabs(rs.suggested - 0.35f) < 1e-4 &&
              dz_shape_at(rs.shape, 0, 1) > 0.9f && dz_shape_at(rs.shape, 0, -1) < 0.3f,
          "tune: drift one way gives a deadzone shape wide that way only");
    HandConfig th;
    th.deadzone = rs.suggested;
    th.deadzone_shape = rs.shape;
    write_tune(p, 0, th);
    Config tc = read_config(p);
    check(tc.hand[0].deadzone_shape.on && std::fabs(tc.hand[0].deadzone - 0.35f) < 1e-4 && !tc.hand[0].center.on,
          "tune: Apply writes deadzone, shape and center together");
    write_curve(p, 1, 0.4f);
    check(std::fabs(read_config(p).hand[1].curve - 0.4f) < 1e-4, "curve: ini write and read back");
    DeleteFileW(p.c_str());
    DeleteFileW(p.c_str());
    check(r.direction == S_dir_forward, "tune direction of forward drift is forward");
    check(r.gate_ok, "tune: thumb never on while let go -> gate alone stops it");
    check(!tune_compute(pts, 30, 100, true).gate_ok, "tune: thumb on 30 % of the time -> gate not enough");
    check(!tune_compute(pts, 0, 100, false).gate_ok, "tune: no touch sensor -> gate not enough");
    check(tune_compute({{0.0f, 0.95f}}, 0, 10, true).suggested <= 0.95f, "tune suggestion never above 0.95");

    // the edge stretch math, measuring, learning and smoothing are tested in
    // test\ancora_test.cpp; here: the Tune page flow and the ini keys
    {
        const float pi = 3.14159265f;
        auto reach_at = [&](float deg) {   // simulated worn stick: 0.999, dipping to 0.65 at 135 deg
            float d = std::fabs(deg - 135.0f);
            if (d > 180) d = 360 - d;
            return d >= 90 ? 0.999f : 0.65f + (0.999f - 0.65f) * d / 90.0f;
        };
        tune_reset(1);
        tune_start_edge(false);
        for (int k = 0; k < 1200 && g_tune.stage == TUNE_EDGE; ++k) {   // up to 13 turns, 4 deg a frame
            float deg = std::fmod(k * 4.0f, 360.0f), m = reach_at(deg);
            tune_feed_edge(m * std::cos(deg * pi / 180), m * std::sin(deg * pi / 180));
        }
        check(g_tune.stage == TUNE_EDGE_REVIEW && g_tune.edge_result.on, "tune edge: finishes once every direction has settled");
        const EdgeReach e = g_tune.edge_result;
        int sk = edge_shortest(e);
        check(sk == kEdgeSectors * 3 / 8 && std::fabs(e.r[sk] - 0.65f) < 0.02f, "tune edge: review shows the shortest reach, 0.65 at 135 deg");
        tune_reset(1);
        tune_start_edge(false);
        for (int k = 0; k < 300; ++k) tune_feed_edge(0.9f * std::cos(k * 0.05f), 0.0f);   // left and right only
        check(g_tune.stage == TUNE_EDGE, "tune edge: never finishes without reaching every direction");
        // a stick too worn to get to the left half: finishing with the right half is
        // offered once nothing new has settled for 8 s
        tune_start_edge(false);
        for (int turn = 0; turn < 3; ++turn)
            for (int deg = -90; deg <= 90; deg += 2) {
                float a = deg * 3.14159265f / 180;
                tune_feed_edge(0.6f * std::cos(a), 0.6f * std::sin(a));
            }
        tune_edge_progress(1000);
        tune_edge_progress(8999);
        bool early = tune_edge_part();
        tune_finish_edge_early();
        check(!early && g_tune.stage == TUNE_EDGE, "tune edge: half the rim is not offered to finish while it may still grow");
        tune_edge_progress(9000);
        check(tune_edge_part(), "tune edge: after 8 s without a new direction it is");
        tune_finish_edge_early();
        check(g_tune.stage == TUNE_EDGE_REVIEW && g_tune.edge_result.on && std::fabs(g_tune.edge_result.r[0] - 0.6f) < 0.01f &&
                  g_tune.edge_result.measured(0) && !g_tune.edge_result.measured(kEdgeSectors / 2),
              "tune edge: the half it reaches is measured, the other shows as not measured");
        tune_reset(0);
        tune_reset(0);
        check(read_config(p).hand[1].edge_on, "edge: switch reads on when the key is missing");
        write_edge(p, 1, e);
        check(read_config(p).hand[1].edge.on && !read_config(p).hand[0].edge.on, "edge: ini write and read back per hand");
        write_edge(p, 1, EdgeReach{});
        check(!read_config(p).hand[1].edge.on, "edge: cleared edge reads as off");
        write_key(p, "right_edge_on", "0");
        write_edge(p, 1, e);
        c = read_config(p);
        check(c.hand[1].edge.on && c.hand[1].edge_on, "edge: a new measurement switches the stretch on in the same write");
        write_key(p, "right_edge_on", "0");
        c = read_config(p);
        check(c.hand[1].edge.on && !c.hand[1].edge_on, "edge: switched off keeps the measured values");
        DeleteFileW(p.c_str());
    }

    // settings profiles on a file: save, change, load back, delete; the panel's
    // switches flip what the file holds, not a cached copy (ancora_config.h has the
    // text level tests in test\ancora_test.cpp)
    {
        Config pd;
        pd.enable = true;
        pd.hand[0].deadzone = 0.25f;
        write_config_file(p, pd);
        check(ancfg::profile_save_file(p, "Racing") && ancfg::profile_save_file(p, "Gem\xC3\xBCtlich"),
              "profiles: saved to the file, also a name that is not ASCII");
        write_deadzone(p, 0, 0.5f);
        bool found = false;
        check(ancfg::profile_load_file(p, "racing", &found) && found && std::fabs(read_config(p).hand[0].deadzone - 0.25f) < 1e-4,
              "profiles: loading puts the saved values back in use, the name in any case");
        std::string text = read_file(p);
        check(ancfg::profile_active(text) == "Racing" && ancfg::profile_names(text).size() == 2,
              "profiles: the loaded one is in use, both are listed");
        check(ancfg::profile_delete_file(p, "Racing") && ancfg::profile_names(read_file(p)).size() == 1 &&
                  ancfg::profile_active(read_file(p)).empty(),
              "profiles: deleting the one in use leaves no profile in use");
        check(!ancfg::profile_save_file(p, "bad=name") && !ancfg::profile_save_file(p, ""), "profiles: bad names are refused");
        bool now = true;
        write_key(p, "left_touch_gate", "0");
        check(ancfg::toggle(p, "left_touch_gate", [](const Config& x) { return x.hand[0].touch_gate; }, &now) && now &&
                  read_config(p).hand[0].touch_gate,
              "switches flip the value the file holds");
        DeleteFileW(p.c_str());
    }

    // the profile name field: typing, the character limit, surrogate pairs and
    // combining marks as one character, selection, and what a paste leaves out
    {
        TextField f;
        f.limit = 5;
        f.insert(L"Rac");
        f.insert(L"ing!");
        check(f.text == L"Racin" && f.caret == 5 && !f.insert(L"x"), "field: typing stops at the limit");
        f.move(-1, false);
        f.move(-1, true);
        f.move(-1, true);
        check(f.selection() == L"ci" && f.insert(L"Z") && f.text == L"RaZn" && f.caret == 3,
              "field: Shift and an arrow select, typing replaces the selection");
        f = TextField{};
        f.limit = 3;
        f.insert(L"a");
        f.insert(L"\xD83D");   // a pair arrives as two WM_CHAR messages
        f.insert(L"\xDE00");
        check(f.text == L"a\xD83D\xDE00" && code_points(f.text) == 2 && f.insert(L"b") && !f.insert(L"c") &&
                  !f.insert(L"\xD83D") && f.text == L"a\xD83D\xDE00" L"b",
              "field: a surrogate pair is one character, the limit counts characters");
        f.move(-1, false);
        f.move(-1, false);
        check(f.caret == 1, "field: the caret steps over a surrogate pair");
        f.erase(1);
        check(f.text == L"ab" && f.caret == 1, "field: Delete removes the whole pair");
        f = TextField{};
        f.set(L"e\x0301x");
        f.move_to(2, false);
        f.erase(-1);
        check(f.text == L"x" && f.caret == 0, "field: Backspace removes a letter with its combining mark");
        f = TextField{};
        f.limit = 32;
        f.insert(L"Track\r\n2\t");
        check(f.text == L"Track2", "field: a paste leaves out line breaks and tabs");
        f.select_all();
        f.erase(-1);
        f.insert(std::wstring(100, L'x'));
        check(f.text.size() == 32, "field: a long paste is cut at the limit");
    }

    // the profile sheets through a hidden panel window's own messages: typing, the
    // arrows, Backspace, a click in the field, Enter, Tab and Esc, on a temp ini
    {
        std::wstring keep_ini = g_ini;
        g_ini = std::wstring(tmp) + L"ancora_selftest_sheet.ini";
        DeleteFileW(g_ini.c_str());
        write_config_file(g_ini, Config{});
        create_resources();
        apply_language(L"en");
        g.cfg = read_config(g_ini);
        profile_refresh();
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = wndproc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ancora_selftest";
        RegisterClassExW(&wc);
        // hidden, its client area the layout size: one pixel per layout unit
        g.hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, (int)kW, (int)kH, nullptr, nullptr, wc.hInstance, nullptr);
        IWICImagingFactory* wic = nullptr;
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
        IWICBitmap* bmp = nullptr;
        if (wic) wic->CreateBitmap((UINT)kW, (UINT)kH, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp);
        auto frame = [&]() { if (bmp) draw_frame(bmp, 96); };
        auto key = [&](WPARAM k) { SendMessageW(g.hwnd, WM_KEYDOWN, k, 0); };
        g.key_down = [](int) { return false; };   // keys held on the real keyboard do not count
        auto type = [&](const wchar_t* s) { for (; *s; ++s) SendMessageW(g.hwnd, WM_CHAR, *s, 0); };
        auto click = [&](float x) {
            LPARAM at = MAKELPARAM((int)x, (int)((g_sheet.text_box.top + g_sheet.text_box.bottom) / 2));
            SendMessageW(g.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, at);
            SendMessageW(g.hwnd, WM_LBUTTONUP, 0, at);
        };
        auto names = [&]() { return ancfg::profile_names(read_file(g_ini)); };

        sheet_open_name();
        frame();
        type(L"Fun");
        key(VK_LEFT);
        key(VK_BACK);
        type(L"u");
        check(g.hwnd && g_sheet.field.text == L"Fun" && g_sheet.field.caret == 2,
              "sheet: typing, Left and Backspace edit the name through the window's messages");
        frame();
        click(g_sheet.text_box.left + 1);
        check(g_sheet.field.caret == 0 && !g_sheet.drag, "sheet: a click puts the caret at that spot");
        g.key_down = [](int vk) { return vk == VK_SHIFT; };
        key(VK_END);
        check(g_sheet.field.selection() == L"Fun", "sheet: Shift+End selects to the end");
        g.key_down = [](int) { return false; };
        key(VK_RETURN);
        check(!g_sheet.kind && names().size() == 1 && ancfg::profile_active(read_file(g_ini)) == "Fun",
              "sheet: Enter in the field saves the profile and closes the sheet");
        sheet_open_name();
        type(L"a#");
        key(VK_RETURN);
        check(g_sheet.kind == SHEET_NAME && g_sheet.tried && names().size() == 1,
              "sheet: a name that breaks the rule keeps the sheet open and saves nothing");
        key(VK_ESCAPE);
        check(!g_sheet.kind, "sheet: Esc closes it");
        sheet_open_delete("Fun");
        frame();
        key(VK_RETURN);
        check(!g_sheet.kind && names().size() == 1, "sheet: the delete question opens on Cancel, Enter alone deletes nothing");
        sheet_open_delete("Fun");
        frame();
        key(VK_TAB);
        key(VK_RETURN);
        check(!g_sheet.kind && names().empty(), "sheet: Tab to Delete and Enter deletes the profile");

        // the extra pages and the mouse stick through the same window: 8 clicks on the
        // logo, the knob grabbed, dragged and let go. The knob goes into a block of its
        // own, so a SteamVR that runs keeps its stick
        {
            g_mouse_block.rename(L"Local\\ancora_mouse_selftest", L"Local\\ancora_mouse_selftest_changed");
            auto send = [&](UINT m, float x, float y) { SendMessageW(g.hwnd, m, m == WM_LBUTTONUP ? 0 : MK_LBUTTON, MAKELPARAM((int)x, (int)y)); };
            auto tap = [&](const D2D1_RECT_F& r) {
                send(WM_LBUTTONDOWN, (r.left + r.right) / 2, (r.top + r.bottom) / 2);
                send(WM_LBUTTONUP, (r.left + r.right) / 2, (r.top + r.bottom) / 2);
                frame();
            };
            auto rect_of = [&](Id id, int hand) {
                for (const Region& r : g_regions) if (r.id == id && r.hand == hand) return r.r;
                return D2D1_RECT_F{-100, -100, -100, -100};
            };
            auto has = [&](Id id) { return rect_of(id, 0).left >= 0; };
            const AncoraMouse* blk = nullptr;
            auto block_hand = [&]() { blk = g_mouse_block.view(); return blk ? blk->hand : -2; };

            LogoTaps lt;
            check(lt.tap(1000) == 7 && lt.tap(2400) == 6 && lt.tap(4000) == 7,
                  "extras: a pause over 1.5 s between two logo clicks starts the count again");
            g_taps = LogoTaps{};
            frame();
            check(!g.cfg.extras && !has(ID_NAV_MOUSE) && g.logo_box.right > g.logo_box.left,
                  "extras: hidden at first, the rail has no Mouse stick entry");
            for (int k = 0; k < 7; ++k) tap(g.logo_box);
            check(!g.cfg.extras && g.status_note == sub(tr(S_note_extras_steps), {{L"n", L"1"}}),
                  "extras: 7 logo clicks count down in the footer and show nothing yet");
            tap(g.logo_box);
            check(g.cfg.extras && read_config(g_ini).extras && has(ID_NAV_MOUSE) && g.status_note == tr(S_note_extras_on),
                  "extras: the 8th click saves extras=1 and the rail shows the Mouse stick entry");

            auto mirror_ini = [&]() { return read_config(g_ini).mirror_right_on_left_click; };
            tap(rect_of(ID_NAV_DIAG, 0));
            bool off_first = g.page == PAGE_DIAG && !has(ID_MIRROR) && !has(ID_TILT);
            tap(rect_of(ID_NAV_GYRO, 0));
            off_first = off_first && g.page == PAGE_GYRO && has(ID_MIRROR) && !mirror_ini();
            tap(rect_of(ID_MIRROR, 0));
            check(off_first && mirror_ini() && g.cfg.mirror_right_on_left_click,
                  "mirror: the Controller gyro page has the one-handed play switch, Diagnostics no longer; a click saves it on");
            tap(rect_of(ID_MIRROR, 0));
            check(!mirror_ini(), "mirror: a second click saves it off");
            auto tilt_ini = [&](int hand) { return read_config(g_ini).tilt[hand]; };
            off_first = rect_of(ID_TILT, 1).left >= 0 && !tilt_ini(1).on;
            tap(rect_of(ID_TILT, 1));
            check(off_first && tilt_ini(1).on && g.cfg.tilt[1].on && !tilt_ini(0).on && !mirror_ini(),
                  "tilt: its switch on the same page saves right_tilt on");
            tap(rect_of(ID_TILT, 1));
            check(!tilt_ini(1).on, "tilt: a second click saves it off");
            tap(rect_of(ID_TILT_AUTO, 1));
            check(!tilt_ini(1).only_stuck && tilt_ini(0).only_stuck, "tilt: only when stuck is on by default, a click saves it off for that controller");
            tap(rect_of(ID_TILT_AUTO, 1));
            check(tilt_ini(1).only_stuck, "tilt: and on again");
            auto drag = [&](Id id, int hand, float f) {   // the knob's track is 12 inside its region at both ends
                D2D1_RECT_F r = rect_of(id, hand);
                float at = r.left + 12 + (r.right - r.left - 24) * f;
                send(WM_LBUTTONDOWN, at, (r.top + r.bottom) / 2);
                send(WM_LBUTTONUP, at, (r.top + r.bottom) / 2);
            };
            drag(ID_TILT_DEAD, 1, 0.5f);
            drag(ID_TILT_FULL, 1, 0.5f);
            check(tilt_ini(1).dead == 10 && tilt_ini(1).full == 35, "tilt: both angle sliders save, half way is 10 and 35 degrees");
            drag(ID_TILT_DEAD, 1, 1.0f);
            drag(ID_TILT_FULL, 1, 0.0f);
            check(tilt_ini(1).dead == 20 && tilt_ini(1).full == 21, "tilt: the full angle stays past the dead one");
            check(tilt_ini(1).limit_learn && rect_of(ID_TILT_LIMIT, 1).left >= 0, "tilt: the stuck limit is learned by default, its slider shown");
            tap(rect_of(ID_TILT_LEARN, 1));
            drag(ID_TILT_LIMIT, 1, 0.0f);
            check(!tilt_ini(1).limit_learn && tilt_ini(1).limit == kStuckLimitMin && tilt_ini(0).limit_learn,
                  "tilt: learning off, the stuck limit slider saves for that controller");
            drag(ID_TILT_LIMIT, 1, 1.0f);
            check(tilt_ini(1).limit == kStuckLimitMax, "tilt: the stuck limit goes up to its most");
            tap(rect_of(ID_TILT_LEARN, 1));
            check(tilt_ini(1).limit_learn && tilt_ini(1).limit == kStuckLimitMax, "tilt: learning on again keeps the set limit for later");
            drag(ID_TILT_LIMIT, 1, 0.5f);
            check(!tilt_ini(1).limit_learn && tilt_ini(1).limit < kStuckLimitMax, "tilt: moving the stuck limit while learned sets it, learning off");
            {
                CenterOffset keep = g.cfg.hand[1].center;
                g.cfg.hand[1].center = {true, 0.477f, 0.0f};
                drag(ID_TILT_LIMIT, 1, 0.0f);
                check(std::fabs(tilt_ini(1).limit - 0.63f) < 1e-6f, "tilt: the stuck limit stays kStuckBeyond past the saved center");
                g.cfg.hand[1].center = keep;
            }
            {
                D2D1_RECT_F r = rect_of(ID_TILT_LIMIT, 1);
                float mid = (r.left + r.right) / 2, at = (r.top + r.bottom) / 2;
                send(WM_LBUTTONDOWN, mid, at);
                float held = g.cfg.tilt[1].limit;
                SendMessageW(g.hwnd, WM_CAPTURECHANGED, 0, 0);
                send(WM_MOUSEMOVE, r.right - 12, at);
                check(g.drag_hand < 0 && g.cfg.tilt[1].limit == held && std::fabs(tilt_ini(1).limit - held) < 1e-6f,
                      "slider: another window takes the mouse, the drag ends there and is saved");
                send(WM_LBUTTONUP, mid, at);
            }
            {
                Live keep = g_live;
                g.cfg.tilt[1].limit_learn = true;
                g_live.valid = true;
                g_live.snap.tick_ms = GetTickCount64();
                g_live.snap.hand[1].tracked = 3;
                g_live.snap.hand[1].tilt_limit = 0.70f;   // stays: the driver publishes late
                for (int k = 0; k < 3; ++k) { slider_step(ID_TILT_LIMIT, 1, true); slider_commit(ID_TILT_LIMIT, 1); }
                check(std::fabs(tilt_ini(1).limit - 0.85f) < 1e-6f && !tilt_ini(1).limit_learn,
                      "tilt: quick arrow keys start at the learned limit and each one counts");
                g_live = keep;
            }
            tap(rect_of(ID_TILT_LEARN, 1));
            tap(rect_of(ID_GYRO_HAND, 0));
            check(g_gyro_hand == 0 && rect_of(ID_TILT, 0).left >= 0 && !has(ID_MIRROR), "tilt: the left controller has tilt but no one-handed play");
            tap(rect_of(ID_TILT, 0));
            drag(ID_TILT_FULL, 0, 1.0f);
            check(tilt_ini(0).on && tilt_ini(0).full == 60 && !tilt_ini(1).on && tilt_ini(1).full == 21,
                  "tilt: the left controller saves settings of its own");
            tap(rect_of(ID_TILT, 0));
            tap(rect_of(ID_GYRO_HAND, 1));

            tap(rect_of(ID_NAV_MOUSE, 0));
            tap(rect_of(ID_MOUSE_HAND, 1));
            check(g.page == PAGE_MOUSE && g_knob.hand == 1 && has(ID_MOUSE_PAD), "mouse: the page opens, the right controller chosen");
            float cx = g_knob.cx, cy = g_knob.cy, R = g_knob.R;
            send(WM_LBUTTONDOWN, cx + R * 0.95f, cy - R * 0.95f);
            check(!g_knob.held, "mouse: a press in the corner of the pad's square grabs nothing");
            send(WM_LBUTTONDOWN, cx + 10, cy + 10);
            check(g_knob.held && block_hand() == 1 && blk->x == 0 && blk->y == 0 && blk->magic == ANCORA_MOUSE_MAGIC,
                  "mouse: grabbing the knob holds the right stick, centered wherever it was grabbed");
            activate(ID_MOUSE_HAND, 0);
            check(g_knob.hand == 1 && g_knob.held, "mouse: the controller cannot change while the knob is held");
            send(WM_MOUSEMOVE, cx + 10 + R / 2, cy + 10);
            bool half = block_hand() == 1 && std::fabs(blk->x - 0.5f) < 0.01f && blk->y == 0;
            send(WM_MOUSEMOVE, cx + 10, cy + 10 - 3 * R);
            bool rim = std::fabs(blk->x) < 1e-6f && std::fabs(blk->y - 1.0f) < 1e-6f;
            check(half && rim, "mouse: half the radius to the right is half right, far up the screen holds full forward");
            send(WM_LBUTTONUP, cx + 10, cy + 10);
            check(!g_knob.held && block_hand() == -1 && blk->x == 0 && blk->y == 0 && (blk->seq & 1) == 0,
                  "mouse: letting go gives the stick back");
            send(WM_LBUTTONDOWN, cx, cy);
            key(VK_ESCAPE);
            check(!g_knob.held && block_hand() == -1 && g.page == PAGE_MOUSE, "mouse: Esc lets go of the knob and stays on the page");
            send(WM_LBUTTONDOWN, cx, cy);
            set_page(PAGE_STATUS);
            check(!g_knob.held && block_hand() == -1, "mouse: another page lets go of the knob");

            // the Gamepad page on a list of two pads: picking from the list, the stick on
            // the hand's own side, one pad stick per hand, the pick by press, the deadzone,
            // a pad that went away, and the pads let go when the page closes
            {
                PadListSource fake;
                PadList fl;
                fl.count = 2;
                strcpy_s(fl.id[0], "xinput:0");
                strcpy_s(fl.name[0], "Controller (Xbox One For Windows)");
                strcpy_s(fl.id[1], "hid:054c:0ce6");
                strcpy_s(fl.name[1], "DualSense Wireless Controller");
                fl.read[0].connected = fl.read[1].connected = true;
                fake.set(fl);
                g_pad_src = &fake;
                auto tick = [&]() { pad_page_tick(GetTickCount64()); frame(); };
                auto ini = [&]() { return read_config(g_ini); };
                tap(rect_of(ID_NAV_PAD, 0));
                tick();
                check(g.page == PAGE_PAD && fake.scans() == 1 && rect_of(ID_PAD_ROW, 2).left >= 0 && rect_of(ID_PAD_STICK, 1).left < 0,
                      "pad: the page lists the pads, no stick to choose before a pad is picked");
                tap(rect_of(ID_PAD_ROW, 2));
                Config c1 = ini();
                check(c1.hand[0].pad_device == "hid:054c:0ce6" && c1.hand[0].pad == PAD_LEFT,
                      "pad: picking a pad for the left controller saves it with the pad's left stick");
                tap(rect_of(ID_PAD_HAND, 1));
                tap(rect_of(ID_PAD_ROW, 2));
                c1 = ini();
                check(c1.hand[1].pad_device == "hid:054c:0ce6" && c1.hand[1].pad == PAD_RIGHT && rect_of(ID_PAD_STICK, 1).left < 0,
                      "pad: the same pad for the right one takes its right stick, the left stick is the left hand's");
                tap(rect_of(ID_PAD_STICK, 0));
                check(ini().hand[1].pad == PAD_OFF, "pad: the stick can be switched off");
                tap(rect_of(ID_PAD_LISTEN, 0));
                bool listening = g_padp.pick.listening();
                fl.read[0].buttons = 1;
                fake.set(fl);
                tick();
                c1 = ini();
                check(listening && !g_padp.pick.listening() && c1.hand[1].pad_device == "xinput:0" && c1.hand[1].pad == PAD_RIGHT,
                      "pad: a button pressed on a pad picks it for the right controller, with its right stick");
                tap(rect_of(ID_PAD_LISTEN, 0));
                key(VK_ESCAPE);
                check(!g_padp.pick.listening() && g.page == PAGE_PAD, "pad: Esc ends the pick by press and stays on the page");
                // the buttons tab: a control takes the next button pressed on the picked pad
                tap(rect_of(ID_PAD_TAB, 1));
                check(rect_of(ID_PAD_MAP, PC_HOLD).left >= 0 && rect_of(ID_PAD_MAP, PC_MENU).left < 0 && rect_of(ID_PAD_ROW, 0).left < 0,
                      "pad: the buttons tab lists the right controller's buttons, without a menu button");
                tap(rect_of(ID_PAD_MAP, PC_GRIP));
                tick();   // the button from the pick above is still held: it does not count
                bool waiting = g_padp.map_pick.on;
                fl.read[0].buttons = 1 | pad_bit(PB_R1);
                fake.set(fl);
                tick();
                c1 = ini();
                check(waiting && !g_padp.map_pick.on && c1.hand[1].pad_buttons.b[PC_GRIP] == PB_R1 && !c1.hand[0].pad_buttons.any(),
                      "pad: a new button pressed on the pad is saved for the control that asked");
                tap(rect_of(ID_PAD_MAP, PC_LOWER));
                bool asked = g_padp.map_pick.on;
                key(VK_ESCAPE);
                check(asked && !g_padp.map_pick.on && g.page == PAGE_PAD, "pad: Esc ends the wait for a button and stays on the page");
                tap(rect_of(ID_PAD_UNMAP, PC_GRIP));
                check(!ini().hand[1].pad_buttons.any() && rect_of(ID_PAD_UNMAP, PC_GRIP).left < 0, "pad: the cross takes the button away");
                tap(rect_of(ID_ONE_CONTROLLER, 0));
                bool one = ini().one_controller;
                tap(rect_of(ID_ONE_CONTROLLER, 0));
                check(one && !ini().one_controller, "pad: the switch for playing with one controller is saved");
                tap(rect_of(ID_PAD_TAB, 0));
                D2D1_RECT_F dz = rect_of(ID_PAD_DZ, 0);
                send(WM_LBUTTONDOWN, (dz.left + dz.right) / 2, (dz.top + dz.bottom) / 2);
                send(WM_LBUTTONUP, (dz.left + dz.right) / 2, (dz.top + dz.bottom) / 2);
                check(std::fabs(ini().pad_deadzone - 0.25f) < 0.011f, "pad: the deadzone slider saves pad_deadzone, half way is 0.25");
                tap(rect_of(ID_PAD_ROW, 0));
                c1 = ini();
                check(c1.hand[1].pad_device.empty() && c1.hand[1].pad == PAD_OFF, "pad: None takes the pad and its stick away");
                tap(rect_of(ID_PAD_HAND, 0));
                fl.count = 1;
                fake.set(fl);
                tick();
                check(rect_of(ID_PAD_ROW, 2).left < 0 && g.cfg.hand[0].pad_device == "hid:054c:0ce6",
                      "pad: a picked pad that went away stays picked, shown as not connected");
                int closes = fake.closes();
                set_page(PAGE_MOUSE);
                check(fake.closes() == closes + 1 && !g_padp.scanned, "pad: leaving the page lets go of the pads");
                g_pad_src = &g_pad_reader;
            }

            set_page(PAGE_MOUSE);
            frame();
            for (int k = 0; k < 5; ++k) tap(g.logo_box);
            check(g.cfg.extras && g.status_note == sub(tr(S_note_extras_hide_steps), {{L"n", L"3"}}),
                  "extras: the count down says the clicks hide the pages once they are shown");
            for (int k = 0; k < 3; ++k) tap(g.logo_box);
            check(!g.cfg.extras && !read_config(g_ini).extras && g.page == PAGE_STATUS && !has(ID_NAV_MOUSE) &&
                      g.status_note == tr(S_note_extras_off),
                  "extras: 8 more clicks hide the pages, from the Mouse stick page back to Status");
            check(!has(ID_NAV_GYRO), "gyro: no entry in the rail while the extra pages are hidden");
            set_page(PAGE_STATUS);
            bool in_profile = false;
            for (auto& kv : ancfg::profile_values(g.cfg)) in_profile |= kv.first == "extras";
            check(ancfg::get(read_file(g_ini), "extras") == "0" && !in_profile, "extras: kept in [ancora], not part of profiles");
            g_mouse_block.rename(L"" ANCORA_MOUSE_NAME, L"" ANCORA_MOUSE_EVENT);
        }
        if (bmp) bmp->Release();
        if (wic) wic->Release();
        g.hwnd = nullptr;   // the window goes with the process
        DeleteFileW(g_ini.c_str());
        g_ini = keep_ini;
    }

    // tune run on a simulated stick that never centers: it creeps forward and jitters
    // every frame, and after each flick it settles off center, never still
    uint32_t seed = 12345;
    auto noise = [&]() { seed = seed * 1664525u + 1013904223u; return ((seed >> 8) & 0xFFFF) / 65535.0f * 0.02f - 0.01f; };
    tune_reset(0);
    g_tune.stage = TUNE_REST;
    g_tune.t0 = 0;
    uint64_t now = 0;
    for (; now <= kRestMs + 33; now += 33) tune_feed(0.10f + noise(), 0.30f + now * 0.000004f + noise(), false, true, now);
    check(g_tune.stage == TUNE_FLICK && g_tune.pts.size() >= 40, "tune rest stage records about 10 points a second");
    for (int f = 0; f < kFlicks; ++f) {
        for (int k = 0; k < 6; ++k, now += 33) tune_feed(0.0f, 0.97f, true, true, now);          // full push
        for (int k = 0; k < 45; ++k, now += 33)                                                   // let go, creeping
            tune_feed(0.12f + noise(), 0.36f + k * 0.0015f + noise(), false, true, now);
    }
    check(g_tune.stage == TUNE_REVIEW && g_tune.flicks == kFlicks, "tune finishes all flicks on a stick that never centers");
    check(g_tune.result.peak > 0.3f && g_tune.result.peak < 0.5f && g_tune.result.direction == S_dir_forward,
          "tune result on the drifting stick: peak about 0.4, forward");
    check(g_tune.result.gate_ok, "tune: thumb was off after every release -> gate alone stops it");
    tune_reset(0);

    // redraw only on a visible change: a new snapshot with the same values to 0.01
    // draws nothing, a step of 0.01, the thumb or the page does
    {
        AncoraState keep = g_live.snap;
        bool valid = g_live.valid;
        g_live.valid = true;
        g_live.snap.tick_ms = 100000;
        g_live.snap.hand[0].raw_x = 0.300f;
        uint64_t k0 = view_key(100000);
        g_live.snap.seq += 2;
        g_live.snap.hand[0].raw_x = 0.302f;
        bool same = view_key(100000) == k0;
        g_live.snap.hand[0].raw_x = 0.312f;
        bool moved = view_key(100000) != k0;
        g_live.snap.hand[0].raw_x = 0.300f;
        g_live.snap.hand[1].touch = !g_live.snap.hand[1].touch;
        bool touched = view_key(100000) != k0;
        g_live.snap.hand[1].touch = !g_live.snap.hand[1].touch;
        g.page = PAGE_DIAG;
        bool paged = view_key(100000) != k0;
        g.page = PAGE_STATUS;
        bool back = view_key(100000) == k0;
        g_live.snap = keep;
        g_live.valid = valid;
        check(same && moved && touched && paged && back,
              "redraw: same values to 0.01 draw nothing, a 0.01 step, the thumb or the page draw");
    }

    // update check: versions, the release list and its notes (ancora_update.h)
    {
        upd::Version a = upd::parse_version("v0.2.10"), b = upd::parse_version("0.2.9"), d = upd::parse_version("dev");
        check(a.ok && b.ok && !d.ok && upd::compare(a, b) > 0 && upd::compare(b, a) < 0 && upd::compare(a, a) == 0,
              "update: versions compare by number, 0.2.10 after 0.2.9, dev is no version");
        std::vector<upd::Release> rel;
        check(upd::parse_releases(kFakeReleases, rel) && rel.size() == 4 && rel[0].version.v[2] == 7 && rel[3].version.v[1] == 1,
              "update: release list read newest first, drafts and tags without a version left out");
        rel.resize(4);   // the checks below then fail instead of reading past the end
        check(rel[0].setup_url == L"https://github.com/poipoisiophina/ancora/releases/download/v0.2.7/ancora-setup-0.2.7.exe" &&
                  rel[0].setup_size == 3712345 && rel[0].sha256.size() == 64 && rel[0].date == L"2026-12-02",
              "update: the setup asset, its size and SHA-256 digest");
        check(rel[1].setup_url.empty(), "update: a setup outside the repository's release downloads is refused");
        {
            std::vector<upd::Release> nod;
            upd::parse_releases(R"json([{"tag_name":"v0.3.0","draft":false,"assets":[{"name":"ancora-setup-0.3.0.exe",
                "size":100,"browser_download_url":"https://github.com/poipoisiophina/ancora/releases/download/v0.3.0/ancora-setup-0.3.0.exe"}]}])json",
                                nod);
            std::atomic<uint64_t> got{0}, total{0};
            std::atomic<bool> stop{false};
            upd::Release fake = nod.empty() ? upd::Release{} : nod[0];
            fake.setup_url = L"https://github.com/poipoisiophina/ancora/releases/download/v0.3.0/ancora-setup-0.3.0.exe";
            std::wstring why;
            check(nod.size() == 1 && nod[0].setup_url.empty() &&
                      !upd::download_setup(fake, L"test", std::wstring(tmp) + L"ancora_selftest.exe", got, total, stop, &why) &&
                      why == L"no checksum for this setup",
                  "update: a setup without GitHub's digest is never run, its page is offered");
        }
        const auto& n = rel[0].notes;
        check(n.size() == 3 && n[0].kind == upd::KIND_NEW && n[0].items.size() == 2 && n[1].kind == upd::KIND_IMPROVED &&
                  n[2].kind == upd::KIND_FIXED && n[2].items[0] == L"The tray icon comes back after Explorer restarts",
              "update: notes in sections by heading, credits and the changelog link dropped");
        check(rel[1].notes.empty(), "update: a release with only the changelog link has no notes");
        check(rel[2].notes.size() == 1 && rel[2].notes[0].items.size() == 1 &&
                  rel[2].notes[0].items[0] == L"bump the actions group with 4 updates",
              "update: GitHub's generated notes keep the change, not the contributors");
        check(rel[3].notes.size() == 1 && rel[3].notes[0].title.empty(), "update: plain text notes are one untitled section");
        g_upd.rel = rel;
        g.cfg.update_skip = "0.2.7";
        g_upd.installed = upd::parse_version("0.2.6");
        bool skipped = !upd_available() && upd_newer();
        g.cfg.update_skip.clear();
        check(skipped && upd_available(), "update: a skipped version is not offered, the next one is");
        auto stage_as = [](const wchar_t* package) { g_upd.staged = package; g_upd.staged_version = staged_version(package); };
        stage_as(L"v0-2-7-20261218040941");
        check(upd_ready() && !upd_available(), "update: the version that waits for the next start is not offered again");
        stage_as(L"v0-2-6-20261218040941");
        check(!upd_ready() && upd_available(), "update: a release newer than the waiting one is offered");
        stage_as(L"p20261218040941");
        check(upd_ready() && !g_upd.staged_version.ok, "update: a waiting package without a version in its name still shows as ready");
        stage_as(L"");
        check(!upd_ready() && upd_available(), "update: nothing waits, the release is offered");
        g_upd.installed = upd::parse_version("0.2.7");
        check(!upd_available(), "update: nothing offered when the newest is installed");
        g_upd.rel.clear();
        Config uc = read_config(p);
        check(uc.update_check && uc.update_skip.empty(), "update: check on and nothing skipped by default");
    }

    // languages: every shipped file parses, has every key and no others, and keeps
    // the English placeholders; English itself is complete
    g.langs = lang_list();
    check(g.langs.size() >= 2, "language files are embedded");
    g.en = load_lang(L"en");
    check(g.en.error.empty() && g.en.missing() == 0 && g.en.unknown.empty(), "English has every string");
    auto u8 = [](const std::wstring& w) {
        std::string u(WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr), 0);
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), u.data(), (int)u.size(), nullptr, nullptr);
        return u;
    };
    for (auto& li : g.langs) {
        Lang l = load_lang(li.code);
        std::string code = u8(li.code), why;
        if (!l.error.empty()) why += " error: " + u8(l.error);
        for (int k = 0; k < S_COUNT; ++k) {
            if (l.s[k].empty()) why += std::string(" missing ") + kStrKey[k];
            else if (lang_placeholders(l.s[k]) != lang_placeholders(g.en.s[k]))
                why += std::string(" placeholders ") + kStrKey[k];
        }
        for (auto& x : l.unknown) why += " unknown " + u8(x);
        std::string what = "language " + code + " (" + u8(li.name) + (li.rtl ? ", rtl" : "") + ") complete" + why;
        check(why.empty(), what.c_str());
    }
    std::vector<LangInfo> fake(5);
    const wchar_t* codes[5] = {L"en", L"pt-BR", L"zh-Hans", L"zh-Hant", L"he"};
    for (int k = 0; k < 5; ++k) fake[k].code = codes[k];
    check(lang_match(fake, L"pt-PT") == L"pt-BR", "Windows pt-PT picks pt-BR when there is no pt-PT");
    {
        std::vector<LangInfo> pt(2);
        pt[0].code = L"pt-BR"; pt[1].code = L"pt-PT";
        check(lang_match(pt, L"pt-PT") == L"pt-PT" && lang_match(pt, L"pt-BR") == L"pt-BR" && lang_match(pt, L"pt-AO") != L"",
              "Windows pt-PT picks pt-PT, pt-BR picks pt-BR, other Portuguese picks one of them");
    }
    check(lang_match(fake, L"zh-CN") == L"zh-Hans" && lang_match(fake, L"zh-TW") == L"zh-Hant" &&
          lang_match(fake, L"zh-HK") == L"zh-Hant" && lang_match(fake, L"zh-Hans-SG") == L"zh-Hans",
          "Windows Chinese variants pick simplified or traditional");
    check(lang_match(fake, L"he-IL") == L"he" && lang_match(fake, L"xx-YY").empty(), "region tags fall back to the language");
    check(lang_resolve(fake, L"he") == L"he" && lang_resolve(fake, L"qps-plocm") == L"qps-plocm", "explicit setting wins");
    g.rtl = false;
    check(sub(L"{n} of {total}, {n}", {{L"n", L"2"}, {L"total", L"6"}}) == L"2 of 6, 2", "placeholders fill every use");
    g.rtl = true;
    std::wstring isod = sub(L"x {v}", {{L"v", L"0.45"}});
    check(isod == std::wstring(L"x \x200f\x202a") + L"0.45" + L"\x202c", "rtl embeds filled values");
    g.rtl = false;
    Lang ps;
    lang_pseudo(ps, g.en, true);
    check(ps.info.rtl && ps.missing() == 0 && lang_placeholders(ps.s[S_step_flick_push]) ==
          lang_placeholders(g.en.s[S_step_flick_push]), "pseudo mirrored language keeps placeholders");
    std::string bad = "<?xml version=\"1.0\"?><!DOCTYPE x [<!ENTITY a \"aaaa\">]><language code=\"x\"><nav_tune>&a;</nav_tune></language>";
    LangInfo bi;
    Lang bl;
    check(!lang_parse(bad, bi, &bl), "a language file with a DTD is refused");

    // SteamVR registration edits (ancora_steamvr.h), on temp copies of Steam files;
    // their progress messages (including the expected "cannot read" of the broken
    // file case) are kept out of the test log
    {
        svr::quiet() = true;
        svr::Json j;
        std::string src = "\xEF\xBB\xBF{\"a\":[1,-2.5e3,true,null,\"x\\\"\\\\\\u00e9\\ud83d\\ude00\\n\"],\"b\":{},\"c\":[]}";
        check(svr::json_parse(src, j) && j.o.size() == 3 && j.o[0].second.a[1].s == "-2.5e3" &&
              j.o[0].second.a[4].s == "x\"\\\xC3\xA9\xF0\x9F\x98\x80\n", "json reads BOM, numbers as text, escapes and surrogates");
        std::string w;
        svr::json_write(w, j);
        svr::Json back;
        std::string w2;
        check(svr::json_parse(w, back) && (svr::json_write(w2, back), w2 == w) && back.o[0].first == "a" &&
              back.o[2].first == "c", "json write round trips and keeps key order");
        check(!svr::json_parse("{\"a\":1,}", j) && !svr::json_parse("{\"a\":1} x", j) && !svr::json_parse("", j) &&
              !svr::json_parse(std::string(200, '['), j), "broken or too deep json is refused");

        std::wstring dir = std::wstring(tmp) + L"ancora_selftest_steam";
        svr::remove_tree(dir);
        svr::make_dirs(dir);
        std::wstring bak = dir + L"\\backup", app = dir + L"\\appconfig.json", set = dir + L"\\steamvr.vrsettings";
        std::wstring man = L"C:\\Users\\T\\AppData\\Local\\ancora\\ancora.vrmanifest";
        std::string mu = svr::utf8(man);
        auto load = [](const std::wstring& p) { std::string s; svr::Json r; svr::read_all(p, s); svr::json_parse(s, r); return r; };
        auto backups = [&]() { int n = 0; WIN32_FIND_DATAW fd; HANDLE f = FindFirstFileW((bak + L"\\*.bak").c_str(), &fd);
                               if (f != INVALID_HANDLE_VALUE) { do ++n; while (FindNextFileW(f, &fd)); FindClose(f); } return n; };

        check(svr::appconfig_register(app, man, bak) && load(app).find("manifest_paths")->a.size() == 1 &&
              load(app).find("manifest_paths")->a[0].s == mu && backups() == 0, "register creates a missing appconfig.json");
        svr::write_all(app, "{\"manifest_paths\":[\"D:\\\\other\\\\x.vrmanifest\",\"E:\\\\old\\\\ANCORA.vrmanifest\"],\"keep\":7}");
        check(svr::appconfig_register(app, man, bak), "register edits an existing appconfig.json");
        svr::Json a = load(app);
        check(a.find("manifest_paths")->a.size() == 2 && a.find("manifest_paths")->a[0].s == "D:\\other\\x.vrmanifest" &&
              a.find("manifest_paths")->a[1].s == mu && a.find("keep")->s == "7" && backups() == 1,
              "old ancora manifest replaced, others kept, backup made");
        check(svr::appconfig_register(app, man, bak) && backups() == 1, "repeated register writes nothing");
        svr::write_all(app, "{ broken");
        check(!svr::appconfig_register(app, man, bak) && load(app).type == svr::Json::Null, "unreadable appconfig.json left alone");

        svr::write_all(app, "{\"manifest_paths\":[\"D:\\\\other\\\\x.vrmanifest\",\"" + std::string("C:\\\\a\\\\ancora.vrmanifest") + "\"]}");
        svr::write_all(set, "{\"driver_ancora\":{\"x\":1},\"ancora.panel\":{},\"steamvr\":{\"y\":2},"
                            "\"system.generated.ancora_probe.exe\":{},\"system.generated.probe.exe\":{}}");
        int before = backups();
        auto unapp = [](svr::Json& x) { return svr::appconfig_set(x, std::string()); };
        check(svr::edit_json(set, bak, svr::vrsettings_strip) == svr::Edit::Written &&
              svr::edit_json(app, bak, unapp) == svr::Edit::Written && backups() == before + 2,
              "unregister strips both files with backups");
        svr::Json s = load(set);
        check(s.o.size() == 2 && s.o[0].first == "steamvr" && s.find("steamvr")->find("y")->s == "2" &&
              s.find("system.generated.probe.exe") && load(app).find("manifest_paths")->a.size() == 1,
              "only ancora's entries removed, a plain probe.exe section of another program stays");
        check(svr::edit_json(set, bak, svr::vrsettings_strip) == svr::Edit::Unchanged &&
              svr::edit_json(app, bak, unapp) == svr::Edit::Unchanged && backups() == before + 2,
              "second unregister changes nothing and makes no backup");
        check(svr::edit_json(dir + L"\\missing.json", bak, svr::vrsettings_strip) == svr::Edit::Unchanged,
              "missing Steam file is skipped");
        svr::remove_tree(dir);
        svr::quiet() = false;
    }

    // update staged while SteamVR runs (ancora_staged.h), on a made up install folder. Each
    // "power cut" is the state the files are in when the PC stops at that step
    {
        std::wstring root = std::wstring(tmp) + L"ancora_selftest_staged";
        const std::wstring loader = staged::loader_file(), logic = staged::logic_file(), panel = L"ancora.exe";
        auto save = [&](const std::wstring& rel, const std::string& text) {
            std::wstring f = root + L"\\" + rel;
            staged::make_folder(f.substr(0, f.find_last_of(L'\\')));
            svr::write_all(f, text);
        };
        auto all = [&](const std::string& loader_is, const std::string& rest_is) {
            std::string a, b, e;
            svr::read_all(root + L"\\" + loader, a);
            svr::read_all(root + L"\\" + logic, b);
            svr::read_all(root + L"\\" + panel, e);
            return a == loader_is && b == rest_is && e == rest_is;
        };
        auto package = [&](const std::wstring& name, const std::string& version) {
            for (const std::wstring& f : {loader, logic, panel}) save(L"update\\" + name + L"\\" + f, version);
        };
        auto fresh = [&] {
            staged::remove_folder(root);
            for (const std::wstring& f : {loader, logic, panel}) save(f, "v1");
            save(L"ancora.ini", "mine");
        };
        auto gone = [&] { return !staged::is_folder(staged::update_dir(root)); };
        using staged::Applied;

        fresh();
        check(staged::apply(root) == Applied::Nothing && all("v1", "v1"), "staged update: a start without one changes nothing");
        package(L"p2", "v2");
        check(staged::apply(root) == Applied::Nothing && all("v1", "v1"),
              "staged update: power cut while setup writes it, the old version stays");
        check(staged::stage(root, L"p2") && all("v2", "v1"), "staged update: only the loader file changes before the next start");
        std::string ini;
        check(staged::apply(root) == Applied::Done && all("v2", "v2") && gone() &&
              svr::read_all(root + L"\\ancora.ini", ini) && ini == "mine", "staged update: the next start applies it, ancora.ini stays");
        check(staged::apply(root) == Applied::Nothing && all("v2", "v2"), "staged update: applied once only");

        fresh();
        package(L"p2", "v2");
        staged::stage(root, L"p2");
        staged::put(root + L"\\update\\p2\\" + logic, root + L"\\" + logic);
        check(staged::apply(root) == Applied::Done && all("v2", "v2") && gone(),
              "staged update: power cut while it is applied, the next start does the rest");

        fresh();
        package(L"p2", "v2");
        staged::write_ready(root, {L"p2"});
        check(staged::apply(root) == Applied::Nothing && all("v2", "v1") && staged::apply(root) == Applied::Done && all("v2", "v2"),
              "staged update: power cut before the loader is in place, never a new logic with the old loader");

        fresh();
        package(L"p2", "v2");
        staged::stage(root, L"p2");
        package(L"p3", "v3");
        check(staged::stage(root, L"p3") && !staged::is_folder(staged::update_dir(root) + L"\\p2") &&
              staged::apply(root) == Applied::Done && all("v3", "v3"), "staged update: a second one before the next start replaces the first");

        fresh();
        package(L"p2", "v2");
        staged::stage(root, L"p2");
        package(L"p3", "v3");
        staged::write_ready(root, {L"p2", L"p3"});
        check(staged::apply(root) == Applied::Done && all("v3", "v2") && staged::apply(root) == Applied::Done &&
              all("v3", "v3") && gone(), "staged update: power cut while the second is staged, the first is applied, then the second");

        fresh();
        package(L"p2", "v2");
        DeleteFileW((root + L"\\update\\p2\\" + logic).c_str());
        check(!staged::stage(root, L"p2") && !staged::stage(root, L"..") && all("v1", "v1"),
              "staged update: an incomplete package or a path as its name is refused");

        // files that are in use: this exe stands in for the running panel and loader
        fresh();
        wchar_t me[MAX_PATH]{};
        GetModuleFileNameW(nullptr, me, MAX_PATH);
        CopyFileW(me, (root + L"\\" + loader).c_str(), FALSE);
        CopyFileW(me, (root + L"\\" + panel).c_str(), FALSE);
        HMODULE m1 = LoadLibraryExW((root + L"\\" + loader).c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
        HMODULE m2 = LoadLibraryExW((root + L"\\" + panel).c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
        package(L"p2", "v2");
        check(m1 && m2 && staged::stage(root, L"p2") && staged::apply(root) == Applied::Done && all("v2", "v2"),
              "staged update: a loader and a panel in use are replaced");
        if (m1) FreeLibrary(m1);
        if (m2) FreeLibrary(m2);
        staged::remove_replaced(root + L"\\" + loader);
        staged::remove_replaced(root + L"\\" + panel);
        check(staged::entries(root + L"\\" + loader + L".old*").empty() && staged::entries(root + L"\\" + panel + L".old*").empty(),
              "staged update: the replaced files go once nothing uses them");
        staged::remove_folder(root);
    }
    std::printf("%d test(s), %d failure(s)\n", count, fails);
    return fails ? 1 : 0;
}

// --pads: the gamepads as the driver lists them, with the ids ancora.ini uses; with
// --watch their sticks and buttons, ten times a second for 10 seconds
int pads_command(bool watch) {
    PadReader r;
    r.scan();
    const PadList& l = r.list();
    if (!l.count) std::printf("no gamepad found\n");
    for (int k = 0; k < l.count; ++k) std::printf("%-16s %s\n", l.id[k], l.name[k]);
    for (int n = 0; watch && n < 100; ++n) {
        Sleep(100);
        if (n % 10 == 9) r.scan();
        else for (int k = 0; k < l.count; ++k) r.poll(k);
        for (int k = 0; k < l.count; ++k) {
            const PadReading& p = l.read[k];
            std::string held;
            for (int b = 0; b < PB_END; ++b) if (p.buttons & pad_bit(b)) held += " " + pad_button_name(b);
            std::printf("%-16s left %+.2f %+.2f  right %+.2f %+.2f  triggers %.2f %.2f  buttons%s%s\n", l.id[k], p.lx, p.ly, p.rx, p.ry,
                        p.lt, p.rt, held.c_str(), p.connected ? "" : "  (not answering)");
        }
    }
    return 0;
}

void attach_console() {
    // stdout already redirected to a file or pipe: keep it
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN) return;
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* f;
        freopen_s(&f, "CONOUT$", "w", stdout);
    }
}
