// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: GPL-3.0-only
// The graph's search of nodes to add, its menus of the right button, the boxes its values are typed in, its dialogs.
#include "Graph/CommentView.hpp"
#include "Icons.hpp"
#include "Graph/GraphStyle.hpp"
#include "Graph/GraphView.hpp"
#include "Graph/NodeView.hpp"
#include "NodeTexts.hpp"
#include "Panels/MyScriptPanel.hpp"

#include <FlowGraph/Intellisense.hpp>
#include <FlowGraph/Compiler.hpp>
#include <FlowGraph/SharedTypes/Geometry.hpp>
#include <FlowGraph/Vm.hpp>
#include <FlowGraph/SharedTypes/Font.hpp>
#include <GLWidgets/Text/Font.hpp>
#include <GLWidgets/Widgets/CheckBox.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/SpinBox.hpp>
#include <GLWidgets/Widgets/ColorPicker.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/LineEdit.hpp>
#include <GLWidgets/Widgets/Menu.hpp>
#include <GLWidgets/Widgets/SearchPopup.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace fged::gl {

using glw::tr;

namespace {

// The box a value is typed in: Enter or the focus leaving it takes what was typed, Escape does not.
class ValueEditor final : public glw::LineEdit {
public:
    ValueEditor(std::string text, std::function<void(bool take)> done, std::function<void(const std::string&)> changed) : done_(std::move(done)) {
        setText(std::move(text));
        selectAll();
        setOnSubmit([this](const std::string&) { finish(true); });
        setOnChanged(std::move(changed));
    }

protected:
    void onKey(glw::KeyEvent& event) override {
        if (event.pressed && event.key == glw::platform::Key::Escape) {
            event.handled = true;
            finish(false);
            return;
        }
        glw::LineEdit::onKey(event);
    }
    void onFocusChanged(bool focused) override {
        glw::LineEdit::onFocusChanged(focused);
        if (!focused)
            finish(true);
    }

private:
    void finish(bool take) {
        if (auto done = std::exchange(done_, nullptr))
            done(take);
    }
    std::function<void(bool)> done_;
};

} // namespace

// ---- adding nodes ----

void GraphView::openPalette(glw::Point at, const core::PinEnd* from) {
    const fg::Script& script = doc_.script();
    const auto types = doc_.types();
    fg::NodeBuildCtx ctx{registry(), &script, script.findGraph(graph_)};
    ctx.types = types.get();
    auto entries = std::make_shared<std::vector<fg::NodeTemplate>>(fg::buildPalette(ctx));
    if (from && from->valid()) {
        fg::PinFilter filter;
        filter.kind = from->kind;
        filter.dir = from->dir;
        filter.type = from->wildcard ? nullptr : from->type;
        *entries = fg::filterPalette(registry(), *entries, filter, types.get());
    }
    if (entries->empty()) {
        tell(tr("No node fits that pin"));
        return;
    }
    // by their titles in the language of the editor, their folders after them; found as Core's palette finds them (its
    // ranking: the title, then the keywords - "+" for Add - then the folder), the English title and folder among the words
    // of a translated one (it is found in either language)
    // Search only needs display strings. Keep signatures and properties in entries.
    auto searched = std::make_shared<std::vector<fg::NodeTemplate>>();
    searched->reserve(entries->size());
    std::vector<glw::SearchItem> items;
    items.reserve(entries->size());
    for (const auto& entry : *entries) {
        auto& t = searched->emplace_back();
        const fg::NodeDef* def = registry().findNode(entry.defId);
        const auto& english = entry.title;
        const auto& englishCategory = entry.category;
        t.title = nodeTexts().nodeTitle(def, entry.props, english);
        t.category = nodeTexts().category(englishCategory);
        t.keywords = entry.keywords;
        for (const auto& input : entry.pins)
            if (input.advanced && !input.hidden) t.keywords += " " + input.name;
        if (english != t.title) t.keywords += " " + english;
        if (englishCategory != t.category) t.keywords += " " + englishCategory;
        // Keep compact English names and initials searchable in every locale.
        std::string compact, initials;
        bool first = true;
        for (char ch : english) {
            if (ch == ' ') { first = true; continue; }
            compact += ch;
            if (first && static_cast<unsigned char>(ch) < 128) initials += ch;
            first = false;
        }
        if (compact != english) t.keywords += " " + compact;
        if (initials.size() >= 3) t.keywords += " " + initials;
        // in a tree of its category's folders ("Math|Float": Math, then Float in it)
        std::vector<glw::LocalizedText> path;
        const auto& folders = t.category;
        for (std::size_t start = 0; start <= folders.size();) {
            const std::size_t end = std::min(folders.find('|', start), folders.size());
            if (end > start)
                path.emplace_back(folders.substr(start, end - start));
            start = end + 1;
        }
        items.push_back({glw::LocalizedText(t.title), glw::LocalizedText(categoryShown(englishCategory)), std::move(path)});
    }
    // Presets are search results only. Each uses the original template and
    // initial values, so inserting, linking and undoing it is a single edit.
    struct Preset {
        std::size_t entry;
        std::map<std::string, fg::Value> defaults;
    };
    const auto presets = std::make_shared<std::vector<Preset>>();
    // Option enums already have a selector on the pin. Keep their literals
    // and switches searchable without adding a folder per option to browsing.
    std::vector<bool> searchOnly;
    searchOnly.reserve(entries->size());
    for (const auto& entry : *entries) {
        const auto option = [](const std::string& name) {
            return name == "TrimSide" || name == "PadSide" || name == "SearchDirection" ||
                   name == "EntryMode" || name == "LogLevel" || name == "TimeUnit";
        };
        const bool literal = entry.defId.starts_with("enum:") && option(entry.defId.substr(5));
        const bool branch = entry.defId == "flow.switch.enum" && entry.props.contains("enum") && option(entry.props.at("enum"));
        searchOnly.push_back(!from && (literal || branch));
    }
    const auto addPreset = [&](const char* id, std::string title, std::string keywords, std::map<std::string, fg::Value> defaults) {
        auto it = std::ranges::find(*entries, id, &fg::NodeTemplate::defId);
        if (it == entries->end()) return;
        const auto index = std::size_t(it - entries->begin());
        auto& item = searched->emplace_back();
        item.title = std::move(title);
        item.category = searched->at(index).category;
        item.keywords = std::move(keywords);
        presets->push_back({index, std::move(defaults)});
        items.push_back({glw::LocalizedText(item.title), glw::LocalizedText(categoryShown(it->category)), {}});
    };
    const auto preset = [&](const char* id, const char* old, const char* pin, int value) {
        if (const auto* previous = registry().findNode(old))
            addPreset(id, nodeTexts().nodeTitle(previous, {}, previous->title), previous->title, {{pin, value}});
    };
    addPreset("m:Graphics.Painter.Draw Ellipse", words(tr("Draw Arc")), "Draw Arc DrawArc", {{"Sweep Angle", 90.}, {"Open Arc", true}});
    addPreset("m:Graphics.Painter.Draw Ellipse", words(tr("Draw Pie")), "Draw Pie DrawPie sector", {{"Sweep Angle", 90.}});
    preset("util.print", "util.warn", "Level", 1);
    preset("util.print", "util.error", "Level", 2);
    preset("fn:String.Trim Whitespace", "fn:String.Trim Start", "Side", 1);
    preset("fn:String.Trim Whitespace", "fn:String.Trim End", "Side", 2);
    preset("fn:String.Find", "fn:String.Find Last", "Direction", 1);
    preset("fn:String.Pad Left", "fn:String.Pad Right", "Side", 1);
    const core::PinEnd pin = from ? *from : core::PinEnd{};
    const glw::Point shown = fromCanvas(at);
    glw::showSearchPopup(*this, {shown.x, shown.y, 0, 0},
                         {.items = std::move(items),
                          .placeholder = pin.valid() ? tr("Search the nodes that fit the pin") : tr("Search the nodes"),
                          .onChosen =
                              [this, entries, presets, pin, at](std::size_t i) {
                                  const Preset* preset = i < entries->size() ? nullptr : &presets->at(i - entries->size());
                                  if (preset) i = preset->entry;
                                  // from an output, it goes after the point; from an input, before it
                                  glw::Point place = pin.valid() && pin.dir == fg::PinDir::In ? glw::Point{at.x - 220, at.y - 20} : glw::Point{at.x, at.y - 20};
                                  if (snap_)
                                      place = {std::round(place.x / snapStep_) * snapStep_, std::round(place.y / snapStep_) * snapStep_};
                                  const std::string step = "add-node:" + graph_ + ":" + std::to_string(++addSerial_);
                                  std::string linked;
                                  const fg::NodeId made = edits_.addNode((*entries)[i], place.x, place.y, pin.valid() ? &pin : nullptr,
                                                                         words(tr("Add node")), &linked, step,
                                                                         preset ? preset->defaults : std::map<std::string, fg::Value>{});
                                  if (!made)
                                      return;
                                  // snapping: level with the pin it was made from, its link straight (one step with it)
                                  const NodeView* view = nodeView(made);
                                  if (snap_ && view && !linked.empty()) {
                                      const auto mine = view->pinCenter(linked, pin.dir == fg::PinDir::Out ? fg::PinDir::In : fg::PinDir::Out);
                                      const auto theirs = pinPoint(pin.node, pin.pin, pin.dir);
                                      if (mine && theirs)
                                          edits_.place({{made, place.x, theirs->y - mine->y}}, {}, words(tr("Add node")), step);
                                  }
                                  select({made});
                                  focus();
                              },
                          .size = {440, 430},
                          .search = [searched, searchOnly = std::move(searchOnly)](const std::string& query) {
                              auto matches = fg::searchPaletteIndices(*searched, query);
                              if (query.empty()) std::erase_if(matches, [&](auto i) { return i >= searchOnly.size() || searchOnly[i]; });
                              return matches;
                          },
                          // the nodes in a tree of their categories (those that fit a pin: all of it open)
                          .tree = true,
                          .expanded = pin.valid(),
                          .rankedResults = true});
}

// ---- what is dropped on it ----

glw::DropAction GraphView::onDragOver(const glw::DragEvent& event) {
    const bool ours = event.data.format == functionDragFormat || event.data.format == variableDragFormat ||
                      event.data.format == hostVariableDragFormat;
    return ours ? glw::DropAction::Copy : glw::DropAction::None;
}

glw::DropAction GraphView::onDrop(const glw::DragEvent& event) {
    const glw::Point dropped = toCanvas(event.position);
    glw::Point at = dropped;
    if (snap_)
        at = {std::round(at.x / snapStep_) * snapStep_, std::round(at.y / snapStep_) * snapStep_};
    const std::string step = "drop:" + graph_ + ":" + std::to_string(++addSerial_);       // what a drop does: one step
    if (event.data.format == functionDragFormat) {
        // a call of the function; let go on a link of execution, put into it (between the nodes it linked)
        const std::optional<fg::Connection> link = linkAt(dropped);
        const std::string label = words(tr("Add call to {function}").arg("function", event.data.content));
        if (const fg::NodeId made = edits_.addCall(event.data.content, at.x, at.y, label, step)) {
            if (link)
                edits_.insertIntoLink(*link, made, label, step);
            select({made});
            focus();
        }
        return glw::DropAction::Copy;
    }
    if (event.data.format == hostVariableDragFormat) {
        const auto* definition = registry().findNode(event.data.content);
        if (!definition || !definition->id.starts_with(fg::Registry::hostVariablePrefix)) return glw::DropAction::None;
        const auto to = dataInputAt(dropped);
        const bool connected = to.valid() && (to.wildcard || registry().canConnect(doc_.types()->typeOrAny(definition->pins.front().type), to.type));
        if (connected)
            if (const auto target = pinPoint(to.node, to.pin, fg::PinDir::In)) at = {target->x - 200, target->y - 14};
        const fg::NodeTemplate entry{.defId = definition->id, .pins = definition->pins};
        if (const auto made = edits_.addNode(entry, at.x, at.y, connected ? &to : nullptr, words(tr("Add Get variable")))) {
            select({made});
            focus();
        }
        return glw::DropAction::Copy;
    }
    if (event.data.format != variableDragFormat)
        return glw::DropAction::None;
    const std::size_t bar = event.data.content.find('|');
    if (bar == std::string::npos)
        return glw::DropAction::None;
    const std::string scope = event.data.content.substr(0, bar), name = event.data.content.substr(bar + 1);
    // let go on an input of data its value fits (a Set not asked for): a Get before it, linked to it
    if (!glw::platform::hasAny(event.modifiers, glw::platform::KeyModifiers::Alt) && getInto(scope, name, dropped, step))
        return glw::DropAction::Copy;
    const auto make = [this, scope, name, at](bool set) {
        if (const fg::NodeId made = edits_.addVariableNode(name, scope, set, at.x, at.y,
                                                           words(set ? tr("Add Set variable") : tr("Add Get variable")))) {
            select({made});
            focus();
        }
    };
    // Ctrl: a Get, Alt: a Set; neither: chosen in a menu, once the drop is over
    if (glw::platform::hasAny(event.modifiers, glw::platform::shortcutModifier))
        make(false);
    else if (glw::platform::hasAny(event.modifiers, glw::platform::KeyModifiers::Alt))
        make(true);
    else if (glw::UiRoot* r = root())
        r->defer([this, make, name, shown = event.position] {
            std::vector<glw::MenuItem> items{{.text = tr("Get {name}").arg("name", name), .onTriggered = [make] { make(false); }},
                                             {.text = tr("Set {name}").arg("name", name), .onTriggered = [make] { make(true); }}};
            giveIcons(items);
            glw::showContextMenu(*this, shown, std::move(items));
        });
    return glw::DropAction::Copy;
}

core::PinEnd GraphView::dataInputAt(glw::Point at) const {
    core::PinEnd result;
    for (const auto& [id, v] : nodes_) {
        if (!itemRect(*v).inflated(4).contains(at))
            continue;
        if (const std::optional<NodeView::PinHit> hit = v->pinAt(at - itemPosition(*v)); hit && hit->dir == fg::PinDir::In && hit->kind == fg::PinKind::Data) {
            result = core::PinEnd::of(v->compiled(), hit->name, fg::PinDir::In);
        }
    }
    return result;
}

bool GraphView::getInto(const std::string& scope, const std::string& name, glw::Point at, const std::string& step) {
    const auto to = dataInputAt(at);
    // the variable's type, and whether it fits the input
    const fg::Script& s = doc_.script();
    const fg::VariableDecl* variable = nullptr;
    if (scope == "local") {
        if (const fg::Graph* g = s.findGraph(graph_))
            variable = g->findLocal(name);
    } else {
        variable = s.findVariable(name);
    }
    const auto types = doc_.types();
    if (!variable || !to.valid() || !types)
        return false;
    if (!to.wildcard && !registry().canConnect(types->typeOrAny(variable->type), to.type))
        return false;
    // the Get left of the input, level with it
    const std::optional<glw::Point> target = pinPoint(to.node, to.pin, fg::PinDir::In);
    const glw::Point place = target ? glw::Point{target->x - 200, target->y - 14} : at;
    const std::string label = words(tr("Add Get variable"));
    const fg::NodeId made = edits_.addVariableNode(name, scope, false, place.x, place.y, label, step);
    const NodeView* get = nodeView(made);
    if (!made || !get)
        return true;
    for (const fg::CompiledPin& p : get->compiled().pins) {
        if (p.dir == fg::PinDir::Out && p.kind == fg::PinKind::Data) {
            edits_.link(core::PinEnd::of(get->compiled(), p.name, fg::PinDir::Out), to, label, nullptr, step);
            break;
        }
    }
    select({made});
    focus();
    return true;
}

// ---- comments, breakpoints ----

void GraphView::addComment(glw::Point at) {
    glw::Rect area;
    bool any = false;
    for (fg::NodeId id : selectedNodes_) {
        if (NodeView* v = nodeView(id)) {
            area = any ? area.united(itemRect(*v)) : itemRect(*v);
            any = true;
        }
    }
    area = any ? glw::Rect{area.x - 30, area.y - 50, area.width + 60, area.height + 80} : glw::Rect{at.x, at.y, 320, 180};
    const int id = edits_.addComment(area.x, area.y, area.width, area.height, words(tr("Comment")), words(tr("Add comment")));
    select({}, {id});
}

void GraphView::toggleBreakpoints() {
    for (fg::NodeId id : selectedNodes_) {
        doc_.debugger().toggleBreakpoint(graph_, id);
        if (NodeView* v = nodeView(id))
            v->invalidatePaint();
    }
}

// ---- the menus of the right button ----

void GraphView::contextMenu(glw::Point at) {
    // what is there: a node (selected with it, unless it is selected already), a comment's header, or the canvas
    NodeView* node = nullptr;
    for (const auto& [id, view] : nodes_) {
        if (itemRect(*view).contains(at))
            node = view;
    }
    CommentView* comment = nullptr;
    if (!node) {
        for (CommentView* c : comments_) {
            const glw::Rect r = itemRect(*c);
            if (glw::Rect{r.x, r.y, r.width, commentHeader}.contains(at))
                comment = c;
        }
    }
    // a link (not on a node or a comment): what is done with it alone
    if (!node && !comment) {
        if (const std::optional<fg::Connection> link = linkAt(at)) {
            selectedNodes_.clear();
            selectedComments_.clear();
            selectedLink_ = link;
            showSelection();
            selectionChanged();
            const fg::Connection c = *link;
            std::vector<glw::MenuItem> items{
                {.text = tr("Delete Link"), .onTriggered = [this, c] { edits_.remove({}, {c}, {}, words(tr("Delete link"))); }, .shortcut = tr("Del")},
                {.text = tr("Add Reroute Node"), .onTriggered = [this, c, at] {
                     if (!edits_.insertReroute(c, at.x - 22, at.y - 10, words(tr("Add reroute"))))
                         tell(tr("Reroute nodes are only for links of data"));
                 }}};
            giveIcons(items);
            glw::showContextMenu(*this, fromCanvas(at), std::move(items));
            return;
        }
    }
    if (node && !selectedNodes_.contains(node->id()))
        select({node->id()});
    std::vector<glw::MenuItem> items;
    const bool selection = !selectedNodes_.empty();
    if (node) {
        const fg::NodeId id = node->id();
        // a pin there: its links broken (Alt and a click does it too)
        const auto local = at - itemPosition(*node);
        auto pin = node->pinAt(local);
        if (!pin)
            if (const auto value = node->valueAt(local))
                pin = NodeView::PinHit{value->pin, fg::PinDir::In, fg::PinKind::Data};
        if (pin) {
            const core::PinEnd end = core::PinEnd::of(node->compiled(), pin->name, pin->dir);
            const fg::CompiledNode& cn = node->compiled();
            const int index = cn.findPinIndex(pin->name, pin->dir);
            const bool linked = index >= 0 && cn.pins[std::size_t(index)].connected;
            if (end.kind == fg::PinKind::Data && index >= 0 && cn.def) {
                const auto& p = cn.pins[index];
                const auto* graph = doc_.graph(graph_);
                const auto* source = graph ? graph->findNode(id) : nullptr;
                if (p.dir == fg::PinDir::In && !linked && source && source->defaults.contains(p.name)) {
                    items.push_back({.text = tr("Reset to Default"), .onTriggered = [this, id, name = p.name] {
                        doc_.edit(words(tr("Reset to Default")), [&](fg::Script& script) {
                            if (auto* g = script.findGraph(graph_))
                                if (auto* n = g->findNode(id)) n->defaults.erase(name);
                        });
                    }});
                }
                const auto group = std::ranges::find_if(cn.splits, [&](const auto& split) {
                    return split.dir == p.dir && p.ordinal >= split.first && p.ordinal < split.first + split.count;
                });
                if (group != cn.splits.end()) {
                    const auto& list = p.dir == fg::PinDir::In ? cn.dataIn : cn.dataOut;
                    const auto& parent = cn.pins[list[group->parent]];
                    bool canJoin = true;
                    std::vector<fg::Value> fields;
                    std::vector<std::string> keys;
                    for (int i = 0; i < group->count; ++i) {
                        const auto& field = cn.pins[list[group->first + i]];
                        canJoin &= !field.connected;
                        fields.push_back(field.def);
                        keys.push_back(field.name);
                    }
                    fg::Value value;
                    if (canJoin && p.dir == fg::PinDir::In) {
                        try {
                            value = fg::combinePinFields(registry(), parent.type, fields.data());
                            if (value.isObject()) value = fg::Value(value.toString());
                        } catch (const fg::ScriptError&) { canJoin = false; }
                    }
                    items.push_back({.text = tr("Recombine Pin"),
                        .onTriggered = [this, id, name = parent.name, dir = p.dir, keys, value] {
                            doc_.edit(words(tr("Recombine Pin")), [&](fg::Script& script) {
                                auto* g = script.findGraph(graph_);
                                if (auto* n = g ? g->findNode(id) : nullptr) {
                                    n->props.erase(fg::splitProperty(dir, name));
                                    if (dir == fg::PinDir::In) {
                                        n->defaults[name] = value;
                                        for (const auto& key : keys) n->defaults.erase(key);
                                    }
                                }
                            });
                        }, .enabled = canJoin});
                } else if (!p.byRef && !p.wildcard && fg::canSplitPin(p.type) && !cn.def->dynamicPins &&
                           (cn.op == fg::NodeOp::Native || cn.op == fg::NodeOp::Event)) {
                    items.push_back({.text = tr("Split Pin"), .onTriggered = [this, end] {
                        doc_.edit(words(tr("Split Pin")), [&](fg::Script& script) {
                            auto* g = script.findGraph(graph_);
                            if (auto* n = g ? g->findNode(end.node) : nullptr)
                                n->props[fg::splitProperty(end.dir, end.pin)] = "1";
                        });
                    }, .enabled = !linked});
                }
            }
            if (end.kind == fg::PinKind::Data) {
                const auto rect = itemRect(*node);
                const float x = end.dir == fg::PinDir::In ? rect.x - 200 : rect.right() + 40;
                items.push_back({.text = tr("Promote to Variable"), .onTriggered = [this, end, x, at] {
                    if (const auto made = edits_.promoteToVariable(end, x, at.y, words(tr("Promote to Variable"))))
                        select({made});
                }, .enabled = edits_.canPromote(end)});
            }
            items.push_back({.text = tr("Break All Links"), .onTriggered = [this, end] { edits_.breakLinks(end, words(tr("Break links"))); },
                             .shortcut = tr("Alt+Click"), .enabled = linked});
            items.push_back(glw::MenuItem::separatorItem());
        }
        items.push_back({.text = tr("Edit Node Comment..."), .onTriggered = [this, id] {
                             const fg::Node* n = doc_.graph(graph_) ? doc_.graph(graph_)->findNode(id) : nullptr;
                             askText(tr("Node Comment"), n ? n->comment : std::string(), [this, id](std::string text) {
                                 edits_.setNodeComment(id, text, words(tr("Edit node comment")));
                             });
                         }});
        items.push_back({.text = tr("Toggle Breakpoint"), .onTriggered = [this] { toggleBreakpoints(); }, .shortcut = tr("F9"),
                         .checked = isBreakpoint(id)});
        if (selectedNodes_.size() >= 2)
            items.push_back({.text = tr("Collapse to Function..."), .onTriggered = [this] { collapseSelection(); }});
        if (onFindReferences_)
            items.push_back({.text = tr("Find References"), .onTriggered = [this, id] {
                                 if (onFindReferences_)
                                     onFindReferences_(id);
                             }, .shortcut = tr("Shift+F12")});
        items.push_back(glw::MenuItem::separatorItem());
    } else if (comment) {
        const int id = comment->box().id;
        items.push_back({.text = tr("Edit Comment Text..."), .onTriggered = [this, id] {
                             std::string text;
                             if (const fg::Graph* g = doc_.graph(graph_)) {
                                 for (const fg::CommentBox& c : g->comments) {
                                     if (c.id == id)
                                         text = c.text;
                                 }
                             }
                             askText(tr("Comment"), text,
                                     [this, id](std::string text) { edits_.setCommentText(id, text, words(tr("Edit comment"))); });
                         }});
        items.push_back({.text = tr("Comment Color..."), .onTriggered = [this, id, initial = rgb(comment->box().color)] {
            glw::showColorPicker(*this, initial, [this, id, initial, weak = std::weak_ptr(pickerLifetime_)](glw::Color color) {
                if (weak.expired() || glw::colorHex(color) == glw::colorHex(initial)) return;
                const auto byte = [](float c) { return static_cast<std::uint32_t>(std::lround(c * 255)); };
                edits_.setCommentColor(id, (byte(color.r) << 16) | (byte(color.g) << 8) | byte(color.b), words(tr("Edit comment color")));
            });
        }});
        items.push_back({.text = tr("Delete Comment"), .onTriggered = [this, id] { edits_.remove({}, {}, {id}, words(tr("Delete"))); }});
        items.push_back(glw::MenuItem::separatorItem());
    } else {
        items.push_back({.text = tr("Add Node..."), .onTriggered = [this, at] { openPalette(at); }, .shortcut = tr("Space")});
        items.push_back({.text = tr("Add Comment"), .onTriggered = [this, at] { addComment(at); }});
        items.push_back(glw::MenuItem::separatorItem());
    }
    if (selection) {
        items.push_back({.text = tr("Cut"), .onTriggered = [this] { cutSelection(); }});
        items.push_back({.text = tr("Copy"), .onTriggered = [this] { copySelection(); }});
        items.push_back({.text = tr("Duplicate"), .onTriggered = [this] { duplicateSelection(); }});
        items.push_back({.text = tr("Delete"), .onTriggered = [this] { deleteSelection(); }, .shortcut = tr("Del")});
        if (node)
            items.push_back({.text = tr("Add Comment Around"), .onTriggered = [this, at] { addComment(at); }});
    }
    glw::UiHost* host = root() ? root()->host() : nullptr;
    const bool pasteable = host && core::GraphEdits::isClip(host->clipboardText());
    items.push_back({.text = tr("Paste"), .onTriggered = [this, at] {
                         mouse_ = fromCanvas(at);
                         mouseIn_ = true;
                         paste();
                     }, .enabled = pasteable});
    items.push_back(glw::MenuItem::separatorItem());
    items.push_back({.text = tr("Frame"), .onTriggered = [this] { frameSelection(); }, .shortcut = tr("F")});
    giveIcons(items);
    glw::showContextMenu(*this, fromCanvas(at), std::move(items));
}

bool GraphView::canCollapseSelection() const {
    if (selectedNodes_.size() < 2)
        return false;
    fg::Script trial = doc_.script();
    return fg::collapseToFunction(trial, doc_.registry(), graph_, {selectedNodes_.begin(), selectedNodes_.end()}).ok;
}

void GraphView::collapseSelection() {
    const std::set<fg::NodeId> nodes = selectedNodes_;
    if (nodes.size() < 2) {
        tell(tr("Select at least two nodes to collapse them into a function"));
        return;
    }
    // what cannot be collapsed is said before the name is asked
    fg::Script trial = doc_.script();
    const fg::CollapseResult probe = fg::collapseToFunction(trial, doc_.registry(), graph_, {nodes.begin(), nodes.end()});
    if (!probe.ok) {
        glw::showMessage(*this, tr("Collapse to Function"), tr("These nodes cannot be collapsed into a function: {why}").arg("why", probe.error),
                         {tr("Close")});
        return;
    }
    askText(tr("Name of the New Function"), doc_.script().uniqueGraphName("NewFunction"), [this, nodes](std::string name) {
        while (!name.empty() && name.back() == ' ')
            name.pop_back();
        while (!name.empty() && name.front() == ' ')
            name.erase(name.begin());
        if (name.empty())
            return;
        const fg::CollapseResult result = edits_.collapse(nodes, name, words(tr("Collapse to function")));
        if (!result.ok) {
            tell(glw::LocalizedText(result.error));
            return;
        }
        for (const std::string& w : result.warnings)
            tell(tr("Collapse to Function: {warning}").arg("warning", w));
        if (result.warnings.empty())
            tell(tr("Collapsed {count} node(s) into {function}").arg("count", nodes.size()).arg("function", result.function));
        select({result.callNode});
    });
}

void GraphView::askText(glw::LocalizedText title, std::string text, std::function<void(std::string)> done) {
    auto typed = std::make_shared<std::string>(text);
    auto field = std::make_unique<glw::LineEdit>(glw::LineEdit::Props{.text = text, .onChanged = [typed](const std::string& t) { *typed = t; }});
    field->setMinimumSize({320, 0});
    glw::showDialog(*this, {.title = std::move(title),
                            .content = std::move(field),
                            .buttons = {tr("OK"), tr("Cancel")},
                            .onClosed = [typed, done = std::move(done)](std::optional<std::size_t> button) {
                                if (button == 0u)
                                    done(*typed);
                            }});
}

// ---- values ----

static void editFont(glw::Widget& owner, fg::Font initial, std::function<void(const fg::Font&)> done) {
    auto font = std::make_shared<fg::Font>(std::move(initial));
    auto form = std::make_unique<glw::Widget>();
    form->setMinimumSize({350, 0});
    form->setLayout(std::make_unique<glw::GridLayout>(std::vector<glw::GridColumn>{{}, {.stretch = 1}}, 10.f, 6.f));
    auto example = std::make_unique<glw::Label>(glw::Label::Props{.text = "Aa Bb 123", .elide = true});
    example->setMinimumSize({180, 52});
    const auto update = [font, sample = example.get()] {
        sample->setFontOverride({static_cast<float>(std::min(font->size, 32.)), font->bold, font->italic,
                                 font->underline, font->strikeout, font->file, static_cast<int>(font->face)});
    };
    update();
    const auto label = [&](glw::LocalizedText text) { form->add(std::make_unique<glw::Label>(std::move(text))); };
    label(tr("Preview"));
    form->add(std::move(example));
    label(tr("Font size"));
    form->add(std::make_unique<glw::SpinBox>(glw::SpinBox::Props{.value = font->size, .minimum = 0,
        .maximum = 4096, .decimals = -1, .onChanged = [font, update](double v) { font->size = v; update(); }}));
    const auto toggle = [&](glw::LocalizedText title, bool fg::Font::*flag) {
        form->add(std::make_unique<glw::CheckBox>(glw::CheckBox::Props{.text = std::move(title), .checked = (*font).*flag,
            .onToggled = [font, flag, update](bool on) { (*font).*flag = on; update(); }}));
    };
    toggle(tr("Bold"), &fg::Font::bold);
    toggle(tr("Italic"), &fg::Font::italic);
    toggle(tr("Underline"), &fg::Font::underline);
    toggle(tr("Strikeout"), &fg::Font::strikeout);
    label(tr("Font file"));
    form->add(std::make_unique<glw::LineEdit>(glw::LineEdit::Props{.text = font->file,
        .onChanged = [font, update](const std::string& path) { font->file = path; update(); }}));
    label(tr("Face"));
    form->add(std::make_unique<glw::SpinBox>(glw::SpinBox::Props{.value = double(font->face), .minimum = 0,
        .maximum = 65535, .onChanged = [font, update](double v) { font->face = static_cast<std::int64_t>(v); update(); }}));
    glw::showDialog(owner, {.title = tr("Font"), .content = std::move(form), .buttons = {tr("OK"), tr("Cancel")},
        .onClosed = [font, done = std::move(done)](std::optional<std::size_t> button) {
            if (button == 0u) done(*font);
        }});
}

void GraphView::editValue(NodeView& node, const NodeView::ValueHit& hit) {
    switch (hit.kind) {
    case NodeView::ValueHit::Kind::Check:
        edits_.setPinValue(node.id(), hit.pin, fg::Value(hit.text.empty()), words(tr("Edit value")));
        return;
    case NodeView::ValueHit::Kind::Choice: {
        if (!hit.type)
            return;
        // the enum's values, the one it has checked
        std::vector<glw::MenuItem> items;
        const fg::NodeId id = node.id();
        const std::string pin = hit.pin;
        if (const auto* choices = literalChoices(node.compiled().defId, pin)) {
            for (const auto& [key, label] : *choices)
                items.push_back({.text = glw::LocalizedText(label),
                    .onTriggered = [this, id, pin, key] { edits_.setPinValue(id, pin, fg::Value(key), words(tr("Edit value"))); },
                    .checked = hit.value.str() == key});
        }
        for (const fg::EnumValueDesc& e : hit.type->enumValues) {
            const fg::Value value(e.value);
            items.push_back({.text = glw::LocalizedText(enumValueText(hit.type, e.value)),
                             .onTriggered = [this, id, pin, value] { edits_.setPinValue(id, pin, value, words(tr("Edit value"))); },
                             .checked = hit.value.toInt() == e.value});
        }
        const glw::Point a = fromCanvas(itemPosition(node) + glw::Point{hit.rect.x, hit.rect.y});
        const glw::Point b = fromCanvas(itemPosition(node) + glw::Point{hit.rect.right(), hit.rect.bottom()});
        glw::showMenu(*this, {a.x, a.y, b.x - a.x, b.y - a.y}, std::move(items));
        return;
    }
    case NodeView::ValueHit::Kind::Font: {
        fg::Font initial;
        try { initial = fg::Font::parse(hit.text); }
        catch (const fg::ScriptError&) {} // Let the user replace a malformed literal.
        editFont(*this, initial, [this, weak = std::weak_ptr(pickerLifetime_), id = node.id(), pin = hit.pin](const fg::Font& font) {
            if (!weak.expired()) edits_.setPinValue(id, pin, fg::Value(font.text()), words(tr("Edit value")));
        });
        return;
    }
    case NodeView::ValueHit::Kind::Color: {
        const auto& theme = context()->theme;
        const auto comma = hit.text.find(',');
        const auto suffix = hit.type && hit.type->name == "Pen" && comma != std::string::npos ? hit.text.substr(comma) : std::string{};
        glw::showColorPicker(*this, pinSwatch(hit.text, theme).value_or(theme.palette.accent),
            [this, weak = std::weak_ptr(pickerLifetime_), id = node.id(), pin = hit.pin, suffix](glw::Color color) {
                if (!weak.expired()) edits_.setPinValue(id, pin, fg::Value(glw::colorHex(color, color.a < 1.f) + suffix), words(tr("Edit value")));
            }, fg::hasGeometryLiteral(hit.type));
        return;
    }
    case NodeView::ValueHit::Kind::Line: {
        finishValue(true);          // another one being typed: taken first
        editNode_ = node.id();
        editPin_ = hit.pin;
        editType_ = hit.type;
        // the whole value (the box shows a long text cut)
        const fg::CompiledNode& cn = node.compiled();
        const int i = cn.findPinIndex(hit.pin, fg::PinDir::In);
        editText_ = i >= 0 ? defaultText(cn.pins[std::size_t(i)]) : hit.text;
        // as wide as the box, its text where the box's is; the box (and the node) as wide as what is typed, as it is typed
        auto editor = std::make_unique<ValueEditor>(editText_, [this](bool take) { finishValue(take); }, [this](const std::string& typed) {
            NodeView* edited = nodeView(editNode_);
            const glw::UiContext* ui = context();
            if (!edited || !ui || !valueEditor_)
                return;
            edited->setValuePreview(editPin_, typed);
            const float w = NodeView::valueBoxWidth(*ui, typed, false), h = valueEditor_->minimumSize().height;
            // (its minimum never past its maximum, on the way)
            valueEditor_->setMaximumSize({glw::unbounded, glw::unbounded});
            valueEditor_->setMinimumSize({w, h});
            valueEditor_->setMaximumSize({w, h});
        });
        editor->setAccepts(typedAccepts(editType_));
        if (const glw::UiContext* ui = context()) {
            glw::LineEditStyle style = ui->theme.lineEdit;
            style.padding = {6, 0, 6, 0};
            style.width = hit.rect.width;
            editor->setStyle(style);
        }
        editor->setMinimumSize({hit.rect.width, hit.rect.height});
        editor->setMaximumSize({hit.rect.width, hit.rect.height});
        valueEditor_ = &addItem(std::move(editor), itemPosition(node) + glw::Point{hit.rect.x, hit.rect.y});
        raiseItem(*valueEditor_);
        valueEditor_->focus();
        return;
    }
    }
}

void GraphView::finishValue(bool take) {
    glw::Widget* editor = std::exchange(valueEditor_, nullptr);
    if (!editor)
        return;
    const std::string typed = static_cast<glw::LineEdit*>(editor)->text();
    // it goes after the event (it may be the one handling it)
    if (glw::UiRoot* r = root())
        r->defer([this, editor] { removeItem(*editor); });
    else
        removeItem(*editor);
    if (NodeView* edited = nodeView(editNode_))
        edited->setValuePreview({}, std::nullopt);
    if (take && typed != editText_) {
        if (fg::hasGeometryLiteral(editType_)) {
            try {
                const auto parsed = fg::geometryLiteral(registry(), editType_, typed);
                edits_.setPinValue(editNode_, editPin_, parsed.isNull() ? fg::Value{} : fg::Value(parsed.toString()), words(tr("Edit value")));
            } catch (const fg::ScriptError& e) { tell(e.what()); }
        } else if (const auto value = parseValue(editType_, typed))
            edits_.setPinValue(editNode_, editPin_, *value, words(tr("Edit value")));
    }
    editNode_ = 0;
}

} // namespace fged::gl
