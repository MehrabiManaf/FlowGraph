// SPDX-License-Identifier: MIT
#include "Unicode.hpp"
#include "Utf8.hpp"
#include <algorithm>
#include <span>

namespace fg::unicode {
namespace {
struct Range { uint32_t first, last; };
struct Mapping { uint32_t first, last; int32_t delta; uint32_t step; };
struct Expansion { uint32_t first, a, b, c; };
#include "UnicodeData.inc"

bool contains(std::span<const Range> ranges, uint32_t cp) {
    auto it = std::ranges::lower_bound(ranges, cp, {}, &Range::last);
    return it != ranges.end() && it->first <= cp;
}

// Return true for expansions even if the UTF-8 byte length stayed the same.
bool appendCase(std::string& out, uint32_t cp, Case mode) {
    if (cp < 128) {
        if (mode == Case::Upper && cp >= 'a' && cp <= 'z') cp -= 32;
        if (mode != Case::Upper && cp >= 'A' && cp <= 'Z') cp += 32;
        out.push_back(static_cast<char>(cp));
        return false;
    }
    std::span<const Mapping> map = upper;
    std::span<const Expansion> extra = upperExtra;
    if (mode == Case::Lower) { map = lower; extra = lowerExtra; }
    if (mode == Case::Fold) { map = fold; extra = foldExtra; }
    auto it = std::ranges::lower_bound(map, cp, {}, &Mapping::last);
    if (it != map.end() && it->first <= cp && (cp - it->first) % it->step == 0) {
        utf8::append(out, static_cast<uint32_t>(static_cast<int32_t>(cp) + it->delta));
        return false;
    }
    auto exp = std::ranges::lower_bound(extra, cp, {}, &Expansion::first);
    if (exp == extra.end() || exp->first != cp) {
        utf8::append(out, cp);
        return false;
    }
    utf8::append(out, exp->a);
    utf8::append(out, exp->b);
    if (exp->c) utf8::append(out, exp->c);
    return true;
}

bool adjacentCased(std::string_view text, size_t pos, bool backwards) {
    while (backwards ? pos != 0 : pos < text.size()) {
        if (backwards) {
            --pos;
            while (pos && utf8::isContinuation(text[pos])) --pos;
        }
        auto next = pos;
        const auto cp = utf8::decode(text, next);
        if (!contains(caseIgnorable, cp)) return contains(beforeFinalSigma, cp);
        if (!backwards) pos = next;
    }
    return false;
}

template<class OnChange>
void transform(std::string_view text, Case mode, std::string& out, OnChange changed) {
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        const size_t start = i, before = out.size();
        const auto cp = utf8::decode(text, i);
        if (cp == utf8::invalid) out.append(text.substr(start, i - start));
        else if (cp == 0x03a3 && mode == Case::Lower && adjacentCased(text, start, true) &&
                 !adjacentCased(text, i, false)) utf8::append(out, 0x03c2);
        else if (appendCase(out, cp, mode) || out.size() - before != i - start)
            changed(before, out.size(), i);
    }
}
} // namespace

bool letter(uint32_t cp) { return contains(letters, cp); }
int decimalDigit(uint32_t cp) {
    auto it = std::ranges::lower_bound(digits, cp, {}, &Range::last);
    // Decimal digits are encoded in contiguous blocks of ten starting at zero.
    if (it == std::end(digits) || cp < it->first) return -1;
    return static_cast<int>((cp - it->first) % 10);
}
bool space(uint32_t cp) { return contains(spaces, cp); }

std::string_view trim(std::string_view text, bool left, bool right) {
    while (left && !text.empty()) {
        size_t i = 0;
        if (!space(utf8::decode(text, i))) break;
        text.remove_prefix(i);
    }
    while (right && !text.empty()) {
        size_t start = text.size() - 1;
        while (start && utf8::isContinuation(text[start])) --start;
        auto i = start;
        if (!space(utf8::decode(text, i)) || i != text.size()) break;
        text = text.substr(0, start);
    }
    return text;
}

std::string convert(std::string_view text, Case mode) {
    std::string result;
    transform(text, mode, result, [](size_t, size_t, size_t) {});
    return result;
}

Search::Search(std::string_view text, std::string_view needle, bool ignoreCase)
    : text_(text), needle_(needle) {
    if (!ignoreCase) return;
    transform(text, Case::Fold, folded_, [this](size_t start, size_t end, size_t source) {
        changes_.push_back({start, end, source});
    });
    pattern_ = convert(needle, Case::Fold);
    text_ = folded_;
    needle_ = pattern_;
}

size_t Search::original(size_t offset) const {
    auto it = std::ranges::lower_bound(changes_, offset, {}, &Change::end);
    if (it != changes_.end() && offset > it->begin) {
        // Never return half of a character such as one of the two s in folded ß.
        return offset == it->end ? it->originalEnd : std::string_view::npos;
    }
    if (it == changes_.begin()) return offset;
    --it;
    return it->originalEnd + (offset - it->end);
}

Search::Match Search::find(bool reverse, size_t& start) const {
    for (;;) {
        const auto p = reverse ? text_.rfind(needle_, start) : text_.find(needle_, start);
        if (p == std::string_view::npos) break;
        Match result{original(p), original(p + needle_.size())};
        if (result && result.end != std::string_view::npos) {
            start = needle_.empty() ? std::string_view::npos : p + needle_.size();
            return result;
        }
        if (reverse && p == 0) break;
        start = reverse ? p - 1 : p + 1;
    }
    return {std::string_view::npos, std::string_view::npos};
}

Search::Match Search::next(bool overlap) {
    const auto result = find(false, cursor_);
    if (overlap && result && !needle_.empty())
        cursor_ = utf8::next(text_, cursor_ - needle_.size());
    return result;
}

Search::Match Search::last() const {
    size_t start = std::string_view::npos;
    return find(true, start);
}
} // namespace fg::unicode
