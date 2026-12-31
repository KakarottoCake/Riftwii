// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Log messages as printable text on one line (riftwii/logtext.hpp).
#include "riftwii/logtext.hpp"

#include <cstdarg>
#include <iostream>
#include <string>
#include <vector>

static int g_failures = 0;
#define EXPECT_EQ(a, b) do { if (!((a) == (b))) { std::cerr << "FAILED: " #a " == " #b " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_TRUE(cond) EXPECT_EQ(static_cast<bool>(cond), true)

namespace {

// A message as logf makes it, in a buffer of `room` bytes with a guard byte
// after it.
__attribute__((format(printf, 2, 3))) std::string message(std::size_t room, const char* format, ...) {
    std::vector<char> out(room + 1, '#');
    va_list args;
    va_start(args, format);
    const std::size_t length = riftwii::format_log_text(out.data(), room, format, args);
    va_end(args);
    EXPECT_TRUE(length < room);
    EXPECT_EQ(out[length], '\0');
    EXPECT_EQ(out[room], '#');
    return std::string(out.data(), length);
}

std::string cleaned(std::string text, bool several_lines) {
    text.resize(riftwii::clean_log_text(&text[0], text.size(), several_lines));
    return text;
}

void test_control_bytes() {
    EXPECT_EQ(message(256, "Pack: %s\n", "plain name"), "Pack: plain name\n");
    EXPECT_EQ(message(256, "Pack: %s\n", "a\x1b" "b"), "Pack: a?b\n");
    EXPECT_EQ(message(256, "Pack: %s\n", "a\x1b[2;5Hb"), "Pack: a?[2;5Hb\n");
    EXPECT_EQ(message(256, "Pack: %s\n", "a\x7f\x01\b\fb"), "Pack: a????b\n");
    EXPECT_EQ(message(256, "Byte %c.\n", 0), "Byte ?.\n");
    EXPECT_EQ(message(256, "Pack: %s\n", "one\rtwo"), "Pack: one?two\n");
    EXPECT_EQ(message(256, "Pack:\t%s\n", "a\tb"), "Pack:\ta\tb\n");
    // Every byte there is: only the control bytes change.
    for (int value = 0; value < 256; ++value) {
        const char byte = static_cast<char>(value);
        const bool control = value < 0x20 || value == 0x7f;
        const std::string text = std::string("a") + byte + "b";
        const char expected = value == '\t' ? '\t' : value == '\n' ? ' ' : control ? '?' : byte;
        EXPECT_EQ(cleaned(text, false), std::string("a") + expected + "b");
        EXPECT_EQ(riftwii::is_control_byte(byte), control);
        EXPECT_EQ(riftwii::has_control_bytes(text), control);
    }
}

void test_utf8() {
    const char* const name = "Pok\xC3\xA9mon \xE3\x82\xBC\xE3\x83\xAB\xE3\x83\x80 \xF0\x9F\x8E\xAE";
    EXPECT_EQ(message(256, "%s\n", name), std::string(name) + "\n");
}

void test_lines() {
    // A line break in an argument starts no line of its own.
    EXPECT_EQ(message(256, "Pack: %s\n", "x\n[     9.999] y"), "Pack: x [     9.999] y\n");
    EXPECT_EQ(message(256, "Pack: %s\n", "x\n"), "Pack: x\n");
    EXPECT_EQ(message(256, "%s", "x\r\n"), "x\n");
    EXPECT_EQ(message(256, "%s", "x\r"), "x?");
    EXPECT_EQ(message(256, "no line end"), "no line end");
    EXPECT_EQ(message(256, "%s", ""), "");
    EXPECT_EQ(message(256, "\n"), "\n");
    // A message written on several lines keeps them.
    EXPECT_EQ(message(256, "\nfirst\nsecond\x1b\n"), "\nfirst\nsecond?\n");
    EXPECT_EQ(cleaned("one\ntwo\x1b\n", true), "one\ntwo?\n");
}

void test_cut() {
    // Cut inside a cursor sequence: what is left of it is printable, and the
    // line still ends.
    EXPECT_EQ(message(8, "%s\n", "abc\x1b[12;34Hrest"), "abc?[1\n");
    EXPECT_EQ(message(5, "%s\n", "abc\x1b[12;34Hrest"), "abc\n");
    EXPECT_EQ(message(6, "%s", "abc\x1b[12;34Hrest"), "abc?[");
    // Exactly full, and one byte over.
    EXPECT_EQ(message(8, "%s\n", "123456"), "123456\n");
    EXPECT_EQ(message(8, "%s\n", "1234567"), "123456\n");
    // Cut inside a UTF-8 character: no byte of it is changed.
    EXPECT_EQ(message(4, "%s", "ab\xC3\xA9"), "ab\xC3");
    EXPECT_EQ(message(2, "%s\n", "long"), "\n");
}

void test_one_line() {
    std::string text = "a\nb\rc\td\x1b" "e\x7f\xC3\xA9";
    riftwii::make_one_line(text);
    EXPECT_EQ(text, "a b c d?e?\xC3\xA9");
    EXPECT_TRUE(!riftwii::has_control_bytes(text));
}

}  // namespace

int main() {
    test_control_bytes();
    test_utf8();
    test_lines();
    test_cut();
    test_one_line();
    if (g_failures == 0) {
        std::cout << "ALL LOG TEXT TESTS PASSED" << std::endl;
        return 0;
    }
    std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
    return 1;
}
