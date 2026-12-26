// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Runs the structural IPC search on a game's main.dol (as dumped by the
// autorun's `dol` command) and prints what it finds: a check of the
// search on titles before they ever meet the runtime. Also the exception
// handler's (runtime/fault) and the way back's functions (runtime/pad). The
// controller hooks' own searches: tools/finderscan.cpp.
//   ipcscan <main.dol> [<main.dol> ...]
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

#include "programfile.hpp"
#include "riftwii/hbmsearch.hpp"
#include "riftwii/osrestart.hpp"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: ipcscan <main.dol>..." << std::endl;
        return 2;
    }
    int failures = 0;
    for (int i = 1; i < argc; ++i) {
        std::cout << argv[i] << ":" << std::endl;
        ProgramFile program;
        std::string error;
        if (!load_program(argv[i], program, error)) {
            std::cout << "  " << error << std::endl;
            ++failures;
            continue;
        }
        if (program.format != "DOL") std::cout << "  read as " << program.format << std::endl;
        const std::vector<riftwii::CodeRange>&text = program.text, &all = program.all;
        // A failed IPC search is reported and counted, and the finders below
        // still run: they don't depend on it.
        riftwii::IpcSymbols symbols;
        riftwii::IpcApi api;
        if (!riftwii::find_ipc_symbols(text, symbols, error)) {
            std::cout << "  " << error << std::endl;
            ++failures;
        } else {
            std::printf("  IOS_IoctlAsync 0x%08x (%u DI commands agree), IOS_IoctlvAsync 0x%08x\n",
                        symbols.ioctl_async, symbols.ioctl_async_commands, symbols.ioctlv_async);
            if (!riftwii::find_ipc_api(text, symbols, api, error)) {
                std::cout << "  " << error << std::endl;
                ++failures;
            } else {
                static const char* const names[8] = {"", "Open", "Close", "Read", "Write", "Seek", "Ioctl", "Ioctlv"};
                for (int c = 1; c <= 7; ++c) {
                    std::printf("  IOS_%-6s async 0x%08x  sync 0x%08x%s\n", names[c], api.async[c], api.sync[c],
                                api.async[c] == 0 || api.sync[c] == 0
                                    ? "  (a form the game never calls is not in its DOL)"
                                    : "");
                }
                std::printf("  their submit routine 0x%08x\n", api.submit);
            }
        }
        // The exception handler the crash record hooks (runtime/fault).
        std::uint32_t unhandled = 0;
        if (riftwii::find_unhandled_exception(text, all, unhandled, error)) {
            std::printf("  __OSUnhandledException 0x%08x\n", unhandled);
        } else {
            std::cout << "  __OSUnhandledException: " << error << std::endl;
            ++failures;
        }
        // The way back that a GameCube-pad combo in a Wii game takes (runtime/pad).
        std::uint32_t return_to_menu = 0;
        if (riftwii::find_os_return_to_menu(text, all, return_to_menu, error)) {
            std::printf("  OSReturnToMenu 0x%08x\n", return_to_menu);
        } else {
            std::cout << "  OSReturnToMenu: " << error << std::endl;
            ++failures;
        }
        std::printf("  OSSleepThread 0x%08x, OSSuspendThread 0x%08x\n", riftwii::find_os_sleep_thread(text),
                    riftwii::find_os_suspend_thread(text));
    }
    return failures == 0 ? 0 : 1;
}
