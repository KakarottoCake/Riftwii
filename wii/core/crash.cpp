// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "crash.hpp"

#include <gccore.h>
#include <ogc/console.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/video.h>
#include <tuxedo/ppc/exception.h>
#include <unistd.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef RIFTWII_TEST_BUILD
#include "cardindoubt.hpp"
#endif
#include "console.hpp"
#include "d2xsd.hpp"
#include "guiscript.hpp"
#include "log.hpp"
#include "menu.h"
#include "plugins.hpp"
#include "restart.hpp"
#include "skin.hpp"
#include "tvshape.hpp"
#include "video.h"

namespace riftwii::wii {
namespace {

// Crashes this soon after a crash restart stop the loop: RiftWii then
// leaves to the Homebrew Channel instead.
constexpr u64 kCrashLoopSeconds = 30;
constexpr int kAutoRestartSeconds = 60;
constexpr unsigned kBacktraceFrames = 12;
constexpr std::size_t kCrashPluginRanges = 40;

struct CrashInfo {
    unsigned exid;
    u32 pc, lr, msr, cr, ctr, dar, dsisr;
    u32 gpr[32];
};

CrashInfo g_info;
volatile int g_crashing = 0;
CrashPhase g_phase = CrashPhase::Early;
u64 g_started = 0;
// The stack the crashed thread goes on with (CrashContinue): 64 KB in MEM2,
// taken at CrashInstall. It was 32 KB in MEM1 right above g_report, and
// the crash screen's printing, logging and controllers ran past it, over
// the end of the report (crash.txt garbled from R19 on, no stack line;
// a tester's crash screen hung at "Saving..."). The MEM1 one is only a
// fallback for a MEM2 that was full. It is pinned past the 16 MiB line
// with the other buffers nothing needs before main (wii/core/mem1tail.ld),
// which leaves .bss room under the line.
constexpr std::size_t kCrashStackBytes = 65536;
__attribute__((section(".mem1crash"), aligned(32))) u8 g_fallback_stack[0x4000];
u8* g_stack = nullptr;
std::size_t g_stack_bytes = 0;
char g_report[3072];

const char* ExceptionName(unsigned exid) {
    switch (exid) {
        case PPC_EXCPT_MCHK: return "machine check";
        case PPC_EXCPT_DSI: return "bad data address (DSI)";
        case PPC_EXCPT_ISI: return "bad code address (ISI)";
        case PPC_EXCPT_ALIGN: return "misaligned access";
        case PPC_EXCPT_UNDEF: return "illegal instruction";
        case PPC_EXCPT_FPU: return "floating point unavailable";
        case PPC_EXCPT_TRACE: return "trace";
        case PPC_EXCPT_PM: return "performance monitor";
        case PPC_EXCPT_BKPT: return "breakpoint";
        default: return "exception";
    }
}

bool Plausible(u32 address) {
    return (address & 3) == 0 && ((address >= 0x80000000 && address < 0x81800000) ||
                                  (address >= 0x90000000 && address < 0x94000000));
}

void Append(std::size_t& at, const char* format, ...) __attribute__((format(printf, 2, 3)));
void Append(std::size_t& at, const char* format, ...) {
    if (at >= sizeof(g_report)) return;
    va_list args;
    va_start(args, format);
    const int n = std::vsnprintf(g_report + at, sizeof(g_report) - at, format, args);
    va_end(args);
    if (n > 0) at += static_cast<std::size_t>(n);
}

void BuildReport() {
    std::size_t at = 0;
    const CrashInfo& c = g_info;
    // Plugins (wii/core/plugins.hpp) run from MEM2, where riftwii.elf has
    // no symbols: an address inside one is named "plugin <name> +0x..",
    // the offset to look up in that plugin's ELF
    // (build-plugins/<name>/<name>.elf, linked at 0).
    PluginRange plugins[kCrashPluginRanges];
    const std::size_t plugin_count = plugin::CrashRanges(plugins, kCrashPluginRanges);
    char where[64];
    Append(at, "RiftWii %s crashed: %s\n", RIFTWII_VERSION, ExceptionName(c.exid));
    Append(at, "PC %08X  LR %08X  MSR %08X  CR %08X  CTR %08X\n", c.pc, c.lr, c.msr, c.cr, c.ctr);
    if (plugin_describe_address(c.pc, plugins, plugin_count, where, sizeof(where))) Append(at, "PC is in %s\n", where);
    if (plugin_describe_address(c.lr, plugins, plugin_count, where, sizeof(where))) Append(at, "LR is in %s\n", where);
    if (c.exid == PPC_EXCPT_DSI) Append(at, "DAR %08X  DSISR %08X\n", c.dar, c.dsisr);
    for (int r = 0; r < 32; r += 4) {
        Append(at, "R%02d %08X  R%02d %08X  R%02d %08X  R%02d %08X\n", r, c.gpr[r], r + 1, c.gpr[r + 1], r + 2,
               c.gpr[r + 2], r + 3, c.gpr[r + 3]);
    }
    // The stack's saved return addresses: back chain at 0(sp), LR at 4(sp).
    Append(at, "Stack:");
    u32 sp = c.gpr[1];
    u32 returns[kBacktraceFrames];
    unsigned frames = 0;
    for (unsigned i = 0; i < kBacktraceFrames && Plausible(sp); ++i) {
        const u32 next = *reinterpret_cast<const u32*>(sp);
        if (!Plausible(next) || next <= sp) break;
        returns[frames] = *reinterpret_cast<const u32*>(next + 4);
        Append(at, " %08X", returns[frames]);
        ++frames;
        sp = next;
    }
    Append(at, "\n");
    for (unsigned i = 0; i < frames; ++i) {
        if (plugin_describe_address(returns[i], plugins, plugin_count, where, sizeof(where)))
            Append(at, "  %08X is in %s\n", returns[i], where);
    }
    if (plugin_count != 0) {
        char loaded[256];
        plugin::CrashSummary(loaded, sizeof(loaded));
        Append(at, "Plugins: %s\n", loaded);
    }
    Append(at, "IOS%d. The addresses are in this release's riftwii.elf.\n", IOS_GetVersion());
}

// Prints `text` with every line indented, clear of the TV's overscan.
void PrintIndented(const char* text) {
    while (*text != '\0') {
        const char* end = std::strchr(text, '\n');
        const int n = end ? static_cast<int>(end - text) : static_cast<int>(std::strlen(text));
        std::printf("   %.*s\n", n, text);
        text += n + (end ? 1 : 0);
    }
}

#ifdef RIFTWII_TEST_BUILD
// The report to the console's debug port, a line at a time: with the card held and no
// restart to carry it, the screen is the only other place it goes.
void ReportToDebugPort() {
    const char* text = g_report;
    while (*text != '\0') {
        const int n = static_cast<int>(std::strcspn(text, "\n"));
        SYS_Report("%.*s\n", n, text);
        text += n + (text[n] == '\n' ? 1 : 0);
    }
}
#endif

#ifdef RIFTWII_TEST_BUILD
// RiftWii's piece in IOS has the card, or what RiftWii wrote through it may have damaged the
// card: nothing is saved there then.
bool g_card_off_limits = false;
#endif

// Text straight onto the picture on screen, with no allocation (the
// crash may have happened inside malloc).
void ShowOnScreen() {
    if (g_phase == CrashPhase::Menu) {
        MenuHaltForCrash();
        void* xfb = Menu_CurrentXfb();
        const int width = Menu_XfbWidth();
        const int height = Menu_XfbHeight();
        CON_Init(xfb, 0, 0, width, height, width * VI_DISPLAY_PIX_SZ);
        VIDEO_SetNextFramebuffer(xfb);
        VIDEO_SetBlack(false);
        VIDEO_Flush();
        std::printf("\x1b[37m\x1b[44m\x1b[2J\x1b[2;0H");
    } else if (g_phase == CrashPhase::Console) {
        // The game's box may stand in for the log: the console first.
        ConsoleRevealForCrash();
        std::printf("\n\n");
    } else {
        return;  // no picture yet
    }
    PrintIndented("RiftWii stopped because of a bug. This report helps fix it:\n\n");
    PrintIndented(g_report);
#ifdef RIFTWII_TEST_BUILD
    if (g_card_off_limits) return;  // no picture to the card, nor a wait for libfat's lock
#endif
    if (g_phase == CrashPhase::Menu) GuiScriptCrashShot(Menu_CurrentXfb(), Menu_XfbWidth(), Menu_XfbHeight());
}

// The log and crash.txt, on a thread of their own: a crash in libogc's
// Bluetooth thread (a Balance Board connecting at start) left the card or
// the log locked, and the crash screen sat at "Saving..." for good, with
// nothing saved (a tester's photo was all there was).
volatile bool g_save_done = false;
bool g_saved = false;
// libfat and the log's formatting take more than 16 KB: a smaller stack ran
// over the report itself (just below it in memory). In MEM2, taken when
// the handler is installed (MEM1 has no 64 KB to spare).
constexpr std::size_t kSaveStackBytes = 65536;
u8* g_save_stack = nullptr;
constexpr unsigned kSaveWaitMs = 3000;

void* SaveReport(void*) {
#ifdef RIFTWII_TEST_BUILD
    // No log line and no crash.txt (CrashContinue has the piece's writes stopped too).
    if (g_card_off_limits) {
        g_save_done = true;
        return nullptr;
    }
#endif
    // The open log gets it line by line (logf takes 1 KB at a time).
    const char* line = g_report;
    while (*line != '\0') {
        const char* end = std::strchr(line, '\n');
        const std::size_t n = end ? static_cast<std::size_t>(end - line) : std::strlen(line);
        logf("%.*s\n", static_cast<int>(n), line);
        line += n + (end ? 1 : 0);
    }
    if (FILE* f = std::fopen("sd:/riftwii/crash.txt", "w")) {
        g_saved = std::fputs(g_report, f) >= 0;
        g_saved = std::fclose(f) == 0 && g_saved;
    }
    g_save_done = true;
    return nullptr;
}

[[noreturn]] void CrashContinue() {
#ifdef RIFTWII_TEST_BUILD
    // First of all: other threads run on while this screen waits, and may have the card
    // mounted for writes through RiftWii's piece in IOS. They fail from here on.
    const bool in_doubt = ios_piece_writes_in_doubt();
    stop_ios_piece_writes();
    g_card_off_limits = in_doubt || sd_held_by_ios_piece();
#endif
    LogEchoToScreen(false);
    BuildReport();
    ShowOnScreen();
    const bool loop = CurrentRestartNote().kind == RestartKind::Crashed &&
                      ticks_to_secs(gettime() - g_started) < kCrashLoopSeconds;
    bool saves = g_phase != CrashPhase::Early;
#ifdef RIFTWII_TEST_BUILD
    if (in_doubt) SayCardInDoubt();
    saves = saves && !g_card_off_limits;
#endif
    if (saves) PrintIndented("\nSaving this to sd:/riftwii/crash.txt...");
    // The restart note carries the registers too (no card needed): the
    // next start logs them, so a report has them even when saving hung.
    // Its first line is Home's notice.
    char summary[640];
    int len = std::snprintf(summary, sizeof(summary),
                            "RiftWii restarted after a crash (%s at %08X). Details: sd:/riftwii/crash.txt\n"
                            "%s PC %08X LR %08X DAR %08X ",
                            ExceptionName(g_info.exid), g_info.pc, RIFTWII_VERSION, g_info.pc, g_info.lr, g_info.dar);
    if (const char* stack = std::strstr(g_report, "Stack:")) {
        const char* end = std::strchr(stack, '\n');
        const int n = end ? static_cast<int>(end - stack) : static_cast<int>(std::strlen(stack));
        if (len > 0 && len < static_cast<int>(sizeof(summary)))
            len += std::snprintf(summary + len, sizeof(summary) - static_cast<std::size_t>(len), "%.*s", n, stack);
    }
    // A crash in a plugin: its name and offset reach the next start's log.
    if (const char* in_plugin = std::strstr(g_report, "PC is in plugin ")) {
        const char* end = std::strchr(in_plugin, '\n');
        const int n = end ? static_cast<int>(end - in_plugin) : static_cast<int>(std::strlen(in_plugin));
        if (len > 0 && len < static_cast<int>(sizeof(summary)))
            std::snprintf(summary + len, sizeof(summary) - static_cast<std::size_t>(len), " %.*s", n, in_plugin);
    }
    lwp_t saver = LWP_THREAD_NULL;
    if (g_save_stack == nullptr ||
        LWP_CreateThread(&saver, SaveReport, nullptr, g_save_stack, kSaveStackBytes, 60) < 0) {
        SaveReport(nullptr);
    } else {
        const u64 start = gettime();
        while (!g_save_done && diff_msec(start, gettime()) < kSaveWaitMs) usleep(20000);
    }
    const bool saved = g_save_done && g_saved;
    if (g_phase != CrashPhase::Early) {
        if (saved) {
            PrintIndented("Saved. To get help, send crash.txt and session.log from the\n"
                          "riftwii folder on your SD card (put the card in a PC or phone).\n");
        } else {
            PrintIndented("Not saved: no SD card could be written. To get help, send a\n"
                          "photo of this screen.\n");
        }
#ifdef RIFTWII_TEST_BUILD
        if (!loop && !CanRestart()) PrintIndented("RiftWii can't start again from here: press A to leave.");
        else
#endif
        PrintIndented(loop ? "It crashed again right after restarting: press A to leave."
                           : "A or RESET: start RiftWii again.\nHOME: leave to the Homebrew Channel.");
    }
#ifdef RIFTWII_TEST_BUILD
    if (!CanRestart()) ReportToDebugPort();
#endif
    const ExitChoice choice =
        g_phase == CrashPhase::Early ? ExitChoice::Restart : WaitForChoice(kAutoRestartSeconds, false);
    // A crash during a launch: put back what the launch changed first, as
    // neither way out returns to it.
    RunLaunchUndo();
    if (!loop && choice == ExitChoice::Restart) WarmRestart(RestartKind::Crashed, summary, false);
#ifdef RIFTWII_TEST_BUILD
    // Not std::exit: it writes out and closes every open file, and would wait for good for
    // libfat's lock if the crash was in the middle of a write.
    if (g_card_off_limits) {
        TvShapeRestoreForCrash();
        _exit(0);
    }
#endif
    std::exit(0);
}

// libogc's panic hook, in exception context: note the registers, then let
// the handler resume the crashed thread in CrashContinue on g_stack.
void RiftPanic(unsigned exid, PPCContext* ctx) {
    if (g_crashing) {
        for (;;) {
        }
    }
    g_crashing = 1;
    g_info.exid = exid;
    g_info.pc = ctx->pc;
    g_info.lr = ctx->lr;
    g_info.msr = ctx->msr;
    g_info.cr = ctx->cr;
    g_info.ctr = ctx->ctr;
    asm volatile("mfspr %0, 19" : "=r"(g_info.dar));
    asm volatile("mfspr %0, 18" : "=r"(g_info.dsisr));
    std::memcpy(g_info.gpr, ctx->gpr, sizeof(g_info.gpr));
    u32 sda2, sda;
    asm volatile("mr %0, 2" : "=r"(sda2));
    asm volatile("mr %0, 13" : "=r"(sda));
    u8* stack = g_stack ? g_stack : g_fallback_stack;
    const std::size_t bytes = g_stack ? g_stack_bytes : sizeof(g_fallback_stack);
    u32* top = reinterpret_cast<u32*>(stack + bytes - 16);
    top[0] = 0;  // the back chain ends here
    ctx->gpr[1] = reinterpret_cast<u32>(top);
    ctx->gpr[2] = sda2;
    ctx->gpr[13] = sda;
    ctx->lr = 0;
    ctx->pc = reinterpret_cast<u32>(&CrashContinue);
    ctx->msr |= 0x8000 | 0x30 | 0x2;  // EE, IR and DR, RI
}

}  // namespace

void CrashInstall() {
    g_started = gettime();
    if (g_save_stack == nullptr) g_save_stack = skin::Mem2Alloc(kSaveStackBytes, skin::Mem2Part::CrashRecorder);
    if (g_stack == nullptr) {
        g_stack = skin::Mem2Alloc(kCrashStackBytes, skin::Mem2Part::CrashRecorder);
        g_stack_bytes = g_stack ? kCrashStackBytes : 0;
    }
    PPCExcptCurPanicFn = RiftPanic;
}

void CrashSetPhase(CrashPhase phase) { g_phase = phase; }

}  // namespace riftwii::wii
