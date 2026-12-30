#include "win.hpp"
#include "view.hpp"
#include <windowsx.h>
#include <commdlg.h>
#include <d2d1.h>
#include <dwrite.h>
#include <dwmapi.h>
#include <wincodec.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <optional>
#include <set>
namespace lab {
using Microsoft::WRL::ComPtr;
static void ok(HRESULT h) {
    if (FAILED(h))
        throw runtime_error("graphics");
}
static ComPtr<ID2D1Factory> factory;
static ComPtr<IDWriteFactory> writeFactory;
static ComPtr<ID2D1HwndRenderTarget> screen;
static ComPtr<IWICImagingFactory> wic;
static map<tuple<int, int, int>, ComPtr<IDWriteTextFormat>> fonts;
struct Canvas : Paint {
    ID2D1RenderTarget *rt;
    ComPtr<ID2D1SolidColorBrush> brush;
    Canvas(ID2D1RenderTarget *p) : rt(p) { ok(rt->CreateSolidColorBrush(D2D1::ColorF(0U), &brush)); }
    void box(float x, float y, float w, float h, unsigned c, float r) override {
        brush->SetColor(D2D1::ColorF(c));
        rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), r, r), brush.Get());
    }
    void line(float x, float y, float u, float v, unsigned c, float width) override {
        brush->SetColor(D2D1::ColorF(c));
        rt->DrawLine({x, y}, {u, v}, brush.Get(), width);
    }
    void text(float x, float y, float w, float h, string s, float sz, unsigned c, int wt, int align) override {
        auto &font = fonts[{int(sz), wt, align}];
        if (!font) {
            ok(writeFactory->CreateTextFormat(L"Segoe UI", nullptr, (DWRITE_FONT_WEIGHT)wt, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, sz, L"ru-RU", &font));
            font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            font->SetTextAlignment(align == 1   ? DWRITE_TEXT_ALIGNMENT_CENTER
                                   : align == 2 ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                                : DWRITE_TEXT_ALIGNMENT_LEADING);
        }
        brush->SetColor(D2D1::ColorF(c));
        auto str = wide(s);
        rt->DrawText(str.c_str(), UINT32(str.size()), font.Get(), D2D1::RectF(x, y, x + w, y + h), brush.Get(),
                     D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
};
static void png(fs::path file, View &v) {
    ComPtr<IWICBitmap> bitmap;
    ok(wic->CreateBitmap(1740, 1140, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap));
    ComPtr<ID2D1RenderTarget> rt;
    auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96, 96);
    ok(factory->CreateWicBitmapRenderTarget(bitmap.Get(), props, &rt));
    Canvas c(rt.Get());
    rt->BeginDraw();
    rt->SetTransform(D2D1::Matrix3x2F::Scale(1.5f, 1.5f));
    v.draw(c);
    ok(rt->EndDraw());
    ComPtr<IWICStream> stream;
    ok(wic->CreateStream(&stream));
    ok(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> enc;
    ok(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc));
    ok(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    ok(enc->CreateNewFrame(&frame, nullptr));
    ok(frame->Initialize(nullptr));
    ok(frame->SetSize(1740, 1140));
    auto pf = GUID_WICPixelFormat32bppBGRA;
    ok(frame->SetPixelFormat(&pf));
    ok(frame->WriteSource(bitmap.Get(), nullptr));
    ok(frame->Commit());
    ok(enc->Commit());
}
struct Form {
    HWND w = nullptr;
    bool done = false, accept = false;
    vector<HWND> edits;
    static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
        auto *self = (Form *)GetWindowLongPtrW(w, GWLP_USERDATA);
        if (m == WM_NCCREATE)
            SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW *)b)->lpCreateParams);
        if (self) {
            if (m == WM_CLOSE || (m == WM_COMMAND && (LOWORD(a) == IDOK || LOWORD(a) == IDCANCEL))) {
                self->accept = m == WM_COMMAND && LOWORD(a) == IDOK;
                self->done = true;
                return 0;
            }
            if (m == WM_CTLCOLORSTATIC || m == WM_CTLCOLOREDIT) {
                SetTextColor((HDC)a, RGB(230, 238, 241));
                SetBkColor((HDC)a, RGB(28, 33, 41));
                return (LRESULT)background();
            }
        }
        return DefWindowProcW(w, m, a, b);
    }
    static HBRUSH background() {
        static HBRUSH b = CreateSolidBrush(RGB(28, 33, 41));
        return b;
    }
    bool edit(HWND parent, string title, vector<pair<string, string>> &fields, bool en) {
        WNDCLASSW cl{};
        cl.hInstance = GetModuleHandleW(nullptr);
        cl.lpfnWndProc = proc;
        cl.lpszClassName = L"VSEM.Settings";
        cl.hbrBackground = background();
        cl.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassW(&cl);
        RECT pr;
        GetWindowRect(parent, &pr);
        MONITORINFO mi{sizeof mi};
        GetMonitorInfoW(MonitorFromWindow(parent, MONITOR_DEFAULTTONEAREST), &mi);
        int columns = fields.size() > 8 ? 2 : 1, rows = (int(fields.size()) + columns - 1) / columns;
        float dpi =
            min({GetDpiForWindow(parent) / 96.f, (mi.rcWork.right - mi.rcWork.left) / (float)(columns * 450 + 40),
                 (mi.rcWork.bottom - mi.rcWork.top) / (float)(rows * 50 + 160)});
        auto s = [&](int n) { return int(dpi * n); };
        int width = s(columns * 450 + 24), height = s(142 + rows * 50);
        w = CreateWindowExW(WS_EX_DLGMODALFRAME, cl.lpszClassName, wide(title).c_str(),
                            WS_POPUP | WS_CAPTION | WS_SYSMENU, (mi.rcWork.left + mi.rcWork.right - width) / 2,
                            (mi.rcWork.top + mi.rcWork.bottom - height) / 2, width, height, parent, nullptr,
                            cl.hInstance, this);
        if (!w)
            return false;
        HFONT font =
            CreateFontW(-s(16), 0, 0, 0, 400, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        auto make = [&](LPCWSTR klass, string txt, DWORD style, int x, int y, int width, int code) {
            auto q = CreateWindowExW(0, klass, wide(txt).c_str(), WS_CHILD | WS_VISIBLE | style, s(x), s(y), s(width),
                                     s(32), w, (HMENU)(INT_PTR)code, cl.hInstance, nullptr);
            SendMessageW(q, WM_SETFONT, (WPARAM)font, 1);
            return q;
        };
        for (int i = 0; i < int(fields.size()); i++) {
            int x = 18 + 450 * (i / rows), y = 19 + (i % rows) * 50;
            make(L"STATIC", fields[i].first, SS_CENTERIMAGE, x, y, 198, 0);
            auto q = make(L"EDIT", fields[i].second, WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, x + 198, y, 222, 100 + i);
            SendMessageW(q, EM_SETLIMITTEXT, 100, 0);
            edits.push_back(q);
        }
        make(L"BUTTON", "OK", WS_TABSTOP | BS_DEFPUSHBUTTON, 450 * columns - 266, rows * 50 + 33, 118, IDOK);
        make(L"BUTTON", en ? "Cancel" : "Отмена", WS_TABSTOP, 450 * columns - 136, rows * 50 + 33, 118, IDCANCEL);
        EnableWindow(parent, FALSE);
        ShowWindow(w, SW_SHOW);
        SetFocus(edits[0]);
        MSG msg{};
        while (!done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == WM_KEYDOWN && (msg.wParam == VK_ESCAPE || msg.wParam == VK_RETURN)) {
                accept = msg.wParam == VK_RETURN;
                break;
            }
            if (!IsDialogMessageW(w, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        if (accept)
            for (size_t i = 0; i < fields.size(); i++) {
                wchar_t buf[128] = {};
                GetWindowTextW(edits[i], buf, 128);
                fields[i].second = utf(buf);
            }
        EnableWindow(parent, TRUE);
        DestroyWindow(w);
        SetForegroundWindow(parent);
        DeleteObject(font);
        return accept;
    }
};
struct App : View {
    HWND w = nullptr;
    float scale = 1, ox = 0, oy = 0;
    DWORD pid = 0;
    unique_ptr<Capture> cap;
    bool elevated = false, closing = false, tray = false, modal = false;
    fs::path home;
    Config cfg;
    DWORD ticksWait = 0;
    bool slowTimer = false;
    NOTIFYICONDATAW note{sizeof(note)};
    string T(string ru, string enText) { return tr(ru, enText); }
    void refresh() { InvalidateRect(w, nullptr, FALSE); }
    void paint() {
        // A pending WM_PAINT must not recreate the Direct2D target in the tray.
        if (!IsWindowVisible(w) || IsIconic(w))
            return;
        RECT rc;
        GetClientRect(w, &rc);
        if (!rc.right || !rc.bottom)
            return;
        auto size = D2D1::SizeU(rc.right, rc.bottom);
        if (!screen) {
            ok(factory->CreateHwndRenderTarget(D2D1::RenderTargetProperties(),
                                               D2D1::HwndRenderTargetProperties(w, size), &screen));
            screen->SetDpi(96, 96);
        }
        if (screen->GetPixelSize().width != size.width || screen->GetPixelSize().height != size.height)
            ok(screen->Resize(size));
        scale = min(size.width / 1160.f, size.height / 760.f);
        ox = (size.width - scale * 1160) / 2;
        oy = (size.height - scale * 760) / 2;
        Canvas c(screen.Get());
        screen->BeginDraw();
        screen->Clear(D2D1::ColorF(0x101317U));
        screen->SetTransform(D2D1::Matrix3x2F(scale, 0, 0, scale, ox, oy));
        draw(c);
        if (FAILED(screen->EndDraw()))
            screen.Reset();
    }
    int ask(string body, bool confirm = false) {
        return MessageBoxW(w, wide(body).c_str(), L"VSEM FrameLab",
                           confirm ? MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION : MB_OK | MB_ICONINFORMATION);
    }
    int popup(const vector<string> &items) {
        auto menu = CreatePopupMenu();
        int i = 0;
        for (auto &s : items)
            AppendMenuW(menu, MF_STRING, ++i, wide(s).c_str());
        POINT pt;
        GetCursorPos(&pt);
        SetForegroundWindow(w);
        auto ans = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, w, nullptr);
        DestroyMenu(menu);
        return ans;
    }
    fs::path choose(bool output = false, int ext = 0, bool local = false) {
        wchar_t name[32768] = {};
        OPENFILENAMEW of{sizeof of};
        of.hwndOwner = w;
        of.lpstrFile = name;
        of.nMaxFile = 32768;
        const wchar_t *filters[] = {L"FrameLab JSON\0*.json\0", L"FrameLab CSV\0*.csv\0", L"PNG\0*.png\0"};
        const wchar_t *suffixes[] = {L"json", L"csv", L"png"};
        of.lpstrFilter = output ? filters[ext] : L"PresentMon / FrameLab\0*.csv;*.json\0";
        of.lpstrDefExt = output ? suffixes[ext] : nullptr;
        if (local)
            of.lpstrInitialDir = home.c_str();
        of.Flags =
            OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (output ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
        if (!(output ? GetSaveFileNameW(&of) : GetOpenFileNameW(&of)))
            return {};
        fs::path path(name);
        if (wcsncmp(name, L"\\\\", 2) == 0 || GetDriveTypeW(path.root_path().c_str()) == DRIVE_REMOTE)
            throw runtime_error("local");
        if (output && _wcsicmp(path.extension().c_str(), (wstring(L".") + suffixes[ext]).c_str()))
            throw runtime_error("extension");
        return path;
    }
    void config(bool read) {
        auto path = home / L"options-v1.txt";
        if (read) {
            ifstream f(path);
            Config c;
            int language = 0;
            if (f >> language >> c.window >> c.minimum >> c.factor >> c.deviations >> c.margin) {
                Run r;
                r.cfg = c;
                r.frames.emplace_back();
                try {
                    validate(r);
                    en = language == 1;
                    cfg = c;
                } catch (...) {
                }
            }
        } else {
            ofstream f(path);
            f.exceptions(ios::failbit | ios::badbit);
            f << setprecision(17) << en << ' ' << cfg.window << ' ' << cfg.minimum << ' ' << cfg.factor << ' ' << cfg.deviations << ' '
              << cfg.margin;
            f.close();
        }
    }
    void init(bool portable) {
        if (portable) {
            home = binary().parent_path() / L"data";
            if (GetDriveTypeW(home.root_path().c_str()) == DRIVE_REMOTE)
                throw runtime_error("local storage required");
        } else {
            PWSTR loc = nullptr;
            ok(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &loc));
            home = fs::path(loc) / L"VSEM-FrameLab";
            CoTaskMemFree(loc);
        }
        fs::create_directories(home);
        folder = utf(home.wstring());
        config(true);
        DragAcceptFiles(w, TRUE);
        BOOL dark = TRUE;
        DwmSetWindowAttribute(w, 20, &dark, sizeof dark);
        note.hWnd = w;
        note.uID = 1;
        note.uFlags = NIF_MESSAGE | NIF_TIP | NIF_ICON;
        note.uCallbackMessage = WM_APP + 7;
        SetTimer(w, 1, 250, nullptr);
    }
    // The timer only refreshes the UI and checks capture state. Packet
    // delivery, hotkeys and stop requests do not depend on its cadence.
    void backgroundTimer(bool slow) {
        if (slowTimer != slow && SetTimer(w, 1, slow ? 1000 : 250, nullptr))
            slowTimer = slow;
    }
    void setTray(bool enabled) {
        if (!enabled) {
            if (tray)
                Shell_NotifyIconW(NIM_DELETE, &note);
            tray = false;
            return;
        }
        note.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(capturing ? 102 : 101));
        auto tip = wide("FrameLab   " + (capturing ? T("ИДЁТ ЗАПИСЬ", "RECORDING")
                                         : waiting ? T("Ожидание", "Waiting")
                                                   : T("Открыть", "Open")));
        wcsncpy_s(note.szTip, tip.c_str(), _TRUNCATE);
        tray = Shell_NotifyIconW(tray ? NIM_MODIFY : NIM_ADD, &note) != 0;
    }
    void restore() {
        ShowWindow(w, SW_RESTORE);
        SetForegroundWindow(w);
        setTray(false);
    }
    bool pick(bool automatic = false) {
        auto list = targets(cs);
        if (list.empty()) {
            if (cs) {
                target = "cs2.exe";
                pid = 0;
            } else
                status = T("Игра не найдена", "No process found");
            return false;
        }
        int i = 0;
        if (!automatic || list.size() > 1) {
            vector<string> names;
            for (auto &[id, s] : list)
                names.push_back(utf(s) + "   /   " + to_string(id));
            i = popup(names) - 1;
            if (i < 0)
                return false;
        }
        pid = list[i].first;
        target = utf(list[i].second) + "   ·   " + to_string(pid);
        return true;
    }
    void start(bool elevate) {
        if (hot && !RegisterHotKey(w, 1, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_F9)) {
            hot = false;
            ask(T("Горячая клавиша занята. Запись без меток.", "Hotkey unavailable. Capturing without markers."));
        }
        live.clear();
        source.clear();
        clock = "00:00";
        waiting = true;
        elevated = elevate;
        cap = make_unique<Capture>();
        cap->preview.show(page == Rec && IsWindowVisible(w) && !IsIconic(w));
        cap->begin(pid, full, elevate);
    }
    void stopNow() {
        backgroundTimer(false);
        if (cap)
            cap->requestStop();
        else {
            waiting = false;
            if (tray)
                setTray(true);
        }
        refresh();
    }
    void tick() {
        if (modal)
            return;
        if (!cap) {
            if (waiting && cs && ++ticksWait % 4 == 0) {
                auto v = targets(true);
                if (v.empty())
                    return;
                waiting = false;
                if (v.size() > 1)
                    restore();
                if (pick(true))
                    start(false);
                refresh();
            }
            return;
        }
        if (cap->done) {
            backgroundTimer(false);
            auto c = std::move(cap);
            UnregisterHotKey(w, 1);
            waiting = capturing = false;
            if (closing) {
                DestroyWindow(w);
                return;
            }
            if (tray)
                setTray(true);
            if (c->error == ERROR_ACCESS_DENIED && !elevated && !full) {
                restore();
                modal = true;
                bool go =
                    ask(T("Нет прав для ETW. Разрешить отдельный сборщик через UAC? Без него доступны импорт и разбор.",
                          "ETW access denied. Elevate the collector via UAC? Offline review remains available."),
                        true) == IDYES;
                modal = false;
                if (go) {
                    start(true);
                    return;
                }
            }
            loadInfo = "CPU  " + num(c->cpu, 2) + " %     /     RAM  " + num(c->peakMB, 1) + " MB     /     " +
                       T("Потери  ", "Lost  ") + to_string(c->lost) +
                       T("    /    Синхронизация  ", "    /    Startup  ") + to_string(c->startup);
            if (c->error && c->error != ERROR_BUFFER_OVERFLOW)
                source = status = errorText(c->error, en);
            else if (c->run.frames.empty())
                source = status =
                    T("Кадры не получены. Проверьте процесс и права.", "No frames. Check the process and permissions.");
            else {
                source = "ETW   /   " + to_string(c->run.frames.size()) + T(" интервалов", " intervals");
                if (c->kernel)
                    source += "   ·   System " + errorText(c->kernel, en);
                c->run.cfg = cfg;
                assign(make_shared<Run>(std::move(c->run)));
                if (c->kernel)
                    status = source;
                if (c->error == ERROR_BUFFER_OVERFLOW)
                    status = errorText(c->error, en);
            }
            if (cs) {
                pid = 0;
                target = "cs2.exe";
            }
            refresh();
            return;
        }
        if (!cap->running)
            return;
        if (!capturing) {
            capturing = true;
            waiting = false;
            if (tray)
                setTray(true);
        }
        bool visible = IsWindowVisible(w) && !IsIconic(w);
        backgroundTimer(!visible && !cap->stop && !closing);
        cap->preview.show(visible && page == Rec);
        if (!visible)
            return;
        int secs = int((ticks() - cap->start.load()) / hz());
        clock =
            (secs < 600 ? "0" : "") + to_string(secs / 60) + ":" + (secs % 60 < 10 ? "0" : "") + to_string(secs % 60);
        if (page == Rec) {
            Run rec;
            rec.frames = cap->preview.snapshot();
            auto id = mainStream(rec);
            live.clear();
            for (auto &f : rec.frames)
                if (f.stream == id)
                    live.push_back(f);
        }
        source = cap->kernel
                     ? "System ETW   /   " + errorText(cap->kernel, en)
                     : "PresentData   ·   ETW   /   " + (full ? T("Расширенная", "Detailed") : T("Базовая", "Basic"));
        loadInfo = "CPU   " + num(cap->cpu) + " %     /     RAM   " + num(cap->memory, 1) + " MB     /     " +
                   T("Потери   ", "Lost   ") + to_string(cap->lost);
        refresh();
    }
    double parse(string s) {
        replace(s.begin(), s.end(), ',', '.');
        size_t used = 0;
        double v = stod(s, &used);
        if (used != s.size() || !isfinite(v) || v < 0 || v > 86400)
            throw invalid_argument("number");
        return v;
    }
    void conditions() {
        vector<pair<string, string>> f;
        auto fill = [&](string n, Condition &c) {
            f.push_back({n + T("Карта", "Map"), c.map});
            f.push_back({n + T("Участок", "Segment"), c.section});
            f.push_back({n + T("Разрешение", "Resolution"), c.resolution});
            f.push_back({n + T("Лимит FPS", "FPS limit"), c.limit});
            f.push_back({n + T("Драйвер", "Driver"), c.driver});
            f.push_back({n + T("Настройка", "Setting"), c.setting});
            f.push_back({n + T("Значение", "Value"), c.value});
        };
        fill("A   ", ca);
        f.push_back({T("Прогрев, с", "Warmup, s"), num(warmup / 1000, 2)});
        fill("B   ", cb);
        f.push_back({T("Окно, с (0 авто)", "Window, s (0 auto)"), num(length / 1000, 2)});
        if (!Form().edit(w, T("Условия A / B", "A / B conditions"), f, en))
            return;
        auto get = [&](int k) {
            return Condition{f[k].second,     f[k + 1].second, f[k + 2].second, f[k + 3].second,
                             f[k + 4].second, f[k + 5].second, f[k + 6].second};
        };
        auto dur = parse(f[15].second);
        warmup = parse(f[7].second) * 1000;
        length = dur * 1000;
        ca = get(0);
        cb = get(8);
    }
    void detector() {
        vector<pair<string, string>> f = {{T("История, мс", "Window, ms"), num(cfg.window, 0)},
                                          {T("Минимум кадров", "Min frames"), to_string(cfg.minimum)},
                                          {T("Медиана ×", "Median ×"), num(cfg.factor)},
                                          {"MAD ×", num(cfg.deviations)},
                                          {T("Запас, мс", "Margin, ms"), num(cfg.margin)}};
        if (!Form().edit(w, T("Детектор", "Detector"), f, en))
            return;
        Config c{parse(f[0].second), parse(f[2].second), parse(f[3].second), parse(f[4].second),
                 unsigned(parse(f[1].second))};
        Run v;
        v.frames.emplace_back();
        v.cfg = c;
        validate(v);
        cfg = c;
        config(false);
        if (run) {
            run->cfg = cfg;
            assign(run);
        }
    }
    void fileOut(bool local) {
        if (!run)
            return;
        int k = local ? 0
                      : popup({"JSON   /   FrameLab", "CSV   /   " + T("Кадры", "Frames"),
                               "PNG   /   " + T("Разбор", "Review")}) -
                            1;
        if (k < 0)
            return;
        string pre = summary(*run, result, en) + "\n\n" +
                     T("Числа, относительное время и псевдонимы. Без путей и имён. Сохранить?",
                       "Numbers, relative times and aliases. No names or paths. Save?");
        if (ask(pre, true) != IDYES)
            return;
        auto path =
            local ? home / (L"Session-" + to_wstring(chrono::system_clock::now().time_since_epoch().count()) + L".json")
                  : choose(true, k);
        if (path.empty())
            return;
        if (k == 2) {
            View safe;
            safe.en = en;
            safe.assign(run);
            safe.select(sel);
            safe.zoom = zoom;
            safe.context = context;
            safe.center = center;
            safe.shown = shown;
            png(path, safe);
        } else
            save(path, *run, result);
        status = T("Сохранено локально", "Saved locally");
    }
    void openSession(const fs::path &path) {
        auto ext = path.extension().wstring();
        if ((_wcsicmp(ext.c_str(), L".csv") && _wcsicmp(ext.c_str(), L".json")) ||
            path.native().starts_with(L"\\\\") || GetDriveTypeW(path.root_path().c_str()) == DRIVE_REMOTE)
            throw runtime_error("local CSV or JSON");
        auto r = make_shared<Run>(load(path));
        if (!r->hasDetector)
            r->cfg = cfg;
        assign(r);
        status.clear();
        focus = hover = 0;
    }
    void handle(int id, float pointer = 0) {
        if (!id)
            return;
        status.clear();
        focus = 0;
        if (id >= Rec && id <= Check) {
            page = id;
            if (cap)
                cap->preview.show(page == Rec && IsWindowVisible(w) && !IsIconic(w));
            if (page == Check)
                info = diagnostics(en);
            return;
        }
        if (id >= Row) {
            shown = false;
            select(id - Row);
            return;
        }
        if ((cap || waiting) && (id == Detail || id == Hot || id == Profile || id == Pick || id == Settings))
            return;
        switch (id) {
        case Lang:
            en = !en;
            config(false);
            if (page == Check)
                info = diagnostics(en);
            break;
        case Profile:
            cs = !cs;
            pid = 0;
            target = cs ? "cs2.exe" : T("Выбрать игру", "Select game");
            break;
        case Pick:
            pick();
            break;
        case Hot:
            hot = !hot;
            break;
        case Detail:
            full = !full;
            break;
        case Sample:
            assign(make_shared<Run>(demo()));
            break;
        case Open:
        case Manage: {
            auto path = choose(false, 0, id == Manage);
            if (path.empty())
                return;
            openSession(path);
            break;
        }
        case RemoveSession: {
            vector<fs::path> paths;
            vector<string> names;
            for (auto &f : fs::directory_iterator(home))
                if (f.is_regular_file() && !f.is_symlink() && f.path().extension() == L".json" &&
                    f.path().filename().wstring().starts_with(L"Session-")) {
                    paths.push_back(f.path());
                    names.push_back(utf(f.path().filename().wstring()));
                }
            if (names.empty()) {
                status = T("Сохранённых сеансов нет", "No saved sessions");
                return;
            }
            int j = popup(names) - 1;
            if (j >= 0 && ask(T("Удалить запись ", "Delete ") + names[j] + "?", true) == IDYES)
                fs::remove(paths[j]);
            break;
        }
        case Record:
            if (cap || waiting) {
                stopNow();
                break;
            }
            if (!pid && cs && targets(true).empty()) {
                waiting = true;
                source = T("Ожидание cs2.exe", "Waiting for cs2.exe");
                break;
            }
            if (!pid && !pick(cs))
                return;
            if (cs && pid) {
                auto choices = targets(true);
                if (none_of(choices.begin(), choices.end(), [&](auto &c) { return c.first == pid; })) {
                    pid = 0;
                    waiting = true;
                    return;
                }
            }
            if (full &&
                ask(T("Для системных событий могут потребоваться дополнительные права. Запустить только сборщик через "
                      "UAC? «Нет» — попробовать без повышения.",
                      "System events can require extra rights. Elevate just the collector? No tries normal rights."),
                    true) == IDYES)
                start(true);
            else
                start(false);
            break;
        case Context:
            context = !context;
            if (!result.peaks.empty())
                select(sel);
            break;
        case ZoomIn:
            context = false;
            zoom = min(512., zoom * 2);
            break;
        case ZoomFit:
            context = false;
            zoom = 1;
            break;
        case ZoomOut:
            context = false;
            zoom = max(1., zoom / 2);
            break;
        case ShowDisplay:
            shown = !shown;
            break;
        case Prev:
        case Next:
            if (!result.peaks.empty()) {
                shown = false;
                select((sel + result.peaks.size() + (id == Prev ? -1 : 1)) % result.peaks.size());
            }
            break;
        case Chart:
            if (run) {
                double time = lo + clamp((pointer - 92) / 1008., 0., 1.) * (hi - lo);
                center = time;
                if (shown || result.peaks.empty())
                    return;
                auto dist = [&](auto &e) { return abs(run->frames[e.peak].t - time); };
                auto it = min_element(result.peaks.begin(), result.peaks.end(),
                                      [&](auto &x, auto &y) { return dist(x) < dist(y); });
                if (dist(*it) < (hi - lo) * .04)
                    select(it - result.peaks.begin());
            }
            break;
        case ViewCard:
        case Clip:
            if (run) {
                string text = summary(*run, result, en);
                if (!result.peaks.empty())
                    text += "\n\n" + card(*run, result, sel, en);
                if (id == ViewCard) {
                    ask(text);
                    break;
                }
                if (ask(text + "\n\n" + T("Копировать?", "Copy?"), true) != IDYES)
                    return;
                auto u = wide(text);
                auto n = (u.size() + 1) * sizeof(wchar_t);
                if (OpenClipboard(w)) {
                    auto mem = GlobalAlloc(GMEM_MOVEABLE, n);
                    if (mem) {
                        auto q = GlobalLock(mem);
                        if (q) {
                            memcpy(q, u.c_str(), n);
                            GlobalUnlock(mem);
                            EmptyClipboard();
                            if (!SetClipboardData(CF_UNICODETEXT, mem))
                                GlobalFree(mem);
                        } else
                            GlobalFree(mem);
                    }
                    CloseClipboard();
                }
            }
            break;
        case Export:
        case Save:
            fileOut(id == Save);
            break;
        case ExcludeRange:
            if (run) {
                vector<pair<string, string>> f = {{T("От, с", "From, s"), num(lo / 1000)},
                                                  {T("До, с", "To, s"), num(hi / 1000)}};
                int cmd = popup({T("Исключить диапазон", "Exclude range"), T("Вернуть все интервалы", "Restore all")});
                if (!cmd)
                    return;
                if (cmd == 1 && !Form().edit(w, T("Загрузка или меню", "Loading or menu"), f, en))
                    return;
                double start = parse(f[0].second) * 1000, end = parse(f[1].second) * 1000;
                if (cmd == 1 && end <= start)
                    throw invalid_argument("range");
                for (auto &v : run->frames)
                    if (cmd == 2)
                        v.flags &= ~Exclude;
                    else if (v.t >= start && v.t - v.ms <= end)
                        v.flags |= Exclude;
                assign(run);
            }
            break;
        case Tags:
        case AddA:
        case AddB:
        case ClearAB: {
            if (id == Tags)
                conditions();
            else if (id == ClearAB) {
                a.clear();
                b.clear();
                ca = cb = {};
                length = warmup = 0;
            } else {
                auto file = choose(false, 0, true);
                if (file.empty())
                    return;
                auto next = make_shared<Run>(load(file));
                if (!next->hasDetector)
                    next->cfg = cfg;
                size_t used = next->frames.size();
                for (auto v : {&a, &b})
                    for (auto &r : *v)
                        used += r->frames.size();
                if (used > 6000000 || a.size() + b.size() >= 40)
                    throw runtime_error("limit");
                (id == AddA ? a : b).push_back(next);
            }
            diff = compare(a, b, ca, cb, warmup, length);
            break;
        }
        case Settings:
            detector();
            break;
        case Refresh:
            info = diagnostics(en);
            break;
        case Second: {
            vector<HMONITOR> screens;
            EnumDisplayMonitors(
                nullptr, nullptr,
                [](HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL {
                    ((vector<HMONITOR> *)p)->push_back(m);
                    return TRUE;
                },
                (LPARAM)&screens);
            auto me = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
            if (screens.size() < 2) {
                status = T("Второй экран не найден", "No second screen");
                break;
            }
            auto it = find(screens.begin(), screens.end(), me);
            auto m = screens[(it - screens.begin() + 1) % screens.size()];
            MONITORINFO mi{sizeof mi};
            GetMonitorInfoW(m, &mi);
            ShowWindow(w, SW_RESTORE);
            auto r = mi.rcWork;
            MoveWindow(w, r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
            break;
        }
        }
    }
    void act(int id, float x = 0) {
        if (modal)
            return;
        modal = true;
        try {
            handle(id, x);
        } catch (...) {
            status = T("Проверьте формат, размер файла и значения полей", "Check file format, size and field values");
        }
        modal = false;
        refresh();
    }
    LRESULT message(UINT msg, WPARAM a, LPARAM b) {
        switch (msg) {
        case WM_DROPFILES: {
            auto drop = reinterpret_cast<HDROP>(a);
            wchar_t path[32768]{};
            auto n = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
            auto len = n == 1 ? DragQueryFileW(drop, 0, path, 32768) : 0;
            DragFinish(drop);
            if (modal || cap || waiting)
                status = T("Завершите запись перед открытием файла", "Stop recording to open a file");
            else {
                try {
                    if (!len || len >= 32767)
                        throw runtime_error("drop");
                    openSession(path);
                } catch (...) {
                    status = T("Нужен один локальный файл CSV или JSON", "Drop one local CSV or JSON file");
                }
            }
            refresh();
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            try {
                paint();
            } catch (...) {
                screen.Reset();
            }
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_GETMINMAXINFO:
            ((MINMAXINFO *)b)->ptMinTrackSize = {780, 550};
            return 0;
        case WM_DPICHANGED: {
            auto r = (RECT *)b;
            SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_TIMER:
            tick();
            return 0;
        case WM_SIZE:
            if (cap)
                cap->preview.show(a != SIZE_MINIMIZED && page == Rec && IsWindowVisible(w));
            if (a == SIZE_MINIMIZED) {
                screen.Reset();
                live.clear();
                setTray(true);
                if (tray)
                    ShowWindow(w, SW_HIDE);
            } else {
                backgroundTimer(false);
                refresh();
            }
            return 0;
        case WM_APP + 7:
            if (b == WM_LBUTTONUP)
                restore();
            else if (b == WM_RBUTTONUP) {
                int n = popup({T("Открыть", "Open"), T("Остановить", "Stop"), T("Выход", "Exit")});
                if (n == 1)
                    restore();
                if (n == 2)
                    stopNow();
                if (n == 3)
                    PostMessageW(w, WM_CLOSE, 0, 0);
            }
            return 0;
        case WM_HOTKEY:
            if (cap && cap->running) {
                DWORD fg = 0;
                GetWindowThreadProcessId(GetForegroundWindow(), &fg);
                if (fg == pid)
                    cap->mark = ticks();
            }
            return 0;
        case WM_MOUSEMOVE:
        case WM_LBUTTONUP: {
            float x = (GET_X_LPARAM(b) - ox) / scale, y = (GET_Y_LPARAM(b) - oy) / scale;
            int current = hit(x, y);
            if (msg == WM_LBUTTONUP) {
                act(current, x);
                return 0;
            }
            if (hover != current) {
                hover = current;
                refresh();
            }
            SetCursor(LoadCursor(nullptr, current ? IDC_HAND : IDC_ARROW));
            return 0;
        }
        case WM_MOUSEWHEEL:
            if (page == Review && run)
                act(GET_WHEEL_DELTA_WPARAM(a) > 0 ? ZoomIn : ZoomOut);
            return 0;
        case WM_KEYDOWN:
            if (a == VK_TAB && !hits.empty()) {
                int pos = -1;
                for (int i = 0; i < (int)hits.size(); i++)
                    if (hits[i].id == focus)
                        pos = i;
                int n = int(hits.size());
                bool reverse = GetKeyState(VK_SHIFT) < 0;
                if (pos < 0 && reverse)
                    pos = 0;
                focus = hits[(pos + n + (reverse ? -1 : 1)) % n].id;
                refresh();
            } else if (a == VK_RETURN || a == VK_SPACE)
                act(focus);
            else if (a >= VK_F1 && a <= VK_F4)
                act(Rec + int(a - VK_F1));
            else if (page == Review && run && (a == VK_LEFT || a == VK_RIGHT))
                act(a == VK_LEFT ? Prev : Next);
            else if (GetKeyState(VK_CONTROL) < 0 && a == 'O')
                act(Open);
            return 0;
        case WM_CLOSE:
            if (cap) {
                closing = true;
                backgroundTimer(false);
                cap->requestStop();
            } else
                DestroyWindow(w);
            return 0;
        case WM_DESTROY:
            setTray(false);
            KillTimer(w, 1);
            UnregisterHotKey(w, 1);
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(w, msg, a, b);
    }
};
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    auto *self = (App *)GetWindowLongPtrW(w, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        self = (App *)((CREATESTRUCTW *)b)->lpCreateParams;
        self->w = w;
        SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)self);
    }
    if (!self)
        return DefWindowProcW(w, m, a, b);
    try {
        return self->message(m, a, b);
    } catch (...) {
        self->status = "FrameLab  /  Error";
        return 0;
    }
}
int launch(HINSTANCE inst) {
    ok(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
    ok(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                           (IUnknown **)writeFactory.GetAddressOf()));
    ok(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool render = args && argc == 3 && !wcscmp(args[1], L"--render-demo");
    fs::path preview = render ? args[2] : L"";
    bool portable = args && argc >= 2 && !wcscmp(args[1], L"--portable");
    int first = portable ? 2 : 1;
    fs::path input = args && argc == first + 1 ? args[first] : L"";
    LocalFree(args);
    if (render) {
        int rc = 0;
        try {
            if (preview.native().starts_with(L"\\\\") ||
                GetDriveTypeW(fs::absolute(preview).root_path().c_str()) == DRIVE_REMOTE)
                throw runtime_error("local output required");
            fs::create_directories(preview);
            View v;
            v.assign(make_shared<Run>(demo()));
            for (int i = 1; i <= 5; ++i) {
                v.en = i == 5;
                v.page = v.en ? int(Review) : i;
                auto path = preview / (v.en ? "en.png" : "view" + to_string(i) + ".png");
                png(path, v);
                if (fs::file_size(path) < 4096)
                    throw runtime_error("empty render");
            }
        } catch (...) {
            rc = 4;
        }
        fonts.clear();
        writeFactory.Reset();
        factory.Reset();
        wic.Reset();
        return rc;
    }
    App app;
    WNDCLASSW cl{};
    cl.lpfnWndProc = proc;
    cl.hInstance = inst;
    cl.hCursor = LoadCursor(nullptr, IDC_ARROW);
    cl.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(101));
    cl.lpszClassName = L"VSEM.FrameLab.1";
    RegisterClassW(&cl);
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    float factor = min({GetDpiForSystem() / 96.f, (work.right - work.left) / 1210.f, (work.bottom - work.top) / 850.f});
    int width = int(1176 * factor), height = int(803 * factor);
    auto win = CreateWindowExW(0, cl.lpszClassName, L"VSEM FrameLab", WS_OVERLAPPEDWINDOW,
                               (work.left + work.right - width) / 2, (work.top + work.bottom - height) / 2, width,
                               height, nullptr, nullptr, inst, &app);
    if (!win)
        return 1;
    app.init(portable);
    if (!input.empty()) {
        try {
            app.openSession(fs::absolute(input));
        } catch (...) {
            app.status = app.T("Не удалось открыть CSV или JSON", "Could not open CSV or JSON");
        }
    }
    ShowWindow(win, SW_SHOW);
    UpdateWindow(win);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    fonts.clear();
    screen.Reset();
    writeFactory.Reset();
    factory.Reset();
    wic.Reset();
    return 0;
}
} // namespace lab
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return 1;
    int rc = 1;
    try {
        rc = lab::launch(inst);
    } catch (...) {
        MessageBoxW(nullptr, L"Ошибка запуска / Initialization failed", L"VSEM FrameLab", MB_ICONERROR);
    }
    CoUninitialize();
    return rc;
}
