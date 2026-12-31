// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace fg::unicode {
bool letter(uint32_t cp);
int decimalDigit(uint32_t cp);
bool space(uint32_t cp);
std::string_view trim(std::string_view text, bool left = true, bool right = true);

enum class Case { Upper, Lower, Fold };
std::string convert(std::string_view text, Case mode);

// Search folded text, but report byte ranges in the original input. Only
// length-changing mappings and multi-character expansions need index entries.
class Search {
public:
    struct Match {
        size_t start, end;
        explicit operator bool() const { return start != std::string_view::npos; }
    };
    Search(std::string_view text, std::string_view needle, bool ignoreCase);
    Search(const Search&) = delete;
    Search& operator=(const Search&) = delete;
    Match next(bool overlap = false);
    Match last() const;
private:
    struct Change { size_t begin, end, originalEnd; };
    std::vector<Change> changes_;
    std::string folded_, pattern_;
    std::string_view text_, needle_;
    size_t cursor_ = 0;
    size_t original(size_t offset) const;
    Match find(bool reverse, size_t& start) const;
};
} // namespace fg::unicode
