// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <FlowGraph/Encoding.hpp>
#include <FlowGraph/Json.hpp>
#include <GLWidgets/Text/Font.hpp>
#include <memory>
#include <stdexcept>
#include <vector>

namespace flowgui {
// A table belongs to a single load/save operation. Controls and undo snapshots
// share the immutable bytes, so copying a form never copies its font files.
class FormFonts {
public:
    using Data = std::shared_ptr<const std::string>;
    static constexpr std::size_t maxBytes = 32 * 1024 * 1024;

    void read(const fg::Json& entries) {
        if (entries.isNull()) return;
        if (!entries.isArray()) throw std::runtime_error("Invalid embedded font table.");
        for (const auto& entry : entries.items()) {
            std::string bytes;
            if (!entry.isString() || entry.asString().size() > (maxBytes + 2) / 3 * 4 ||
                !fg::base64Decode(entry.asString(), bytes) || bytes.empty() || bytes.size() > maxBytes)
                throw std::runtime_error("Invalid embedded font data.");
            files_.push_back(std::make_shared<const std::string>(std::move(bytes)));
        }
    }

    Data resolve(const fg::Json& index, int face) {
        if (!index.isInt() || index.asInt() < 0 || static_cast<std::size_t>(index.asInt()) >= files_.size())
            throw std::runtime_error("Invalid embedded font reference.");
        const auto& file = files_[static_cast<std::size_t>(index.asInt())];
        if (!validator_) validator_ = std::make_unique<glw::text::FontLibrary>();
        validator_->resolve({.face = face, .data = file});
        return file;
    }

    std::int64_t include(const Data& file) {
        for (std::size_t i = 0; i < files_.size(); ++i)
            if (files_[i] == file || *files_[i] == *file) return static_cast<std::int64_t>(i);
        files_.push_back(file);
        return static_cast<std::int64_t>(files_.size() - 1);
    }

    void write(fg::Json& document) const {
        if (files_.empty()) return;
        auto fonts = fg::Json::array();
        for (const auto& file : files_) fonts.push(fg::base64Encode(*file));
        document.set("fonts", std::move(fonts));
    }
private:
    std::vector<Data> files_;
    std::unique_ptr<glw::text::FontLibrary> validator_;
};
} // namespace flowgui
