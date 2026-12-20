#pragma once

#include "InputPolicy.h"
#include <array>
#include <atomic>
#include <cstdio>
#include <filesystem>

namespace ej::input {

// Only the companion and the guard worker write files, never a window or input hook.
class InputLog {
    HANDLE file = INVALID_HANDLE_VALUE;
    DWORD remaining = 256 * 1024;

public:
    InputLog() = default;
    InputLog(const InputLog&) = delete;
    InputLog& operator=(const InputLog&) = delete;
    ~InputLog() { if (file != INVALID_HANDLE_VALUE) CloseHandle(file); }

    void Open(const std::filesystem::path& directory, const wchar_t* role) {
        const auto logs = directory / L"logs";
        if (!CreateDirectoryW(logs.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return;
        if (GetFileAttributesW(logs.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) return;
        const auto path = logs / (std::wstring(role) + L"-" + std::to_wstring(GetCurrentProcessId()) + L".log");
        file = CreateFileW(path.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        LARGE_INTEGER length{};
        if (file != INVALID_HANDLE_VALUE && GetFileSizeEx(file, &length))
            remaining = length.QuadPart >= remaining ? 0 : remaining - static_cast<DWORD>(length.QuadPart);
        Write("build=v0.2.8 pid=%lu", GetCurrentProcessId());
    }

    template<class... Args>
    void Write(const char* format, Args... args) {
        if (file == INVALID_HANDLE_VALUE || !remaining) return;
        char line[1024];
        const int offset = std::snprintf(line, sizeof(line), "%llu ", GetTickCount64());
        const int size = std::snprintf(line + offset, sizeof(line) - offset, format, args...);
        if (size < 0 || size + offset + 2 > sizeof(line)) return;
        const DWORD bytes = offset + size + 2;
        if (bytes > remaining) { remaining = 0; return; }
        line[bytes - 2] = '\r';
        line[bytes - 1] = '\n';
        DWORD written = 0;
        if (!WriteFile(file, line, bytes, &written, nullptr)) remaining = 0;
        else remaining -= written;
    }
};

class InputTrace {
public:
    enum Event { Down, MoveX, MoveY, DragEnd, Click, Wheel, Pointer, Raw, RawX, RawY,
        RawWheel, GameCursor, UnityCursor, GameButtonBlocked, GameButtonPassed,
        EfmiCursor, EfmiHeld, Count };

    void Observe(const Sample& sample, Decision decision) {
        const Mode next = !sample.enabled ? Off : !sample.foreground ? Background :
            decision.draining ? Draining : decision.motion ? (sample.leftButton ? Drag : Alt) :
            sample.alt ? Bypass : Idle;
        if (mode.load(std::memory_order_relaxed) != next) mode.store(next, std::memory_order_relaxed);
    }

    bool Active() const { return mode.load(std::memory_order_relaxed) >= Bypass; }
    void Hit(Event event) {
        if (Active()) totals[event].fetch_add(1, std::memory_order_relaxed);
    }

    // Take cumulative snapshots so even a click between two worker polls is visible.
    void Flush(InputLog& log) {
        const auto now = GetTickCount64();
        const auto current = mode.load(std::memory_order_relaxed);
        if (last == current && now < nextReport) return;
        nextReport = now + 500;
        std::array<unsigned, Count> values{};
        for (size_t i = 0; i < Count; ++i) values[i] = totals[i].load(std::memory_order_relaxed);
        if (current == last && values == previous) return;
        static constexpr const char* names[]{"starting", "off", "background", "idle", "bypass", "alt", "drag", "drain"};
        log.Write("mode=%s down=%u moveX=%u moveY=%u dragEnd=%u click=%u wheel=%u pointer=%u "
            "raw=%u rawX=%u rawY=%u rawWheel=%u gameCursor=%u unityCursor=%u "
            "maskedQueries=%u passedHeld=%u efmiCursor=%u efmiHeld=%u", names[current],
            values[Down], values[MoveX], values[MoveY], values[DragEnd], values[Click],
            values[Wheel], values[Pointer], values[Raw], values[RawX], values[RawY],
            values[RawWheel], values[GameCursor], values[UnityCursor], values[GameButtonBlocked],
            values[GameButtonPassed], values[EfmiCursor], values[EfmiHeld]);
        previous = values;
        last = current;
    }

private:
    enum Mode { Starting, Off, Background, Idle, Bypass, Alt, Drag, Draining };
    std::atomic<Mode> mode{Starting};
    std::array<std::atomic<unsigned>, Count> totals{};
    std::array<unsigned, Count> previous{};
    Mode last = Starting;
    ULONGLONG nextReport = 0;
};

}
