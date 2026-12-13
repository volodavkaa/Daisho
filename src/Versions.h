#pragma once
#include <SKSE/Version.h>
#include <algorithm>
#include <initializer_list>

#if !defined(ENABLE_SKYRIM_SE) || !defined(ENABLE_SKYRIM_AE)
#error Daisho requires both SE and AE in CommonLibSSE-NG
#endif

namespace daisho {
inline constexpr REL::Version release{1, 3, 1, 0};
inline constexpr std::initializer_list<REL::Version> runtimes{
    SKSE::RUNTIME_SSE_1_5_97,
    SKSE::RUNTIME_SSE_1_6_640, SKSE::RUNTIME_SSE_1_6_659,
    SKSE::RUNTIME_SSE_1_6_1130, SKSE::RUNTIME_SSE_1_6_1170, SKSE::RUNTIME_SSE_1_6_1179,
    SKSE::RUNTIME_SSE_1_7_99, SKSE::RUNTIME_SSE_1_7_104
};

inline constexpr bool supports(const REL::Version& version) {
    return std::find(runtimes.begin(), runtimes.end(), version) != runtimes.end();
}
}
