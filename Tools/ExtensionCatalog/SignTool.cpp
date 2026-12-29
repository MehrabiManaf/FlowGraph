// SPDX-License-Identifier: MIT
#include "Signing.hpp"
#include "ToolFiles.hpp"
#include <monocypher.h>
#include <array>
#include <iostream>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <termios.h>
#endif

namespace fs = std::filesystem;
namespace {
struct Password {
    std::array<char, 4096> bytes{};
    std::size_t length = 0;
    ~Password() { crypto_wipe(bytes.data(), bytes.size()); }
    std::string_view view() const { return {bytes.data(), length}; }

    void prompt(const char* label) {
        std::cerr << label << std::flush;
#ifdef _WIN32
        HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
        DWORD mode = 0;
        if (!GetConsoleMode(input, &mode) || !SetConsoleMode(input, (mode | ENABLE_LINE_INPUT) & ~ENABLE_ECHO_INPUT))
            throw std::runtime_error("Use an interactive terminal.");
        std::array<wchar_t, 1024> wide{};
        DWORD count = 0;
        const BOOL ok = ReadConsoleW(input, wide.data(), static_cast<DWORD>(wide.size()), &count, nullptr);
        SetConsoleMode(input, mode);
        if (ok && count > 1 && wide[count - 1] == L'\n') {
            while (count && (wide[count - 1] == L'\n' || wide[count - 1] == L'\r')) --count;
            length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), static_cast<int>(count),
                                         bytes.data(), static_cast<int>(bytes.size()), nullptr, nullptr);
        }
        crypto_wipe(wide.data(), sizeof(wide));
#else
        termios original{};
        if (tcgetattr(STDIN_FILENO, &original)) throw std::runtime_error("Use an interactive terminal.");
        auto hidden = original;
        hidden.c_lflag &= ~(ECHO | ISIG);
        hidden.c_lflag |= ICANON;
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &hidden)) throw std::runtime_error("Cannot hide input.");
        const auto count = ::read(STDIN_FILENO, bytes.data(), bytes.size());
        tcsetattr(STDIN_FILENO, TCSANOW, &original);
        if (count > 1 && bytes[count - 1] == '\n') length = static_cast<std::size_t>(count - 1);
#endif
        std::cerr << '\n';
        if (!length || view().find('\x03') != std::string_view::npos) throw std::runtime_error("Empty, cancelled or oversized input.");
    }
};
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    try {
        const auto action = argc > 1 ? fs::path(argv[1]).string() : "";
        fs::path pub;
        if (action == "keygen" && argc == 3) {
            const fs::path directory(argv[2]);
            if (fs::exists(directory)) throw std::runtime_error("Choose a new private directory.");
            Password first, again;
            first.prompt("New passphrase (at least 16 characters): ");
            again.prompt("Repeat passphrase: ");
            if (first.view() != again.view()) throw std::runtime_error("Passphrases differ.");
            signing::generate(directory, first.view());
            pub = directory / signing::publicFile;
            std::cout << "Keep catalog-private.fgkey and its backup offline. Export only catalog-key.bin.\n";
        } else if (action == "sign" && argc == 5) {
            const fs::path directory(argv[2]), file(argv[3]);
            if (fs::exists(file.parent_path() / "catalog.sig")) throw std::runtime_error("A signature already exists.");
            Password password;
            password.prompt("Passphrase: ");
            signing::sign(directory, file, fs::path(argv[4]).string(), password.view());
            pub = directory / signing::publicFile;
            std::cout << "Created catalog.sig beside catalog.json.\n";
        } else if (action == "verify" && argc == 5) {
            signing::verify(argv[2], argv[3], argv[4]);
            pub = argv[4];
            std::cout << "Verified catalog signature and header.\n";
        } else if (action == "fingerprint" && argc == 3) {
            pub = argv[2];
        } else {
            std::cerr << "Usage: fgext-sign keygen <new-key-directory>\n"
                         "       fgext-sign sign <key-directory> <catalog.json> <reviewed-sha256>\n"
                         "       fgext-sign verify <catalog.json> <catalog.sig> <catalog-key.bin>\n"
                         "       fgext-sign fingerprint <catalog-key.bin>\n";
            return 2;
        }
        const auto fingerprint = catalogtool::digest(signing::publicKey(pub));
        std::cout << "Public key SHA-256: " << fingerprint << '\n';
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
