#include "InputGuard.h"
#include "InputTrace.h"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <cstring>
#include <filesystem>
#include <d3d11.h>
#include <wrl/client.h>

using namespace ej::input;
namespace {
int checks = 0;
void Check(bool condition, const char* name) {
    if (!condition) throw std::runtime_error(name);
    ++checks;
}

struct EfmiFixture {
    using Factory = HRESULT(WINAPI*)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
        const D3D_FEATURE_LEVEL*, UINT, UINT, const DXGI_SWAP_CHAIN_DESC*,
        IDXGISwapChain**, ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
    HMODULE library = nullptr;
    HWND window = nullptr;
    Microsoft::WRL::ComPtr<IDXGISwapChain> swap;
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;

    void Open(const wchar_t* path) {
        const auto absolute = std::filesystem::absolute(path);
        std::filesystem::current_path(absolute.parent_path());
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"EJInputGuardOfflineFixture";
        Check(RegisterClassW(&wc) != 0, "register isolated EFMI window");
        window = CreateWindowW(wc.lpszClassName, L"EJ input fixture", WS_OVERLAPPEDWINDOW,
            0, 0, 320, 180, nullptr, nullptr, wc.hInstance, nullptr);
        Check(window != nullptr, "create hidden isolated EFMI window");
        library = LoadLibraryExW(absolute.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        Check(library != nullptr, "load unchanged official EFMI DLL in fixture");
        const auto factory = reinterpret_cast<Factory>(GetProcAddress(library, "D3D11CreateDeviceAndSwapChain"));
        Check(factory != nullptr, "resolve official D3D11 factory");
        DXGI_SWAP_CHAIN_DESC desc{};
        desc.BufferDesc.Width = 320;
        desc.BufferDesc.Height = 180;
        desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 1;
        desc.OutputWindow = window;
        desc.Windowed = TRUE;
        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        Check(SUCCEEDED(factory(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &level, 1,
            D3D11_SDK_VERSION, &desc, swap.GetAddressOf(), device.GetAddressOf(),
            nullptr, context.GetAddressOf())), "create official EFMI WARP swap chain");
        Check(SUCCEEDED(swap->Present(0, 0)), "official EFMI present runs before input guard");
    }

    ~EfmiFixture() {
        context.Reset();
        device.Reset();
        swap.Reset();
        if (window) DestroyWindow(window);
        // The official loader owns process-wide hooks and remains loaded until exit.
    }
};

void TestPolicy() {
    Policy policy;
    auto sample = Sample{true, true, false, false, false, false, false};
    Check(!policy.Update(sample).motion, "startup passes camera input");
    sample.alt = true;
    Check(policy.Update(sample).motion, "Alt alone locks mouse motion");
    sample.buttons = true;
    sample.leftButton = true;
    Check(policy.Update(sample).buttons, "touch button remains isolated");
    sample.alt = false;
    auto released = policy.Update(sample);
    Check(released.motion && released.buttons && released.draining,
        "Alt release keeps camera isolated until the held UI button is released");
    sample.buttons = false;
    sample.leftButton = false;
    Check(!policy.Update(sample).buttons && !policy.Update(sample).motion,
        "mouse release ends button and motion draining");
    sample.buttons = true;
    sample.leftButton = true;
    Check(!policy.Update(sample).motion, "camera drag starts without Alt");
    sample.alt = true;
    Check(!policy.Update(sample).motion, "Alt does not steal a preexisting camera drag");
    sample.buttons = false;
    sample.leftButton = false;
    Check(policy.Update(sample).motion, "lock starts once the preexisting drag ends");
    sample.ctrl = true;
    Check(!policy.Update(sample).motion, "Ctrl chord bypasses guard");
    sample.ctrl = false;
    sample.shift = true;
    Check(!policy.Update(sample).motion, "Shift chord bypasses guard");
    sample.shift = false;
    sample.escape = true;
    Check(!policy.Update(sample).motion, "Escape unlocks while Alt is held");
    sample.escape = false;
    Check(!policy.Update(sample).motion, "Escape bypass persists until Alt release");
    sample.alt = false;
    policy.Update(sample);
    sample.alt = true;
    Check(policy.Update(sample).motion, "next Alt hold re-arms guard");
    sample.foreground = false;
    Check(!policy.Update(sample).motion, "focus loss unlocks");
    sample.foreground = true;
    sample.enabled = false;
    Check(!policy.Update(sample).motion, "companion loss unlocks");
    Policy quickPress;
    quickPress.Update({true, true});
    const Sample together{true, true, true, false, false, false, true, true};
    const auto first = quickPress.Update(together);
    Check(first.motion && first.buttons && !first.draining,
        "Alt and left first seen in one poll isolate the first drag packet");
    Check(quickPress.Update(together).motion, "same-poll drag stays locked");
    Control control{Protocol, 1, 0, 0, 10000};
    Check(IsLive(&control, 11000), "fresh heartbeat is live");
    Check(!IsLive(&control, 11500), "stale heartbeat fails open");
    Check(!IsLive(&control, 9999), "future heartbeat fails open");
    control.enabled = 0;
    Check(!IsLive(&control, 10000), "disabled companion fails open");
}

void TestPackets() {
    RAWMOUSE mouse{};
    mouse.lLastX = 120;
    mouse.lLastY = -42;
    mouse.usButtonFlags = RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_WHEEL;
    mouse.usButtonData = WHEEL_DELTA;
    mouse.ulRawButtons = 1;
    mouse.ulExtraInformation = 42;
    auto original = mouse;
    AbsolutePosition absolute;
    FilterMouse(mouse, {}, absolute);
    Check(std::memcmp(&mouse, &original, sizeof(mouse)) == 0, "unlocked raw mouse is byte-identical");
    FilterMouse(mouse, {true, true}, absolute);
    Check(mouse.lLastX == 0 && mouse.lLastY == 0, "relative camera motion removed");
    Check(mouse.usButtonFlags == 0 && mouse.usButtonData == 0 && mouse.ulRawButtons == 0,
        "raw left press and wheel do not start camera drag");
    Check(mouse.ulExtraInformation == 42, "unrelated packet data retained");
    mouse = original;
    FilterMouse(mouse, {true, true, true}, absolute);
    Check(mouse.lLastX == 0 && mouse.usButtonFlags == 0,
        "button drain keeps camera frozen and rejects a new press");
    mouse = original;
    mouse.usButtonFlags = RI_MOUSE_LEFT_BUTTON_UP;
    FilterMouse(mouse, {true, true, true}, absolute);
    Check(mouse.usButtonFlags == 0, "raw button drain stays isolated");
    mouse.usButtonFlags = RI_MOUSE_LEFT_BUTTON_UP | RI_MOUSE_RIGHT_BUTTON_UP | RI_MOUSE_WHEEL;
    mouse.ulRawButtons = 0;
    FilterMouse(mouse, {true, true}, absolute);
    Check(mouse.usButtonFlags == 0 && mouse.usButtonData == 0,
        "raw left release, right button and wheel stay isolated");
    mouse.usFlags = MOUSE_MOVE_ABSOLUTE;
    mouse.lLastX = 30000;
    mouse.lLastY = 20000;
    FilterMouse(mouse, {}, absolute);
    mouse.lLastX = 40000;
    mouse.lLastY = 25000;
    FilterMouse(mouse, {true, true}, absolute);
    Check(mouse.lLastX == 30000 && mouse.lLastY == 20000, "absolute devices keep their last free position");
    MouseMessages queue;
    for (UINT value : {WM_MOUSEMOVE, WM_MOUSEWHEEL, WM_MOUSEHWHEEL,
        WM_RBUTTONDBLCLK, WM_XBUTTONDOWN}) {
        MSG message{};
        message.message = value;
        queue.Filter(message, {true, true}, true);
        Check(message.message == WM_NULL, "legacy camera message suppressed");
    }
    for (UINT value : {WM_TIMER, WM_KEYDOWN, WM_SYSKEYDOWN, WM_INPUT, WM_PAINT, WM_APP + 1}) {
        MSG message{};
        message.message = value;
        queue.Filter(message, {true, true}, true);
        Check(message.message == value, "script, keyboard, rendering and raw-input cleanup messages retained");
    }
}

void TestQueuedClicks() {
    const Sample idle{true, true};
    const Decision locked{true, true};
    const MSG down{nullptr, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(40, 90), 7, {-800, 520}};
    const MSG up{nullptr, WM_LBUTTONUP, 0, MAKELPARAM(41, 90), 9, {-799, 520}};
    MouseMessages queue;
    auto begin = [&]() {
        MSG press = down;
        queue.Filter(press, locked, true);
        Check(press.message == WM_NULL, "game cannot start zoom while the press could become a drag");
    };
    MSG preview = down;
    queue.Filter(preview, locked, false);
    Check(preview.message == WM_NULL && !queue.WithPendingRelease({}, idle, 1).motion,
        "peeking a press never arms or exposes a drag");
    begin();
    auto pending = queue.WithPendingRelease({}, idle, 2);
    Check(pending.motion && pending.buttons && pending.draining, "polling waits for queued release");
    MSG other = up;
    other.hwnd = HWND_MESSAGE;
    queue.Filter(other, pending, true);
    Check(other.lParam == up.lParam, "different window does not inherit press coordinates");
    MSG release = up;
    const auto click = queue.Filter(release, pending, true);
    Check(click.message == down.message && click.time == down.time && click.wParam == down.wParam &&
        release.lParam == down.lParam && release.pt.x == down.pt.x && release.pt.y == down.pt.y &&
        release.time == up.time && release.wParam == up.wParam && release.message == WM_LBUTTONUP,
        "click pairs client and negative screen coordinates without changing release flags or time");
    Check(!queue.WithPendingRelease({}, idle, 3).motion, "consumed release unlocks polling immediately");
    MSG delayed = down;
    queue.Filter(delayed, pending, true);
    release = up;
    Check(delayed.message == WM_NULL && !queue.Filter(release, pending, true).message &&
        release.message == WM_NULL, "a late press during draining cannot leak a lone release");
    for (POINT excursion : {POINT{-980, 520}, POINT{-800, 350}}) {
        begin();
        queue.ObserveCursor(excursion);
        queue.ObserveCursor(down.pt);
        release = up;
        Check(!queue.Filter(release, locked, true).message && release.message == WM_NULL,
            "polling detects an out-and-back drag even without window movement messages");
    }
    begin();
    queue.WithPendingRelease({}, idle, 10);
    Check(!queue.WithPendingRelease({}, idle, 110).motion, "missing release cannot leave the camera stuck");
    for (Sample cancel : {Sample{false, true}, Sample{true, false}, Sample{true, true, false, false, false, true}}) {
        begin();
        Check(!queue.WithPendingRelease({}, cancel, 200).motion, "focus, heartbeat or escape cancels pending release");
        release = up;
        queue.Filter(release, {}, true);
        Check(release.lParam == up.lParam && release.pt.x == up.pt.x, "cancelled click leaves no stale target");
    }
}

struct ButtonEvents {
    int presses = 0, releases = 0;
    LPARAM down = 0, up = 0;
    UINT kind = 0;
    bool heldOnDown = false, freeOnUp = false;
} events;

LRESULT CALLBACK ZoomWindowProc(HWND window, UINT id, WPARAM keys, LPARAM data) {
    if (id == WM_LBUTTONDOWN || id == WM_LBUTTONDBLCLK) {
        ++events.presses;
        events.down = data;
        events.kind = id;
        events.heldOnDown = GetAsyncKeyState(VK_LBUTTON) < 0 && GetKeyState(VK_LBUTTON) < 0;
        return 0;
    }
    if (id == WM_LBUTTONUP) {
        ++events.releases;
        events.up = data;
        events.freeOnUp = GetAsyncKeyState(VK_LBUTTON) >= 0 && GetKeyState(VK_LBUTTON) >= 0;
        return 0;
    }
    return DefWindowProcW(window, id, keys, data);
}

void TestZoomWindow() {
    WNDCLASSW wc{};
    wc.lpfnWndProc = ZoomWindowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"EJZoomOfflineFixture";
    Check(RegisterClassW(&wc) != 0, "register zoom test window");
    const HWND window = CreateWindowW(wc.lpszClassName, L"zoom test", WS_OVERLAPPEDWINDOW,
        0, 0, 320, 180, nullptr, nullptr, wc.hInstance, nullptr);
    Check(window != nullptr, "create hidden zoom test window");
    const auto pump = [&](UINT id, LPARAM position) {
        const WPARAM keys = id == WM_LBUTTONUP ? 0 : MK_LBUTTON;
        MSG message{};
        Check(PostMessageW(window, id, keys, position) &&
            PeekMessageW(&message, window, id, id, PM_NOREMOVE), "preview a posted button event");
        if (id != WM_MOUSEMOVE) Check(message.message == WM_NULL, "preview never exposes a held game button");
        Check(PeekMessageW(&message, window, id, id, PM_REMOVE), "consume the event once");
        DispatchMessageW(&message);
    };
    const Sample alt{true, true, true};
    const Sample drag{true, true, true, false, false, false, true, true};
    const LPARAM start = MAKELPARAM(65, 80);
    SetTestSample(alt);
    for (LPARAM point : {MAKELPARAM(250, 80), MAKELPARAM(65, 170), MAKELPARAM(10, 20)}) {
        SetTestSample(drag);
        pump(WM_LBUTTONDOWN, start);
        Check(!events.presses, "no window press during touch");
        pump(WM_MOUSEMOVE, point);
        SetTestSample(alt);
        pump(WM_LBUTTONUP, start);
        Check(!events.presses && !events.releases, "out-and-back drag cannot zoom or trigger a click");
    }
    pump(WM_LBUTTONDOWN, start);
    pump(WM_LBUTTONUP, MAKELPARAM(65, 160));
    Check(!events.presses && !events.releases, "coalesced drag with only endpoints is suppressed");
    for (UINT kind : {WM_LBUTTONDOWN, WM_LBUTTONDBLCLK}) {
        events = {};
        pump(kind, start);
        Check(!events.presses && !events.releases, "UI click waits for classification");
        pump(WM_LBUTTONUP, MAKELPARAM(66, 80));
        Check(events.presses == 1 && events.releases == 1 && events.kind == kind &&
            events.down == start && events.up == start, "one UI click pair at original position");
        Check(events.heldOnDown && events.freeOnUp, "window handler sees correct button states during click");
    }
    events = {};
    SetTestSample(drag);
    pump(WM_LBUTTONDOWN, start);
    SetTestSample({true, true});
    pump(WM_LBUTTONUP, start);
    Check(events.presses == 1 && events.releases == 1 && events.heldOnDown && events.freeOnUp,
        "a stationary UI click survives both keys releasing before the message is consumed");
    SetTestSample({true, true});
    DestroyWindow(window);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
}

void TestActualHooks() {
    wchar_t self[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    HMODULE probe = LoadLibraryW((std::filesystem::path(self).parent_path() / L"input_cursor_probe.dll").c_str());
    Check(probe != nullptr, "load an external cursor-reader fixture");
    HMODULE uiProbe = LoadLibraryW((std::filesystem::path(self).parent_path() / L"UnityPlayer.dll").c_str());
    Check(uiProbe != nullptr, "load an isolated Unity input-layer fixture");
    const auto readPicker = reinterpret_cast<BOOL(WINAPI*)(POINT*)>(GetProcAddress(probe, "ReadProbeCursor"));
    const auto readUi = reinterpret_cast<BOOL(WINAPI*)(POINT*)>(GetProcAddress(uiProbe, "ReadProbeCursor"));
    const auto pickerButton = reinterpret_cast<int(*)()>(GetProcAddress(probe, "ReadProbeLeftButton"));
    const auto uiButton = reinterpret_cast<int(*)()>(GetProcAddress(uiProbe, "ReadProbeLeftButton"));
    Check(pickerButton && uiButton, "button polling probes available");
    Check(readPicker != nullptr, "external cursor reader available");
    Check(readUi != nullptr, "Unity input-layer cursor reader available");
    const auto cursorInfoApi = reinterpret_cast<const void*>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetCursorInfo"));
    unsigned char cursorInfoCode[16]{};
    std::memcpy(cursorInfoCode, cursorInfoApi, sizeof(cursorInfoCode));
    Control control{Protocol, 0, 0, 0, 0};
    SetTestEfmi(probe);
    InputLog log;
    const auto output = std::filesystem::path(self).parent_path();
    log.Open(output, L"test");
    Check(Initialize(&control), "eleven actual Win32 hooks installed");
    try {
        TestZoomWindow();
        WriteTestTrace(log);
        SetTestSample({true, true, false, false, false, false, true, true});
        Check(pickerButton() == 3 && uiButton() == 3 && GetKeyState(VK_LBUTTON) < 0 &&
            GetAsyncKeyState(VK_LBUTTON) < 0, "ordinary left-button polling works outside Alt");
        SetTestSample({true, true, true, false, false, false, false});
        POINT anchor{};
        Check(GetCursorPos(&anchor), "locked cursor position available");
        Check(SetCursorPos(anchor.x + 20, anchor.y + 20), "game recenter call succeeds without moving cursor");
        POINT after{};
        GetCursorPos(&after);
        Check(after.x == anchor.x && after.y == anchor.y, "game cursor delta remains zero");
        CURSORINFO cursor{sizeof(cursor)};
        Check(GetCursorInfo(&cursor), "EFMI cursor-info API remains available");
        Check(std::memcmp(cursorInfoCode, cursorInfoApi, sizeof(cursorInfoCode)) == 0,
            "EFMI GetCursorInfo code remains unmodified");
        SetPhysicalCursorForTest({anchor.x + 7, anchor.y + 7});
        POINT picked{};
        Check(readPicker(&picked) && picked.x == anchor.x + 7 && picked.y == anchor.y + 7,
            "external picker sees the physical cursor away from any character");
        SetUiCursorForTest(true);
        POINT ui{};
        Check(readUi(&ui) && ui.x == anchor.x && ui.y == anchor.y,
            "visible Unity UI keeps the camera cursor anchored without a click");
        GetCursorPos(&after);
        Check(after.x == anchor.x && after.y == anchor.y,
            "game camera cursor stays anchored while UI coordinates move");
        MSG message{};
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
        Check(PostThreadMessageW(GetCurrentThreadId(), WM_MOUSEMOVE, 0, 1), "post isolated pointer move");
        Check(PeekMessageW(&message, nullptr, WM_MOUSEMOVE, WM_MOUSEMOVE, PM_REMOVE) &&
            message.message == WM_NULL, "visible UI does not reopen legacy camera motion");
        Check(PostThreadMessageW(GetCurrentThreadId(), WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 1),
            "post isolated wheel message");
        Check(PeekMessageW(&message, nullptr, WM_MOUSEWHEEL, WM_MOUSEWHEEL, PM_REMOVE) &&
            message.message == WM_NULL, "actual PeekMessageW removes camera zoom");
        SetTestSample({true, true, true, false, false, false, true, true});
        const LPARAM press = MAKELPARAM(75, 80);
        const LPARAM end = MAKELPARAM(423, 290);
        Check(PostThreadMessageA(GetCurrentThreadId(), WM_LBUTTONDOWN, MK_LBUTTON, press), "post isolated button message");
        Check(GetMessageA(&message, nullptr, WM_LBUTTONDOWN, WM_LBUTTONDOWN) > 0 &&
            message.message == WM_NULL, "GetMessageA does not arm drag zoom");
        Check(pickerButton() == 3 && uiButton() == 0 && GetAsyncKeyState(VK_LBUTTON) == 0 &&
            GetKeyState(VK_LBUTTON) == 0, "only the external picker sees a held left button");
        Check(readUi(&ui) && ui.x == anchor.x && ui.y == anchor.y,
            "Unity stays anchored while classifying a press");
        SetPhysicalCursorForTest({picked.x + 48, picked.y + 64});
        POINT movingPicker{};
        Check(readPicker(&movingPicker) && movingPicker.y == picked.y + 64 &&
            readUi(&ui) && ui.x == anchor.x && ui.y == anchor.y,
            "Alt background drag keeps Unity fixed while EFMI picking moves");
        Check(PostThreadMessageA(GetCurrentThreadId(), WM_MOUSEMOVE, 1, 2), "post drag outside character");
        Check(GetMessageA(&message, nullptr, WM_MOUSEMOVE, WM_MOUSEMOVE) > 0 &&
            message.message == WM_NULL, "drag outside character does not reopen legacy camera motion");
        WriteTestTrace(log);
        const auto file = output / L"logs" / (L"test-" + std::to_wstring(GetCurrentProcessId()) + L".log");
        std::ifstream input(file);
        std::string before, last, line;
        while (std::getline(input, line)) { before = last; last = line; }
        Check(before.find("moveX=2 moveY=2 dragEnd=4 click=3 wheel=0 ") != std::string::npos,
            "horizontal and vertical drag events reach the log without wheel input");
        Check(last.find("mode=drag ") != std::string::npos && last.find("dragEnd=4 click=3 wheel=1 ") != std::string::npos,
            "trace separates real wheel packets, window clicks, and no-wheel drags");
        Check(before.find("maskedQueries=4 passedHeld=0 ") != std::string::npos &&
            last.find("maskedQueries=8 passedHeld=0 efmiCursor=2 efmiHeld=2") != std::string::npos,
            "trace distinguishes game suppression from physical picker polling");
        SetUiCursorForTest(false);
        Check(readUi(&ui) && ui.x == anchor.x && ui.y == anchor.y,
            "hiding the Unity cursor mid-drag keeps the Alt anchor");
        SetUiCursorForTest(true);
        SetTestSample({true, true, true});
        Check(PostThreadMessageW(GetCurrentThreadId(), WM_LBUTTONUP, 0, end), "post UI button release");
        Check(PeekMessageW(&message, nullptr, WM_LBUTTONUP, WM_LBUTTONUP, PM_NOREMOVE) &&
            message.message == WM_NULL,
            "peeking a queued release does not reveal the drag endpoint");
        Check(GetMessageW(&message, nullptr, WM_LBUTTONUP, WM_LBUTTONUP) > 0 &&
            message.message == WM_NULL, "GetMessageW withholds the release of a drag");
        Check(readUi(&ui) && ui.x == anchor.x && ui.y == anchor.y,
            "Unity stays anchored after releasing a drag");
        Check(GetCursorPos(&after) && after.x == anchor.x && after.y == anchor.y,
            "camera never follows an off-target click");
        SetTestSample({true, true, true, false, false, false, true, true});
        Check(PostThreadMessageW(GetCurrentThreadId(), WM_LBUTTONDBLCLK, MK_LBUTTON, end) &&
            PeekMessageW(&message, nullptr, WM_LBUTTONDBLCLK, WM_LBUTTONDBLCLK, PM_REMOVE) &&
            message.message == WM_NULL, "next double-click press is private until release");
        SetPhysicalCursorForTest({picked.x + 210, picked.y - 90});
        SetTestSample({true, true, false, false, false, false, true, true});
        Check(readUi(&ui) && ui.x == anchor.x && ui.y == anchor.y &&
            uiButton() == 0 && pickerButton() == 3, "releasing Alt first preserves isolation");
        SetTestSample({true, true, false, false, false, false, false});
        Check(readUi(&ui) && ui.x == anchor.x && ui.y == anchor.y &&
            GetCursorPos(&after) && after.x == anchor.x && after.y == anchor.y,
            "polls do not leak the drag endpoint before the queued release is consumed");
        Check(PostThreadMessageA(GetCurrentThreadId(), WM_MOUSEMOVE, MK_LBUTTON, press) &&
            PeekMessageA(&message, nullptr, WM_MOUSEMOVE, WM_MOUSEMOVE, PM_REMOVE) &&
            message.message == WM_NULL, "queued last move stays filtered until the paired UI release");
        Check(PostThreadMessageA(GetCurrentThreadId(), WM_LBUTTONUP, 0, press) &&
            PeekMessageA(&message, nullptr, WM_LBUTTONUP, WM_LBUTTONUP, PM_REMOVE) &&
            message.message == WM_NULL, "queued release stays private even after both physical keys are up");
        Check(PostThreadMessageW(GetCurrentThreadId(), WM_MOUSEMOVE, MK_LBUTTON, press) &&
            PeekMessageW(&message, nullptr, WM_MOUSEMOVE, WM_MOUSEMOVE, PM_REMOVE) &&
            message.message == WM_MOUSEMOVE && message.lParam == press,
            "ordinary camera motion resumes after the matching release");
        Check(GetCursorPos(&after) && after.x == picked.x + 210 && after.y == picked.y - 90,
            "ordinary cursor polling restores the physical position");
        SetTestSample({true, true, true});
        Check(PostThreadMessageW(GetCurrentThreadId(), WM_LBUTTONDOWN, MK_LBUTTON, press) &&
            PeekMessageW(&message, nullptr, WM_LBUTTONDOWN, WM_LBUTTONDOWN, PM_REMOVE) &&
            message.message == WM_NULL, "a short click between samples is deferred");
        Check(PostThreadMessageW(GetCurrentThreadId(), WM_LBUTTONUP, 0, press) &&
            PeekMessageW(&message, nullptr, WM_LBUTTONUP, WM_LBUTTONUP, PM_REMOVE) &&
            message.message == WM_LBUTTONUP && message.lParam == press &&
            readUi(&ui) && ui.x == message.pt.x && ui.y == message.pt.y,
            "short click reaches Unity at the queued position on release");
        const ULONGLONG started = GetTickCount64();
        int narrativeFrames = 0;
        while (narrativeFrames < 20) {
            PostThreadMessageW(GetCurrentThreadId(), WM_APP + 1, narrativeFrames, 0);
            Check(GetMessageW(&message, nullptr, WM_APP + 1, WM_APP + 1) > 0 &&
                message.message == WM_APP + 1, "narrative tick passes through during Alt hold");
            ++narrativeFrames;
            Sleep(1);
        }
        Check(GetTickCount64() > started, "system time keeps advancing during Alt hold");
        SetTestSample({true, true, false, false, false, false, false});
        PostThreadMessageA(GetCurrentThreadId(), WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 1);
        Check(PeekMessageA(&message, nullptr, WM_MOUSEWHEEL, WM_MOUSEWHEEL, PM_REMOVE) &&
            message.message == WM_MOUSEWHEEL, "actual PeekMessageA restores zoom after Alt release");
        SetTestSample({true, true, true, false, false, true, false});
        PostThreadMessageW(GetCurrentThreadId(), WM_LBUTTONDOWN, 1, 1);
        Check(GetMessageW(&message, nullptr, WM_LBUTTONDOWN, WM_LBUTTONDOWN) > 0 &&
            message.message == WM_LBUTTONDOWN, "actual GetMessageW bypasses on Escape");
        StopForTest();
        FreeLibrary(probe);
        FreeLibrary(uiProbe);
    } catch (...) {
        StopForTest();
        FreeLibrary(probe);
        FreeLibrary(uiProbe);
        throw;
    }
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        EfmiFixture efmi;
        if (argc == 3 && wcscmp(argv[1], L"--efmi") == 0) efmi.Open(argv[2]);
        else Check(argc == 1, "known test arguments");
        TestPolicy();
        TestPackets();
        TestQueuedClicks();
        TestActualHooks();
        if (efmi.swap) Check(SUCCEEDED(efmi.swap->Present(0, 0)), "official EFMI present runs after input guard");
        std::cout << "PASS: " << checks << " input policy, packet and actual Win32 hook checks.\n"
            "No game process was opened; no game camera or cutscene was tested.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
