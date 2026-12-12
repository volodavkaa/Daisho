#pragma once
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <string_view>

namespace daisho {
// Пише тільки з основного потоку. Відсутність каталогу журналів не блокує гру.
class Diagnostics {
    std::ofstream file;
public:
    bool debug{};
    bool open(const std::filesystem::path& path) {
        file.open(path, std::ios::trunc);
        return file.is_open();
    }
    void write(std::string_view level, std::string_view message) {
        if (!file.is_open()) return;
        const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        std::tm stamp{};
        localtime_s(&stamp, &now);
        file << std::put_time(&stamp, "%Y-%m-%d %H:%M:%S") << " [" << level << "] " << message << '\n';
        file.flush();
    }
    void trace(std::string_view message) {
        if (debug) write("DEBUG", message);
    }
};
inline Diagnostics diagnostics;
}
