#include "win.hpp"
#include <d3d11.h>
#include <wrl/client.h>
using namespace lab;
using Microsoft::WRL::ComPtr;
struct Sample {
    LONGLONG q;
    int delay;
};
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_CLOSE || m == WM_KEYDOWN && a == VK_ESCAPE) {
        DestroyWindow(w);
        return 0;
    }
    if (m == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    int n = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &n);
    if (!args)
        return 2;
    int seconds = n > 1 ? _wtoi(args[1]) : 30;
    fs::path path = n > 2 ? args[2] : L"FrameLab-Bench.csv";
    bool wait = n == 4 && !wcscmp(args[3], L"--wait-capture");
    LocalFree(args);
    if (seconds < 8 || seconds > 1200 || path.extension() != L".csv" || fs::exists(path))
        return 2;
    // Do not charge the consent dialog or collector startup to the measured run.
    if (wait) {
        auto name = benchReady(GetCurrentProcessId());
        Handle cancel(CreateEventW(nullptr, TRUE, FALSE, (name + L".Cancel").c_str()));
        if (!cancel.ok() || GetLastError() == ERROR_ALREADY_EXISTS)
            return 5;
        Handle ready(CreateEventW(nullptr, TRUE, FALSE, name.c_str()));
        if (!ready.ok() || GetLastError() == ERROR_ALREADY_EXISTS)
            return 5;
        HANDLE events[] = {ready, cancel};
        if (WaitForMultipleObjects(2, events, FALSE, 240000) != WAIT_OBJECT_0)
            return 5;
    }
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = inst;
    wc.lpszClassName = L"VSEM.Bench";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    auto win =
        CreateWindowW(wc.lpszClassName, L"FrameLab  /  DirectX 11  /  QPC   •   Esc", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                      CW_USEDEFAULT, CW_USEDEFAULT, 960, 540, nullptr, nullptr, inst, nullptr);
    if (!win)
        return 3;
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 3;
    sd.OutputWindow = win;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain> sc;
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                                             D3D11_SDK_VERSION, &sd, &sc, &d, nullptr, &ctx)))
        return 3;
    ComPtr<ID3D11Texture2D> buffer;
    ComPtr<ID3D11RenderTargetView> rt;
    if (FAILED(sc->GetBuffer(0, IID_PPV_ARGS(&buffer))) ||
        FAILED(d->CreateRenderTargetView(buffer.Get(), nullptr, &rt)))
        return 3;
    Handle timer(CreateWaitableTimerExW(nullptr, nullptr, 0x2, TIMER_MODIFY_STATE | SYNCHRONIZE));
    if (!timer.ok())
        return 3;
    vector<Sample> data;
    data.reserve(seconds * 600);
    ShowWindow(win, SW_SHOW);
    SetForegroundWindow(win);
    double freq = hz();
    auto origin = ticks(), prev = origin;
    int next = 5000, idx = 0;
    bool running = true;
    while (running) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT)
                running = false;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running)
            break;
        double t = (ticks() - origin) * 1000. / freq;
        if (t >= seconds * 1000)
            break;
        int delay = 0;
        if (t >= next) {
            delay = array{8, 16, 33, 100}[idx++ % 4];
            next += 1500;
        }
        float x = float(.5 + .5 * sin(t * .003));
        float color[] = {.035f, .12f + .07f * x, .17f + .08f * x, 1};
        ctx->ClearRenderTargetView(rt.Get(), color);
        double remaining = 2. + delay - (ticks() - prev) * 1000. / freq;
        if (remaining > 0.01) {
            LARGE_INTEGER due;
            due.QuadPart = -LONGLONG(remaining * 10000);
            if (!SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
                return 3;
            WaitForSingleObject(timer, 500);
        }
        auto q = ticks();
        auto rc = sc->Present(0, 0);
        if (FAILED(rc))
            return 3;
        data.push_back({q, delay});
        prev = q;
    }
    if (!running)
        return 5;
    ofstream out(path, ios::binary);
    if (!out)
        return 4;
    out << "QPC,Frequency,MsBetweenPresents,DelayMs,TimeInSeconds\r\n" << setprecision(15);
    for (size_t i = 1; i < data.size(); i++)
        out << data[i].q << ',' << freq << ',' << (data[i].q - data[i - 1].q) * 1000. / freq << ',' << data[i].delay
            << ',' << (data[i].q - origin) / freq << "\r\n";
    out.close();
    return out ? 0 : 4;
}
