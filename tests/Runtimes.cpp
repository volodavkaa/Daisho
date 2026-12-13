// Вибір гілки CommonLibSSE-NG без Skyrim та завантаження ігрових модулів.
#include <SKSE/SKSE.h>
#include <RE/Offsets.h>
#include "../src/Versions.h"
#include <fstream>
#include <iostream>

int wmain(int argc, wchar_t** argv) {
    using REL::Module;
    if (daisho::runtimes.size() != 8 || argc > 2) return 1;
    for (const auto& version : daisho::runtimes) {
        if (!Module::mock(version)) return 2;
        const bool se = version == SKSE::RUNTIME_SSE_1_5_97;
        if (!daisho::supports(version) || Module::IsSE() != se || Module::IsAE() == se) return 3;
        if (RE::Offset::ActorEquipManager::EquipObject.id() != (se ? 37938u : 38894u)) return 4;
        if (RE::Offset::ActorEquipManager::Singleton.id() != (se ? 514494u : 400636u)) return 5;
        if (RE::Offset::PlayerCamera::Singleton.id() != (se ? 514642u : 400802u)) return 11;
        std::uint32_t slots[]{1, 2, 3};
        if (REL::RuntimeMember<std::uint32_t>(slots, 0, 4, 8) != (se ? 1u : 2u)) return 6;
        const auto name = Module::AddressLibraryFileName(version);
        const auto expected = (se ? "version-" : "versionlib-") + version.string() + ".bin";
        if (name != expected) return 7;
        std::cout << (se ? "SE " : "AE ") << name;
        if (argc == 2) {
            std::ifstream file(std::filesystem::path(argv[1]) / name, std::ios::binary);
            std::uint32_t header[5]{};
            if (!file.read(reinterpret_cast<char*>(header), sizeof header)) return 8;
            for (int i = 0; i < 4; ++i) if (version[i] != header[1+i]) return 9;
            if (se ? header[0] != 1 : (header[0] != 2 && header[0] != 5)) return 10;
            std::cout << " format " << header[0];
        }
        std::cout << " OK\n";
    }
    Module::reset();
    return 0;
}
