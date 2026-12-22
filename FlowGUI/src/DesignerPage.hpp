// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/TabView.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <GLWidgets/Widgets/WindowFrame.hpp>
#include <algorithm>

namespace flowgui {
struct FormTabs final : glw::TabView {
    const glw::DockStyle& inactiveTabStyle() const override {
        return root() ? root()->context().theme.dock : style();
    }
    void paint(glw::PaintContext& context) override {
        // Let the Designer show through the strip. Raised stacks already do this
        // and paint the selected tab as part of their surface.
        if (style().islandBevel.relief > 0) {
            TabView::paint(context);
            return;
        }
        const float top = std::max(0.0f, style().tabHeight - 1.0f); // keep the separator
        context.painter.pushClip({0, top, size().width, std::max(0.0f, size().height - top)});
        TabView::paint(context);
        context.painter.popClip();
    }
};

struct FormPage final : glw::ScrollArea {
    struct CanvasHost final : glw::Widget {
        glw::Size leastSize() const override {
            return fixed ? minimumSize() : Widget::leastSize();
        }
        bool fixed = false;
    };
    explicit FormPage(std::string key)
        : ScrollArea(Props{.horizontal = glw::ScrollBarPolicy::Auto, .fitViewport = true}), id(std::move(key)) {
        auto host = std::make_unique<CanvasHost>();
        host->setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 0.0f));
        setContent(std::move(host));
    }
    void setWindowSize(std::optional<glw::Size> size) {
        auto& host = static_cast<CanvasHost&>(*content());
        host.fixed = size.has_value();
        host.setMinimumSize(size.value_or(glw::Size{}));
        host.setMaximumSize(size.value_or(glw::Size{glw::unbounded, glw::unbounded}));
        const auto alignment = size ? glw::Alignment::Center : glw::Alignment::Stretch;
        host.setAlignment(alignment, alignment);
        host.setClipsChildren(host.fixed);
    }
    void show(const Form& form, std::unique_ptr<glw::Widget> layout, std::unique_ptr<glw::Widget> titleMenu) {
        setWindowSize(form.fixedSize);
        if (form.fixedSize) {
            auto& frame = content()->add(std::make_unique<glw::WindowFrame>(std::move(layout), false));
            frame.setStretch(1);
            auto& title = frame.titleBar();
            title.setTitle(glw::LocalizedText(form.logic.name));
            // A preview of the chrome must never move, minimize or close FlowStudio.
            const auto passive = [](auto& self, glw::Widget& widget) -> void {
                widget.setHitTestVisible(false);
                widget.setWindowArea(glw::platform::HitArea::Client);
                for (auto& child : widget.children()) self(self, *child);
            };
            passive(passive, title);
            if (titleMenu) title.setStart(std::move(titleMenu));
        } else {
            if (titleMenu) content()->add(std::move(titleMenu));
            content()->add(std::move(layout));
        }
    }
    std::string id, selection;
    std::map<std::string, std::string> shownTabs;
};
}
