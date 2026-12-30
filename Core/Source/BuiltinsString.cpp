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

std::vector<int64_t> findAll(Text text, Text part, bool ignoreCase) {
    std::vector<int64_t> indices;
    if (part.empty()) return indices;
    Search search(text, part, ignoreCase);
    size_t previous = 0, index = 0;
    while (auto match = search.next()) {
        index += utf8::length(View(text).substr(previous, match.start - previous));
        indices.push_back(static_cast<int64_t>(index));
        previous = match.start;
    }
    return indices;
}

std::vector<std::string> splitLines(Text text) {
    std::vector<std::string> lines;
    size_t start = 0;
    for (size_t i = 0; i < text.size();) {
        const size_t pos = i;
        const auto cp = utf8::decode(text, i);
        if (cp != '\n' && cp != '\r' && cp != 0x85 && cp != 0x2028 && cp != 0x2029) continue;
        lines.emplace_back(text, start, pos - start);
        if (cp == '\r' && i < text.size() && text[i] == '\n') ++i;
        start = i;
    }
    lines.emplace_back(text, start);
    return lines;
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
    r.addFunction("String.Split", [](Text s, Text sep, bool ignoreCase) {
        std::vector<std::string> out;
        if (sep.empty()) { out.push_back(s); return out; }
        Search search(s, sep, ignoreCase);
        size_t p = 0;
        while (const auto match = search.next()) {
            out.emplace_back(s, p, match.start - p);
            p = match.end;
        }
        out.emplace_back(s, p);
        return out;
    }, {"String", "Separator", "Ignore Case"}).makePure();
    r.addFunction("String.Join", [](const std::vector<std::string>& v, const std::string& sep) {
        std::string out;
        for (size_t i = 0; i < v.size(); ++i) { if (i) out += sep; out += v[i]; }
        return out;
    }, {"Strings", "Separator"}).makePure();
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
    r.addFunction("String.Find", [](Text s, Text sub, int64_t start, bool ignoreCase) {
        if (start < 0) start = 0;
        // Start and the result are character positions; the search itself runs on the bytes (a UTF-8 match always starts a character)
        const size_t from = utf8::offset(s, static_cast<size_t>(start));
        if (from == s.size() && static_cast<size_t>(start) > utf8::length(s)) return int64_t(-1);
        if (ignoreCase) {
            const auto rest = View(s).substr(from);
            const auto m = Search(rest, sub, true).next();
            return m ? start + static_cast<int64_t>(utf8::index(rest, m.start)) : int64_t(-1);
        }
        const size_t p = s.find(sub, from);
        return p == std::string::npos ? int64_t(-1) : static_cast<int64_t>(static_cast<size_t>(start) + utf8::index(std::string_view(s).substr(from), p - from));
    }, {"String", "Substring", "Start", "Ignore Case"}).makePure().withKeywords("index of search position").withResultName("Index")
        .withDoc("Position (in characters) of the first Substring at or after character Start, -1 when there is none.");
    r.addFunction("String.Uppercase", [](Text text) { return unicode::convert(text, unicode::Case::Upper); }, {"String"})
        .makePure().withTitle("To Upper");
    r.addFunction("String.Lowercase", [](Text text) { return unicode::convert(text, unicode::Case::Lower); }, {"String"})
        .makePure().withTitle("To Lower");
    r.addFunction("String.Trim Whitespace", [](Text text) { return std::string(unicode::trim(text)); }, {"String"})
        .makePure().withTitle("Trim").withKeywords("strip whitespace");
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
    r.addFunction("String.Pad Left", [](Text s, int64_t width, Text fill) { return pad(s, width, fill, true); },
                  {"String", "Width", "Character"}).makePure().withDefault(2, " ");
    r.addFunction("String.Pad Right", [](Text s, int64_t width, Text fill) { return pad(s, width, fill, false); },
                  {"String", "Width", "Character"}).makePure().withDefault(2, " ");
    r.addFunction("String.Format Int", [](int64_t value, int64_t base) {
        if (base < 2 || base > 36) throw ScriptError("Base must be between 2 and 36.");
        char buffer[66];
        auto result = std::to_chars(buffer, buffer + sizeof buffer, value, static_cast<int>(base));
        return std::string(buffer, result.ptr);
    }, {"Value", "Base"}).makePure().withDefault(1, 10);
    r.addFunction("String.Format Float", [](double value, int64_t decimals) {
        if (!std::isfinite(value) || decimals < 0 || decimals > 1074)
            throw ScriptError("Expected a finite number and 0 to 1074 decimal places.");
        char buffer[1400]; // Largest finite double, sign, point and all significant fractional digits.
        auto result = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::fixed, static_cast<int>(decimals));
        return std::string(buffer, result.ptr);
    }, {"Value", "Decimals"}).makePure().withDefault(1, 2);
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
    r.addFunction("String.Find All", &findAll, {"String", "Substring", "Ignore Case"}).makePure().withResultName("Indices");
    r.addFunction("String.Count Occurrences", [](Text s, Text sub, bool ignoreCase) {
        if (sub.empty()) return int64_t(0);
        Search search(s, sub, ignoreCase);
        int64_t count = 0;
        while (search.next()) ++count;
        return count;
    }, {"String", "Substring", "Ignore Case"}).makePure().withResultName("Count");
    r.addFunction("String.Remove Prefix", [](Text s, Text prefix, bool ignoreCase) {
        const auto m = Search(s, prefix, ignoreCase).next();
        return m.start == 0 ? s.substr(m.end) : s;
    }, {"String", "Prefix", "Ignore Case"}).makePure();
    r.addFunction("String.Remove Suffix", [](Text s, Text suffix, bool ignoreCase) {
        const auto m = Search(s, suffix, ignoreCase).last();
        return m.end == s.size() ? s.substr(0, m.start) : s;
    }, {"String", "Suffix", "Ignore Case"}).makePure();
    r.addFunction("String.Split Lines", &splitLines, {"String"}).makePure().withResultName("Lines");
    {
        auto d = pureNode("string.splitonce", "Split Once", "String");
        d.pins = {dataIn("String", "string"), dataIn("Separator", "string", Value("=")), dataIn("Ignore Case", "bool", Value(false)),
                  dataOut("Before", "string"), dataOut("After", "string"), dataOut("Found", "bool")};
        d.run = [](NodeCtx& c) {
            const auto text = c.inString(0), sep = c.inString(1);
            const auto m = Search(text, sep, c.inBool(2)).next();
            const bool found = !sep.empty() && bool(m);
            c.out(0, found ? text.substr(0, m.start) : text);
            c.out(1, found ? text.substr(m.end) : std::string{});
            c.out(2, found);
        };
        r.addNode(std::move(d));
    }
    r.addFunction("String.Is Empty", [](const std::string& s) { return s.empty(); }, {"String"}).makePure();
    {
        NodeDef d = flowNode("string.foreachchar", "For Each Character", "String");
        d.keywords = "loop characters letters chars iterate text";
        d.doc = "Runs the loop body for every character of the string, from the first to the last; Index is its position (from 0). The "
                "string is read when the loop starts. Goes through the text once: faster than Character At in a loop.";
        d.breakPin = 0;                                    // Break continues with "Completed"
        d.pins = {execIn(), dataIn("String", "string", Value("")), execOut("Completed"), execOut("Loop Body"),
                  dataOut("Character", "string"), dataOut("Index", "int")};
        // native(): the string and where the loop is in it (a byte offset, so each step costs one character, not a count from the start)
        struct Walk {
            Value text;
            size_t offset = 0;
            int64_t index = 0;
        };
        d.run = [](NodeCtx& c) {
            std::shared_ptr<Walk> w;
            if (c.resumed()) w = std::static_pointer_cast<Walk>(c.native());
            else {
                w = std::make_shared<Walk>();
                w->text = c.in(0).isString() ? c.in(0) : Value(c.inString(0));
            }
            const std::string& s = w->text.str();
            if (w->offset >= s.size()) { c.next(0); return; }
            const size_t end = utf8::next(s, w->offset);
            c.out(0, Value(s.substr(w->offset, end - w->offset)));
            c.out(1, Value(w->index));
            w->offset = end;
            ++w->index;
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
