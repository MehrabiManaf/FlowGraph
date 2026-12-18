// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"
#include <unordered_set>
#include <GLWidgets/Widgets/TreeView.hpp>

namespace flowgui {
inline constexpr char formItemDrag[] = "flowgraph/form-control";

class Inspector final : public glw::TreeView {
public:
    enum class DropPosition { Into, Before, After };
    using Destination = std::function<std::optional<DropLocation>(const glw::DragData&, const std::string&,
                                                                   const std::string&, DropPosition)>;
    using Drop = std::function<void(glw::DragData, DropLocation)>;

    Inspector(std::function<void(const std::string&)> selected, std::function<void()> remove,
              Destination destination, Drop drop);
    void refresh(const Form& form, const std::string& selected, const std::string& filter = {});
    void selectItem(const std::string& id);
    void renameItem(const FormItem& item);
    glw::Size leastSize() const override;

private:
    void onPreviewKey(glw::KeyEvent& event) override;
    glw::DropAction onDragOver(const glw::DragEvent& event) override;
    glw::DropAction onDrop(const glw::DragEvent& event) override;
    void onDragLeave() override;
    void paintOver(glw::PaintContext& context) override;
    std::optional<glw::TreeNode> dropRow(glw::Point point) const;
    struct DropTarget {
        glw::TreeNode row;
        DropPosition position = DropPosition::Into;
        bool operator==(const DropTarget&) const = default;
    };
    DropTarget dropTarget(glw::TreeNode row, const glw::DragEvent& event) const;
    std::optional<DropLocation> dropLocation(DropTarget target, const glw::DragData& data) const;
    std::optional<glw::Rect> rowRect(glw::TreeNode row) const;

    class Model;
    std::shared_ptr<Model> model_;
    std::function<void()> remove_;
    Destination destination_;
    Drop drop_;
    std::optional<DropTarget> dropHighlight_;
    std::unordered_set<std::string> collapsed_;
    bool filtering_ = false;
    bool updating_ = false;
};
}
