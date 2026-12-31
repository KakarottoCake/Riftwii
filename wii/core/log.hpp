// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// printf-style logging for the console/boot path: goes to the on-screen
// console (and the USB Gecko when one is attached, see ConsoleStart) and,
// while a log file is open, to the SD card as well. With Settings > USB
// Gecko log (wii/core/gecko.hpp) every line also reaches the USB Gecko,
// with the time it has in the file.
namespace riftwii::wii {

void LogOpen(const char* sd_path, bool append = false);
void LogClose();
// No more lines for the card, for good: called right before the game takes the
// console over, when a line kept for later would only touch heap memory that
// may already be the game's. The USB Gecko still gets every line.
void LogCardGone();
// Opens the last path again, appending: for code that must close the
// file around an unmount of the card.
void LogReopen();
// One message, up to 1023 bytes. Only printable text comes out (a control
// byte in an argument becomes '?'), and it stays one line whatever its
// arguments hold: only the format's own line breaks count. So a format with
// a line break before its end must quote nothing from outside RiftWii.
void logf(const char* format, ...) __attribute__((format(printf, 1, 2)));
// Text RiftWii made itself, with a line break after each of its lines.
void LogLines(const char* lines);
// Whether logf also prints to the text console. ConsoleStart turns it on;
// it is off during the GUI, where lines go to the SD log only.
void LogEchoToScreen(bool on);
// From now on (a launch), the last few KB of what logf prints, or would
// print with the echo off, are kept: the launch screen can show the
// game's box instead of its log, and its log window is cleared when it
// is drawn again (after the missing-files question). LogPrintHeld puts
// those lines back. Drops what was kept before.
void LogKeepScreen();
// Prints what LogKeepScreen kept to the console; keeps it for next time.
void LogPrintHeld();
bool LogEchoesToScreen();
// Every line is written to the card as it is logged (about 9 ms each on a
// Wii's SD card), so a hang leaves the line before it. Lines that only
// report, with nothing between them that could hang, are held back while a
// LogBatch lives and reach the card together when the last one ends.
class LogBatch {
public:
    LogBatch();
    ~LogBatch();
    LogBatch(const LogBatch&) = delete;
    LogBatch& operator=(const LogBatch&) = delete;
};
// Writes what a LogBatch held back to the card now: before a step inside
// the batch that could hang.
void LogSync();

}  // namespace riftwii::wii
