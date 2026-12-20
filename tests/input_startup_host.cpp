#include "InputGuard.h"
#include "CompanionPaths.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace ej::input;

void Check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

int wmain(int argc, wchar_t** argv) {
    try {
        Check(argc == 4, "Expected fresh root, binaries, mode");
        const auto root = fs::absolute(argv[1]);
        const auto binaries = fs::absolute(argv[2]);
        const std::wstring mode = argv[3];
        const bool companion = mode == L"companion";
        const bool missing = mode == L"missing";
        Check(companion || missing || mode == L"startup", "Unexpected mode");
        Check(!fs::exists(root), "Use a fresh fixture");
        const auto efmi = root / L"\u6e38\u620f\u5305" / L"EFMI";
        const auto input = efmi / L"Mods" / L"Touch" / L"InputGuard";
        const auto guard = input / L"EndfieldJiggleInputGuard.dll";
        const auto d3d = efmi / L"d3d11.dll";
        const auto loader = root / L"Resources" / L"Packages" / L"XXMI" / L"3dmloader.dll";
        fs::create_directories(input);
        fs::create_directories(loader.parent_path());
        std::ofstream(efmi / L"d3dx.ini") << "[Include]\n";
        if (!missing) std::ofstream(input.parent_path() / L"EndfieldJiggle.ini") << "[Constants]\n";
        fs::copy_file(binaries / guard.filename(), guard);
        fs::copy_file(binaries / L"input_cursor_probe.dll", d3d);
        std::ofstream(loader) << "path test only";
        Check(FindEfmiDirectory(input) == efmi, "Nested EFMI detection");
        Check(FindOfficialLoader(efmi).empty(), "Ignore unrelated loader without XXMI config");
        std::ofstream(root / L"XXMI Launcher Config.json") << "{}";
        Check(FindOfficialLoader(efmi) == loader, "XXMI shared loader lookup");
        const auto adjacent = efmi / L"3dmloader.dll";
        std::ofstream(adjacent) << "path test only";
        Check(FindOfficialLoader(efmi) == adjacent, "Adjacent loader priority");

        const DWORD pid = GetCurrentProcessId();
        const auto name = ControlName(pid);
        HANDLE mapping = nullptr;
        Control* control = nullptr;
        const auto view = [&]() {
            return static_cast<Control*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Control)));
        };
        if (companion) {
            Check(LoadLibraryW(d3d.c_str()) != nullptr, "Load EFMI identity fixture first");
            mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Control), name.c_str());
            Check(mapping && (control = view()), "Create test companion control");
            control->protocol = Protocol;
            control->owner = -1;
        }
        Check(LoadLibraryW(guard.c_str()) != nullptr, "Load test input module");
        const auto log = input / L"logs" / (L"input-" + std::to_wstring(pid) + L".log");
        auto waitFor = [&](const char* marker) {
            const auto deadline = GetTickCount64() + 5000;
            while (GetTickCount64() < deadline) {
                std::ifstream file(log);
                std::string line;
                while (std::getline(file, line)) if (line.find(marker) != std::string::npos) return;
                Sleep(20);
            }
            throw std::runtime_error(marker);
        };
        if (!companion) {
            waitFor(missing ? "error=no-companion-or-runtime" : "startup=waiting-for-efmi");
            Check(!OpenFileMappingW(FILE_MAP_READ, FALSE, name.c_str()), "No session until runtime matches");
            if (missing) {
                std::cout << "PASS: loose DLL stays inactive and logs reason.\n" << std::flush;
                ExitProcess(0);
            }
            Check(LoadLibraryW(d3d.c_str()) != nullptr, "Load EFMI identity fixture later");
        }
        waitFor(companion ? "hooks=ready source=companion efmiIdentified=1" : "hooks=ready source=xxmi efmiIdentified=1");
        if (!companion) {
            mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name.c_str());
            Check(mapping && (control = view()), "Open XXMI startup control");
            Check(control->owner == static_cast<LONG>(pid) && IsLive(control, GetTickCount64()), "Startup is live");
            const auto before = control->heartbeat;
            Sleep(50);
            Check(control->heartbeat > before, "Startup heartbeat advanced");
        } else {
            Check(!IsLive(control, GetTickCount64()) && !control->heartbeat, "Companion owns its heartbeat");
        }
        Check(control->status == 1, "Hooks ready");
        InterlockedExchange(&control->owner, -1);
        InterlockedExchange(&control->enabled, 0);
        waitFor("mode=off");
        std::cout << "PASS: isolated " << (companion ? "companion" : "XXMI startup")
            << " control, path discovery, hooks, heartbeat and logging.\n" << std::flush;
        ExitProcess(0);
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n' << std::flush;
        ExitProcess(1);
    }
}
