#include "InputGuard.h"
#include "CompanionPaths.h"
#include "InputTrace.h"
#include <MinHook.h>
#include <intrin.h>
#include <array>
#include <unordered_map>

namespace ej::input {
namespace {

Control* shared = nullptr;
SRWLOCK stateLock = SRWLOCK_INIT;
Policy policy;
MouseMessages mouseMessages;
InputTrace trace;
HMODULE efmiCaller = nullptr;
bool active = false;
POINT anchor{};
POINT unityPoint{};
thread_local unsigned clickDepth = 0;
RECT restoreClip{};
bool clipped = false;
std::unordered_map<HANDLE, AbsolutePosition> absolutePositions;
std::array<void*, 11> targets{};
size_t targetCount = 0;
#ifdef EJ_INPUT_GUARD_TESTING
Sample testSample{};
bool testUiCursor = false;
bool testPhysicalCursor = false;
POINT physicalCursorForTest{};
#endif

decltype(&GetCursorPos) realGetCursorPos = nullptr;
decltype(&GetAsyncKeyState) realGetAsyncKeyState = nullptr;
decltype(&GetKeyState) realGetKeyState = nullptr;
decltype(&SetCursorPos) realSetCursorPos = nullptr;
decltype(&ClipCursor) realClipCursor = nullptr;
decltype(&GetRawInputData) realGetRawInputData = nullptr;
decltype(&GetRawInputBuffer) realGetRawInputBuffer = nullptr;
decltype(&PeekMessageW) realPeekMessageW = nullptr;
decltype(&PeekMessageA) realPeekMessageA = nullptr;
decltype(&GetMessageW) realGetMessageW = nullptr;
decltype(&GetMessageA) realGetMessageA = nullptr;

struct Exclusive {
    Exclusive() { AcquireSRWLockExclusive(&stateLock); }
    ~Exclusive() { ReleaseSRWLockExclusive(&stateLock); }
};

bool Held(int key) { return (realGetAsyncKeyState(key) & 0x8000) != 0; }

BOOL PhysicalCursor(LPPOINT point) {
#ifdef EJ_INPUT_GUARD_TESTING
    if (testPhysicalCursor && point) { *point = physicalCursorForTest; return TRUE; }
#endif
    return realGetCursorPos(point);
}

bool UiCursorVisible() {
#ifdef EJ_INPUT_GUARD_TESTING
    return testUiCursor;
#else
    CURSORINFO cursor{sizeof(cursor)};
    return GetCursorInfo(&cursor) && (cursor.flags & CURSOR_SHOWING) != 0;
#endif
}

Sample ReadSample() {
#ifdef EJ_INPUT_GUARD_TESTING
    return testSample;
#else
    DWORD foregroundPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foregroundPid);
    const bool leftButton = Held(VK_LBUTTON);
    return {IsLive(shared, GetTickCount64()), foregroundPid == GetCurrentProcessId(),
        Held(VK_MENU), Held(VK_CONTROL), Held(VK_SHIFT), Held(VK_ESCAPE),
        leftButton || Held(VK_RBUTTON) || Held(VK_MBUTTON) ||
        Held(VK_XBUTTON1) || Held(VK_XBUTTON2), leftButton};
#endif
}

Decision UpdateLocked() {
    const auto sample = ReadSample();
    const auto decision = mouseMessages.WithPendingRelease(policy.Update(sample), sample, GetTickCount64());
    trace.Observe(sample, decision);
    if (decision.motion && !active) {
        PhysicalCursor(&anchor);
        unityPoint = anchor;
        clipped = GetClipCursor(&restoreClip) != FALSE;
        realClipCursor(nullptr);
    } else if (!decision.motion && active && sample.foreground && clipped) {
        realClipCursor(&restoreClip);
    }
    active = decision.motion;
    if (sample.leftButton && mouseMessages.Tracking()) {
        POINT point{};
        if (PhysicalCursor(&point)) mouseMessages.ObserveCursor(point);
    }
    return decision;
}

Decision Evaluate(POINT* cameraPoint = nullptr, bool unityCaller = false) {
    const DWORD error = GetLastError();
    Exclusive lock;
    const auto decision = UpdateLocked();
    if (cameraPoint && decision.motion)
        *cameraPoint = unityCaller ? unityPoint : anchor;
    SetLastError(error);
    return decision;
}

void FilterQueuedMessage(MSG& message, bool remove) {
    MSG click{};
    {
        Exclusive lock;
        const auto decision = UpdateLocked();
        const UINT id = message.message;
        if (remove && trace.Active()) {
            if (id == WM_MOUSEMOVE && (message.wParam & MK_LBUTTON)) {
                const auto delta = mouseMessages.ClientDelta(message.lParam);
                if (delta.x) trace.Hit(InputTrace::MoveX);
                if (delta.y) trace.Hit(InputTrace::MoveY);
            }
            if (id == WM_MOUSEWHEEL || id == WM_MOUSEHWHEEL) trace.Hit(InputTrace::Wheel);
            if (id == WM_POINTERDOWN || id == WM_POINTERUPDATE || id == WM_POINTERUP)
                trace.Hit(InputTrace::Pointer);
        }
        click = mouseMessages.Filter(message, decision, remove);
        if (remove && message.message == WM_NULL) {
            if (id == WM_LBUTTONDOWN || id == WM_LBUTTONDBLCLK) trace.Hit(InputTrace::Down);
            if (id == WM_LBUTTONUP) trace.Hit(InputTrace::DragEnd);
        }
        if (click.message) {
            trace.Hit(InputTrace::Click);
            if (UiCursorVisible()) unityPoint = click.pt;
        }
    }
    // Run the saved down on the window's own thread, immediately before the
    // matching up. Window code can poll input again, so never hold stateLock here.
    if (click.message && click.hwnd) {
        ++clickDepth;
        DispatchMessageW(&click);
        --clickDepth;
    }
}

enum class Reader { Other, Efmi, Game, Unity };

Reader Caller(void* address) {
    MEMORY_BASIC_INFORMATION caller{};
    if (!VirtualQuery(address, &caller, sizeof(caller))) return Reader::Other;
    if (caller.AllocationBase == efmiCaller) return Reader::Efmi;
    if (caller.AllocationBase == GetModuleHandleW(L"UnityPlayer.dll")) return Reader::Unity;
    if (caller.AllocationBase == GetModuleHandleW(nullptr) ||
        caller.AllocationBase == GetModuleHandleW(L"GameAssembly.dll")) return Reader::Game;
    return Reader::Other;
}

SHORT ButtonState(int key, void* address, decltype(&GetKeyState) original) {
    if (key != VK_LBUTTON) return original(key);
    const DWORD error = GetLastError();
    const auto reader = Caller(address);
    SetLastError(error);
    if (reader == Reader::Game || reader == Reader::Unity) {
        if (clickDepth) return static_cast<SHORT>(0x8000);
        if (Evaluate().buttons) {
            trace.Hit(InputTrace::GameButtonBlocked);
            return 0;
        }
    }
#ifdef EJ_INPUT_GUARD_TESTING
    const SHORT result = testSample.leftButton ? static_cast<SHORT>(0x8000) : 0;
#else
    const SHORT result = original(key);
#endif
    if (result < 0) {
        if (reader == Reader::Efmi) trace.Hit(InputTrace::EfmiHeld);
        if (reader == Reader::Game || reader == Reader::Unity) trace.Hit(InputTrace::GameButtonPassed);
    }
    return result;
}

SHORT WINAPI GuardGetAsyncKeyState(int key) {
    return ButtonState(key, _ReturnAddress(), realGetAsyncKeyState);
}

SHORT WINAPI GuardGetKeyState(int key) {
    return ButtonState(key, _ReturnAddress(), realGetKeyState);
}

BOOL WINAPI GuardGetCursorPos(LPPOINT point) {
    const DWORD error = GetLastError();
    const auto reader = Caller(_ReturnAddress());
    SetLastError(error);
    // EFMI and User32 must keep reading the physical cursor for picking.
    if (reader == Reader::Efmi) trace.Hit(InputTrace::EfmiCursor);
    if (!point || reader == Reader::Other || reader == Reader::Efmi) return PhysicalCursor(point);
    const auto decision = Evaluate(point, reader == Reader::Unity);
    if (decision.motion) trace.Hit(reader == Reader::Unity ? InputTrace::UnityCursor : InputTrace::GameCursor);
    return decision.motion ? TRUE : PhysicalCursor(point);
}

BOOL WINAPI GuardSetCursorPos(int x, int y) {
    return Evaluate().motion ? TRUE : realSetCursorPos(x, y);
}

BOOL WINAPI GuardClipCursor(const RECT* rect) {
    if (!Evaluate().motion) return realClipCursor(rect);
    Exclusive lock;
    if (rect) {
        restoreClip = *rect;
    } else {
        restoreClip = {GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
            GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
            GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    }
    clipped = true;
    return TRUE;
}

void FilterRaw(RAWINPUT& raw, Decision decision) {
    if (raw.header.dwType != RIM_TYPEMOUSE) return;
    Exclusive lock;
    if (decision.motion) {
        const auto& mouse = raw.data.mouse;
        trace.Hit(InputTrace::Raw);
        if (mouse.lLastX) trace.Hit(InputTrace::RawX);
        if (mouse.lLastY) trace.Hit(InputTrace::RawY);
        if (mouse.usButtonFlags & (RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL)) trace.Hit(InputTrace::RawWheel);
    }
    FilterMouse(raw.data.mouse, decision, absolutePositions[raw.header.hDevice]);
}

UINT WINAPI GuardGetRawInputData(HRAWINPUT raw, UINT command, LPVOID data,
    PUINT size, UINT headerSize) {
    // Evaluate before reading: a short Alt press must not leak its first packet.
    const auto decision = Evaluate();
    const UINT result = realGetRawInputData(raw, command, data, size, headerSize);
    const DWORD error = GetLastError();
    if (result != static_cast<UINT>(-1) && command == RID_INPUT && data &&
        result >= sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE)) {
        FilterRaw(*static_cast<RAWINPUT*>(data), decision);
    }
    SetLastError(error);
    return result;
}

UINT WINAPI GuardGetRawInputBuffer(PRAWINPUT data, PUINT size, UINT headerSize) {
    using QWORD = ULONGLONG; // The Windows SDK's NEXTRAWINPUTBLOCK macro expects this alias.
    const auto decision = Evaluate();
    const UINT capacity = data && size ? *size : 0;
    const UINT result = realGetRawInputBuffer(data, size, headerSize);
    const DWORD error = GetLastError();
    if (result != static_cast<UINT>(-1) && data) {
        const auto end = reinterpret_cast<const BYTE*>(data) + capacity;
        auto packet = data;
        for (UINT i = 0; i < result; ++i) {
            if (reinterpret_cast<const BYTE*>(packet) + sizeof(RAWINPUTHEADER) > end ||
                packet->header.dwSize < sizeof(RAWINPUTHEADER) ||
                packet->header.dwSize > static_cast<size_t>(
                    end - reinterpret_cast<const BYTE*>(packet))) break;
            if (packet->header.dwSize >= sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE)) {
                FilterRaw(*packet, decision);
            }
            packet = NEXTRAWINPUTBLOCK(packet);
        }
    }
    SetLastError(error);
    return result;
}

BOOL WINAPI GuardPeekMessageW(LPMSG message, HWND window, UINT first, UINT last, UINT flags) {
    const BOOL result = realPeekMessageW(message, window, first, last, flags);
    const DWORD error = GetLastError();
    if (result && message) FilterQueuedMessage(*message, (flags & PM_REMOVE) != 0);
    SetLastError(error);
    return result;
}

BOOL WINAPI GuardPeekMessageA(LPMSG message, HWND window, UINT first, UINT last, UINT flags) {
    const BOOL result = realPeekMessageA(message, window, first, last, flags);
    const DWORD error = GetLastError();
    if (result && message) FilterQueuedMessage(*message, (flags & PM_REMOVE) != 0);
    SetLastError(error);
    return result;
}

BOOL WINAPI GuardGetMessageW(LPMSG message, HWND window, UINT first, UINT last) {
    const BOOL result = realGetMessageW(message, window, first, last);
    const DWORD error = GetLastError();
    if (result > 0 && message) FilterQueuedMessage(*message, true);
    SetLastError(error);
    return result;
}

BOOL WINAPI GuardGetMessageA(LPMSG message, HWND window, UINT first, UINT last) {
    const BOOL result = realGetMessageA(message, window, first, last);
    const DWORD error = GetLastError();
    if (result > 0 && message) FilterQueuedMessage(*message, true);
    SetLastError(error);
    return result;
}

template<class Function>
bool Hook(const char* name, Function replacement, Function* original) {
    auto target = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), name));
    if (!target || MH_CreateHook(target, reinterpret_cast<void*>(replacement),
        reinterpret_cast<void**>(original)) != MH_OK) return false;
    targets[targetCount++] = target;
    return true;
}

void RemoveHooks() {
    for (size_t i = 0; i < targetCount; ++i) MH_DisableHook(targets[i]);
    for (size_t i = 0; i < targetCount; ++i) MH_RemoveHook(targets[i]);
    targetCount = 0;
    MH_Uninitialize();
}

}

bool Initialize(Control* control) {
    shared = control;
    if (!control || control->protocol != Protocol || MH_Initialize() != MH_OK) return false;
    const bool created =
        Hook("GetCursorPos", GuardGetCursorPos, &realGetCursorPos) &&
        Hook("GetAsyncKeyState", GuardGetAsyncKeyState, &realGetAsyncKeyState) &&
        Hook("GetKeyState", GuardGetKeyState, &realGetKeyState) &&
        Hook("SetCursorPos", GuardSetCursorPos, &realSetCursorPos) &&
        Hook("ClipCursor", GuardClipCursor, &realClipCursor) &&
        Hook("GetRawInputData", GuardGetRawInputData, &realGetRawInputData) &&
        Hook("GetRawInputBuffer", GuardGetRawInputBuffer, &realGetRawInputBuffer) &&
        Hook("PeekMessageW", GuardPeekMessageW, &realPeekMessageW) &&
        Hook("PeekMessageA", GuardPeekMessageA, &realPeekMessageA) &&
        Hook("GetMessageW", GuardGetMessageW, &realGetMessageW) &&
        Hook("GetMessageA", GuardGetMessageA, &realGetMessageA);
    if (!created) {
        RemoveHooks();
        return false;
    }
    for (size_t i = 0; i < targetCount; ++i) {
        if (MH_QueueEnableHook(targets[i]) != MH_OK) {
            RemoveHooks();
            return false;
        }
    }
    if (MH_ApplyQueued() != MH_OK) {
        RemoveHooks();
        return false;
    }
    InterlockedExchange(&control->status, 1);
    return true;
}

void Refresh() { Evaluate(); }

#ifdef EJ_INPUT_GUARD_TESTING
void WriteTestTrace(InputLog& log) { trace.Flush(log); }
void SetTestEfmi(HMODULE module) { efmiCaller = module; }

void SetTestSample(Sample sample) {
    {
        Exclusive lock;
        testSample = sample;
    }
    Refresh();
}

void SetUiCursorForTest(bool visible) { testUiCursor = visible; }

void SetPhysicalCursorForTest(POINT point) {
    physicalCursorForTest = point;
    testPhysicalCursor = true;
}

void ClearPhysicalCursorForTest() { testPhysicalCursor = false; }

BOOL MovePhysicalCursorForTest(int x, int y) { return realSetCursorPos(x, y); }

void StopForTest() {
    SetTestSample({});
    RemoveHooks();
}
#endif

#ifndef EJ_INPUT_GUARD_TESTING
namespace {
DWORD RunGuard(HMODULE instance, InputLog& log) {
    wchar_t path[32768]{};
    const auto length = GetModuleFileNameW(instance, path, _countof(path));
    if (!length || length >= _countof(path)) return 1;
    const auto directory = std::filesystem::path(path).parent_path();
    log.Open(directory, L"input");
    const DWORD pid = GetCurrentProcessId();
    const auto name = ControlName(pid);
    const auto efmi = FindEfmiDirectory(directory);
    if (!efmi.empty()) efmiCaller = GetModuleHandleW((efmi / L"d3d11.dll").c_str());
    HANDLE mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name.c_str());
    bool startup = false;
    if (!mapping) {
        // XXMI can load the optional library before the matching EFMI runtime.
        // Never self-enable for an unrelated d3d11.dll or a loose copy of this DLL.
        if (GetLastError() != ERROR_FILE_NOT_FOUND || efmi.empty() ||
            !std::filesystem::is_regular_file(directory.parent_path() / L"EndfieldJiggle.ini")) {
            log.Write("error=no-companion-or-runtime");
            return 1;
        }
        log.Write("startup=waiting-for-efmi");
        const auto expected = efmi / L"d3d11.dll";
        const auto deadline = GetTickCount64() + 120000;
        while (!efmiCaller && GetTickCount64() < deadline) {
            Sleep(50);
            efmiCaller = GetModuleHandleW(expected.c_str());
        }
        if (!efmiCaller || !GetModuleFileNameW(efmiCaller, path, _countof(path)) ||
            _wcsicmp(expected.c_str(), path) != 0) {
            log.Write("error=efmi-not-matched");
            return 1;
        }
        mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
            0, sizeof(Control), name.c_str());
        startup = mapping && GetLastError() != ERROR_ALREADY_EXISTS;
    }
    if (!mapping) { log.Write("error=control-open win32=%lu", GetLastError()); return 1; }
    auto control = static_cast<Control*>(
        MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Control)));
    if (!control) {
        log.Write("error=control-view win32=%lu", GetLastError());
        CloseHandle(mapping);
        return 1;
    }
    if (startup) {
        control->protocol = Protocol;
        control->owner = pid;
        InterlockedExchange64(&control->heartbeat, static_cast<LONG64>(GetTickCount64()));
        InterlockedExchange(&control->enabled, 1);
    } else if (control->protocol != Protocol || control->status != 0) {
        log.Write("error=control-not-available");
        UnmapViewOfFile(control);
        CloseHandle(mapping);
        return 1;
    }
    // Hooks stay resident but become passive when their heartbeat stops.
    HMODULE pinned = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&RunGuard), &pinned);
    if (!Initialize(control)) {
        log.Write("error=hooks-not-ready");
        InterlockedExchange(&control->status, -1);
        UnmapViewOfFile(control);
        CloseHandle(mapping);
        return 1;
    }
    log.Write("hooks=ready source=%s efmiIdentified=%d", startup ? "xxmi" : "companion", efmiCaller != nullptr);
    for (;;) {
        if (startup && InterlockedCompareExchange(&control->owner, 0, 0) == static_cast<LONG>(pid))
            InterlockedExchange64(&control->heartbeat, static_cast<LONG64>(GetTickCount64()));
        Refresh();
        trace.Flush(log);
        Sleep(8);
    }
}

DWORD WINAPI GuardWorker(void* instance) {
    InputLog log;
    try { return RunGuard(static_cast<HMODULE>(instance), log); }
    catch (...) { log.Write("error=guard-startup"); return 1; }
}
}
#endif

}

#ifndef EJ_INPUT_GUARD_TESTING
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        wchar_t path[MAX_PATH]{};
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        const wchar_t* name = wcsrchr(path, L'\\');
        if (name && _wcsicmp(name + 1, L"Endfield.exe") == 0) {
            if (HANDLE worker = CreateThread(nullptr, 0, ej::input::GuardWorker, instance, 0, nullptr)) {
                CloseHandle(worker);
            }
        }
    }
    return TRUE;
}
#endif
