#include "InputGuard.h"
#include "CompanionPaths.h"
#include "InputTrace.h"
#include <tlhelp32.h>
#include <filesystem>
#include <iostream>
#include <vector>

namespace {
ej::input::Control* control = nullptr;
HANDLE mapping = nullptr;
HANDLE mutex = nullptr;
ej::input::InputLog logFile;
using Inject = int(__cdecl*)(DWORD, LPCWSTR, int);

BOOL WINAPI ConsoleControl(DWORD) {
    if (control) InterlockedExchange(&control->enabled, 0);
    return FALSE;
}

bool EqualPath(const std::filesystem::path& left, const std::filesystem::path& right) {
    return _wcsicmp(left.lexically_normal().c_str(), right.lexically_normal().c_str()) == 0;
}

std::vector<DWORD> FindGames() {
    std::vector<DWORD> result;
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return result;
    PROCESSENTRY32W entry{sizeof(entry)};
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, L"Endfield.exe") == 0) result.push_back(entry.th32ProcessID);
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return result;
}

bool HasModule(DWORD pid, const std::filesystem::path& requested, DWORD& error) {
    error = ERROR_SUCCESS;
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
    if (snapshot == INVALID_HANDLE_VALUE) { error = GetLastError(); return false; }
    MODULEENTRY32W entry{sizeof(entry)};
    bool found = false;
    if (Module32FirstW(snapshot, &entry)) {
        do {
            if (EqualPath(entry.szExePath, requested)) found = true;
        } while (Module32NextW(snapshot, &entry));
    } else error = GetLastError();
    CloseHandle(snapshot);
    return found;
}

int Run(int argc, wchar_t** argv) {
    const bool background = argc > 1 && wcscmp(argv[1], L"--background") == 0;
    const bool check = argc > 1 && wcscmp(argv[1], L"--check") == 0;
    const int first = background || check ? 2 : 1;
    if (argc > first + 1) {
        std::cerr << "Usage: EndfieldJiggleInputGuard.exe [--background|--check] [EFMI directory]\n";
        return 2;
    }
    wchar_t self[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const auto directory = std::filesystem::path(self).parent_path();
    if (!check) logFile.Open(directory, L"companion");
    const auto guard = directory / L"EndfieldJiggleInputGuard.dll";
    const auto efmi = argc == first + 1 ? std::filesystem::absolute(argv[first]) :
        ej::input::FindEfmiDirectory(directory);
    if (efmi.empty() || !ej::input::IsEfmiDirectory(efmi)) {
        logFile.Write("error=efmi-directory-missing");
        std::cerr << "Missing EFMI directory with d3dx.ini and d3d11.dll.\n";
        return 3;
    }
    const auto loaderPath = ej::input::FindOfficialLoader(efmi);
    const auto d3dPath = efmi / L"d3d11.dll";
    if (loaderPath.empty() || !std::filesystem::is_regular_file(guard)) {
        logFile.Write("error=%s", loaderPath.empty() ? "loader-missing" : "guard-missing");
        std::cerr << "Missing official 3dmloader.dll (EFMI or XXMI shared folder) or adjacent input guard DLL.\n";
        return 3;
    }
    if (check) {
        std::cout << "EJ_INPUT_GUARD_PATHS_OK\nEFMI=" << efmi.u8string()
            << "\nLOADER=" << loaderPath.u8string() << "\nGUARD=" << guard.u8string() << '\n';
        return 0;
    }
    logFile.Write("paths=ok loader=%s", loaderPath.parent_path() == efmi ? "adjacent" : "xxmi-shared");
    const auto games = FindGames();
    if (games.size() != 1) {
        logFile.Write("error=game-count count=%zu", games.size());
        std::cerr << "Start exactly one game via EFMI before running this helper.\n";
        return 4;
    }
    const DWORD pid = games.front();
    DWORD error = 0;
    if (!HasModule(pid, d3dPath, error)) {
        logFile.Write("game=%lu error=%s win32=%lu", pid, error ? "module-access" : "efmi-mismatch", error);
        if (error) std::cerr << "Cannot verify the running game's EFMI (Win32 " << error
            << "). See the XXMI startup option in README.txt.\n";
        else std::cerr << "This EFMI is not loaded in the running game.\n";
        return 4;
    }
    logFile.Write("game=%lu efmi=matched", pid);
    const bool alreadyLoaded = HasModule(pid, guard, error);
    if (error) { logFile.Write("error=guard-check win32=%lu", error); return 4; }
    const auto mappingName = ej::input::ControlName(pid);
    mutex = CreateMutexW(nullptr, TRUE, (mappingName + L".Companion").c_str());
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        std::cerr << "An input guard companion is already running for this game.\n";
        return 5;
    }
    mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
        sizeof(ej::input::Control), mappingName.c_str());
    if (!mapping) return 6;
    const bool existing = GetLastError() == ERROR_ALREADY_EXISTS;
    control = static_cast<ej::input::Control*>(
        MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ej::input::Control)));
    if (!control) return 6;
    if (existing && (control->protocol != ej::input::Protocol || !alreadyLoaded)) {
        logFile.Write("error=other-guard-session");
        std::cerr << "Another input module is present. Restart the game with a single matching input guard.\n";
        UnmapViewOfFile(control);
        control = nullptr;
        return 6;
    }
    control->protocol = ej::input::Protocol;
    InterlockedExchange(&control->owner, static_cast<LONG>(GetCurrentProcessId()));
    InterlockedExchange(&control->enabled, 0);
    InterlockedExchange64(&control->heartbeat, static_cast<LONG64>(GetTickCount64()));
    SetConsoleCtrlHandler(ConsoleControl, TRUE);
    if (!alreadyLoaded) {
        InterlockedExchange(&control->status, 0);
        const HMODULE loader = LoadLibraryExW(loaderPath.c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!loader) { logFile.Write("error=loader-open win32=%lu", GetLastError()); return 7; }
        const auto inject = reinterpret_cast<Inject>(GetProcAddress(loader, "Inject"));
        const int result = inject ? inject(pid, guard.c_str(), 10) : -1;
        FreeLibrary(loader);
        if (result != 0) {
            logFile.Write("error=loader-result code=%d", result);
            std::cerr << "Official loader returned " << result << ".\n";
            return 8;
        }
    }
    const auto deadline = GetTickCount64() + 5000;
    while (InterlockedCompareExchange(&control->status, 0, 0) == 0 &&
        GetTickCount64() < deadline) Sleep(20);
    if (InterlockedCompareExchange(&control->status, 0, 0) != 1) {
        logFile.Write("error=hooks-not-ready status=%ld", control->status);
        std::cerr << "Input hooks did not become ready. Restart the game to retry.\n";
        return 9;
    }
    const HANDLE game = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!game) { logFile.Write("error=game-wait win32=%lu", GetLastError()); return 10; }
    InterlockedExchange64(&control->heartbeat, static_cast<LONG64>(GetTickCount64()));
    InterlockedExchange(&control->enabled, 1);
    logFile.Write("game=%lu EJ_INPUT_GUARD_READY alreadyLoaded=%d", pid, alreadyLoaded);
    std::cout << "EJ_INPUT_GUARD_READY\n" << std::flush;
    if (!background) std::cout << "ALT input guard ready. Hold Alt to isolate mouse input.\n"
        "Keep using Alt + left mouse to touch. Release Alt to restore camera input.\n"
        "Escape bypasses the guard until Alt is released. Ctrl+C stops this companion.\n"
        "Game focus, clocks, rendering, camera matrices and keyboard input are untouched.\n";
    while (WaitForSingleObject(game, 100) == WAIT_TIMEOUT) {
        InterlockedExchange64(&control->heartbeat, static_cast<LONG64>(GetTickCount64()));
    }
    CloseHandle(game);
    return 0;
}
}

int wmain(int argc, wchar_t** argv) {
    int result = 1;
    try {
        result = Run(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    }
    logFile.Write("exit=%d", result);
    if (control) {
        InterlockedExchange(&control->enabled, 0);
        UnmapViewOfFile(control);
    }
    if (mapping) CloseHandle(mapping);
    if (mutex) CloseHandle(mutex);
    if (result != 0 && argc == 1) {
        std::cerr << "Press Enter to close.\n";
        std::cin.get();
    }
    return result;
}
