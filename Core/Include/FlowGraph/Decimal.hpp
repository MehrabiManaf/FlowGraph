// SPDX-License-Identifier: MIT
#pragma once
#include <charconv>
#include <cmath>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>

namespace fg::detail {
// Some libc++ versions only implement the integral from_chars overloads.
template<class Number>
bool decimalNumber(std::string_view text, Number& value) {
    const auto first = text.data();
    if (text.empty()) return false;
    const auto last = first + text.size();
    if constexpr (requires { std::from_chars(first, last, value); }) {
        const auto result = std::from_chars(first, last, value);
        return result.ec == std::errc{} && result.ptr == last;
    } else {
        if (text.front() == '+' || text.find_first_not_of("0123456789+-.eE") != text.npos)
            return false;
        std::istringstream input{std::string(text)};
        input.imbue(std::locale::classic());
        Number parsed{};
        if (!(input >> parsed) || !input.eof() || !std::isfinite(parsed)) return false;
        // Streams may round a nonzero significand to zero on underflow.
        if (parsed == 0 && text.substr(0, text.find_first_of("eE")).find_first_of("123456789") != text.npos)
            return false;
        value = parsed;
        return true;
    }
}
} // namespace fg::detail
