// SPDX-License-Identifier: Apache-2.0

#include "machine.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// windows.h first: psapi.h needs its types.
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#define CS_BENCH_CPUID 1
#elif defined(_M_X64) || defined(_M_IX86)
#include <intrin.h>
#define CS_BENCH_CPUID 1
#endif

namespace cs_bench {
namespace {

constexpr std::size_t max_slug_length = 64;
// A Vulkan device name is at most 256 bytes, a CPUID brand string 48: anything longer is cut.
constexpr std::size_t max_name_length = 256;

char lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool is_alnum(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

std::string lowered(std::string_view text) {
    std::string out(text.substr(0, max_name_length));
    std::ranges::transform(out, out.begin(), lower);
    return out;
}

// The text without anything in round brackets: "Intel(R) Iris(R) Xe Graphics (TGL GT2)" becomes
// "Intel Iris Xe Graphics ". An unclosed bracket drops the rest.
std::string without_brackets(std::string_view text) {
    std::string out;
    int depth = 0;
    for (const char c : text) {
        if (c == '(') {
            ++depth;
            out += ' ';
        } else if (c == ')') {
            depth = std::max(0, depth - 1);
        } else if (depth == 0) {
            out += c;
        }
    }
    return out;
}

// The words of a lower-case text, split at spaces, tabs and commas.
std::vector<std::string> words(std::string_view text) {
    std::vector<std::string> out;
    std::string word;
    for (const char c : text) {
        if (c == ' ' || c == '\t' || c == ',') {
            if (!word.empty())
                out.push_back(std::move(word));
            word.clear();
        } else {
            word += c;
        }
    }
    if (!word.empty())
        out.push_back(std::move(word));
    return out;
}

bool any_of(std::string_view word, std::initializer_list<std::string_view> list) {
    return std::ranges::find(list, word) != list.end();
}

bool all_digits(std::string_view text) {
    return !text.empty() && std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; });
}

// "8-core", "16-core": a core count.
bool is_core_count(std::string_view word) {
    return word.ends_with("-core") && all_digits(word.substr(0, word.size() - 5));
}

// "12th", "1st", "2nd", "3rd": an Intel generation, before "gen".
bool is_ordinal(std::string_view word) {
    return word.size() >= 3 && any_of(word.substr(word.size() - 2), {"st", "nd", "rd", "th"}) &&
           all_digits(word.substr(0, word.size() - 2));
}

// The kept words, joined: each run of other characters than a-z and 0-9 (the spaces between the
// words among them) made one '-', none at either end, at most max_slug_length characters;
// fallback if that leaves nothing.
std::string slug_of(const std::vector<std::string>& kept, std::string_view fallback) {
    std::string slug;
    bool gap = false;
    for (const std::string& word : kept) {
        for (const char c : word + ' ') {
            if (!is_alnum(c)) {
                gap = !slug.empty();
            } else if (slug.size() + (gap ? 2 : 1) > max_slug_length) {
                return slug;
            } else {
                slug += gap ? std::string{'-', c} : std::string{c};
                gap = false;
            }
        }
    }
    return slug.empty() ? std::string(fallback) : slug;
}

} // namespace

bool is_slug(std::string_view text) {
    if (text.empty() || text.size() > max_slug_length || !is_alnum(text.front()))
        return false;
    return std::ranges::all_of(text, [](char c) { return is_alnum(c) || c == '.' || c == '-'; });
}

std::string gpu_slug(std::string_view device_name, std::string_view driver_name) {
    if (driver_name == "llvmpipe")
        return "lavapipe";
    std::vector<std::string> kept;
    for (std::string& word : words(without_brackets(lowered(device_name)))) {
        if (!any_of(word, {"amd", "ati", "nvidia", "geforce", "intel", "graphics", "gpu"}))
            kept.push_back(std::move(word));
    }
    return slug_of(kept, "unknown-gpu");
}

std::string cpu_slug(std::string_view brand) {
    std::string text = lowered(brand);
    for (const std::string_view cut : {" w/ ", " with ", "@"}) {
        if (const std::size_t at = text.find(cut); at != std::string::npos)
            text.resize(at);
    }
    std::vector<std::string> kept;
    for (std::string& word : words(without_brackets(text))) {
        if (!any_of(word, {"amd", "intel", "pro", "processor", "cpu", "gen"}) &&
            !is_core_count(word) && !is_ordinal(word))
            kept.push_back(std::move(word));
    }
    return slug_of(kept, "unknown-cpu");
}

std::string cpu_brand() {
#if defined(CS_BENCH_CPUID)
    std::array<unsigned, 12> registers{};
#if defined(_MSC_VER)
    std::array<int, 4> info{};
    __cpuid(info.data(), static_cast<int>(0x80000000u));
    if (static_cast<unsigned>(info[0]) < 0x80000004u)
        return {};
    for (unsigned leaf = 0; leaf < 3; ++leaf) {
        __cpuid(info.data(), static_cast<int>(0x80000002u + leaf));
        std::memcpy(&registers[leaf * 4], info.data(), sizeof(info));
    }
#else
    if (__get_cpuid_max(0x80000000u, nullptr) < 0x80000004u)
        return {};
    for (unsigned leaf = 0; leaf < 3; ++leaf) {
        unsigned* r = &registers[leaf * 4];
        __get_cpuid(0x80000002u + leaf, &r[0], &r[1], &r[2], &r[3]);
    }
#endif
    std::array<char, sizeof(registers) + 1> text{};
    std::memcpy(text.data(), registers.data(), sizeof(registers));
    std::string brand(text.data()); // stops at the first NUL; the array ends with one
    const std::size_t first = brand.find_first_not_of(' ');
    if (first == std::string::npos)
        return {};
    brand.erase(0, first);
    brand.erase(brand.find_last_not_of(' ') + 1);
    return brand;
#else
    return {};
#endif
}

std::uint64_t peak_resident_bytes() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) == 0)
        return 0;
    return counters.PeakWorkingSetSize;
#else
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0 || usage.ru_maxrss < 0)
        return 0;
#if defined(__APPLE__)
    return static_cast<std::uint64_t>(usage.ru_maxrss); // bytes
#else
    return static_cast<std::uint64_t>(usage.ru_maxrss) * 1024; // kibibytes
#endif
#endif
}

Percentiles percentiles(std::span<const double> values) {
    if (values.empty())
        return {};
    std::vector<double> sorted(values.begin(), values.end());
    std::ranges::sort(sorted);
    // The nearest rank, ceil(p n), counted from 1.
    const auto at = [&](double p) {
        const double rank = std::ceil(p * static_cast<double>(sorted.size()));
        return sorted[static_cast<std::size_t>(std::max(rank, 1.0)) - 1];
    };
    return {at(0.50), at(0.95), at(0.99)};
}

} // namespace cs_bench
