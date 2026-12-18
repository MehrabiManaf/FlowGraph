// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraph/Value.hpp>
#include <utility>

namespace fg {

// The encoded source, shared by scripts and host plugins. Rendering and decoding
// belong to consumers. A format hint is not proof that the file can be decoded.
class FG_CORE_EXPORT Image {
public:
    explicit Image(Bytes encoded) : encoded_(std::move(encoded)) {}
    Bytes bytes() const { return encoded_; }
    std::string format() const;
private:
    Bytes encoded_;
};

} // namespace fg
