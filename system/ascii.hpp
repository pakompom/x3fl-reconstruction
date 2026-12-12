#pragma once

#include <algorithm>
#include <string>
#include <string_view>

namespace x3fl::system {

// Asset names and command-line options fold only ASCII letters, regardless of locale.
constexpr char asciiLower(char c) {
    return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c;
}

inline std::string lowercaseAscii(std::string_view text) {
    std::string result(text);
    std::ranges::transform(result, result.begin(), asciiLower);
    return result;
}

constexpr bool equalIgnoreCase(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, {}, asciiLower, asciiLower);
}

constexpr bool startsIgnoreCase(std::string_view text, std::string_view prefix) {
    return equalIgnoreCase(text.substr(0, prefix.size()), prefix);
}

constexpr bool endsIgnoreCase(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() && equalIgnoreCase(text.substr(text.size() - suffix.size()), suffix);
}

} // namespace x3fl::system
