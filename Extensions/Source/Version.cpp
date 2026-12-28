// SPDX-License-Identifier: MIT
#include <FlowGraphExtensions/Manifest.hpp>
#include <charconv>
#include <limits>
#include <stdexcept>

namespace fg::extensions {

Version Version::parse(std::string_view text) {
    const auto component = [](std::string_view part) {
        std::uint32_t value = 0;
        if (!part.empty() && (part.size() == 1 || part.front() != '0')) {
            const auto end = part.data() + part.size();
            const auto result = std::from_chars(part.data(), end, value);
            if (result.ec == std::errc{} && result.ptr == end) return value;
        }
        throw std::invalid_argument("expected a version such as 1.2.3");
    };
    const auto dot = text.find('.');
    const auto next = dot == text.npos ? text.npos : text.find('.', dot + 1);
    if (next == text.npos) throw std::invalid_argument("expected major.minor.patch");
    return {component(text.substr(0, dot)), component(text.substr(dot + 1, next - dot - 1)),
            component(text.substr(next + 1))};
}

std::string Version::str() const {
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
}

VersionRange VersionRange::parse(std::string_view text) {
    if (text.starts_with('^')) {
        const Version minimum = Version::parse(text.substr(1));
        const auto next = [](std::uint32_t value) {
            if (value == std::numeric_limits<std::uint32_t>::max()) throw std::invalid_argument("version bound overflows");
            return value + 1;
        };
        if (minimum.major) return {minimum, Version{next(minimum.major), 0, 0}};
        if (minimum.minor) return {minimum, Version{0, next(minimum.minor), 0}};
        return {minimum, Version{0, 0, next(minimum.patch)}};
    }
    if (text.starts_with(">=")) {
        const auto split = text.find(" <");
        if (split == text.npos) throw std::invalid_argument("expected a range such as >=1.0.0 <2.0.0");
        const auto lower = Version::parse(text.substr(2, split - 2));
        const auto upper = Version::parse(text.substr(split + 2));
        if (upper <= lower) throw std::invalid_argument("empty version range");
        return {lower, upper};
    }
    return {Version::parse(text), std::nullopt};
}

bool VersionRange::contains(Version version) const {
    return before ? minimum <= version && version < *before : version == minimum;
}

std::string VersionRange::str() const {
    return before ? ">=" + minimum.str() + " <" + before->str() : minimum.str();
}

} // namespace fg::extensions
