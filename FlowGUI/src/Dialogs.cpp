// SPDX-License-Identifier: GPL-3.0-only
#include "ControlSupport.hpp"
#include "ItemRow.hpp"
#include "FormWindows.hpp"

#include <chrono>
#include <future>

namespace flowgui::controls {
namespace {
using Kind = glw::platform::FileDialogKind;
using Files = glw::platform::FileDialogResult;
struct Choice {
    std::optional<std::size_t> index;
    std::string error;
    std::shared_ptr<FormInstance> instance;
};

// Only the suspended activation owns the promise. Closing the form or stopping
// the script drops it, so a late native dialog result cannot touch the VM.
template<class T, class Start, class Finish>
void awaitDialog(fg::NodeCtx& ctx, Start start, Finish finish) {
    using Pending = std::pair<std::promise<T>, std::future<T>>;
    if (ctx.resumed()) {
        finish(std::static_pointer_cast<Pending>(ctx.native())->second.get());
        return;
    }
    auto* form = static_cast<FormBindings*>(ctx.instance().userData());
    if (!form) throw fg::ScriptError("Dialogs require a running form.");
    auto pending = std::make_shared<Pending>();
    pending->second = pending->first.get_future();
    ctx.native() = pending;
    const auto weak = std::weak_ptr(pending);
    start(*form, [weak](T value) {
        if (auto state = weak.lock()) state->first.set_value(std::move(value));
    });
    ctx.waitThenResume([weak](double) {
        auto state = weak.lock();
        return !state || state->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    });
}

fg::NodeDef dialogNode(const char* id, const char* title, const char* doc) {
    fg::NodeDef node;
    node.id = id;
    node.title = title;
    node.category = "UI|Dialogs";
    node.doc = doc;
    node.waits = true;
    node.pins = {fg::execIn(), fg::dataIn("Title", "string")};
    return node;
}

void messageNode(fg::Registry& reg, bool question) {
    auto node = dialogNode(question ? "form.dialog.question" : "form.dialog.message",
        question ? "Ask Question" : "Show Message Box",
        "Waits for the user's choice. Closing the dialog or pressing Escape follows Cancelled.");
    node.keywords = "Message Box Modal Dialog Confirm Yes No";
    node.pins.push_back(fg::dataIn("Message", "string"));
    node.pins.push_back(fg::execOut(question ? "Yes" : "OK"));
    if (question) node.pins.push_back(fg::execOut("No"));
    node.pins.push_back(fg::execOut("Cancelled"));
    node.pins.push_back(fg::execOut("Failed"));
    node.pins.push_back(fg::dataOut("Accepted", "bool"));
    node.pins.push_back(fg::dataOut("Error", "string"));
    node.run = [question](fg::NodeCtx& c) {
        awaitDialog<Choice>(c, [&](FormBindings& form, auto done) {
            form.message(c.inString(0), c.inString(1), question, [done](auto index, std::string error) {
                done({index, std::move(error)});
            });
        }, [&](Choice choice) {
            const std::size_t cancel = question ? 2 : 1;
            c.out(0, choice.index == 0 && choice.error.empty());
            c.next(choice.error.empty() ? choice.index.value_or(cancel) : cancel + 1);
            c.out(1, std::move(choice.error));
        });
    };
    reg.addNode(std::move(node));
}

void fileNode(fg::Registry& reg, Kind kind, const char* id, const char* title) {
    const bool many = kind == Kind::OpenMany;
    auto node = dialogNode(id, title, "Waits for the system dialog. Location is an initial folder or a suggested save path.");
    node.keywords = "File Dialog Browse Choose Select Directory";
    node.pins.push_back(fg::dataIn("Location", "string"));
    if (kind != Kind::Folder) {
        auto extensions = fg::dataIn("Extensions", "string");
        extensions.doc = "Optional extensions separated by semicolons, for example png;jpg.";
        node.pins.push_back(std::move(extensions));
    }
    node.pins.push_back(fg::execOut("Selected"));
    node.pins.push_back(fg::execOut("Cancelled"));
    node.pins.push_back(fg::execOut("Failed"));
    node.pins.push_back(many ? fg::dataOut("Paths", "array<string>") : fg::dataOut("Path", "string"));
    node.pins.push_back(fg::dataOut("Error", "string"));
    node.run = [kind, many](fg::NodeCtx& c) {
        awaitDialog<Files>(c, [&](FormBindings& form, auto done) {
            glw::platform::FileDialogRequest request{.kind = kind, .title = c.inString(0), .location = c.inString(1)};
            if (kind != Kind::Folder && !c.inString(2).empty()) request.filters.push_back({c.inString(2), c.inString(2)});
            form.chooseFile(std::move(request), std::move(done));
        }, [&](Files result) {
            c.next(result.failed() ? 2 : result.files.empty() ? 1 : 0);
            if (many) {
                auto paths = std::make_shared<fg::ArrayData>();
                for (auto& path : result.files) paths->items.emplace_back(std::move(path));
                c.out(0, fg::Value(std::move(paths)));
            } else c.out(0, result.files.empty() ? std::string{} : std::move(result.files.front()));
            c.out(1, std::move(result.error));
        });
    };
    reg.addNode(std::move(node));
}
} // namespace

void registerDialogs(fg::Registry& reg) {
    auto window = reg.registerClass<FormInstance>("FormInstance", "UI|Forms");
    window.toString([](const FormInstance& target) { return target.name + (target.open ? "" : " (closed)"); });
    window.method("Is Open", [](const FormInstance& target) { return target.open.load(); }).pure()
        .describe("Whether this particular window is still open.");
    window.method("Send Message", [](FormInstance& target, std::string text) {
        if (target.open) target.send(std::move(text));
    }, {"Message"}).describe("Raises Message on this window only. Closed windows ignore messages.");
    window.method("Close Instance", [](FormInstance& target, int code) {
        if (target.open) target.close(code);
    }, {"Exit Code"}).describe("Closes only this window. Other copies of the same form remain open.");

    for (const bool modal : {false, true}) {
        auto linked = dialogNode(modal ? "form.dialog.custom" : "form.open", modal ? "Show Custom Dialog" : "Open Form",
            modal ? "Waits for OK or Cancel. Close Form accepts with code 0 and cancels otherwise."
                  : "Opens a non-modal window. Connect Instance to Send Message or Close Instance. Closed reports the instance and exit code.");
        linked.pins = {fg::execIn(), fg::dataIn("Form", "string"), fg::execOut(modal ? "Accepted" : "Opened")};
        if (modal) linked.pins.push_back(fg::execOut("Cancelled"));
        linked.pins.push_back(fg::execOut("Failed"));
        linked.pins.push_back(fg::dataOut("Error", "string"));
        if (!modal) linked.pins.push_back(fg::dataOut("Instance", "FormInstance"));
        linked.run = [modal](fg::NodeCtx& c) {
            awaitDialog<Choice>(c, [&](FormBindings& form, auto done) {
                if (!form.openForm) throw fg::ScriptError("Opening a form requires a window.");
                form.openForm(c.inString(0), modal, [done](auto index, std::string error, auto instance) {
                    done({index, std::move(error), std::move(instance)});
                });
            }, [&](Choice result) {
                c.next(!result.error.empty() ? (modal ? 2 : 1) : result.index == 0 ? 0 : 1);
                c.out(0, std::move(result.error));
                if (!modal) c.out(1, c.registry().wrap(std::move(result.instance)));
            });
        };
        reg.addNode(std::move(linked));
    }
    fg::NodeDef context;
    context.id = "form.item-context";
    context.title = "Get Item Context";
    context.category = "UI";
    context.pure = true;
    context.style = fg::NodeStyle::Pure;
    context.doc = "Read this item's text and saved state. Lists and trees supply Key, tables supply Row and Column.";
    context.pins = {fg::dataOut("Key", "string"), fg::dataOut("Text", "string"), fg::dataOut("Row", "int"),
                    fg::dataOut("Column", "string"), fg::dataOut("State", "string")};
    context.run = [](fg::NodeCtx& c) {
        auto* owner = static_cast<FormBindings*>(c.instance().userData());
        auto item = owner ? owner->item.lock() : Item{};
        c.out(0, item ? item->key : std::string{});
        c.out(1, item ? item->text : std::string{});
        c.out(2, item ? item->row.load() : std::int64_t(-1));
        c.out(3, item ? item->column : std::string{});
        c.out(4, item ? item->state : std::string{});
    };
    reg.addNode(std::move(context));
    fg::NodeDef state;
    state.id = "form.set-item-state";
    state.title = "Set Item State";
    state.category = "UI";
    state.doc = "Keep a string with this item while its form is off screen. Read it in Form Opened using Get Item Context.";
    state.pins = {fg::execIn(), fg::execOut(), fg::dataIn("State", "string")};
    state.run = [](fg::NodeCtx& c) {
        auto* owner = static_cast<FormBindings*>(c.instance().userData());
        if (auto item = owner ? owner->item.lock() : Item{}) item->state = c.inString(0);
        c.next(0);
    };
    reg.addNode(std::move(state));
    for (bool write : {false, true}) {
        fg::NodeDef field;
        field.id = write ? "form.set-item-field" : "form.get-item-field";
        field.title = write ? "Set Item Field" : "Get Item Field";
        field.category = "UI";
        field.pure = !write;
        field.style = write ? fg::NodeStyle::Function : fg::NodeStyle::Pure;
        field.typeParams.push_back({"T", {"bool", "int", "float", "string"}, "string"});
        if (write) {
            field.doc = "Store a named scalar in the current item until it is removed. Reusing the name replaces its value.";
            field.pins = {fg::execIn(), fg::execOut(), fg::dataIn("Name", "string"), fg::dataIn("Value", "T")};
        } else {
            field.doc = "Read a field saved by Set Item Field. Missing fields or type mismatches return Default and Found false.";
            field.pins = {fg::dataIn("Name", "string"), fg::dataIn("Default", "T"), fg::dataOut("Value", "T"),
                          fg::dataOut("Found", "bool")};
        }
        field.run = [write](fg::NodeCtx& c) {
            auto* owner = static_cast<FormBindings*>(c.instance().userData());
            auto entry = owner ? owner->item.lock() : Item{};
            auto name = c.inString(0);
            if (write) {
                if (!entry || name.empty()) c.error("Set Item Field needs an item form and a field name.");
                entry->fields[std::move(name)] = c.in(1);
                c.next(0);
            } else {
                const auto* value = &c.in(1);
                if (entry) {
                    auto it = entry->fields.find(name);
                    if (it != entry->fields.end() && it->second.kind() == value->kind()) value = &it->second;
                }
                c.out(0, *value);
                c.out(1, value != &c.in(1));
            }
        };
        reg.addNode(std::move(field));
    }
    fg::NodeDef send;
    send.id = "form.send-to-parent";
    send.title = "Send to Parent";
    send.category = "UI";
    send.doc = "Delivers a message from a user control or child window to its parent.";
    send.pins = {fg::execIn(), fg::execOut(), fg::dataIn("Message", "string")};
    send.run = [](fg::NodeCtx& c) {
        if (auto* bindings = static_cast<FormBindings*>(c.instance().userData()); bindings && bindings->sendToParent)
            bindings->sendToParent(c.inString(0));
        c.next(0);
    };
    reg.addNode(std::move(send));
    fg::NodeDef notify;
    notify.id = "form.notification";
    notify.title = "Show Notification";
    notify.category = "UI";
    notify.doc = "Shows a message without blocking the form. Zero milliseconds keeps it visible. An empty message clears it.";
    notify.pins = {fg::execIn(), fg::execOut(), fg::dataIn("Message", "string"), fg::dataIn("Milliseconds", "int", 3000)};
    notify.run = [](fg::NodeCtx& context) {
        auto* form = static_cast<FormBindings*>(context.instance().userData());
        if (!form || !form->notify) throw fg::ScriptError("Notifications require a running form.");
        form->notify(context.inString(0), context.in(1).toInt());
        context.next(0);
    };
    reg.addNode(std::move(notify));
    messageNode(reg, false);
    messageNode(reg, true);
    fileNode(reg, Kind::Open, "form.dialog.open", "Open File Dialog");
    fileNode(reg, Kind::OpenMany, "form.dialog.open-many", "Open Files Dialog");
    fileNode(reg, Kind::Save, "form.dialog.save", "Save File Dialog");
    fileNode(reg, Kind::Folder, "form.dialog.folder", "Select Folder Dialog");
}
} // namespace flowgui::controls
