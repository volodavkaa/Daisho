#include "../src/Diagnostics.h"
#include <cassert>
#include <iostream>
#include <iterator>
#include <string>

int main() {
    using daisho::Diagnostics;
    const auto dir = std::filesystem::path("build/Daisho/test");
    std::filesystem::create_directories(dir);
    const auto path = dir / "Diagnostics.log";
    const auto read = [&]() {
        std::ifstream in(path);
        assert(in.is_open());
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    {
        Diagnostics release;
        assert(!release.debug);
        assert(release.open(path));
        release.write("INFO", "startup");
        release.trace("hip");
        release.write("WARN", "invalid patch");
    }
    const auto normal = read();
    assert(normal.find("[INFO] startup") != std::string::npos);
    assert(normal.find("[WARN] invalid patch") != std::string::npos);
    assert(normal.find("DEBUG") == std::string::npos);
    {
        Diagnostics verbose;
        assert(verbose.open(path));
        verbose.debug = true;
        verbose.trace("rear belt");
        verbose.debug = false;
        verbose.trace("back");
    }
    const auto trace = read();
    assert(trace.find("startup") == std::string::npos);
    assert(trace.find("[DEBUG] rear belt") != std::string::npos);
    assert(trace.find("back") == std::string::npos);
    std::cout << "Diagnostics OK: startup, warning, opt-in trace, reset on restart\n";
}
