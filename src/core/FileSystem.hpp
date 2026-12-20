#pragma once

#include <filesystem>
#include <string_view>
#include <vector>

// Runtime files are found relative to the executable, not the source tree.
// CMake places compiled shaders and copied assets next to the executable:
//
//   bin/VulkanEngine.exe
//   bin/shaders/*.spv
//   bin/assets/...
namespace FileSystem
{
std::filesystem::path executableDirectory();
std::filesystem::path assetPath(std::string_view relativePath);
std::filesystem::path shaderPath(std::string_view fileName);
std::vector<char> readBinaryFile(const std::filesystem::path &path);
} // namespace FileSystem
