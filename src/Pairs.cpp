#include "Pairs.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <roapi.h>

namespace daisho {
namespace {
using winrt::to_string;
using winrt::Windows::Data::Json::JsonObject;
namespace fs = std::filesystem;

std::string lower(std::string s) {
    for (auto& c : s) if ('A' <= c && c <= 'Z') c += 'a' - 'A';
    return s;
}
bool forbidden(const std::string& s) {
    return s.find_first_of(":*?\"<>|") != s.npos ||
        std::any_of(s.begin(), s.end(), [](unsigned char c) { return c < 32; });
}

FormRef parseRef(const std::string& s) {
    auto split = s.find('|');
    auto plugin = s.substr(0, split);
    const auto name = lower(plugin);
    if (split == s.npos || split <= 4 || split > 255 || forbidden(plugin) ||
        plugin.find_first_of("\\/") != s.npos || plugin.front() == ' ' ||
        !(name.ends_with(".esp") || name.ends_with(".esm") || name.ends_with(".esl")))
        throw std::invalid_argument("expected Plugin.esp|0xLOCAL");
    std::string_view hex(s);
    hex.remove_prefix(split + 1);
    if (hex.starts_with("0x") || hex.starts_with("0X")) hex.remove_prefix(2);
    std::uint32_t id{};
    const auto end = hex.data() + hex.size();
    auto result = std::from_chars(hex.data(), end, id, 16);
    if (hex.size() > 8 || result.ec != std::errc{} || result.ptr != end || !id || id > 0xFFFFFF)
        throw std::invalid_argument("expected local hex ID without load order");
    return {plugin, id};
}

Patch parse(const fs::path& path, const std::string& name) {
    std::ifstream file(path, std::ios::binary);
    if (!file || fs::file_size(path) > 65536) throw std::invalid_argument("unreadable or exceeds 64 KiB");
    std::string text(std::istreambuf_iterator<char>(file), {});
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
    // Не зберігаємо фабрику між двома окремими сеансами COM.
    auto factory = winrt::get_activation_factory<JsonObject, winrt::Windows::Data::Json::IJsonObjectStatics>();
    auto obj = factory.Parse(winrt::to_hstring(text));
    for (auto const& entry : obj) {
        auto k = entry.Key();
        if (k != L"1H" && k != L"2H" && k != L"model" && k != L"priority")
            throw std::invalid_argument("unknown field");
    }
    Patch p;
    p.file = name;
    p.one = parseRef(to_string(obj.GetNamedString(L"1H")));
    p.two = parseRef(to_string(obj.GetNamedString(L"2H")));
    if (lower(p.one.plugin) == lower(p.two.plugin) && p.one.local == p.two.local)
        throw std::invalid_argument("identical weapons");
    if (obj.HasKey(L"priority")) {
        auto n = obj.GetNamedNumber(L"priority");
        if (std::trunc(n) != n || !(n >= -10000 && n <= 10000))
            throw std::invalid_argument("priority must be an integer from -10000 to 10000");
        p.priority = static_cast<int>(n);
    }
    if (obj.HasKey(L"model")) {
        p.model = to_string(obj.GetNamedString(L"model"));
        std::replace(p.model.begin(), p.model.end(), '/', '\\');
        const auto key = lower(p.model);
        if (forbidden(key) || key.size() > 240 || !key.starts_with("daisho\\") ||
            !key.ends_with(".nif") || key.find("..") != key.npos || key.find("\\\\") != key.npos)
            throw std::invalid_argument("model must be a NIF under meshes/Daisho");
    }
    return p;
}
}

Patches loadPatches(const std::filesystem::path& folder) {
    Patches out;
    // На головному потоці Skyrim COM міг бути ініціалізований як STA.
    const HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        out.errors.push_back("Windows JSON initialization failed");
        return out;
    }
    struct Apartment {
        bool initialized;
        ~Apartment() {
            winrt::clear_factory_cache();
            if (initialized) RoUninitialize();
        }
    } apartment{SUCCEEDED(hr)};
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const auto& path = it->path();
        std::error_code status;
        if (!it->is_regular_file(status) || lower(to_string(path.extension().native())) != ".json") continue;
        auto name = to_string(path.filename().native());
        try {
            out.valid.push_back(parse(path, name));
        } catch (const winrt::hresult_error&) {
            out.errors.push_back(name + ": invalid JSON, missing 1H/2H or wrong type");
        } catch (const std::exception& e) {
            out.errors.push_back(name + ": " + e.what());
        }
    }
    if (ec) out.errors.push_back("cannot read SKSE/Plugins/Daisho/Pairs");
    std::sort(out.valid.begin(), out.valid.end(), [](auto& a, auto& b) {
        return a.priority == b.priority ? a.file < b.file : a.priority > b.priority;
    });
    return out;
}
}
