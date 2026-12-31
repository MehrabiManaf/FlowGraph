// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <FlowGraph/Vm.hpp>
#include "BuiltinNodes.hpp"
#include "Utf8.hpp"
#include "Unicode.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace fg {
namespace {
using builtins::flowNode;
using builtins::pureNode;

using Text = const std::string&;
using View = std::string_view;
using unicode::Search;

uint32_t scalar(View text) {
    if (text.empty()) return utf8::invalid;
    size_t i = 0;
    const auto cp = utf8::decode(text, i);
    return i == text.size() ? cp : utf8::invalid;
}

std::string repeat(View text, int64_t count) {
    std::string out;
    if (count <= 0 || text.empty()) return out;
    if (static_cast<uint64_t>(count) >= out.max_size() / text.size()) throw ScriptError("String is too long.");
    const auto length = static_cast<size_t>(count) * text.size();
    if (text.size() == 1) return std::string(length, text.front());
    out.reserve(length);
    for (int64_t i = 0; i < count; ++i) out += text;
    return out;
}

std::string pad(Text text, int64_t width, Text fill, bool left) {
    if (width <= 0) return text;
    const auto count = width - static_cast<int64_t>(utf8::length(text));
    if (count <= 0) return text;
    if (scalar(fill) == utf8::invalid) throw ScriptError("Padding requires one character.");
    auto padding = repeat(fill, count);
    if (left) { padding += text; return padding; }
    return text + padding;
}

std::string replace(Text text, Text from, Text to, bool ignoreCase, int64_t limit) {
    if (from.empty() || !limit) return text;
    Search search(text, from, ignoreCase);
    std::string out;
    size_t pos = 0;
    while (limit != 0) {
        auto match = search.next();
        if (!match) break;
        out.append(text, pos, match.start - pos);
        out += to;
        pos = match.end;
        if (limit > 0) --limit;
    }
    out.append(text, pos);
    return out;
}

std::vector<int64_t> findAll(Text text, Text part, bool ignoreCase, int64_t start, int64_t limit, bool overlap) {
    std::vector<int64_t> indices;
    if (part.empty() || limit == 0) return indices;
    start = std::max<int64_t>(0, start);
    const auto rest = View(text).substr(utf8::offset(text, static_cast<size_t>(start)));
    Search search(rest, part, ignoreCase);
    size_t previous = 0, index = static_cast<size_t>(start);
    while (auto match = search.next(overlap)) {
        index += utf8::length(rest.substr(previous, match.start - previous));
        indices.push_back(static_cast<int64_t>(index));
        previous = match.start;
        if (limit > 0 && --limit == 0) break;
    }
    return indices;
}

void appendPart(std::vector<std::string>& out, View part, bool trim, bool removeEmpty) {
    if (trim) part = unicode::trim(part);
    if (!removeEmpty || !part.empty()) out.emplace_back(part);
}

std::vector<std::string> splitLines(Text text, bool trim, bool removeEmpty) {
    std::vector<std::string> lines;
    size_t start = 0;
    for (size_t i = 0; i < text.size();) {
        const size_t pos = i;
        const auto cp = utf8::decode(text, i);
        if (cp != '\n' && cp != '\r' && cp != 0x85 && cp != 0x2028 && cp != 0x2029) continue;
        appendPart(lines, View(text).substr(start, pos - start), trim, removeEmpty);
        if (cp == '\r' && i < text.size() && text[i] == '\n') ++i;
        start = i;
    }
    appendPart(lines, View(text).substr(start), trim, removeEmpty);
    return lines;
}

using Lines = std::vector<std::string>;
using Match = std::pair<size_t, size_t>;

// Myers' shortest edit path. At distance d, slot j represents diagonal
// 2*j-d. Store only the furthest x per diagonal for backtracking.
std::vector<Match> matchingLines(const auto& a, const auto& b, size_t maxDistance = 2048) {
    size_t first = 0, endA = a.size(), endB = b.size();
    std::vector<Match> matches;
    while (first < endA && first < endB && a[first] == b[first]) {
        matches.emplace_back(first, first);
        ++first;
    }
    while (first < endA && first < endB && a[endA-1] == b[endB-1]) { --endA; --endB; }
    const auto n = static_cast<int64_t>(endA - first), m = static_cast<int64_t>(endB - first);
    // Limit the trace to about 16 MiB even for unrelated documents.
    std::vector<std::vector<int64_t>> trace;
    auto insertion = [&](size_t d, size_t j) {
        return j == 0 || (j < d && trace[d-1][j-1] < trace[d-1][j]);
    };
    bool done = !n || !m;
    if (std::abs(n - m) <= static_cast<int64_t>(maxDistance)) {
        for (size_t d = 0; !done && d <= maxDistance; ++d) {
            auto& row = trace.emplace_back(d + 1);
            for (size_t j = 0; j <= d; ++j) {
                int64_t x = !d ? 0 : insertion(d, j) ? trace[d-1][j] : trace[d-1][j-1] + 1;
                int64_t y = x - static_cast<int64_t>(2*j) + static_cast<int64_t>(d);
                while (x < n && y < m && a[first + static_cast<size_t>(x)] == b[first + static_cast<size_t>(y)]) {
                    ++x;
                    ++y;
                }
                row[j] = x;
                if (x != n || y != m) continue;
                for (size_t step = d; step; --step) {
                    const bool insert = insertion(step, j);
                    if (!insert) --j;
                    const auto start = trace[step-1][j] + (insert ? 0 : 1);
                    while (x > start) {
                        --x;
                        --y;
                        matches.emplace_back(first + static_cast<size_t>(x), first + static_cast<size_t>(y));
                    }
                    if (insert) --y;
                    else --x;
                }
                std::reverse(matches.begin() + static_cast<std::ptrdiff_t>(first), matches.end());
                done = true;
                break;
            }
        }
    }
    if (!done) {
        // A wide edit can still have a long common subsequence. Find the
        // longest increasing chain of matching positions (Hunt-Szymanski).
        // For dense repetitions bound the candidate list by pairing the
        // k-th occurrence on one side with the k-th on the other.
        struct Positions {
            std::vector<size_t> offsets;
            size_t seen = 0;
        };
        std::unordered_map<View, Positions> positions;
        for (size_t j = first; j < endB; ++j) positions[b[j]].offsets.push_back(j);
        struct Link { Match pair; size_t previous; };
        std::vector<Link> links;
        std::vector<size_t> tails;
        const size_t perLine = std::max<size_t>(1, 1000000 / (endA - first));
        for (size_t i = first; i < endA; ++i) {
            auto it = positions.find(a[i]);
            if (it == positions.end()) continue;
            auto& [offsets, seen] = it->second;
            auto candidate = [&](size_t j) {
                auto where = std::lower_bound(tails.begin(), tails.end(), j,
                    [&](size_t index, size_t value) { return links[index].pair.second < value; });
                if (where != tails.end() && links[*where].pair.second == j) return;
                links.push_back({{i, j}, where == tails.begin() ? View::npos : *(where - 1)});
                if (where == tails.end()) tails.push_back(links.size() - 1);
                else *where = links.size() - 1;
            };
            if (offsets.size() <= perLine) {
                for (auto k = offsets.rbegin(); k != offsets.rend(); ++k) candidate(*k);
            } else if (seen < offsets.size()) candidate(offsets[seen++]);
        }
        if (!tails.empty()) {
            for (auto k = tails.back(); k != View::npos; k = links[k].previous)
                matches.push_back(links[k].pair);
            std::reverse(matches.begin() + static_cast<std::ptrdiff_t>(first), matches.end());
        }
    }
    while (endA < a.size()) matches.emplace_back(endA++, endB++);
    return matches;
}

// Keep each array slot as one line, including empty strings. String values
// share immutable storage, so a loop body may safely modify the source arrays.
struct DiffInput {
    std::vector<Value> lines;
    Lines folded;
    std::vector<View> keys;
    DiffInput(const Value& input, bool fold, bool trim) {
        if (const auto* array = input.arrayPtr()) lines = array->items;
        if (fold) folded.reserve(lines.size());
        keys.reserve(lines.size());
        for (const auto& line : lines) {
            if (!line.isString()) throw ScriptError("Diff Lines requires arrays of strings.");
            View key = line.str();
            if (trim) key = unicode::trim(key);
            if (fold) key = folded.emplace_back(unicode::convert(key, unicode::Case::Fold));
            keys.push_back(key);
        }
    }
};

// Exact matches anchor each replacement hunk. When the two sides have
// different lengths, choose gaps by similarity instead of padding at the end.
constexpr size_t gap = View::npos;
using Rows = std::vector<Match>;

double similarity(View a, View b) {
    // Compare complete UTF-8 prefixes and suffixes, even on very long lines.
    size_t start = 0, end = 0;
    const auto limit = std::min(a.size(), b.size());
    while (start < limit && start < 256 && a[start] == b[start]) ++start;
    while (start && start < a.size() && !utf8::starts(a, start)) --start;
    while (end < limit - start && end < 256 && a[a.size()-end-1] == b[b.size()-end-1]) ++end;
    while (end && !utf8::starts(a, a.size()-end)) --end;
    return static_cast<double>(start + end) / static_cast<double>(std::clamp<size_t>(std::max(a.size(), b.size()), 1, 512));
}

void alignChanges(Rows& rows, const std::vector<View>& a, const std::vector<View>& b,
                  size_t i, size_t j, size_t x, size_t y) {
    const auto n = x-i, m = y-j;
    // Bound the local scoring matrix independently of the size of the file.
    if (!n || !m || n == m || n > 65536 / m) {
        while (i < x || j < y) rows.emplace_back(i < x ? i++ : gap, j < y ? j++ : gap);
        return;
    }
    const size_t width = m + 1;
    std::vector<double> best((n + 1) * width);
    auto score = [&](size_t u, size_t v) -> double& { return best[u * width + v]; };
    for (size_t u = n; u-- > 0;) {
        for (size_t v = m; v-- > 0;) {
            const double pair = score(u+1, v+1) + 1.0 + similarity(a[i+u], b[j+v]);
            score(u,v) = std::max({pair, score(u+1,v), score(u,v+1)});
        }
    }
    size_t u = 0, v = 0;
    while (u < n || v < m) {
        if (u < n && v < m && score(u,v) == score(u+1,v+1) + 1.0 + similarity(a[i+u], b[j+v]))
            rows.emplace_back(i + u++, j + v++);
        else if (u == n || (v < m && score(u,v) == score(u,v+1))) rows.emplace_back(gap, j + v++);
        else rows.emplace_back(i + u++, gap);
    }
}

struct DiffBlock {
    View left, right;
    bool changed;
};

// Compare words, numbers and punctuation separately. Keep offsets into the
// original UTF-8 text even when case folding changes the length of a token.
struct Tokens {
    Lines keys;
    std::vector<size_t> offsets;
    Tokens(View text, bool fold) {
        int previous = -1;
        for (size_t i = 0; i < text.size();) {
            const auto start = i;
            const auto cp = utf8::decode(text, i);
            const int kind = unicode::space(cp) ? 0 : unicode::decimalDigit(cp) >= 0 ? 1 : unicode::letter(cp) ? 2 : 3;
            if (kind != previous || kind == 3) offsets.push_back(start);
            previous = kind;
        }
        offsets.push_back(text.size());
        for (size_t i = 1; i < offsets.size(); ++i) {
            auto token = text.substr(offsets[i-1], offsets[i] - offsets[i-1]);
            keys.push_back(fold ? unicode::convert(token, unicode::Case::Fold) : std::string(token));
        }
    }
};

void inlineDiff(View a, View b, bool fold, bool trim, std::vector<DiffBlock>& blocks) {
    const Tokens left(a, fold), right(b, fold);
    auto matches = matchingLines(left.keys, right.keys, 128);
    matches.emplace_back(left.keys.size(), right.keys.size());
    size_t i = 0, j = 0;
    auto add = [&](size_t x, size_t y, bool changed) {
        if (x == i && y == j) return;
        if (trim && changed && ((!i && !j) || (x == a.size() && y == b.size())))
            changed = !unicode::trim(a.substr(i, x-i)).empty() || !unicode::trim(b.substr(j, y-j)).empty();
        if (!blocks.empty() && blocks.back().changed == changed) {
            i -= blocks.back().left.size();
            j -= blocks.back().right.size();
            blocks.pop_back();
        }
        blocks.push_back({a.substr(i, x-i), b.substr(j, y-j), changed});
        i = x;
        j = y;
    };
    for (const auto& [x, y] : matches) {
        add(left.offsets[x], right.offsets[y], true);
        if (x != left.keys.size()) add(left.offsets[x+1], right.offsets[y+1], false);
    }
}

struct LineDiff {
    DiffInput left, right;
    Rows rows;
    std::vector<DiffBlock> blocks;
    size_t block = 0, row = 0;
    int64_t changes = 0;
    bool fold, trim, detail, changed = false;

    explicit LineDiff(NodeCtx& c)
        : left(c.in(0), c.inBool(2), c.inBool(3)), right(c.in(1), c.inBool(2), c.inBool(3)),
          fold(c.inBool(2)), trim(c.inBool(3)), detail(c.inBool(4)) {
        const auto& a = left.keys;
        const auto& b = right.keys;
        rows.reserve(std::max(a.size(), b.size()));
        size_t i = 0, j = 0;
        for (const auto& [x, y] : matchingLines(a, b)) {
            alignChanges(rows, a, b, i, j, x, y);
            rows.emplace_back(x, y);
            i = x+1;
            j = y+1;
        }
        alignChanges(rows, a, b, i, j, a.size(), b.size());
    }
    bool nextRow() {
        if (row == rows.size()) return false;
        const auto [li, ri] = rows[row++];
        changed = li == gap || ri == gap || left.keys[li] != right.keys[ri];
        if (changed) ++changes;
        const View a = li == gap ? View{} : View(left.lines[li].str());
        const View b = ri == gap ? View{} : View(right.lines[ri].str());
        blocks.clear();
        block = 0;
        if (detail && changed && !a.empty() && !b.empty()) inlineDiff(a, b, fold, trim, blocks);
        else blocks.push_back({a, b, changed});
        return true;
    }
};

void diffLines(NodeCtx& c) {
    if (!c.resumed()) c.native() = std::make_shared<LineDiff>(c);
    auto& d = *static_cast<LineDiff*>(c.native().get());
    if (d.block == d.blocks.size() && !d.nextRow()) {
        c.out(3, d.changes);
        c.next(0);
        return;
    }
    const auto& part = d.blocks[d.block];
    c.out(0, std::string(part.left));
    c.out(1, std::string(part.right));
    c.out(2, part.changed);
    c.out(3, d.changes);
    const auto [li, ri] = d.rows[d.row-1];
    c.out(4, li == gap ? -1 : static_cast<int64_t>(li));
    c.out(5, ri == gap ? -1 : static_cast<int64_t>(ri));
    c.out(6, static_cast<int64_t>(d.row-1));
    c.out(7, d.block == 0);
    c.out(8, d.changed);
    ++d.block;
    c.call(1);
}

template<class T>
bool parseNumber(View text, T& value) {
    if (text.empty()) return false;
    std::string normalized;
    if (std::any_of(text.begin(), text.end(), [](unsigned char c) { return c >= 128; })) {
        normalized.reserve(text.size());
        for (size_t i = 0; i < text.size();) {
            const auto cp = utf8::decode(text, i);
            if (cp < 128) normalized += static_cast<char>(cp);
            else if (cp == 0x066b) normalized += '.';
            else {
                const int digit = unicode::decimalDigit(cp);
                if (digit < 0) return false;
                normalized += static_cast<char>('0' + digit);
            }
        }
        text = normalized;
    }
    if (text.front() == '+') {
        text.remove_prefix(1);
        if (text.empty() || text.front() == '-') return false;
    }
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc() || result.ptr != end) return false;
    if constexpr (std::is_floating_point_v<T>) return std::isfinite(value);
    return true;
}

bool parseBool(View text, bool& value) {
    if (text == "1" || text == "0") { value = text == "1"; return true; }
    if (text.size() != 4 && text.size() != 5) return false;
    const auto word = unicode::convert(text, unicode::Case::Fold);
    value = word == "true";
    return value || word == "false";
}

template<class T>
void parser(Registry& r, const char* id, const char* title, const char* type, bool (*parse)(View, T&)) {
    auto node = pureNode(id, title, "String");
    node.pins = {dataIn("String", "string", Value("")), dataOut("Value", type), dataOut("Success", "bool")};
    node.run = [parse](NodeCtx& c) {
        T value{};
        const auto input = c.inString(0);
        const bool success = parse(unicode::trim(input), value);
        c.out(0, Value(success ? value : T{}));
        c.out(1, Value(success));
    };
    r.addNode(std::move(node));
}


} // namespace

// ------------------------------------------------------------------ strings
void registerStrings(Registry& r) {
    enum class TrimSide { Both, Start, End };
    enum class PadSide { Left, Right };
    enum class Direction { Forward, Backward };
    r.registerEnum<TrimSide>("TrimSide").value("Both", TrimSide::Both).value("Start", TrimSide::Start).value("End", TrimSide::End);
    r.registerEnum<PadSide>("PadSide").value("Left", PadSide::Left).value("Right", PadSide::Right);
    r.registerEnum<Direction>("SearchDirection").value("Forward", Direction::Forward).value("Backward", Direction::Backward);
    r.addFunction("String.Concat", [](const std::string& a, const std::string& b) { return a + b; }, {"A", "B"}).makePure().withKeywords("append join +");
    // Positions and lengths count characters (Unicode code points), not bytes: a character is a string of length 1 in every language.
    r.addFunction("String.Length", [](const std::string& s) { return static_cast<int64_t>(utf8::length(s)); }, {"String"}).makePure()
        .withKeywords("size count characters").withDoc("The number of characters (\"سلام\" has 4). Byte Length gives the size in bytes.");
    r.addFunction("String.Byte Length", [](const std::string& s) { return static_cast<int64_t>(s.size()); }, {"String"}).makePure()
        .withKeywords("size bytes utf-8 encoding").withDoc("The size of the text in bytes, encoded as UTF-8 (\"سلام\" takes 8).");
    r.addFunction("String.Character At", [](const std::string& s, int64_t index) {
        if (index < 0) return std::string();
        const size_t from = utf8::offset(s, static_cast<size_t>(index));
        return from < s.size() ? s.substr(from, utf8::next(s, from) - from) : std::string();
    }, {"String", "Index"}).makePure().withResultName("Character").withKeywords("char letter index get")
        .withDoc("The character at Index (from 0), as a string of length 1; empty when there is none. To go through every character, "
                 "For Each Character or To Characters is faster than Character At in a loop (each call counts from the start).");
    r.addFunction("String.To Characters", [](const std::string& s) {
        std::vector<std::string> out;
        for (size_t i = 0; i < s.size();) {
            const size_t end = utf8::next(s, i);
            out.push_back(s.substr(i, end - i));
            i = end;
        }
        return out;
    }, {"String"}).makePure().withResultName("Characters").withKeywords("chars letters split explode array")
        .withDoc("The characters of the string, each one a string of length 1.");
    r.addFunction("String.To Upper", [](std::string s) { for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c))); return s; }, {"String"}).makePure().deprecation = {"0.9.0", "Use the Unicode-aware To Upper node with the same pins."};
    r.addFunction("String.To Lower", [](std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }, {"String"}).makePure().deprecation = {"0.9.0", "Use the Unicode-aware To Lower node with the same pins."};
    r.addFunction("String.Contains", [](Text s, Text sub, bool ignoreCase) {
        return ignoreCase ? bool(Search(s, sub, true).next()) : s.find(sub) != View::npos;
    }, {"String", "Substring", "Ignore Case"}).makePure();
    r.addFunction("String.Substring", [](const std::string& s, int64_t start, int64_t len) {
        if (start < 0) start = 0;
        const size_t from = utf8::offset(s, static_cast<size_t>(start));
        if (from >= s.size()) return std::string();
        if (len < 0) return s.substr(from);
        const size_t to = from + utf8::offset(std::string_view(s).substr(from), static_cast<size_t>(len));
        return s.substr(from, to - from);
    }, {"String", "Start", "Length"}).makePure().withDefault(2, Value(-1))
        .withDoc("Length characters from character Start (from 0); Length -1: to the end.");
    r.addFunction("String.Replace", &replace, {"String", "From", "To", "Ignore Case", "Limit"})
        .makePure().withDefault(4, -1);
    r.addFunction("String.Split", [](Text s, Text sep, bool ignoreCase, bool trim, bool removeEmpty, int64_t limit) {
        std::vector<std::string> out;
        size_t p = 0;
        if (!sep.empty() && limit != 0) {
            Search search(s, sep, ignoreCase);
            while (const auto match = search.next()) {
                appendPart(out, View(s).substr(p, match.start - p), trim, removeEmpty);
                p = match.end;
                if (limit > 0 && --limit == 0) break;
            }
        }
        appendPart(out, View(s).substr(p), trim, removeEmpty);
        return out;
    }, {"String", "Separator", "Ignore Case", "Trim Items", "Remove Empty", "Max Splits"}).makePure().withDefault(5, -1);
    r.addFunction("String.Join", [](const std::vector<std::string>& v, Text sep, bool skip, Text prefix, Text suffix) {
        std::string out = prefix;
        bool first = true;
        for (const auto& part : v) {
            if (skip && part.empty()) continue;
            if (!first) out += sep;
            out += part;
            first = false;
        }
        out += suffix;
        return out;
    }, {"Strings", "Separator", "Skip Empty", "Prefix", "Suffix"}).makePure();
    r.addFunction("String.To String", [](const Value& v) { return v.toString(); }, {"Value"}).makePure().withKeywords("convert format");
    r.addFunction("String.Parse Int", [](const std::string& s) { try { return static_cast<int64_t>(std::stoll(s)); } catch (...) { return int64_t(0); } }, {"String"}).makePure();
    r.addFunction("String.Parse Float", [](const std::string& s) { try { return std::stod(s); } catch (...) { return 0.0; } }, {"String"}).makePure();
    r.addFunction("String.Trim", [](const std::string& s) {
        auto space = [](char ch) { return std::isspace(static_cast<unsigned char>(ch)) != 0; };
        size_t b = 0, e = s.size();
        while (b < e && space(s[b])) ++b;
        while (e > b && space(s[e - 1])) --e;
        return s.substr(b, e - b);
    }, {"String"}).makePure().withKeywords("strip whitespace").deprecation = {"0.9.0", "Use the Unicode-aware Trim node with the same pins."};
    r.addFunction("String.Starts With", [](Text s, Text prefix, bool ignoreCase) {
        return ignoreCase ? Search(s, prefix, true).next().start == 0 : s.starts_with(prefix);
    }, {"String", "Prefix", "Ignore Case"}).makePure().withKeywords("begins prefix");
    r.addFunction("String.Ends With", [](Text s, Text suffix, bool ignoreCase) {
        return ignoreCase ? Search(s, suffix, true).last().end == s.size() : s.ends_with(suffix);
    }, {"String", "Suffix", "Ignore Case"}).makePure().withKeywords("suffix");
    r.addFunction("String.Find", [](Text s, Text sub, int64_t start, bool ignoreCase, Direction direction) {
        if (start < 0) start = 0;
        // Start and the result are character positions; the search itself runs on the bytes (a UTF-8 match always starts a character)
        const size_t from = utf8::offset(s, static_cast<size_t>(start));
        if (from == s.size() && static_cast<size_t>(start) > utf8::length(s)) return int64_t(-1);
        if (ignoreCase || direction == Direction::Backward) {
            const auto rest = View(s).substr(from);
            Search search(rest, sub, ignoreCase);
            const auto m = direction == Direction::Backward ? search.last() : search.next();
            return m ? start + static_cast<int64_t>(utf8::index(rest, m.start)) : int64_t(-1);
        }
        const size_t p = s.find(sub, from);
        return p == std::string::npos ? int64_t(-1) : static_cast<int64_t>(static_cast<size_t>(start) + utf8::index(std::string_view(s).substr(from), p - from));
    }, {"String", "Substring", "Start", "Ignore Case", "Direction"}).makePure().withKeywords("index of search position find last rfind").withResultName("Index")
        .withDoc("First or last match at or after Start, in characters. Returns -1 if absent.");
    r.addFunction("String.Uppercase", [](Text text) { return unicode::convert(text, unicode::Case::Upper); }, {"String"})
        .makePure().withTitle("To Upper");
    r.addFunction("String.Lowercase", [](Text text) { return unicode::convert(text, unicode::Case::Lower); }, {"String"})
        .makePure().withTitle("To Lower");
    r.addFunction("String.Trim Whitespace", [](Text text, TrimSide side) {
        return std::string(unicode::trim(text, side != TrimSide::End, side != TrimSide::Start));
    }, {"String", "Side"}).makePure().withTitle("Trim").withKeywords("strip whitespace trim start end");
    r.addFunction("String.Trim Start", [](Text text) { return std::string(unicode::trim(text, true, false)); }, {"String"}).makePure();
    r.addFunction("String.Trim End", [](Text text) { return std::string(unicode::trim(text, false, true)); }, {"String"}).makePure();
    r.addFunction("String.Is Blank", [](Text text) { return unicode::trim(text).empty(); }, {"String"}).makePure();
    r.addFunction("String.Is Letter", [](Text text) { return unicode::letter(scalar(text)); }, {"Character"}).makePure();
    r.addFunction("String.Is Digit", [](Text text) { return unicode::decimalDigit(scalar(text)) >= 0; }, {"Character"}).makePure();
    r.addFunction("String.Is Whitespace", [](Text text) { return unicode::space(scalar(text)); }, {"Character"}).makePure();
    r.addFunction("String.To Code Point", [](Text text) {
        const auto cp = scalar(text);
        return cp == utf8::invalid ? int64_t(-1) : int64_t(cp);
    }, {"Character"}).makePure().withResultName("Code Point");
    r.addFunction("String.From Code Point", [](int64_t cp) {
        std::string result;
        if (cp >= 0 && cp <= 0x10ffff && (cp < 0xd800 || cp > 0xdfff))
            utf8::append(result, static_cast<uint32_t>(cp));
        return result;
    }, {"Code Point"}).makePure().withResultName("Character");
    r.addFunction("String.Left", [](Text s, int64_t count) {
        return count <= 0 ? std::string{} : s.substr(0, utf8::offset(s, static_cast<size_t>(count)));
    }, {"String", "Count"}).makePure().withDefault(1, 1);
    r.addFunction("String.Right", [](Text s, int64_t count) {
        if (count <= 0) return std::string{};
        size_t start = s.size();
        while (start && count > 0) if (utf8::starts(s, --start)) --count;
        return s.substr(start);
    }, {"String", "Count"}).makePure().withDefault(1, 1);
    r.addFunction("String.Insert", [](std::string s, int64_t index, Text text) {
        s.insert(index <= 0 ? 0 : utf8::offset(s, static_cast<size_t>(index)), text);
        return s;
    }, {"String", "Index", "Text"}).makePure();
    r.addFunction("String.Remove", [](std::string s, int64_t start, int64_t length) {
        const auto pos = start <= 0 ? 0 : utf8::offset(s, static_cast<size_t>(start));
        s.erase(pos, length < 0 ? View::npos : utf8::offset(View(s).substr(pos), static_cast<size_t>(length)));
        return s;
    }, {"String", "Start", "Length"}).makePure().withDefault(2, 1);
    r.addFunction("String.Repeat", [](Text s, int64_t count) { return repeat(s, count); }, {"String", "Count"}).makePure().withDefault(1, 2);
    r.addFunction("String.Reverse", [](Text s) {
        std::string out(s.size(), '\0');
        for (size_t i = 0; i < s.size();) {
            const size_t end = utf8::next(s, i);
            s.copy(out.data() + s.size() - end, end - i, i);
            i = end;
        }
        return out;
    }, {"String"}).makePure();
    r.addFunction("String.Pad Left", [](Text s, int64_t width, Text fill, PadSide side) {
        return pad(s, width, fill, side == PadSide::Left);
    }, {"String", "Width", "Character", "Side"}).makePure().withTitle("Pad").withDefault(2, " ").withKeywords("pad left right");
    r.addFunction("String.Pad Right", [](Text s, int64_t width, Text fill) { return pad(s, width, fill, false); },
                  {"String", "Width", "Character"}).makePure().withDefault(2, " ");
    r.addFunction("String.Format Int", [](int64_t value, int64_t base, int64_t digits, bool upper) {
        if (base < 2 || base > 36) throw ScriptError("Base must be between 2 and 36.");
        if (digits < 0 || digits > 4096) throw ScriptError("Minimum Digits must be between 0 and 4096.");
        char buffer[66];
        auto result = std::to_chars(buffer, buffer + sizeof buffer, value, static_cast<int>(base));
        std::string text(buffer, result.ptr);
        if (upper) for (auto& ch : text) if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
        const size_t sign = value < 0 ? 1 : 0;
        if (static_cast<size_t>(digits) > text.size() - sign)
            text.insert(sign, static_cast<size_t>(digits) - (text.size() - sign), '0');
        return text;
    }, {"Value", "Base", "Minimum Digits", "Uppercase"}).makePure().withDefault(1, 10);
    r.addFunction("String.Format Float", [](double value, int64_t decimals, bool trim, bool scientific) {
        if (!std::isfinite(value) || decimals < 0 || decimals > 1074)
            throw ScriptError("Expected a finite number and 0 to 1074 decimal places.");
        char buffer[1400];
        const auto mode = scientific ? std::chars_format::scientific : std::chars_format::fixed;
        const auto result = std::to_chars(buffer, buffer + sizeof buffer, value, mode, static_cast<int>(decimals));
        std::string text(buffer, result.ptr);
        if (trim && decimals) {
            const auto end = scientific ? text.find('e') : text.size();
            auto pos = end;
            while (pos && text[pos - 1] == '0') --pos;
            if (pos && text[pos - 1] == '.') --pos;
            text.erase(pos, end - pos);
        }
        return text;
    }, {"Value", "Decimals", "Trim Trailing Zeros", "Scientific"}).makePure().withDefault(1, 2);
    parser<int64_t>(r, "string.tryparseint", "Try Parse Int", "int", parseNumber<int64_t>);
    parser<double>(r, "string.tryparsefloat", "Try Parse Float", "float", parseNumber<double>);
    parser<bool>(r, "string.tryparsebool", "Try Parse Bool", "bool", parseBool);
    r.addFunction("String.Compare", [](Text a, Text b, bool ignoreCase) {
        const auto cmp = ignoreCase ? unicode::convert(a, unicode::Case::Fold).compare(unicode::convert(b, unicode::Case::Fold))
                                    : a.compare(b);
        return (cmp > 0) - (cmp < 0);
    }, {"A", "B", "Ignore Case"}).makePure();
    r.addFunction("String.Find Last", [](Text s, Text sub, bool ignoreCase) {
        const auto match = Search(s, sub, ignoreCase).last();
        return match ? static_cast<int64_t>(utf8::index(s, match.start)) : int64_t(-1);
    }, {"String", "Substring", "Ignore Case"}).makePure().withResultName("Index").withKeywords("last index of rfind");
    r.addFunction("String.Find All", &findAll, {"String", "Substring", "Ignore Case", "Start", "Limit", "Allow Overlap"})
        .makePure().withDefault(4, -1).withResultName("Indices");
    r.addFunction("String.Count Occurrences", [](Text s, Text sub, bool ignoreCase, bool overlap) {
        if (sub.empty()) return int64_t(0);
        Search search(s, sub, ignoreCase);
        int64_t count = 0;
        while (search.next(overlap)) ++count;
        return count;
    }, {"String", "Substring", "Ignore Case", "Allow Overlap"}).makePure().withResultName("Count");
    r.addFunction("String.Remove Prefix", [](Text s, Text prefix, bool ignoreCase) {
        const auto m = Search(s, prefix, ignoreCase).next();
        return m.start == 0 ? s.substr(m.end) : s;
    }, {"String", "Prefix", "Ignore Case"}).makePure();
    r.addFunction("String.Remove Suffix", [](Text s, Text suffix, bool ignoreCase) {
        const auto m = Search(s, suffix, ignoreCase).last();
        return m.end == s.size() ? s.substr(0, m.start) : s;
    }, {"String", "Suffix", "Ignore Case"}).makePure();
    r.addFunction("String.Split Lines", &splitLines, {"String", "Trim Items", "Remove Empty"}).makePure().withResultName("Lines");
    {
        auto d = flowNode("string.diff", "Diff Lines", "String");
        d.keywords = "compare text changes insert delete alignment";
        d.doc = "Align two arrays of strings. Loop Body runs once per aligned row, or once per "
                "matching or changed text block with Inline enabled. Row and indices start at zero. Missing sides have "
                "index -1 and empty text. Changes counts changed rows. Large rewrites may use a non-minimal alignment.";
        d.breakPin = 0;
        d.pins = {execIn(), reads(dataIn("Left", "array<string>")), reads(dataIn("Right", "array<string>")),
                  dataIn("Ignore Case", "bool", false), dataIn("Trim Lines", "bool", false),
                  dataIn("Inline", "bool", false),
                  execOut("Completed"), execOut("Loop Body"),
                  dataOut("Left Text", "string"), dataOut("Right Text", "string"), dataOut("Changed", "bool"),
                  dataOut("Changes", "int"),
                  dataOut("Left Index", "int"), dataOut("Right Index", "int"), dataOut("Row", "int"),
                  dataOut("First Block", "bool"), dataOut("Row Changed", "bool")};
        d.run = diffLines;
        r.addNode(std::move(d));
    }
    {
        auto d = pureNode("string.splitonce", "Split Once", "String");
        d.pins = {dataIn("String", "string"), dataIn("Separator", "string", Value("=")), dataIn("Ignore Case", "bool", Value(false)),
                  dataIn("Direction", "SearchDirection", 0), dataOut("Before", "string"), dataOut("After", "string"), dataOut("Found", "bool")};
        d.run = [](NodeCtx& c) {
            const auto text = c.inString(0), sep = c.inString(1);
            Search search(text, sep, c.inBool(2));
            const auto m = c.inInt(3) ? search.last() : search.next();
            const bool found = !sep.empty() && bool(m);
            c.out(0, found ? text.substr(0, m.start) : text);
            c.out(1, found ? text.substr(m.end) : std::string{});
            c.out(2, found);
        };
        r.addNode(std::move(d));
    }
    for (const auto& [name, instruction] : {std::pair{"String.Trim Start", "Use Trim with Side set to Start."},
                                          {"String.Trim End", "Use Trim with Side set to End."},
                                          {"String.Find Last", "Use Find with Direction set to Backward."},
                                          {"String.Pad Right", "Use Pad with Side set to Right."}})
        r.mutableFunction(name)->deprecation = {"0.9.0", instruction};
    r.addFunction("String.Is Empty", [](const std::string& s) { return s.empty(); }, {"String"}).makePure();
    {
        NodeDef d = flowNode("string.foreachchar", "For Each Character", "String");
        d.keywords = "loop characters letters chars iterate text";
        d.doc = "Runs the loop body for every character of the string, from the first to the last; Index is its position (from 0). The "
                "string is read when the loop starts. Goes through the text once: faster than Character At in a loop.";
        d.breakPin = 0;                                    // Break continues with "Completed"
        d.pins = {execIn(), dataIn("String", "string", Value("")), dataIn("Descending", "bool", false),
                  dataIn("Start", "int", 0), dataIn("Count", "int", -1), execOut("Completed"), execOut("Loop Body"),
                  dataOut("Character", "string"), dataOut("Index", "int")};
        // native(): the string and where the loop is in it (a byte offset, so each step costs one character, not a count from the start)
        struct Walk {
            Value text;
            size_t offset = 0;
            int64_t index = 0, remaining = -1;
            bool reverse = false;
        };
        d.run = [](NodeCtx& c) {
            std::shared_ptr<Walk> w;
            if (c.resumed()) w = std::static_pointer_cast<Walk>(c.native());
            else {
                w = std::make_shared<Walk>();
                w->text = c.in(0).isString() ? c.in(0) : Value(c.inString(0));
                const auto& text = w->text.str();
                w->reverse = c.inBool(1);
                w->remaining = c.inInt(3);
                const auto skip = std::max<int64_t>(0, c.inInt(2));
                if (w->reverse) {
                    w->index = std::max<int64_t>(0, static_cast<int64_t>(utf8::length(text)) - skip);
                    w->offset = skip ? utf8::offset(text, static_cast<size_t>(w->index)) : text.size();
                } else {
                    w->index = skip;
                    w->offset = utf8::offset(text, static_cast<size_t>(skip));
                }
            }
            const auto& s = w->text.str();
            if (w->remaining == 0 || (w->reverse ? !w->offset : w->offset >= s.size())) { c.next(0); return; }
            if (w->remaining > 0) --w->remaining;
            const auto pos = w->offset;
            if (w->reverse) {
                do { --w->offset; } while (w->offset && utf8::isContinuation(s[w->offset]));
                c.out(0, Value(s.substr(w->offset, pos - w->offset)));
                c.out(1, Value(--w->index));
            } else {
                w->offset = utf8::next(s, pos);
                c.out(0, Value(s.substr(pos, w->offset - pos)));
                c.out(1, Value(w->index++));
            }
            c.native() = w;
            c.call(1);
        };
        r.addNode(std::move(d));
    }
    {
        // Format: "Hello {Name}, you are {Age}" - the user adds an input per placeholder (Details > Inputs); {{ and }} are literal braces.
        NodeDef d = pureNode("string.format", "Format", "String");
        d.keywords = "format template interpolate placeholder string";
        d.doc = "Replaces every {Name} of Format with the value of the input Name (add the inputs in Details). {{ and }} stand for { and }.";
        d.customInputs = true;
        d.pins = {dataIn("Format", "string", Value("Hello {Name}")), dataOut("Result", "string")};
        d.run = [](NodeCtx& c) {
            const CompiledNode& n = c.node();
            const std::string fmt = c.inString(0);
            std::string out;
            out.reserve(fmt.size());
            for (size_t i = 0; i < fmt.size(); ++i) {
                const char ch = fmt[i];
                if ((ch == '{' || ch == '}') && i + 1 < fmt.size() && fmt[i + 1] == ch) { out += ch; ++i; continue; }
                if (ch == '{') {
                    const size_t close = fmt.find('}', i + 1);
                    if (close != std::string::npos) {
                        const std::string name = fmt.substr(i + 1, close - i - 1);
                        bool found = false;
                        for (size_t k = 1; k < n.dataIn.size() && !found; ++k) {
                            const CompiledPin& p = n.pins[static_cast<size_t>(n.dataIn[k])];
                            if (p.name != name) continue;
                            out += c.registry().toString(c.in(k), p.type);
                            found = true;
                        }
                        if (found) { i = close; continue; }
                    }
                }
                out += ch;                  // unknown placeholders stay as they are
            }
            c.out(0, Value(std::move(out)));
        };
        r.addNode(std::move(d));
    }
}

} // namespace fg
