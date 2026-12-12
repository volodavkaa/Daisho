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
using winrt::Windows::Data::Json::JsonValueType;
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

JsonObject readObject(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file || fs::file_size(path) > 65536) throw std::invalid_argument("unreadable or exceeds 64 KiB");
    std::string text(std::istreambuf_iterator<char>(file), {});
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
    // Не зберігаємо фабрику між двома окремими сеансами COM.
    auto factory = winrt::get_activation_factory<JsonObject, winrt::Windows::Data::Json::IJsonObjectStatics>();
    return factory.Parse(winrt::to_hstring(text));
}

Settings readSettings(const fs::path& path) {
    Settings result;
    const auto obj = readObject(path);
    for (auto const& entry : obj) {
        const auto key = entry.Key();
        if (key == L"keyboard") {
            const auto value = obj.GetNamedNumber(key);
            if (!(value >= 0 && value <= 255) || value != std::trunc(value))
                throw std::invalid_argument("keyboard must be a DirectInput scan code 0..255");
            result.keyboard = static_cast<unsigned>(value);
        } else if (key == L"gamepad") {
            // BSWin32GamepadDevice::Keys. Події тригерів мають окремі коди.
            static const std::unordered_map<std::string, unsigned> codes{
                {"off",0}, {"dpadup",1}, {"dpaddown",2}, {"dpadleft",4}, {"dpadright",8},
                {"start",16}, {"back",32}, {"ls",64}, {"rs",128}, {"lb",256}, {"rb",512},
                {"a",4096}, {"b",8192}, {"x",16384}, {"y",32768}, {"lt",9}, {"rt",10}
            };
            auto code = codes.find(lower(to_string(obj.GetNamedString(key))));
            if (code == codes.end()) throw std::invalid_argument("unknown gamepad button");
            result.gamepad = code->second;
        } else if (key == L"debug") {
            result.debug = obj.GetNamedBoolean(key);
        } else throw std::invalid_argument("unknown setting " + to_string(key));
    }
    return result;
}

Patch parse(const fs::path& path, const std::string& name) {
    auto obj = readObject(path);
    for (auto const& entry : obj) {
        auto k = entry.Key();
        if (k != L"1H" && k != L"2H" && k != L"model" && k != L"priority")
            throw std::invalid_argument("unknown field " + to_string(k));
        if (k == L"priority" && entry.Value().ValueType() != JsonValueType::Number)
            throw std::invalid_argument("priority must be a number");
        if (k == L"model" && entry.Value().ValueType() != JsonValueType::String)
            throw std::invalid_argument("model must be a string");
    }
    Patch p;
    p.file = name;
    auto readRef = [&](const wchar_t* field, std::string label) {
        try {
            return parseRef(to_string(obj.GetNamedString(field)));
        } catch (const winrt::hresult_error&) {
            throw std::invalid_argument(label + " missing or not a string");
        } catch (const std::invalid_argument& e) {
            throw std::invalid_argument(label + " " + e.what());
        }
    };
    auto array = [&](const wchar_t* key) {
        return obj.HasKey(key) && obj.GetNamedValue(key).ValueType() == JsonValueType::Array;
    };
    const bool sameOne = array(L"1H"), sameTwo = array(L"2H");
    if (sameOne || sameTwo) {
        if (obj.HasKey(L"1H") && obj.HasKey(L"2H"))
            throw std::invalid_argument("use one array or two individual strings, never both");
        const std::string label = sameOne ? "1H" : "2H";
        const auto items = obj.GetNamedArray(sameOne ? L"1H" : L"2H");
        if (items.Size() != 2) throw std::invalid_argument(label + " requires exactly two weapons");
        auto slot = [&](unsigned index) {
            const auto field = label + "[" + std::to_string(index) + "]";
            if (items.GetAt(index).ValueType() != JsonValueType::String)
                throw std::invalid_argument(field + " must be a string");
            try {
                return parseRef(to_string(items.GetStringAt(index)));
            } catch (const std::invalid_argument& e) {
                throw std::invalid_argument(field + " " + e.what());
            }
        };
        p.one = slot(0);
        p.two = slot(1);
        p.layout = sameOne ? Layout::bothOneHanded : Layout::bothTwoHanded;
    } else {
        p.one = readRef(L"1H", "1H");
        p.two = readRef(L"2H", "2H");
    }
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

Patches loadPatches(const fs::path& folder, const fs::path& settings) {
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
    if (!settings.empty() && (fs::exists(settings, ec) || ec)) {
        try {
            out.settings = readSettings(settings);
        } catch (const winrt::hresult_error&) {
            out.errors.push_back("settings.json invalid JSON or value type, using defaults");
        } catch (const std::exception& e) {
            out.errors.push_back(std::string("settings.json ") + e.what() + ", using defaults");
        }
    }
    ec.clear();
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const auto& path = it->path();
        std::error_code status;
        if (!it->is_regular_file(status) || lower(to_string(path.extension().native())) != ".json") continue;
        auto name = to_string(path.filename().native());
        try {
            out.valid.push_back(parse(path, name));
        } catch (const winrt::hresult_error&) {
            out.errors.push_back(name + ": expected a valid UTF-8 JSON object");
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
