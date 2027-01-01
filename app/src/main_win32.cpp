// RuBi app - Windows entry point (desktop window only).
// Based on the Steam Link Pyrowave app (same author, MIT).
// SPDX-License-Identifier: MIT
#include "RmlUi_Include_GL3.h"
#include "RmlUi_Renderer_GL3.h"
#include "RmlUi_Platform_Win32.h"

#include <RmlUi/Core.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <atomic>
#include <memory>
#include <thread>

#include "settings_model.h"
#include "ui.h"

namespace fs = std::filesystem;

namespace {

const wchar_t *kWndClass = L"RuBiWindow";
const wchar_t *kTitle = L"RuBi";

fs::path exe_dir()
{
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return fs::path(std::wstring(buf, n)).parent_path();
}

void log_line(const char *fmt, ...)
{
    static fs::path p = rubi::data_dir() / "logs" / "app.log";
    FILE *f = _wfopen(p.c_str(), L"a");
    if (!f) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(f, "%02d:%02d:%02d ", st.wHour, st.wMinute, st.wSecond);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

class Log : public SystemInterface_Win32 {
public:
    bool LogMessage(Rml::Log::Type type, const Rml::String &message) override
    {
        if (type <= Rml::Log::LT_WARNING) log_line("[rml] %s", message.c_str());
        return true;
    }
};

void open_path(const std::string &utf8)
{
    std::wstring w = RmlWin32::ConvertToUTF16(utf8);
    HINSTANCE r = ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if ((INT_PTR)r <= 32) ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + w + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
}

// The install folder: <install>\app\RuBi\RuBi.exe (frame\ and the scripts are in
// <install>). Run from a build folder, the exe's own folder.
fs::path install_dir()
{
    fs::path e = exe_dir();
    fs::path up = e.parent_path().parent_path();
    std::error_code ec;
    if (fs::exists(up / L"Install-Frame.ps1", ec)) return up;
    return e;
}

std::string app_version()
{
    std::ifstream f(install_dir() / L"VERSION");
    std::string v;
    std::getline(f, v);
    while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
    return v.empty() ? "(dev)" : v;
}

DWORD g_vrserver = 0;   // its process ID, from the last steamvr_uptime()

// seconds vrserver.exe has been running, 0 = running but not known how long, -1 = not running
double steamvr_uptime()
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe))
        if ((found = _wcsicmp(pe.szExeFile, L"vrserver.exe") == 0)) break;   // pe stays on it
    CloseHandle(snap);
    g_vrserver = found ? pe.th32ProcessID : 0;
    if (!found) return -1;
    double up = 0;
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID)) {
        FILETIME c, e, k, u, now;
        if (GetProcessTimes(p, &c, &e, &k, &u)) {
            GetSystemTimeAsFileTime(&now);
            auto v = [](const FILETIME &f) { return (double)((uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime) / 1e7; };
            up = std::max(0.0, v(now) - v(c));
        }
        CloseHandle(p);
    }
    return up;
}

// Does vrserver.exe have driver_rubi.dll loaded? 1 yes, 0 no, -1 can't tell. Not from rubi.log's file time: the driver keeps
// the file open, and Windows may show an old time for it. A yes is final for that process; a no is asked again every 10 s.
int driver_loaded()
{
    static DWORD pid = 0;
    static int answer = -1;
    static ULONGLONG asked = 0;
    if (!g_vrserver) return -1;
    const ULONGLONG now = GetTickCount64();
    if (pid == g_vrserver && (answer == 1 || now - asked < 10000)) return answer;
    pid = g_vrserver;
    asked = now;
    answer = -1;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
    if (snap == INVALID_HANDLE_VALUE) return answer;
    MODULEENTRY32W me = {};
    me.dwSize = sizeof(me);
    int seen = 0;
    bool ok = false;
    for (BOOL more = Module32FirstW(snap, &me); more; more = Module32NextW(snap, &me)) {
        ++seen;
        if ((ok = _wcsicmp(me.szModule, L"driver_rubi.dll") == 0)) break;
    }
    CloseHandle(snap);
    if (ok) answer = 1;
    else if (seen > 5) answer = 0;     // a real list, without it
    return answer;
}

// Opens the headset installer in its own console window: it asks for the Frame's address, and ssh asks for the
// password there (typed by the user, never seen by this app).
void run_headset(const std::string &what)
{
    fs::path ps1 = install_dir() / L"Install-Frame.ps1";
    std::error_code ec;
    if (!fs::exists(ps1, ec)) {
        MessageBoxW(nullptr, L"Install-Frame.ps1 is missing from the install folder. Reinstall RuBi.", kTitle,
                    MB_ICONERROR);
        return;
    }
    std::wstring args = L"-NoProfile -ExecutionPolicy Bypass -File \"" + ps1.wstring() + L"\" -FromApp";
    if (what == "uninstall") args += L" -Uninstall";
    ShellExecuteW(nullptr, L"open", L"powershell.exe", args.c_str(), install_dir().c_str(), SW_SHOWNORMAL);
}

// ---- OpenGL 3.3 core context on a window ----
typedef HGLRC(WINAPI *PFN_wglCreateContextAttribsARB)(HDC, HGLRC, const int *);
typedef BOOL(WINAPI *PFN_wglSwapIntervalEXT)(int);

bool create_gl(HWND hwnd, HDC *out_dc, HGLRC *out_rc)
{
    HDC dc = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;
    pfd.cStencilBits = 8;
    int pf = ChoosePixelFormat(dc, &pfd);
    if (!pf || !SetPixelFormat(dc, pf, &pfd)) return false;
    HGLRC tmp = wglCreateContext(dc);
    if (!tmp || !wglMakeCurrent(dc, tmp)) return false;
    auto create = (PFN_wglCreateContextAttribsARB)wglGetProcAddress("wglCreateContextAttribsARB");
    HGLRC rc = nullptr;
    if (create) {
        const int attrs[] = {0x2091, 3, 0x2092, 3, 0x9126, 0x00000001, 0};   // 3.3 core
        rc = create(dc, nullptr, attrs);
    }
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(tmp);
    if (!rc || !wglMakeCurrent(dc, rc)) return false;
    if (auto swap = (PFN_wglSwapIntervalEXT)wglGetProcAddress("wglSwapIntervalEXT")) swap(1);
    *out_dc = dc;
    *out_rc = rc;
    return true;
}

float window_scale(HWND hwnd)
{
    typedef UINT(WINAPI * PFN_GetDpiForWindow)(HWND);
    static auto fn = (PFN_GetDpiForWindow)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    UINT dpi = fn && hwnd ? fn(hwnd) : 96;
    return dpi / 96.0f;
}

void enable_dpi_awareness()
{
    typedef BOOL(WINAPI * PFN_SetCtx)(HANDLE);
    if (auto fn = (PFN_SetCtx)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"))
        if (fn((HANDLE)-4)) return;   // per-monitor v2
    SetProcessDPIAware();
}

// ---- desktop window ----
struct Desktop {
    HWND hwnd = nullptr;
    HDC dc = nullptr;
    HGLRC rc = nullptr;
    Rml::Context *ctx = nullptr;
    RenderInterface_GL3 *ren = nullptr;
    TextInputMethodEditor_Win32 ime;
    bool redraw = true;
    int w = 0, h = 0;
};
Desktop *g_desk = nullptr;

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    Desktop *d = g_desk;
    switch (msg) {
    case WM_CLOSE: PostQuitMessage(0); return 0;
    case WM_SIZE:
        if (d && d->ctx) {
            d->w = LOWORD(lp);
            d->h = HIWORD(lp);
            d->ctx->SetDimensions({d->w, d->h});
            d->ren->SetViewport(d->w, d->h);
            d->redraw = true;
        }
        return 0;
    case WM_DPICHANGED:
        if (d && d->ctx) {
            d->ctx->SetDensityIndependentPixelRatio(HIWORD(wp) / 96.0f);
            const RECT *r = (const RECT *)lp;
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    case WM_GETMINMAXINFO: {
        float s = window_scale(hwnd);
        auto *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize.x = (LONG)(900 * s);
        mm->ptMinTrackSize.y = (LONG)(600 * s);
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        if (d) d->redraw = true;
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    }
    if (d && d->ctx) {
        d->redraw = true;
        if (!RmlWin32::WindowProcedure(d->ctx, d->ime, hwnd, msg, wp, lp)) return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int run_desktop(HINSTANCE inst, const std::string &show)
{
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\RuBiApp");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(kWndClass, nullptr)) {
            ShowWindow(other, SW_RESTORE);
            SetForegroundWindow(other);
        }
        return 0;
    }
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = kWndClass;
    RegisterClassExW(&wc);

    Desktop d;
    g_desk = &d;
    d.hwnd = CreateWindowExW(0, kWndClass, kTitle, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 100, 100,
                             nullptr, nullptr, inst, nullptr);
    if (!d.hwnd) return 1;
    float s = window_scale(d.hwnd);
    RECT r = {0, 0, (LONG)(1180 * s), (LONG)(780 * s)};
    AdjustWindowRectEx(&r, WS_OVERLAPPEDWINDOW, FALSE, 0);
    SetWindowPos(d.hwnd, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(d.hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    COLORREF cap = RGB(0x0b, 0x0b, 0x0f);
    DwmSetWindowAttribute(d.hwnd, 35 /* DWMWA_CAPTION_COLOR, Windows 11 */, &cap, sizeof(cap));

    if (!create_gl(d.hwnd, &d.dc, &d.rc)) {
        MessageBoxW(d.hwnd, L"OpenGL 3.3 is not available on this PC.", kTitle, MB_ICONERROR);
        return 1;
    }
    Rml::String msg;
    if (!RmlGL3::Initialize(&msg)) {
        MessageBoxW(d.hwnd, L"Could not load OpenGL.", kTitle, MB_ICONERROR);
        return 1;
    }
    Log sys;
    sys.SetWindow(d.hwnd);
    static RenderInterface_GL3 ren;   // static: destroyed after RmlUi
    d.ren = &ren;
    Rml::SetSystemInterface(&sys);
    Rml::SetRenderInterface(&ren);
    Rml::SetTextInputHandler(&d.ime);
    Rml::Initialise();
    std::string assets = (exe_dir() / L"assets").u8string();
    rubi::App::load_fonts(assets);
    RECT cr;
    GetClientRect(d.hwnd, &cr);
    d.w = cr.right;
    d.h = cr.bottom;
    d.ctx = Rml::CreateContext("main", {d.w, d.h});
    d.ctx->SetDensityIndependentPixelRatio(s);
    ren.SetViewport(d.w, d.h);

    rubi::PlatformHooks hooks;
    hooks.open_path = open_path;
    hooks.run_headset = run_headset;
    hooks.steamvr_uptime = steamvr_uptime;
    hooks.driver_loaded = driver_loaded;
    hooks.attention = [hwnd = d.hwnd] {
        if (GetForegroundWindow() == hwnd) return;
        FLASHWINFO f = {sizeof(f), hwnd, FLASHW_TRAY, 3, 0};
        FlashWindowEx(&f);
    };
    {   // on its own thread, so the window opens at once; the answer shows up when it's there
        auto av1 = std::make_shared<std::atomic<int>>((int)rubi::Av1::Unknown);
        std::thread([av1] { *av1 = (int)rubi::av1_support(); }).detach();
        hooks.av1 = [av1] { return (rubi::Av1)av1->load(); };
    }
    hooks.install_dir = install_dir().u8string();
    hooks.version = app_version();
    {
        rubi::App app(d.ctx, assets, hooks);
        if (!app.ok()) {
            MessageBoxW(d.hwnd, L"The interface files are missing (assets folder next to RuBi.exe).", kTitle, MB_ICONERROR);
            return 1;
        }
        if (!show.empty()) app.show(show);
        ShowWindow(d.hwnd, SW_SHOWNORMAL);
        log_line("desktop started (%s)", msg.c_str());

        bool running = true;
        while (running) {
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                if (m.message == WM_QUIT) running = false;
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
            if (!running) break;
            if (app.tick()) d.redraw = true;
            if (d.redraw && d.w > 0 && d.h > 0) {
                d.redraw = false;
                app.update_context();
                glViewport(0, 0, d.w, d.h);
                ren.BeginFrame();
                ren.Clear();
                d.ctx->Render();
                ren.EndFrame();
                SwapBuffers(d.dc);
            } else {
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 100, QS_ALLINPUT);
            }
        }
        app.tick();   // write pending edits
    }
    Rml::Shutdown();
    ReleaseMutex(mutex);
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int)
{
    enable_dpi_awareness();
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::string show;
    for (int i = 1; i + 1 < argc; ++i)
        if (!wcscmp(argv[i], L"--show")) show = RmlWin32::ConvertToUTF8(argv[i + 1]);
    LocalFree(argv);
    return run_desktop(inst, show);
}
