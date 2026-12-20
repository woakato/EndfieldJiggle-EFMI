#pragma once

#include <filesystem>

namespace ej::input {

inline bool IsEfmiDirectory(const std::filesystem::path& directory) {
    return std::filesystem::is_regular_file(directory / L"d3dx.ini") &&
        std::filesystem::is_regular_file(directory / L"d3d11.dll");
}

inline std::filesystem::path FindEfmiDirectory(std::filesystem::path directory) {
    for (int depth = 0; depth < 24 && !directory.empty(); ++depth) {
        if (IsEfmiDirectory(directory)) return directory;
        if (directory == directory.parent_path()) break;
        directory = directory.parent_path();
    }
    return {};
}

inline std::filesystem::path FindOfficialLoader(const std::filesystem::path& efmi) {
    if (!IsEfmiDirectory(efmi)) return {};
    const auto adjacent = efmi / L"3dmloader.dll";
    if (std::filesystem::is_regular_file(adjacent)) return adjacent;

    // XXMI keeps this shared library in the launcher, outside individual importers.
    auto directory = efmi;
    for (int depth = 0; depth < 24 && !directory.empty(); ++depth) {
        const auto shared = directory / L"Resources" / L"Packages" / L"XXMI" / L"3dmloader.dll";
        if (std::filesystem::is_regular_file(directory / L"XXMI Launcher Config.json") &&
            std::filesystem::is_regular_file(shared)) return shared;
        if (directory == directory.parent_path()) break;
        directory = directory.parent_path();
    }
    return {};
}

}
