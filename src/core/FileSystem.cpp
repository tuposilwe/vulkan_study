// FileSystem finds runtime files relative to the executable, so the game
// works no matter which folder it is started from.
#include "core/FileSystem.hpp"

#include <fstream>
#include <stdexcept>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace FileSystem
{
// Asks the operating system for the full path of the running executable.
// The current working directory is not used because it depends on how the
// program was started, for example from a terminal or from VS Code.
std::filesystem::path executableDirectory()
{
    // Computed once on first use, then reused.
    static const std::filesystem::path directory = []
    {
#if defined(_WIN32)
        wchar_t buffer[MAX_PATH]{};
        DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
        if (length > 0 && length < MAX_PATH)
            return std::filesystem::path(buffer).parent_path();
#elif defined(__linux__)
        std::error_code error;
        auto path = std::filesystem::read_symlink("/proc/self/exe", error);
        if (!error)
            return path.parent_path();
#endif
        return std::filesystem::current_path();
    }();
    return directory;
}

std::filesystem::path assetPath(std::string_view relativePath)
{
    return executableDirectory() / "assets" / relativePath;
}

std::filesystem::path shaderPath(std::string_view fileName)
{
    return executableDirectory() / "shaders" / fileName;
}

std::vector<char> readBinaryFile(const std::filesystem::path &path)
{
    // SPIR-V and other binary data must not be read in text mode.
    std::ifstream file(path, std::ios::ate | std::ios::binary);
    if (!file)
        throw std::runtime_error("Failed to open file: " + path.string());
    std::vector<char> data(static_cast<size_t>(file.tellg()));
    file.seekg(0);
    file.read(data.data(), static_cast<std::streamsize>(data.size()));
    return data;
}
} // namespace FileSystem
