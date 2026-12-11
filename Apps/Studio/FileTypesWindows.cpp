// SPDX-License-Identifier: GPL-3.0-only
#include "FileTypesWindows.hpp"
#include "Branding/Icons.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>

#include <iterator>
#include <string>
#include <system_error>

namespace flowstudio {
namespace {
struct FileType {
    const wchar_t* extension;
    const wchar_t* progId;
    const wchar_t* description;
    int icon;
};

constexpr FileType script{L".flow", L"FlowGraph.Script", L"FlowGraph Script", IDI_FLOW_SCRIPT};
constexpr FileType form{L".flowui", L"FlowGraph.Form", L"FlowGUI Form", IDI_FLOW_FORM};
constexpr auto classes = L"Software\\Classes\\";

void check(LSTATUS status) {
    if (status != ERROR_SUCCESS)
        throw std::system_error(static_cast<int>(status), std::system_category(), "FlowStudio file registration");
}

bool missing(LSTATUS status) {
    return status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
}

void setValue(const std::wstring& key, const wchar_t* name, const std::wstring& value) {
    check(RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(),
                          static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))));
}

std::wstring defaultValue(const std::wstring& key) {
    DWORD bytes = 0;
    const auto status = RegGetValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, nullptr, &bytes);
    if (missing(status)) return {};
    check(status);
    std::wstring value(bytes / sizeof(wchar_t), L'\0');
    check(RegGetValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, value.data(), &bytes));
    value.resize(bytes / sizeof(wchar_t) - 1);
    return value;
}

void updateType(const FileType& type, const std::wstring& executable, bool install) {
    const auto id = classes + std::wstring(type.progId);
    const auto candidates = classes + std::wstring(type.extension) + L"\\OpenWithProgids";
    const auto open = id + L"\\shell\\open\\command";
    const auto command = executable + L" -- \"%1\"";
    if (install) {
        setValue(id, nullptr, type.description);
        setValue(id + L"\\DefaultIcon", nullptr, executable + L",-" + std::to_wstring(type.icon));
        setValue(open, nullptr, command);
        setValue(candidates, type.progId, L"");
        return;
    }
    // Another copy of the archive may have taken over this registration.
    if (defaultValue(open) != command) return;
    const auto candidate = RegDeleteKeyValueW(HKEY_CURRENT_USER, candidates.c_str(), type.progId);
    if (!missing(candidate)) check(candidate);
    const auto tree = RegDeleteTreeW(HKEY_CURRENT_USER, id.c_str());
    if (!missing(tree)) check(tree);
}
}

void updateFileTypes(bool install, bool formsAvailable) {
    wchar_t path[32768];
    const DWORD size = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    if (size == 0 || size == std::size(path))
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "FlowStudio executable path");
    const auto executable = L"\"" + std::wstring(path, size) + L"\"";
    updateType(script, executable, install);
    if (formsAvailable) updateType(form, executable, install);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}
}
