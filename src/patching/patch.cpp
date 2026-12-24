// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/patch.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/logtext.hpp"
#include "riftwii/mempatch.hpp"
#include "riftwii/reservedfolders.hpp"
#include <pugixml.hpp>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>
#include <vector>
#include <map>
namespace riftwii {
namespace {
constexpr std::size_t kMaxXml = kMaxPackageXml;
constexpr std::size_t kMaxString = 4096;
// Hex payloads (memory value/original) carry binary data as hex text, two
// characters per byte. The budget matches the runtime's 1 MiB memory value
// cap; the 1 MiB XML cap bounds the total anyway. Names and paths stay at
// kMaxString: only these two attributes are exempted in CheckAttrLengths.
constexpr std::size_t kMaxHexChars = kMaxMemoryValueBytes * 2;
constexpr std::size_t kMaxNodes = 8192;
// What a package may grow to once its macros are cloned and a repeated
// patch id names all its definitions: patch references across all choices.
// A track-slot pack (32 slots of a few hundred tracks) needs about 10,000;
// a crafted 200 KB XML used to reach 2.4 GB.
constexpr std::size_t kMaxReferences = 100000;
// The duplicate-attribute check compares each attribute with the ones
// before it on its element: with the first 64 only (real elements have a
// dozen at most), so 50,000 attributes on one element cost no more than
// 64 comparisons each instead of 50,000.
constexpr std::size_t kMaxAttributes = 64;
constexpr std::size_t kMaxWarnings = 64;
constexpr int kMaxDepth = 16;

// About what a value takes on the heap, for the RoomBudget of a step that
// copies many of them (macro clones, resolved references, a launch plan).
std::size_t HeapBytes(const std::string& s) {
    return sizeof(std::string) + s.size() + 1;
}
std::size_t HeapBytes(const std::vector<Param>& params) {
    std::size_t bytes = sizeof(params);
    for (const Param& p : params) bytes += HeapBytes(p.name) + HeapBytes(p.value);
    return bytes;
}
std::size_t HeapBytes(const Choice& c) {
    std::size_t bytes = sizeof(Choice) + HeapBytes(c.name) + HeapBytes(c.params);
    for (const std::string& id : c.patches) bytes += HeapBytes(id);
    for (const std::vector<Param>& params : c.patch_params) bytes += HeapBytes(params);
    return bytes;
}
std::size_t HeapBytes(const Option& o) {
    std::size_t bytes = sizeof(Option) + HeapBytes(o.section) + HeapBytes(o.id) + HeapBytes(o.name) +
                        HeapBytes(o.config_id) + HeapBytes(o.params);
    for (const Choice& c : o.choices) bytes += HeapBytes(c);
    return bytes;
}

bool IsControl(unsigned char c) {
    return c < 0x20 || c == 0x7F;
}
bool HasControlChars(const std::string& s) {
    for (unsigned char c : s) {
        if (IsControl(c)) return true;
    }
    return false;
}
// Characters that can never appear in a resolved SD or disc path. Braces and
// '$' are excluded here because {$name} placeholders must be substituted
// before a path is used; see substitute_params().
bool HasBadPathChars(const std::string& s) {
    for (unsigned char c : s) {
        if (c == ':' || c == '\\' || c == '{' || c == '}' || c == '$' || IsControl(c)) {
            return true;
        }
    }
    return false;
}
bool HasPlaceholder(const std::string& s) {
    return s.find("{$") != std::string::npos;
}
bool IsAlnumUpper(const std::string& s) {
    if (s.empty()) return false;
    for (char ch : s) {
        bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
        if (!ok) return false;
    }
    return true;
}
bool ParseU64(const std::string& s, std::uint64_t& out) {
    if (s.empty()) return false;
    if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        if (s.size() == 2) return false;
        if (s.size() > 18) return false;
        std::uint64_t v = 0;
        for (std::size_t i = 2; i < s.size(); ++i) {
            char c = s[i];
            unsigned digit = 0;
            if (c >= '0' && c <= '9') digit = static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') digit = static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') digit = static_cast<unsigned>(c - 'A' + 10);
            else return false;
            if (v > (std::numeric_limits<std::uint64_t>::max() - digit) / 16) return false;
            v = v * 16 + digit;
        }
        out = v;
        return true;
    }
    if (s.size() > 20) return false;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
    }
    std::uint64_t v = 0;
    for (char c : s) {
        unsigned digit = static_cast<unsigned>(c - '0');
        if (v > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) return false;
        v = v * 10 + digit;
    }
    out = v;
    return true;
}
bool SameNoCase(const std::string& a, const char* b) {
    std::size_t i = 0;
    for (; i < a.size() && b[i] != '\0'; ++i) {
        char x = a[i];
        if (x >= 'A' && x <= 'Z') x = static_cast<char>(x - 'A' + 'a');
        if (x != b[i]) return false;
    }
    return i == a.size() && b[i] == '\0';
}
// Riivolution reads "yes" and "true", in any case, as yes and every other
// value as no. `known` is false for a value that is neither yes/true nor
// no/false, so the caller can say how it was read.
bool ParseBool(const std::string& s, bool& out, bool& known) {
    out = SameNoCase(s, "yes") || SameNoCase(s, "true");
    known = out || SameNoCase(s, "no") || SameNoCase(s, "false");
    return true;
}
// Hex string: optional 0x prefix, hex digits, at least one byte. An odd
// last digit is left out (`odd` is set), as Riivolution counts whole bytes.
bool IsHexDigit(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
bool ParseHex(const std::string& s, std::vector<std::uint8_t>& out, bool& odd) {
    std::size_t start = 0;
    if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) start = 2;
    const std::size_t digits = s.size() - start;
    odd = (digits % 2) != 0;
    if (odd && !IsHexDigit(s.back())) return false;
    if (digits < 2) return false;
    const std::size_t end = s.size() - (odd ? 1 : 0);
    std::vector<std::uint8_t> bytes;
    // Checked: with no exceptions a failed reserve would end the program.
    // False with the thread's OutOfMemoryScope set (ReadHex tells it apart).
    if (!try_reserve(bytes, digits / 2)) return false;
    for (std::size_t i = start; i < end; i += 2) {
        unsigned v = 0;
        for (std::size_t k = 0; k < 2; ++k) {
            char c = s[i + k];
            unsigned digit = 0;
            if (c >= '0' && c <= '9') digit = static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') digit = static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') digit = static_cast<unsigned>(c - 'A' + 10);
            else return false;
            v = v * 16 + digit;
        }
        bytes.push_back(static_cast<std::uint8_t>(v));
    }
    out = std::move(bytes);
    return true;
}
bool IsWhitespaceOnly(const char* s) {
    if (s == nullptr) return true;
    for (const char* p = s; *p != '\0'; ++p) {
        unsigned char c = static_cast<unsigned char>(*p);
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') return false;
    }
    return true;
}
bool HasDoctype(const std::string& xml) {
    std::size_t n = xml.size();
    std::size_t i = 0;
    while (i < n) {
        if (xml.compare(i, 4, "<!--") == 0) {
            std::size_t e = xml.find("-->", i + 4);
            if (e == std::string::npos) return true;
            i = e + 3;
            continue;
        }
        if (xml.compare(i, 9, "<![CDATA[") == 0) {
            std::size_t e = xml.find("]]>", i + 9);
            if (e == std::string::npos) return true;
            i = e + 3;
            continue;
        }
        if (i + 9 <= n) {
            const char* needle = "<!doctype";
            bool hit = true;
            for (std::size_t k = 0; k < 9; ++k) {
                char a = xml[i + k];
                char b = needle[k];
                if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
                if (a != b) { hit = false; break; }
            }
            if (hit) return true;
        }
        ++i;
    }
    return false;
}
// Rejects processing instructions except a single leading XML declaration
// (optionally preceded by a UTF-8 BOM and whitespace), which every published
// patch file carries.
bool HasForbiddenPi(const std::string& xml, std::string& error) {
    std::size_t n = xml.size();
    std::size_t i = 0;
    if (n >= 3 && static_cast<unsigned char>(xml[0]) == 0xEF &&
        static_cast<unsigned char>(xml[1]) == 0xBB && static_cast<unsigned char>(xml[2]) == 0xBF) {
        i = 3;
    }
    while (i < n && (xml[i] == ' ' || xml[i] == '\t' || xml[i] == '\n' || xml[i] == '\r')) ++i;
    if (xml.compare(i, 5, "<?xml") == 0 && i + 5 < n &&
        (xml[i + 5] == ' ' || xml[i + 5] == '\t' || xml[i + 5] == '\n' || xml[i + 5] == '\r')) {
        std::size_t e = xml.find("?>", i + 5);
        if (e == std::string::npos) {
            error = "unterminated xml declaration";
            return true;
        }
        i = e + 2;
    }
    while (i < n) {
        if (xml.compare(i, 4, "<!--") == 0) {
            std::size_t e = xml.find("-->", i + 4);
            if (e == std::string::npos) {
                error = "unterminated comment";
                return true;
            }
            i = e + 3;
            continue;
        }
        if (xml.compare(i, 9, "<![CDATA[") == 0) {
            std::size_t e = xml.find("]]>", i + 9);
            if (e == std::string::npos) {
                error = "unterminated CDATA";
                return true;
            }
            i = e + 3;
            continue;
        }
        if (i + 2 <= n && xml[i] == '<' && xml[i + 1] == '?') {
            error = "processing instruction not allowed";
            return true;
        }
        ++i;
    }
    return false;
}
bool CheckDuplicateAttrs(const std::string& xml, std::string& error) {
    std::size_t n = xml.size();
    std::size_t i = 0;
    while (i < n) {
        if (xml[i] != '<') { ++i; continue; }
        if (i + 4 <= n && xml.compare(i, 4, "<!--") == 0) {
            std::size_t e = xml.find("-->", i + 4);
            if (e == std::string::npos) return true;
            i = e + 3;
            continue;
        }
        if (i + 9 <= n && xml.compare(i, 9, "<![CDATA[") == 0) {
            std::size_t e = xml.find("]]>", i + 9);
            if (e == std::string::npos) return true;
            i = e + 3;
            continue;
        }
        if (i + 2 <= n && xml[i + 1] == '?') {
            std::size_t e = xml.find("?>", i + 2);
            if (e == std::string::npos) return true;
            i = e + 2;
            continue;
        }
        if (i + 2 <= n && xml[i + 1] == '!') {
            std::size_t j = i + 2;
            char q = 0;
            while (j < n) {
                char c = xml[j];
                if (q != 0) {
                    if (c == q) q = 0;
                } else {
                    if (c == '"' || c == '\'') q = c;
                    else if (c == '>') break;
                }
                ++j;
            }
            if (j >= n) return true;
            i = j + 1;
            continue;
        }
        std::size_t j = i + 1;
        char q = 0;
        while (j < n) {
            char c = xml[j];
            if (q != 0) {
                if (c == q) q = 0;
            } else {
                if (c == '"' || c == '\'') q = c;
                else if (c == '>') break;
            }
            ++j;
        }
        if (j >= n) return true;
        std::string inner = xml.substr(i + 1, j - i - 1);
        i = j + 1;
        std::size_t m = inner.size();
        std::size_t p = 0;
        while (p < m && (inner[p] == ' ' || inner[p] == '\t' || inner[p] == '\n' || inner[p] == '\r')) ++p;
        if (p < m && inner[p] == '/') continue;
        std::size_t ns = p;
        while (p < m && inner[p] != ' ' && inner[p] != '\t' && inner[p] != '\n' && inner[p] != '\r' && inner[p] != '/' && inner[p] != '>') ++p;
        std::string tag = inner.substr(ns, p - ns);
        if (tag.empty()) continue;
        if (!tag.empty() && tag[0] == '/') continue;
        std::vector<std::string> names;
        while (p < m) {
            while (p < m && (inner[p] == ' ' || inner[p] == '\t' || inner[p] == '\n' || inner[p] == '\r')) ++p;
            if (p >= m) break;
            if (inner[p] == '/') { ++p; continue; }
            std::size_t an_s = p;
            while (p < m && inner[p] != '=' && inner[p] != ' ' && inner[p] != '\t' && inner[p] != '\n' && inner[p] != '\r' && inner[p] != '/' && inner[p] != '>') ++p;
            std::string aname = inner.substr(an_s, p - an_s);
            if (aname.empty()) { ++p; continue; }
            std::size_t t = p;
            while (t < m && (inner[t] == ' ' || inner[t] == '\t' || inner[t] == '\n' || inner[t] == '\r')) ++t;
            if (t >= m || inner[t] != '=') continue;
            p = t + 1;
            while (p < m && (inner[p] == ' ' || inner[p] == '\t' || inner[p] == '\n' || inner[p] == '\r')) ++p;
            if (p >= m) break;
            char qq = inner[p];
            if (qq != '"' && qq != '\'') break;
            ++p;
            while (p < m && inner[p] != qq) ++p;
            if (p < m) ++p;
            for (const auto& e : names) {
                if (e == aname) {
                    error = "duplicate attribute '" + aname + "' in element '" + tag + "'";
                    return false;
                }
            }
            if (names.size() < kMaxAttributes) names.push_back(aname);
        }
    }
    return true;
}
// Splits on '/' and reports a "." or ".." segment. A name such as "a..b" is
// fine; only whole segments are traversal.
bool HasDotSegment(const std::string& path) {
    std::size_t start = 0;
    while (start <= path.size()) {
        std::size_t end = path.find('/', start);
        if (end == std::string::npos) end = path.size();
        std::size_t len = end - start;
        if (len == 1 && path[start] == '.') return true;
        if (len == 2 && path[start] == '.' && path[start + 1] == '.') return true;
        start = end + 1;
    }
    return false;
}
// Riivolution resolves disc paths component by component, so "/a//b" and
// "/Stage/" name the same thing as "/a/b" and "/Stage". Runs of '/' are
// collapsed and a trailing one dropped (the root stays "/").
std::string TidyDiscPath(std::string path) {
    std::string out;
    out.reserve(path.size());
    for (char c : path) {
        if (c == '/' && !out.empty() && out.back() == '/') continue;
        out += c;
    }
    if (out.size() > 1 && out.back() == '/') out.pop_back();
    return out;
}
// Structural rules for a disc path or bare name. `is_name` reports the bare
// form. When `full` is false (parse time) a string carrying placeholders is
// only checked for length and control characters; the rest waits until the
// planner has substituted them.
bool CheckDiscPath(const std::string& disc, bool allow_empty, bool full, bool& is_name,
                   std::string& error) {
    is_name = false;
    if (disc.size() > kMaxString) { error = "disc path too long"; return false; }
    if (HasControlChars(disc)) { error = "invalid disc path"; return false; }
    if (disc.empty()) {
        if (allow_empty) return true;
        error = "disc path empty";
        return false;
    }
    if (!full && HasPlaceholder(disc)) return true;
    if (HasBadPathChars(disc)) { error = "invalid disc path '" + disc + "'"; return false; }
    if (disc[0] == '/') {
        if (disc.find("//") != std::string::npos) { error = "disc path has empty segment '" + disc + "'"; return false; }
        if (disc.size() > 1 && disc.back() == '/') { error = "disc path must not end with '/' ('" + disc + "')"; return false; }
        if (HasDotSegment(disc)) { error = "disc path traversal not allowed '" + disc + "'"; return false; }
        if (disc.size() == 1 && !allow_empty) { error = "disc path names the root"; return false; }
        return true;
    }
    if (disc.find('/') != std::string::npos) {
        error = "disc path must be absolute or a bare name '" + disc + "'";
        return false;
    }
    if (disc == "." || disc == "..") { error = "invalid disc name '" + disc + "'"; return false; }
    is_name = true;
    return true;
}
struct Ctx {
    Package& pkg;
    std::size_t nodes = 1;
    struct PendingMacro {
        std::string section;
        std::string name;
        std::string id;
        std::vector<Param> params;
    };
    std::vector<PendingMacro> macros;
    // Set when a resource limit (depth, node budget, string length) is hit:
    // those stop the parse. Anything else malformed only drops the element
    // it is in (see Recover), as Riivolution drops what it cannot read.
    bool fatal = false;
    // A second <patch> with an id already defined is kept under a hidden
    // alias; every reference to the id then selects all of them.
    std::map<std::string, std::vector<std::string>> aliases;
    // A <dlc> met anywhere but in a <patch> (a <choice>, an <option>, a
    // <section>...): the parse fails at its end, as for one under <wiidisc>.
    bool stray_dlc = false;
};
// Most warnings quote the pack's own text, which may hold line breaks and
// control bytes: each warning is one printable line.
void Warn(Ctx& ctx, const std::string& message) {
    if (ctx.pkg.warnings.size() < kMaxWarnings) {
        ctx.pkg.warnings.push_back(message);
        make_one_line(ctx.pkg.warnings.back());
    } else if (ctx.pkg.warnings.size() == kMaxWarnings) {
        ctx.pkg.warnings.push_back("further warnings suppressed");
    }
}
// Riivolution reads every attribute through one accessor that drops the
// value when it is the empty string, so `foo=""` behaves exactly like an
// omitted `foo` for the whole format: optional attributes keep their
// default, inherited ones keep the inherited value, and required ones are
// reported as missing. Matching that here keeps XMLs written against
// Riivolution loadable instead of failing on a per-attribute check.
// A malformed element is dropped with a warning naming it and the reason;
// the rest of the package still loads. Returns false (stop) only after a
// resource limit.
bool Recover(Ctx& ctx, const std::string& what, std::string& error) {
    if (ctx.fatal) return false;
    Warn(ctx, "ignoring " + what + ": " + error);
    error.clear();
    return true;
}
bool AttrPresent(pugi::xml_node node, const char* name) {
    pugi::xml_attribute a = node.attribute(name);
    return a && a.as_string()[0] != '\0';
}
// RiftWii's own attributes go by `riftwii-controllers` and `riftwii-layout`;
// packs written before that said `riftwii-gc-controllers` and
// `riftwii-gc-layout`, which still work. The name the element uses, the new
// one when it has both; nullptr when it has neither.
const char* RiftAttrName(pugi::xml_node node, const char* name, const char* old_name) {
    if (AttrPresent(node, name)) return name;
    if (AttrPresent(node, old_name)) return old_name;
    return nullptr;
}

std::string AttrValue(pugi::xml_node node, const char* name) {
    return std::string(node.attribute(name).as_string());
}
bool CheckAttrLengths(pugi::xml_node node, const std::string& label, std::string& error) {
    for (auto a : node.attributes()) {
        std::string an = a.name();
        // Memory hex payloads are budgeted by character count in ReadHex and
        // by byte count in ParseMemoryNode, not by the name/path cap.
        if (label == "memory" && (an == "value" || an == "original")) continue;
        std::string v = a.as_string();
        if (v.size() > kMaxString) {
            error = std::string("string too long in attribute '") + a.name() + "'";
            return false;
        }
        if (an.size() > kMaxString) {
            error = "attribute name too long";
            return false;
        }
    }
    return true;
}
bool CheckNoText(pugi::xml_node node, std::string& error) {
    for (auto c : node.children()) {
        auto t = c.type();
        if (t == pugi::node_pcdata || t == pugi::node_cdata) {
            std::string v = c.value();
            if (v.size() > kMaxString) {
                error = "string too long";
                return false;
            }
            if (!IsWhitespaceOnly(c.value())) {
                error = std::string("unexpected text in element '") + node.name() + "'";
                return false;
            }
        } else if (t == pugi::node_pi || t == pugi::node_doctype || t == pugi::node_declaration) {
            error = "processing instruction or doctype not allowed";
            return false;
        }
    }
    return true;
}
// Common entry checks for every element: depth, node budget, attribute
// lengths, no text content, and a warning for each attribute outside
// `allowed` (nullptr-terminated). Unknown attributes are ignored, not fatal.
bool EnterElement(pugi::xml_node n, Ctx& ctx, int depth, const char* const* allowed,
                  const std::string& label, std::string& error) {
    if (depth > kMaxDepth) { error = "depth exceeded"; ctx.fatal = true; return false; }
    if (++ctx.nodes > kMaxNodes) { error = "too many nodes"; ctx.fatal = true; return false; }
    if (!CheckAttrLengths(n, label, error)) { ctx.fatal = true; return false; }
    {
        std::string text_error;
        if (!CheckNoText(n, text_error)) {
            if (text_error == "string too long") { error = text_error; ctx.fatal = true; return false; }
            Warn(ctx, label + ": " + text_error + " ignored");
        }
    }
    for (auto a : n.attributes()) {
        std::string an = a.name();
        bool ok = false;
        for (const char* const* p = allowed; *p != nullptr; ++p) {
            if (an == *p) { ok = true; break; }
        }
        if (!ok) Warn(ctx, label + ": ignoring unknown attribute '" + an + "'");
    }
    return true;
}
void WarnUnknownChild(Ctx& ctx, const std::string& label, pugi::xml_node child) {
    // An unsupported element's subtree is skipped whole, so a <dlc> inside
    // it is outside any <patch> too: it is looked for there as well.
    const auto is_dlc = [](pugi::xml_node n) {
        return n.type() == pugi::node_element && std::string(n.name()) == "dlc";
    };
    if (is_dlc(child) || child.find_node(is_dlc)) ctx.stray_dlc = true;
    Warn(ctx, label + ": ignoring unsupported element '" + child.name() + "'");
}
bool ReadBool(pugi::xml_node n, const char* name, const std::string& label, bool& out, Ctx& ctx, std::string& error) {
    if (!AttrPresent(n, name)) return true;
    std::string v = AttrValue(n, name);
    if (v.empty()) { error = label + " " + name + " empty"; return false; }
    bool known = true;
    ParseBool(v, out, known);
    if (!known) Warn(ctx, label + " " + name + "=\"" + v + "\" read as no (only yes and true mean yes)");
    return true;
}
bool ReadU64(pugi::xml_node n, const char* name, const std::string& label, std::uint64_t& out, std::string& error) {
    if (!AttrPresent(n, name)) return true;
    std::string v = AttrValue(n, name);
    if (v.empty()) { error = label + " " + name + " empty"; return false; }
    if (!ParseU64(v, out)) { error = "invalid " + label + " " + name + " '" + v + "'"; return false; }
    return true;
}
bool ReadHex(pugi::xml_node n, const char* name, const std::string& label, std::vector<std::uint8_t>& out,
             Ctx& ctx, std::string& error) {
    if (!AttrPresent(n, name)) return true;
    std::string v = AttrValue(n, name);
    if (v.empty()) { error = label + " " + name + " empty"; return false; }
    if (v.size() > kMaxHexChars) { error = label + " " + name + " too long"; return false; }
    bool odd = false;
    bool parsed = false;
    bool no_room = false;
    {
        OutOfMemoryScope out_of_memory;
        parsed = ParseHex(v, out, odd);
        no_room = !parsed && out_of_memory.failed();
    }
    if (!parsed) {
        if (no_room) {
            // The scope above restored the caller's state on closing, so
            // the failure is told again to any scope around the parse.
            // fatal: Recover() must not drop this element and go on, which
            // would load the pack without the patch.
            detail::note_out_of_memory();
            ctx.fatal = true;
            error = "allocation failure";
            return false;
        }
        error = "invalid " + label + " " + name + " (hex bytes expected)";
        return false;
    }
    if (odd) Warn(ctx, label + " " + name + " has an odd number of hex digits; the last one is left out");
    return true;
}
// External-style path attributes (external, valuefile): checked for length
// and control characters only; placeholders are substituted and the path is
// resolved by the planner.
bool ReadExternal(pugi::xml_node n, const char* name, const std::string& label, bool required,
                  std::string& out, std::string& error) {
    if (!AttrPresent(n, name)) {
        if (required) { error = label + " missing " + name; return false; }
        return true;
    }
    std::string v = AttrValue(n, name);
    if (v.empty()) { error = label + " " + name + " empty"; return false; }
    if (v.size() > kMaxString) { error = "string too long in " + label + " " + name; return false; }
    if (HasControlChars(v)) { error = "invalid " + label + " " + name; return false; }
    out = v;
    return true;
}
bool ParseFileNode(pugi::xml_node n, Patch& patch, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {"disc", "external", "resize", "create", "offset", "length", "fileoffset", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "file", error)) return false;
    for (auto c : n.children()) {
        if (c.type() == pugi::node_element) WarnUnknownChild(ctx, "file", c);
    }
    if (!AttrPresent(n, "disc")) { error = "file missing disc"; return false; }
    FilePatch f;
    f.disc = TidyDiscPath(AttrValue(n, "disc"));
    {
        std::string perr;
        if (!CheckDiscPath(f.disc, false, false, f.is_filename, perr)) { error = "file " + perr; return false; }
    }
    if (!ReadExternal(n, "external", "file", true, f.external, error)) return false;
    if (!ReadBool(n, "resize", "file", f.resize, ctx, error)) return false;
    if (!ReadBool(n, "create", "file", f.create, ctx, error)) return false;
    if (!ReadU64(n, "offset", "file", f.offset, error)) return false;
    if (!ReadU64(n, "length", "file", f.length, error)) return false;
    if (!ReadU64(n, "fileoffset", "file", f.file_offset, error)) return false;
    patch.files.push_back(f);
    patch.order.push_back(PatchStep{PatchKind::File, patch.files.size() - 1});
    return true;
}
bool ParseFolderNode(pugi::xml_node n, Patch& patch, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {"disc", "external", "resize", "create", "recursive", "length", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "folder", error)) return false;
    for (auto c : n.children()) {
        if (c.type() == pugi::node_element) WarnUnknownChild(ctx, "folder", c);
    }
    FolderPatch f;
    f.disc = TidyDiscPath(AttrValue(n, "disc"));
    {
        std::string perr;
        if (!CheckDiscPath(f.disc, true, false, f.is_name, perr)) { error = "folder " + perr; return false; }
    }
    if (!ReadExternal(n, "external", "folder", true, f.external, error)) return false;
    if (!ReadBool(n, "resize", "folder", f.resize, ctx, error)) return false;
    if (!ReadBool(n, "create", "folder", f.create, ctx, error)) return false;
    if (!ReadBool(n, "recursive", "folder", f.recursive, ctx, error)) return false;
    if (!ReadU64(n, "length", "folder", f.length, error)) return false;
    patch.folders.push_back(f);
    patch.order.push_back(PatchStep{PatchKind::Folder, patch.folders.size() - 1});
    return true;
}
bool ParseMemoryNode(pugi::xml_node n, Patch& patch, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {"offset", "value", "valuefile", "original", "ocarina", "search", "align", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "memory", error)) return false;
    for (auto c : n.children()) {
        if (c.type() == pugi::node_element) WarnUnknownChild(ctx, "memory", c);
    }
    MemoryPatch m;
    m.has_offset = AttrPresent(n, "offset");
    if (!ReadU64(n, "offset", "memory", m.offset, error)) return false;
    if (!ReadHex(n, "value", "memory", m.value, ctx, error)) return false;
    if (!ReadExternal(n, "valuefile", "memory", false, m.valuefile, error)) return false;
    if (!ReadHex(n, "original", "memory", m.original, ctx, error)) return false;
    if (!ReadBool(n, "ocarina", "memory", m.ocarina, ctx, error)) return false;
    if (!ReadBool(n, "search", "memory", m.search, ctx, error)) return false;
    if (!ReadU64(n, "align", "memory", m.align, error)) return false;
    // The rules follow Dolphin's: a valuefile wins over a value, a search
    // may write more or fewer bytes than it matched, and an ocarina patch
    // may take its pattern from a valuefile.
    if (m.value.empty() && m.valuefile.empty()) { error = "memory needs value or valuefile"; return false; }
    if (!m.valuefile.empty()) m.value.clear();
    if (m.ocarina && m.search) { error = "memory cannot be both ocarina and search"; return false; }
    if (m.search) {
        if (m.original.empty()) { error = "memory search needs original"; return false; }
    } else if (!m.has_offset) {
        error = "memory missing offset";
        return false;
    }
    // Addresses are 32-bit; one cut down to fit would patch somewhere else.
    if (m.offset > 0xFFFFFFFFu) { error = "memory offset is above 32 bits"; return false; }
    if (m.value.size() > kMaxMemoryValueBytes || m.original.size() > kMaxMemoryValueBytes) {
        error = "memory value too large";
        return false;
    }
    if (m.align == 0) { error = "memory align must be at least 1"; return false; }
    patch.memory.push_back(m);
    patch.order.push_back(PatchStep{PatchKind::Memory, patch.memory.size() - 1});
    return true;
}
bool ParseSavegameNode(pugi::xml_node n, Patch& patch, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {"external", "clone", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "savegame", error)) return false;
    for (auto c : n.children()) {
        if (c.type() == pugi::node_element) WarnUnknownChild(ctx, "savegame", c);
    }
    SavegamePatch s;
    if (!ReadExternal(n, "external", "savegame", true, s.external, error)) return false;
    if (!ReadBool(n, "clone", "savegame", s.clone, ctx, error)) return false;
    patch.savegames.push_back(s);
    patch.order.push_back(PatchStep{PatchKind::Savegame, patch.savegames.size() - 1});
    return true;
}
bool ParseDlcNode(pugi::xml_node n, Patch& patch, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {"external", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "dlc", error)) return false;
    for (auto c : n.children()) {
        if (c.type() == pugi::node_element) WarnUnknownChild(ctx, "dlc", c);
    }
    // The title and the folder are the game's own; `external` is where the
    // game's DLC comes from, resolved like every other external path. An
    // element without it would be dropped and the game would start without
    // the content the pack asked for, so the pack is refused instead
    // (`ctx.fatal`: Recover() must not turn this into a warning).
    if (!AttrPresent(n, "external")) {
        ctx.fatal = true;
        error = "dlc missing external";
        return false;
    }
    DlcPatch d;
    // `external=""` names no folder: the pack is refused like one whose
    // element is missing, not dropped with a warning so that the game
    // starts without the content the pack asked for.
    if (!ReadExternal(n, "external", "dlc", true, d.external, error)) {
        ctx.fatal = true;
        return false;
    }
    patch.dlc.push_back(d);
    patch.order.push_back(PatchStep{PatchKind::Dlc, patch.dlc.size() - 1});
    return true;
}
// Riivolution looks both paths up from the disc's root, so a path
// without the leading '/' is taken as one.
bool ReadShiftPath(pugi::xml_node n, const char* name, std::string& out, std::string& error) {
    if (!AttrPresent(n, name)) { error = std::string("shift missing ") + name; return false; }
    std::string path = AttrValue(n, name);
    if (!path.empty() && path[0] != '/') path = "/" + path;
    path = TidyDiscPath(path);
    bool is_name = false;
    std::string perr;
    if (!CheckDiscPath(path, false, false, is_name, perr)) { error = std::string("shift ") + name + " " + perr; return false; }
    out = path;
    return true;
}
bool ParseShiftNode(pugi::xml_node n, Patch& patch, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {"source", "destination", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "shift", error)) return false;
    for (auto c : n.children()) {
        if (c.type() == pugi::node_element) WarnUnknownChild(ctx, "shift", c);
    }
    ShiftPatch s;
    if (!ReadShiftPath(n, "source", s.source, error)) return false;
    if (!ReadShiftPath(n, "destination", s.destination, error)) return false;
    patch.shifts.push_back(s);
    patch.order.push_back(PatchStep{PatchKind::Shift, patch.shifts.size() - 1});
    return true;
}
bool ParseNetworkNode(pugi::xml_node n, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {"protocol", "address", "port", "log", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "network", error)) return false;
    for (auto c : n.children()) {
        if (c.type() == pugi::node_element) WarnUnknownChild(ctx, "network", c);
    }
    const std::string protocol = AttrPresent(n, "protocol") ? AttrValue(n, "protocol") : "riifs";
    if (protocol != "riifs") {
        Warn(ctx, "network: ignoring protocol '" + protocol + "' (only riifs is supported)");
        return true;
    }
    NetworkServer s;
    s.address = AttrValue(n, "address");
    std::uint64_t port = s.port;
    if (!ReadU64(n, "port", "network", port, error)) return false;
    if (port == 0 || port > 65535) {
        error = "invalid network port '" + AttrValue(n, "port") + "'";
        return false;
    }
    s.port = static_cast<std::uint16_t>(port);
    ctx.pkg.networks.push_back(s);
    return true;
}
bool ParsePatchDef(pugi::xml_node n, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {"id", "root", "riftwii-layout", "riftwii-gc-layout", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "patch", error)) return false;
    if (!AttrPresent(n, "id")) { error = "patch missing id"; return false; }
    std::string id = AttrValue(n, "id");
    if (id.empty()) { error = "patch id empty"; return false; }
    std::string key = id;
    if (ctx.pkg.patches.find(id) != ctx.pkg.patches.end()) {
        std::vector<std::string>& more = ctx.aliases[id];
        key = id + '\x1f' + std::to_string(more.size() + 1);
        more.push_back(key);
        Warn(ctx, "patch id '" + id + "' is defined more than once; references select every definition");
    }
    Patch p;
    if (AttrPresent(n, "root")) {
        std::string r = AttrValue(n, "root");
        if (HasControlChars(r)) { error = "invalid patch root"; return false; }
        p.root = r;
    }
    // A layout file for the choices that pick this patch, kept as written
    // like the <wiidisc> one (see there); one that isn't a path is ignored.
    if (const char* attr = RiftAttrName(n, "riftwii-layout", "riftwii-gc-layout")) {
        const std::string file = AttrValue(n, attr);
        if (!file.empty() && !HasBadPathChars(file))
            p.gc_layout = file;
        else
            Warn(ctx, "patch '" + id + "': ignoring " + attr + " '" + file + "' (not a path)");
    }
    const std::string label = "patch '" + id + "'";
    for (auto c : n.children()) {
        if (c.type() != pugi::node_element) continue;
        std::string cn = c.name();
        bool ok = true;
        if (cn == "file") {
            ok = ParseFileNode(c, p, ctx, depth + 1, error);
        } else if (cn == "folder") {
            ok = ParseFolderNode(c, p, ctx, depth + 1, error);
        } else if (cn == "memory") {
            ok = ParseMemoryNode(c, p, ctx, depth + 1, error);
        } else if (cn == "savegame") {
            ok = ParseSavegameNode(c, p, ctx, depth + 1, error);
        } else if (cn == "dlc") {
            ok = ParseDlcNode(c, p, ctx, depth + 1, error);
        } else if (cn == "shift") {
            ok = ParseShiftNode(c, p, ctx, depth + 1, error);
        } else {
            WarnUnknownChild(ctx, label, c);
        }
        if (!ok && !Recover(ctx, label + " <" + cn + ">", error)) return false;
    }
    ctx.pkg.patches[key] = p;
    return true;
}
bool ParseParam(pugi::xml_node n, std::vector<Param>& out, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {"name", "value", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "param", error)) return false;
    for (auto c : n.children()) {
        if (c.type() == pugi::node_element) WarnUnknownChild(ctx, "param", c);
    }
    if (!AttrPresent(n, "name")) { error = "param missing name"; return false; }
    Param p;
    p.name = AttrValue(n, "name");
    if (p.name.empty()) { error = "param name empty"; return false; }
    p.value = AttrValue(n, "value");
    if (HasControlChars(p.name) || HasControlChars(p.value)) { error = "invalid param"; return false; }
    out.push_back(p);
    return true;
}
bool ParsePatchRef(pugi::xml_node n, Choice& ch, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {"id", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "patch reference", error)) return false;
    if (!AttrPresent(n, "id")) { error = "patch reference missing id"; return false; }
    std::string id = AttrValue(n, "id");
    if (id.empty()) { error = "patch reference id empty"; return false; }
    // As in Dolphin, <param>s here fill the referenced patch's {$name}s.
    std::vector<Param> params;
    for (auto c : n.children()) {
        if (c.type() != pugi::node_element) continue;
        if (std::string(c.name()) == "param") {
            if (!ParseParam(c, params, ctx, depth + 1, error) &&
                !Recover(ctx, "a param in patch reference '" + id + "'", error)) {
                return false;
            }
        } else {
            WarnUnknownChild(ctx, "patch reference", c);
        }
    }
    ch.patch_params.resize(ch.patches.size());
    ch.patches.push_back(id);
    ch.patch_params.push_back(std::move(params));
    return true;
}
bool ParseChoice(pugi::xml_node n, Option& opt, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {"name", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "choice", error)) return false;
    if (!AttrPresent(n, "name")) { error = "choice missing name"; return false; }
    Choice ch;
    ch.name = AttrValue(n, "name");
    if (ch.name.empty()) { error = "choice name empty"; return false; }
    for (auto c : n.children()) {
        if (c.type() != pugi::node_element) continue;
        std::string cn = c.name();
        if (cn == "patch") {
            if (!ParsePatchRef(c, ch, ctx, depth + 1, error) &&
                !Recover(ctx, "a patch reference in choice '" + ch.name + "'", error)) {
                return false;
            }
        } else if (cn == "param") {
            if (!ParseParam(c, ch.params, ctx, depth + 1, error) &&
                !Recover(ctx, "a param in choice '" + ch.name + "'", error)) {
                return false;
            }
        } else {
            WarnUnknownChild(ctx, "choice '" + ch.name + "'", c);
        }
    }
    opt.choices.push_back(ch);
    return true;
}
bool ParseOption(pugi::xml_node n, const std::string& section, const std::string& section_id, Ctx& ctx, int depth,
                 std::string& error) {
    static const char* const allowed[] = {"name", "id", "default", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "option", error)) return false;
    if (!AttrPresent(n, "name")) { error = "option missing name"; return false; }
    Option opt;
    opt.section = section;
    opt.name = AttrValue(n, "name");
    if (opt.name.empty()) { error = "option name empty"; return false; }
    if (AttrPresent(n, "id")) {
        opt.id = AttrValue(n, "id");
        if (opt.id.empty()) { error = "option id empty"; return false; }
    }
    opt.config_id = opt.id.empty() ? section_id + opt.name : opt.id;
    for (auto c : n.children()) {
        if (c.type() != pugi::node_element) continue;
        std::string cn = c.name();
        if (cn == "choice") {
            if (!ParseChoice(c, opt, ctx, depth + 1, error) &&
                !Recover(ctx, "a choice of option '" + opt.name + "'", error)) {
                return false;
            }
        } else if (cn == "param") {
            if (!ParseParam(c, opt.params, ctx, depth + 1, error) &&
                !Recover(ctx, "a param of option '" + opt.name + "'", error)) {
                return false;
            }
        } else {
            WarnUnknownChild(ctx, "option '" + opt.name + "'", c);
        }
    }
    if (AttrPresent(n, "default")) {
        std::string defStr = AttrValue(n, "default");
        std::uint64_t u = 0;
        if (!ParseU64(defStr, u)) {
            Warn(ctx, "option '" + opt.name + "': default '" + defStr + "' is not a number, treating as disabled");
            u = 0;
        }
        if (u > static_cast<std::uint64_t>(opt.choices.size())) {
            // Documented behaviour is "0 disables"; an index past the last
            // choice cannot select anything, so treat it the same way.
            Warn(ctx, "option '" + opt.name + "': default " + defStr + " is out of range, treating as disabled");
            u = 0;
        }
        opt.selected = static_cast<std::size_t>(u);
    }
    ctx.pkg.options.push_back(opt);
    return true;
}
bool ParseMacro(pugi::xml_node n, const std::string& section, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {"name", "id", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "macro", error)) return false;
    if (!AttrPresent(n, "name")) { error = "macro missing name"; return false; }
    if (!AttrPresent(n, "id")) { error = "macro missing id"; return false; }
    Ctx::PendingMacro m;
    m.section = section;
    m.name = AttrValue(n, "name");
    m.id = AttrValue(n, "id");
    if (m.name.empty()) { error = "macro name empty"; return false; }
    if (m.id.empty()) { error = "macro id empty"; return false; }
    for (auto c : n.children()) {
        if (c.type() != pugi::node_element) continue;
        std::string cn = c.name();
        if (cn == "param") {
            if (!ParseParam(c, m.params, ctx, depth + 1, error)) return false;
        } else {
            WarnUnknownChild(ctx, "macro '" + m.name + "'", c);
        }
    }
    ctx.macros.push_back(m);
    return true;
}
bool ParseSection(pugi::xml_node n, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {"name", "id", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "section", error)) return false;
    if (!AttrPresent(n, "name")) { error = "section missing name"; return false; }
    std::string nm = AttrValue(n, "name");
    if (nm.empty()) { error = "section name empty"; return false; }
    const std::string section_id = AttrPresent(n, "id") && !AttrValue(n, "id").empty() ? AttrValue(n, "id") : nm;
    for (auto c : n.children()) {
        if (c.type() != pugi::node_element) continue;
        std::string cn = c.name();
        if (cn == "option") {
            if (!ParseOption(c, nm, section_id, ctx, depth + 1, error) &&
                !Recover(ctx, "an option in section '" + nm + "'", error)) {
                return false;
            }
        } else if (cn == "macro") {
            if (!ParseMacro(c, nm, ctx, depth + 1, error) && !Recover(ctx, "a macro in section '" + nm + "'", error)) {
                return false;
            }
        } else {
            WarnUnknownChild(ctx, "section '" + nm + "'", c);
        }
    }
    return true;
}
bool ParseOptions(pugi::xml_node n, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "options", error)) return false;
    for (auto c : n.children()) {
        if (c.type() != pugi::node_element) continue;
        std::string cn = c.name();
        if (cn == "section") {
            if (!ParseSection(c, ctx, depth + 1, error) && !Recover(ctx, "a section", error)) return false;
        } else if (cn == "macro") {
            if (!ParseMacro(c, "", ctx, depth + 1, error) && !Recover(ctx, "a macro", error)) return false;
        } else {
            WarnUnknownChild(ctx, "options", c);
        }
    }
    return true;
}
// A macro clones the option carrying its id under a new name, and its id
// with the macro's name added (so a saved choice finds the right one). The
// macro's params join the clone's option params, where the original
// option's own params win. As in Riivolution, an option that macros clone
// is a template: its clones take its place, in macro order, and it is not
// offered itself. A clone stays in the original's section, or joins the
// macro's for a macro placed inside a <section> (which only RiftWii reads).
bool ExpandMacros(Ctx& ctx, std::string& error) {
    for (const auto& m : ctx.macros) {
        bool found = false;
        for (const auto& o : ctx.pkg.options) found = found || (!o.id.empty() && o.id == m.id);
        if (!found) Warn(ctx, "ignoring macro '" + m.name + "': it references unknown option id '" + m.id + "'");
    }
    // Each clone copies the option's choices and their references: counted
    // before copying, so a few thousand macros over an option of thousands
    // of choices stop here instead of filling memory.
    const auto references = [](const Option& o) {
        std::size_t n = 0;
        for (const auto& ch : o.choices) n += 1 + ch.patches.size();
        return n;
    };
    std::size_t total = 0;
    std::vector<Option> expanded;
    // Every copy's room is asked for before it is made: a pack that passes
    // the counts above can still be large in bytes (long ids and params).
    RoomBudget budget;
    const auto out_of_room = [&error]() {
        error = "allocation failure";
        return false;
    };
    for (const Option& source : ctx.pkg.options) {
        bool cloned = false;
        const std::size_t size = references(source);
        const std::size_t source_bytes = HeapBytes(source);
        for (const auto& m : ctx.macros) {
            if (source.id.empty() || source.id != m.id) continue;
            total += size;
            if (total > kMaxReferences) {
                error = "the package's macros expand to too many choices";
                return false;
            }
            if (!budget.need(source_bytes + HeapBytes(m.params) + 3 * HeapBytes(m.name))) return out_of_room();
            Option clone = source;
            clone.name = m.name;
            clone.id = source.id + m.name;
            clone.config_id = source.config_id + m.name;
            if (!m.section.empty()) clone.section = m.section;
            clone.params = m.params;
            clone.params.insert(clone.params.end(), source.params.begin(), source.params.end());
            if (!try_push_back(expanded, std::move(clone))) return out_of_room();
            cloned = true;
            if (expanded.size() > kMaxNodes) { error = "too many options"; return false; }
        }
        if (!cloned) {
            total += size;
            if (total > kMaxReferences) {
                error = "the package's macros expand to too many choices";
                return false;
            }
            if (!budget.need(source_bytes) || !try_push_back(expanded, source)) return out_of_room();
        }
    }
    ctx.pkg.options = std::move(expanded);
    return true;
}
bool ParseRegionNode(pugi::xml_node c, DiscFilter& filter, Ctx& ctx, int depth, std::string& error) {
    // <region type="E"/> appears nested in <id> (Newer) or beside it under
    // <wiidisc> (Spectral); both spellings feed the same filter.
    static const char* const region_allowed[] = {"type", nullptr};
    if (!EnterElement(c, ctx, depth, region_allowed, "region", error)) return false;
    for (auto gc : c.children()) {
        if (gc.type() == pugi::node_element) WarnUnknownChild(ctx, "region", gc);
    }
    // A region Riftwii cannot read is ignored with a warning (it then
    // does not narrow the filter), like any other malformed element.
    if (!AttrPresent(c, "type")) {
        Warn(ctx, "ignoring <region> without a type");
        return true;
    }
    std::string t = AttrValue(c, "type");
    if (t.size() != 1 || t[0] < 'A' || t[0] > 'Z') {
        Warn(ctx, "ignoring <region type=\"" + t + "\">: a region is one letter (the game id's fourth character)");
        return true;
    }
    filter.regions.push_back(t);
    return true;
}
bool ParseId(pugi::xml_node n, DiscFilter& filter, Ctx& ctx, int depth, std::string& error) {
    static const char* const allowed[] = {"game", "developer", "disc", "revision", "version", nullptr};
    if (!EnterElement(n, ctx, depth, allowed, "id", error)) return false;
    // `game` is a prefix of the six-character game id: "RMC" for every
    // region, "RMCP" or even "RMCP01" for one. An attribute that cannot be
    // read is ignored with a warning rather than refusing the package; for
    // `game` that would widen the filter to every disc, so it stays fatal.
    if (AttrPresent(n, "game")) {
        std::string g = AttrValue(n, "game");
        if (g.size() > 6) { error = "id game '" + g + "' is longer than a game id"; return false; }
        if (!IsAlnumUpper(g)) { error = "invalid id game '" + g + "'"; return false; }
        filter.game = g;
    }
    if (AttrPresent(n, "developer")) {
        std::string d = AttrValue(n, "developer");
        if (d.size() != 2 || !IsAlnumUpper(d)) {
            Warn(ctx, "ignoring id developer '" + d + "': a developer is two characters");
        } else {
            filter.developer = d;
        }
    }
    if (AttrPresent(n, "disc")) {
        std::string v = AttrValue(n, "disc");
        std::uint64_t u = 0;
        if (!ParseU64(v, u) || u > 255) {
            Warn(ctx, "ignoring id disc '" + v + "'");
        } else {
            filter.number = static_cast<int>(u);
        }
    }
    // `revision` and its older spelling `version`; revision wins.
    for (const char* name : {"version", "revision"}) {
        if (!AttrPresent(n, name)) continue;
        std::string v = AttrValue(n, name);
        std::uint64_t u = 0;
        if (!ParseU64(v, u) || u > 255) {
            Warn(ctx, std::string("ignoring id ") + name + " '" + v + "'");
            continue;
        }
        if (filter.revision >= 0 && filter.revision != static_cast<int>(u)) {
            Warn(ctx, "id revision and version differ; using revision");
        }
        filter.revision = static_cast<int>(u);
    }
    for (auto c : n.children()) {
        if (c.type() != pugi::node_element) continue;
        std::string cn = c.name();
        if (cn != "region") {
            WarnUnknownChild(ctx, "id", c);
            continue;
        }
        if (!ParseRegionNode(c, filter, ctx, depth + 1, error)) return false;
    }
    return true;
}
}  // namespace
bool DiscFilter::matches(const DiscIdentity& disc) const {
    if (disc.id.size() != 6) return false;
    for (char ch : disc.id) {
        bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
        if (!ok) return false;
    }
    if (!game.empty()) {
        if (game.size() > 6) return false;
        if (disc.id.compare(0, game.size(), game) != 0) return false;
    }
    if (!developer.empty()) {
        if (developer.size() != 2) return false;
        if (disc.id.compare(4, 2, developer) != 0) return false;
    }
    if (!regions.empty() && std::find(regions.begin(), regions.end(), disc.id.substr(3, 1)) == regions.end()) return false;
    if (revision < -1 || revision > 255 || number < -1 || number > 255) return false;
    if (revision != -1) {
        if (disc.revision != static_cast<std::uint8_t>(revision)) return false;
    }
    if (number != -1) {
        if (disc.number != static_cast<std::uint8_t>(number)) return false;
    }
    return true;
}
bool resolve_path(const std::string& root, const std::string& path, std::string& output) {
    std::string tmp;
    if (root.find('\0') != std::string::npos || path.find('\0') != std::string::npos) return false;
    if (root.empty() || path.empty()) return false;
    if (root.size() > kMaxString || path.size() > kMaxString) return false;
    if (root[0] != '/') return false;
    if (HasBadPathChars(root) || HasBadPathChars(path)) return false;
    std::string combined;
    if (!path.empty() && path[0] == '/') {
        combined = path;
    } else {
        combined = root;
        if (!combined.empty() && combined.back() != '/') combined += '/';
        combined += path;
    }
    if (combined.size() > kMaxString * 2) return false;
    if (HasBadPathChars(combined)) return false;
    std::vector<std::string> parts;
    std::string cur;
    for (std::size_t i = 0; i <= combined.size(); ++i) {
        char c = (i < combined.size()) ? combined[i] : '/';
        if (c == '/') {
            if (!cur.empty()) {
                if (cur == ".") {
                } else if (cur == "..") {
                    if (parts.empty()) return false;
                    parts.pop_back();
                } else {
                    parts.push_back(cur);
                }
                cur.clear();
            }
        } else {
            cur += c;
        }
    }
    if (parts.empty()) {
        tmp = "/";
    } else {
        tmp = "";
        for (auto& p : parts) {
            tmp += '/';
            tmp += p;
        }
    }
    if (tmp.size() > kMaxString) return false;
    output = std::move(tmp);
    return true;
}
bool substitute_params(const std::string& input, const std::vector<Param>& params,
                       const DiscIdentity& disc, std::string& output, std::string& error) {
    std::string out;
    const std::size_t n = input.size();
    std::size_t i = 0;
    while (i < n) {
        if (input[i] == '{' && i + 1 < n && input[i + 1] == '$') {
            std::size_t close = input.find('}', i + 2);
            if (close == std::string::npos) {
                error = "unterminated placeholder in '" + input + "'";
                return false;
            }
            std::string name = input.substr(i + 2, close - (i + 2));
            if (name.empty()) {
                error = "empty placeholder in '" + input + "'";
                return false;
            }
            std::string value;
            bool found = false;
            if (name == "__ngid") {
                char id[9];
                std::snprintf(id, sizeof(id), "%08X", static_cast<unsigned>(disc.console_id));
                value = id;
                found = true;
            } else if (name == "__gameid" || name == "__region" || name == "__maker") {
                if (disc.id.size() != 6) {
                    error = "disc id required for {$" + name + "}";
                    return false;
                }
                if (name == "__gameid") value = disc.id.substr(0, 3);
                else if (name == "__region") value = disc.id.substr(3, 1);
                else value = disc.id.substr(4, 2);
                found = true;
            } else {
                for (std::size_t k = params.size(); k > 0; --k) {
                    if (params[k - 1].name == name) {
                        value = params[k - 1].value;
                        found = true;
                        break;
                    }
                }
            }
            // Riivolution substitutes nothing for a name no param sets.
            (void)found;
            out += value;
            i = close + 1;
        } else {
            out += input[i];
            ++i;
        }
        if (out.size() > kMaxString) {
            error = "substituted path too long";
            return false;
        }
    }
    output = out;
    return true;
}
bool is_foreign_xml(const std::string& xml) {
    pugi::xml_document doc;
    if (!doc.load_buffer(xml.data(), xml.size())) return false;  // malformed: maybe a pack with a mistake
    const pugi::xml_node root = doc.document_element();
    return root && std::string(root.name()) != "wiidisc";
}

namespace {

// A quotation mark at `at`: '"' or '\'' for a plain or a curly one (what
// phones and word processors type, U+2018 to U+201F in UTF-8), 0 for none.
char QuoteAt(const std::string& xml, std::size_t at, std::size_t& bytes) {
    bytes = 1;
    if (at >= xml.size()) return 0;
    if (xml[at] == '"' || xml[at] == '\'') return xml[at];
    if (xml.compare(at, 2, "\xE2\x80") != 0 || at + 2 >= xml.size()) return 0;
    const unsigned char last = static_cast<unsigned char>(xml[at + 2]);
    if (last < 0x98 || last > 0x9F) return 0;
    bytes = 3;
    return last < 0x9C ? '\'' : '"';
}

// The file with its attributes written out properly: `port=1137`, a value in
// curly quotes, or no space before the next name. People type these by hand,
// a RiiFS.xml above all, and Riivolution reads such files. Only for a file
// that didn't parse, and only what can mean one thing: false leaves it alone.
bool MendAttributes(const std::string& xml, std::string& out) {
    const std::string spaces = " \t\r\n";
    if (!try_reserve(out, xml.size() + xml.size() / 2)) return false;
    std::size_t at = 0;
    while (at < xml.size()) {
        const std::size_t tag = std::min(xml.find('<', at), xml.size());
        out.append(xml, at, tag - at);
        at = tag;
        if (xml.compare(at, 2, "<!") == 0) {
            const char* const closer = xml.compare(at, 4, "<!--") == 0 ? "-->" : xml.compare(at, 9, "<![CDATA[") == 0 ? "]]>" : ">";
            const std::size_t end = xml.find(closer, at);
            if (end == std::string::npos) return false;
            out.append(xml, at, end - at);
            at = end;
        }
        while (at < xml.size() && xml[at] != '>') {
            out += xml[at];
            if (xml[at++] != '=') continue;
            at = std::min(xml.find_first_not_of(spaces, at), xml.size());
            std::size_t bytes = 0;
            char quote = QuoteAt(xml, at, bytes);
            std::size_t end;
            if (quote != 0) {
                const std::size_t next_tag = std::min(xml.find('<', at), xml.size());
                end = bytes == 1 ? xml.find(quote, at + 1) : std::string::npos;
                at += bytes;
                if (end >= next_tag) {
                    for (end = at; end < next_tag && QuoteAt(xml, end, bytes) != quote; ++end) {
                    }
                    if (end >= next_tag) return false;
                } else {
                    bytes = 1;
                }
            } else {
                for (end = at; end < xml.size() && spaces.find(xml[end]) == std::string::npos && xml[end] != '>' &&
                               xml.compare(end, 2, "/>") != 0 && xml.compare(end, 2, "?>") != 0; ++end) {
                    if (QuoteAt(xml, end, bytes) != 0 || xml[end] == '=' || xml[end] == '<') return false;
                }
                if (end == at) return false;
                quote = '"';
                bytes = 0;
            }
            out += quote;
            out.append(xml, at, end - at);
            out += quote;
            at = end + bytes;
            if (at < xml.size() && spaces.find(xml[at]) == std::string::npos && std::string("/?>").find(xml[at]) == std::string::npos)
                out += ' ';
        }
    }
    return out.size() <= kMaxXml;
}

bool ParsePackageText(const std::string& input, Package& output, std::string& error, const std::string& folder) {
    // Anything after the last '>' (NUL padding, a stray line) is not
    // XML; Riivolution cuts it off too. The copy is as big as the pack's
    // file, so its room is checked; the parse's own allocations are small
    // (and pugixml reports running out as a parse error).
    const std::size_t last = input.find_last_of('>');
    const std::size_t xml_size = last == std::string::npos ? input.size() : last + 1;
    std::string xml;
    if (!try_reserve(xml, xml_size)) {
        error = "allocation failure";
        return false;
    }
    xml.assign(input, 0, xml_size);
    const bool trimmed = !IsWhitespaceOnly(input.c_str() + xml.size()) ||
                         input.find('\0', xml.size()) != std::string::npos;
    if (folder.empty() || folder[0] != '/' || HasBadPathChars(folder)) {
        error = "invalid XML folder";
        return false;
    }
    if (xml.find('\0') != std::string::npos) {
        error = "embedded null not allowed";
        return false;
    }
    if (xml.size() > kMaxXml) {
        error = "xml too large";
        return false;
    }
    if (HasDoctype(xml)) {
        error = "doctype not allowed";
        return false;
    }
    {
        std::string piErr;
        if (HasForbiddenPi(xml, piErr)) {
            error = piErr;
            return false;
        }
    }
    // pugixml keeps every copy of a repeated attribute and reads the
    // first, as Riivolution's reader does; say so rather than refuse.
    std::string duplicate_attr;
    if (!CheckDuplicateAttrs(xml, duplicate_attr)) duplicate_attr += " (the first is used)";
    else duplicate_attr.clear();
    pugi::xml_document doc;
    pugi::xml_parse_result res = doc.load_buffer(xml.data(), xml.size(), pugi::parse_full);
    std::string mended;
    if (res.status == pugi::status_bad_attribute && MendAttributes(xml, mended)) {
        pugi::xml_document again;
        if (again.load_buffer(mended.data(), mended.size(), pugi::parse_full)) {
            res = doc.load_buffer(mended.data(), mended.size(), pugi::parse_full);
            if (!CheckDuplicateAttrs(mended, duplicate_attr)) duplicate_attr += " (the first is used)";
            else duplicate_attr.clear();
        }
    }
    if (!res) {
        const auto stopped = xml.begin() + std::min<std::ptrdiff_t>(res.offset, static_cast<std::ptrdiff_t>(xml.size()));
        error = "xml parse error on line " + std::to_string(1 + std::count(xml.begin(), stopped, '\n')) + ": " +
                res.description();
        if (res.status == pugi::status_bad_attribute) error += " (a value needs \"quotation marks\")";
        return false;
    }
    bool seenDecl = false;
    bool seenElement = false;
    for (auto c : doc.children()) {
        auto t = c.type();
        if (t == pugi::node_declaration) {
            if (seenDecl || seenElement) {
                error = "xml declaration must come first";
                return false;
            }
            seenDecl = true;
            continue;
        }
        if (t == pugi::node_pi || t == pugi::node_doctype) {
            error = "processing instruction or doctype not allowed";
            return false;
        }
        if (t == pugi::node_pcdata || t == pugi::node_cdata) {
            if (!IsWhitespaceOnly(c.value())) {
                error = "unexpected text at top level";
                return false;
            }
        }
        if (t == pugi::node_element) seenElement = true;
    }
    std::vector<pugi::xml_node> roots;
    for (auto c : doc.children()) {
        if (c.type() == pugi::node_element) roots.push_back(c);
    }
    if (roots.empty()) {
        error = "missing root";
        return false;
    }
    if (roots.size() > 1) {
        error = "multiple roots not allowed";
        return false;
    }
    pugi::xml_node r = roots[0];
    std::string rname = r.name();
    if (rname != "wiidisc") {
        error = "unsupported root '" + rname + "'";
        return false;
    }
    Package tmp;
    tmp.root = folder;
    Ctx ctx{tmp, 1, {}, false, {}};
    if (trimmed) Warn(ctx, "ignoring what follows the last '>'");
    if (!duplicate_attr.empty()) Warn(ctx, duplicate_attr);
    static const char* const root_allowed[] = {"version",
                                               "root",
                                               "shiftfiles",
                                               "log",
                                               "riftwii-controllers",
                                               "riftwii-layout",
                                               "riftwii-gc-controllers",
                                               "riftwii-gc-layout",
                                               nullptr};
    if (!EnterElement(r, ctx, 1, root_allowed, "wiidisc", error)) return false;
    if (!AttrPresent(r, "version")) {
        error = "wiidisc missing version";
        return false;
    }
    {
        std::string v = AttrValue(r, "version");
        if (v != "1") {
            error = "unsupported wiidisc version '" + v + "'";
            return false;
        }
    }
    // `root=""` is absent (see AttrPresent), so the folder default
    // survives it. A relative root starts in the XML's folder.
    if (AttrPresent(r, "root")) {
        const std::string rt = AttrValue(r, "root");
        if (HasBadPathChars(rt) || !resolve_path(folder, rt, tmp.root)) {
            error = "invalid wiidisc root '" + rt + "'";
            return false;
        }
    }
    if (!ReadBool(r, "shiftfiles", "wiidisc", tmp.shift_files, ctx, error)) return false;
    // The stand-in form the pack asks for; an unknown one is ignored, not
    // fatal (a newer form this RiftWii doesn't have).
    if (const char* attr = RiftAttrName(r, "riftwii-controllers", "riftwii-gc-controllers")) {
        const std::string form = AttrValue(r, attr);
        if (form == "classic" || form == "nunchuk" || form == "sideways" || form == "pointing")
            tmp.gc_controllers = form;
        else
            Warn(ctx, std::string("wiidisc: ignoring ") + attr + " '" + form + "' (not a stand-in form this RiftWii has)");
    }
    // The pack's layout file, kept as written: the launch model resolves it
    // against the folder the XML was read from (LaunchModel::pack_gc_layout),
    // which the caller may not have passed here, so whether `..` climbs above
    // the card's root is judged there. A path with characters no path can
    // have is ignored here, not fatal.
    if (const char* attr = RiftAttrName(r, "riftwii-layout", "riftwii-gc-layout")) {
        const std::string file = AttrValue(r, attr);
        if (!file.empty() && !HasBadPathChars(file))
            tmp.gc_layout = file;
        else
            Warn(ctx, std::string("wiidisc: ignoring ") + attr + " '" + file + "' (not a path)");
    }
    bool seenId = false;
    bool seenOptions = false;
    for (auto c : r.children()) {
        if (c.type() != pugi::node_element) continue;
        std::string cn = c.name();
        if (cn == "id") {
            // The first <id> is the filter; a later one is ignored.
            if (seenId) {
                Warn(ctx, "ignoring a second <id>");
                continue;
            }
            seenId = true;
            if (!ParseId(c, tmp.filter, ctx, 2, error)) return false;
        } else if (cn == "region") {
            if (!ParseRegionNode(c, tmp.filter, ctx, 2, error)) return false;
        } else if (cn == "options") {
            // A second <options> block adds its sections to the first.
            if (seenOptions) Warn(ctx, "more than one <options>; their sections are merged");
            seenOptions = true;
            if (!ParseOptions(c, ctx, 2, error)) return false;
        } else if (cn == "dlc") {
            // A <dlc> outside a <patch> selects downloadable content that
            // nothing in the plan could carry. Refusing the pack is the one
            // answer that cannot launch a game without its DLC.
            error = "dlc must be inside a patch";
            return false;
        } else if (cn == "patch") {
            if (!ParsePatchDef(c, ctx, 2, error) && !Recover(ctx, "a <patch>", error)) return false;
        } else if (cn == "network") {
            if (!ParseNetworkNode(c, ctx, 2, error)) return false;
        } else {
            WarnUnknownChild(ctx, "wiidisc", c);
        }
    }
    // Ignoring a <dlc> elsewhere would launch the game without the DLC the
    // pack's author meant it to have, so it fails the pack the same way.
    if (ctx.stray_dlc) {
        error = "dlc must be inside a patch";
        return false;
    }
    if (!ExpandMacros(ctx, error)) return false;
    if (ctx.nodes > kMaxNodes) { error = "too many nodes"; return false; }
    // References: every definition of a repeated id, and none for an id
    // no <patch> defines (a warning, as Riivolution just skips it).
    std::size_t references = 0;
    RoomBudget budget;  // the resolved lists are copies, checked as they grow
    for (auto& o : tmp.options) {
        for (auto& ch : o.choices) {
            std::vector<std::string> resolved;
            std::vector<std::vector<Param>> resolved_params;
            // Room for the whole choice at once: reserving at each
            // reference would reallocate and move both lists every time.
            std::size_t total_copies = 0;
            for (const std::string& pid : ch.patches) {
                if (tmp.patches.find(pid) == tmp.patches.end()) continue;
                const auto more = ctx.aliases.find(pid);
                total_copies += 1 + (more != ctx.aliases.end() ? more->second.size() : 0);
            }
            if (total_copies > kMaxReferences - references) {
                error = "the package's choices name too many patches";
                return false;
            }
            if (!try_reserve(resolved, total_copies) || !try_reserve(resolved_params, total_copies)) {
                error = "allocation failure";
                return false;
            }
            for (std::size_t r = 0; r < ch.patches.size(); ++r) {
                const std::string& pid = ch.patches[r];
                if (tmp.patches.find(pid) == tmp.patches.end()) {
                    Warn(ctx, "choice '" + ch.name + "' of option '" + o.name + "' references undefined patch '" +
                                  pid + "'; ignored");
                    continue;
                }
                const std::vector<Param>* source_params = r < ch.patch_params.size() ? &ch.patch_params[r] : nullptr;
                const auto more = ctx.aliases.find(pid);
                // A repeated id names all its definitions, in every
                // choice that names it: counted against the same budget.
                references += 1 + (more != ctx.aliases.end() ? more->second.size() : 0);
                if (references > kMaxReferences) {
                    error = "the package's choices name too many patches";
                    return false;
                }
                const std::size_t copies = 1 + (more != ctx.aliases.end() ? more->second.size() : 0);
                // The local copy of the params made below counts once more.
                const std::size_t params_bytes = source_params != nullptr ? HeapBytes(*source_params) : 0;
                if (!budget.need(params_bytes + copies * (HeapBytes(pid) + params_bytes))) {
                    error = "allocation failure";
                    return false;
                }
                const std::vector<Param> params = source_params != nullptr ? *source_params : std::vector<Param>();
                resolved.push_back(pid);
                resolved_params.push_back(params);
                if (more != ctx.aliases.end()) {
                    resolved.insert(resolved.end(), more->second.begin(), more->second.end());
                    resolved_params.insert(resolved_params.end(), more->second.size(), params);
                }
            }
            ch.patches = std::move(resolved);
            ch.patch_params = std::move(resolved_params);
        }
    }
    output = std::move(tmp);
    error.clear();
    return true;
}

}  // namespace

bool parse_package(const std::string& input, Package& output, std::string& error, const std::string& folder) {
    const bool ok = ParsePackageText(input, output, error, folder);
    make_one_line(error);  // it may quote the pack, as a warning does
    return ok;
}
namespace {
struct Selection {
    const Option* option = nullptr;
    const Choice* choice = nullptr;
    const Patch* patch = nullptr;
    std::string patch_id;
    std::vector<Param> params;
};
std::string Where(const Selection& s) {
    return "option '" + s.option->name + "' choice '" + s.choice->name + "' patch '" + s.patch_id + "'";
}
// A save folder is the game's own: the card's root, or a folder that holds
// someone else's files (reservedfolders.hpp: RiftWii's, the Homebrew
// Channel's, CTGP-R's, game images', other loaders'), would put the game's
// saves and a copy of its NAND save among them (BUG-19).
bool SavegameFolderAllowed(const std::string& resolved) {
    std::string top;
    std::size_t depth = 0;
    for (std::size_t at = 0; at < resolved.size();) {
        std::size_t end = resolved.find('/', at);
        if (end == std::string::npos) end = resolved.size();
        const std::string part = resolved.substr(at, end - at);
        at = end + 1;
        if (part.empty() || part == ".") continue;
        const std::string key = card_name_key(part);
        // ".." is worked out before a path comes here; a name of only dots
        // and spaces is none FAT can store.
        if (key.empty()) return false;
        if (depth++ == 0) top = key;
    }
    if (depth == 0) return false;
    if (!reserved_root_folder(top)) return true;
    // Two reserved folders are shared by design, and a folder inside them
    // is a save's own: a pack's saves usually go to
    // sd:/riivolution/save/<its name>, and sd:/saves holds only Nintendont's
    // memory card files.
    return depth > 1 && (top == "riivolution" || top == "saves");
}

// Substitutes placeholders and resolves an external-style path against
// `base`. `what` names the field for messages.
bool ResolveExternal(const std::string& raw, const std::string& base, const Selection& sel,
                     const DiscIdentity& disc, const char* what, std::string& out, std::string& error) {
    std::string substituted;
    if (!substitute_params(raw, sel.params, disc, substituted, error)) {
        error = Where(sel) + ": " + error;
        return false;
    }
    std::string resolved;
    if (!resolve_path(base, substituted, resolved)) {
        error = Where(sel) + ": invalid " + what + " path '" + substituted + "'";
        return false;
    }
    out = resolved;
    return true;
}
}  // namespace

bool savegame_folder_allowed(const std::string& resolved) { return SavegameFolderAllowed(resolved); }

namespace {

bool SameFolded(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = static_cast<char>(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = static_cast<char>(y - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}

// Index of the single candidate whose name matches exactly, else the
// single one matching case-insensitively; npos for none or several.
template <typename Match>
std::size_t PickOne(std::size_t count, Match match) {
    for (int folded = 0; folded < 2; ++folded) {
        std::size_t found = std::string::npos;
        std::size_t hits = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (match(i, folded == 1)) {
                found = i;
                ++hits;
            }
        }
        if (hits == 1) return found;
        if (hits > 1) return std::string::npos;
    }
    return std::string::npos;
}

}  // namespace

bool select_choice(Package& package, const std::string& option, const std::string& choice, std::string& error) {
    if (option.empty()) {
        error = "option name is empty";
        return false;
    }
    // "Section/Option" may split at any '/' (a section name can hold one);
    // the whole string is also tried as a bare option name.
    std::size_t oi = std::string::npos;
    for (std::size_t split = 0; split <= option.size() && oi == std::string::npos; ++split) {
        const bool whole = split == option.size();
        if (!whole && option[split] != '/') continue;
        const std::string section = whole ? std::string() : option.substr(0, split);
        const std::string name = whole ? option : option.substr(split + 1);
        if (name.empty()) continue;
        oi = PickOne(package.options.size(), [&](std::size_t i, bool folded) {
            const Option& o = package.options[i];
            if (!section.empty() && !(folded ? SameFolded(o.section, section) : o.section == section)) return false;
            return folded ? (SameFolded(o.name, name) || SameFolded(o.id, name)) : (o.name == name || o.id == name);
        });
    }
    if (oi == std::string::npos) {
        error = "no single option named '" + option + "'";
        return false;
    }
    Option& o = package.options[oi];
    const auto off = [&] {
        o.selected = 0;
        error.clear();
        return true;
    };
    if (choice.empty()) return off();
    // A choice of that name first: a pack's own "Disabled" (or "0") choice,
    // with patches of its own, was taken for the option being off, and the
    // mod launched without them (a review).
    std::size_t ci = PickOne(o.choices.size(), [&](std::size_t i, bool folded) {
        return folded ? SameFolded(o.choices[i].name, choice) : o.choices[i].name == choice;
    });
    if (ci == std::string::npos && (choice == "0" || SameFolded(choice, "disabled"))) return off();
    if (ci == std::string::npos) {
        // A 1-based number.
        std::size_t n = 0;
        bool numeric = !choice.empty();
        for (char c : choice) {
            if (c < '0' || c > '9' || n > o.choices.size()) {
                numeric = false;
                break;
            }
            n = n * 10 + static_cast<std::size_t>(c - '0');
        }
        if (!numeric || n == 0 || n > o.choices.size()) {
            error = "option '" + o.name + "' has no single choice '" + choice + "'";
            return false;
        }
        ci = n - 1;
    }
    o.selected = ci + 1;
    error.clear();
    return true;
}

std::string chosen_gc_layout(const Package& package) {
    for (const Option& o : package.options) {
        if (o.selected == 0 || o.selected > o.choices.size()) continue;
        for (const std::string& id : o.choices[o.selected - 1].patches) {
            // Copies after the first are keyed id, '\x1f', 1, 2, ... (ParsePatchDef).
            for (std::size_t copy = 0;; ++copy) {
                const auto found = package.patches.find(copy == 0 ? id : id + '\x1f' + std::to_string(copy));
                if (found == package.patches.end()) break;
                if (!found->second.gc_layout.empty()) return found->second.gc_layout;
            }
        }
    }
    return package.gc_layout;
}

bool chosen_gc_layout_files(const Package& package, const std::string& pack_folder, std::string& layout,
                            std::string& gestures_folder) {
    layout.clear();
    gestures_folder.clear();
    const std::string named = chosen_gc_layout(package);
    std::string resolved;
    if (named.empty() || !resolve_path(pack_folder, named, resolved) || resolved.empty() || resolved == "/")
        return false;
    layout = resolved;
    gestures_folder = resolved.substr(0, resolved.rfind('/') + 1) + "gestures";
    return true;
}

bool plan_package(const Package& package, const DiscIdentity& disc, const PlanOptions& options,
                  Plan& output, std::string& error) {
    if (disc.id.size() != 6 || !IsAlnumUpper(disc.id)) {
        error = "invalid disc id";
        return false;
    }
    if (package.root.empty() || package.root[0] != '/' || package.root.size() > kMaxString || HasBadPathChars(package.root)) {
        error = "invalid package root";
        return false;
    }
    if (!package.filter.matches(disc)) {
        output = Plan();
        error.clear();
        return true;
    }
    // The plan copies every selected patch's entries: each copy's room is
    // asked for first, so a pack too big for the memory is an error.
    RoomBudget budget;
    const auto out_of_room = [&error]() {
        error = "allocation failure";
        return false;
    };
    std::vector<Selection> selected;
    for (const auto& o : package.options) {
        if (o.selected > o.choices.size()) {
            error = "invalid selection in option '" + o.name + "'";
            return false;
        }
        if (o.selected == 0) continue;
        const Choice& ch = o.choices[o.selected - 1];
        for (std::size_t r = 0; r < ch.patches.size(); ++r) {
            const std::string& pid = ch.patches[r];
            auto it = package.patches.find(pid);
            if (it == package.patches.end()) {
                error = "unresolved patch reference '" + pid + "'";
                return false;
            }
            Selection s;
            s.option = &o;
            s.choice = &ch;
            s.patch = &it->second;
            // The copy of the params below is the big allocation (all three
            // lists end up in s.params), so its room is asked for before it
            // is made, not after.
            std::size_t params_bytes = HeapBytes(ch.params) + HeapBytes(o.params);
            if (r < ch.patch_params.size()) params_bytes += HeapBytes(ch.patch_params[r]);
            if (!budget.need(sizeof(Selection) + HeapBytes(pid) + params_bytes)) return out_of_room();
            if (!try_reserve(s.patch_id, pid.size())) return out_of_room();
            s.patch_id = pid;
            // Riivolution lets an option's params win over its
            // choice's, and the reference's own win over both:
            // later entries win here.
            s.params = ch.params;
            s.params.insert(s.params.end(), o.params.begin(), o.params.end());
            if (r < ch.patch_params.size()) {
                s.params.insert(s.params.end(), ch.patch_params[r].begin(), ch.patch_params[r].end());
            }
            if (!try_push_back(selected, std::move(s))) {
                error = "allocation failure";
                return false;
            }
        }
    }
    Plan tmp;
    std::vector<std::string> unsupported;
    std::size_t memory_bytes = 0;
    for (const auto& sel : selected) {
        const Patch& p = *sel.patch;
        std::string base = package.root;
        if (!p.root.empty()) {
            if (!ResolveExternal(p.root, package.root, sel, disc, "patch root", base, error)) return false;
        }
        // Patches built in code rather than parsed may leave `order`
        // empty; treat that as kind-by-kind document order so nothing
        // selected is silently skipped.
        std::vector<PatchStep> order = p.order;
        if (order.empty()) {
            for (std::size_t i = 0; i < p.files.size(); ++i) order.push_back(PatchStep{PatchKind::File, i});
            for (std::size_t i = 0; i < p.folders.size(); ++i) order.push_back(PatchStep{PatchKind::Folder, i});
            for (std::size_t i = 0; i < p.memory.size(); ++i) order.push_back(PatchStep{PatchKind::Memory, i});
            for (std::size_t i = 0; i < p.savegames.size(); ++i) order.push_back(PatchStep{PatchKind::Savegame, i});
            for (std::size_t i = 0; i < p.dlc.size(); ++i) order.push_back(PatchStep{PatchKind::Dlc, i});
            for (std::size_t i = 0; i < p.shifts.size(); ++i) order.push_back(PatchStep{PatchKind::Shift, i});
        }
        for (const auto& step : order) {
            switch (step.kind) {
            case PatchKind::File: {
                if (step.index >= p.files.size()) { error = "corrupt patch order"; return false; }
                FilePatch f = p.files[step.index];
                if (!substitute_params(f.disc, sel.params, disc, f.disc, error)) {
                    error = Where(sel) + ": " + error;
                    return false;
                }
                f.disc = TidyDiscPath(f.disc);
                {
                    std::string perr;
                    if (!CheckDiscPath(f.disc, false, true, f.is_filename, perr)) {
                        error = Where(sel) + ": file " + perr;
                        return false;
                    }
                }
                if (!ResolveExternal(f.external, base, sel, disc, "external", f.external, error)) return false;
                if (f.is_filename && !options.allow_filename_targets) {
                    unsupported.push_back(Where(sel) + ": <file disc=\"" + f.disc + "\"> file-name lookup is not supported yet");
                }
                if (!budget.need(sizeof(FilePatch) + sizeof(PatchStep) + HeapBytes(f.disc) + HeapBytes(f.external)) ||
                    !try_push_back(tmp.files, std::move(f)) ||
                    !try_push_back(tmp.order, PatchStep{PatchKind::File, tmp.files.size() - 1})) {
                    return out_of_room();
                }
                break;
            }
            case PatchKind::Folder: {
                if (step.index >= p.folders.size()) { error = "corrupt patch order"; return false; }
                FolderPatch f = p.folders[step.index];
                if (!f.disc.empty()) {
                    if (!substitute_params(f.disc, sel.params, disc, f.disc, error)) {
                        error = Where(sel) + ": " + error;
                        return false;
                    }
                    f.disc = TidyDiscPath(f.disc);
                }
                {
                    std::string perr;
                    if (!CheckDiscPath(f.disc, true, true, f.is_name, perr)) {
                        error = Where(sel) + ": folder " + perr;
                        return false;
                    }
                }
                if (!ResolveExternal(f.external, base, sel, disc, "external", f.external, error)) return false;
                if (!options.allow_folders) {
                    unsupported.push_back(Where(sel) + ": <folder> patches are not supported yet");
                }
                if (!budget.need(sizeof(FolderPatch) + sizeof(PatchStep) + HeapBytes(f.disc) + HeapBytes(f.external)) ||
                    !try_push_back(tmp.folders, std::move(f)) ||
                    !try_push_back(tmp.order, PatchStep{PatchKind::Folder, tmp.folders.size() - 1})) {
                    return out_of_room();
                }
                break;
            }
            case PatchKind::Memory: {
                if (step.index >= p.memory.size()) { error = "corrupt patch order"; return false; }
                const MemoryPatch& listed = p.memory[step.index];
                memory_bytes += listed.value.size() + listed.original.size();
                if (memory_bytes > kMaxPlanMemoryBytes) {
                    error = Where(sel) + ": the selected <memory> patches carry more than 16 MiB of values in all";
                    return false;
                }
                if (!budget.need(sizeof(MemoryPatch) + sizeof(PatchStep) + listed.value.size() +
                                 listed.original.size() + HeapBytes(listed.valuefile))) {
                    return out_of_room();
                }
                MemoryPatch m = listed;
                if (!m.valuefile.empty()) {
                    if (!ResolveExternal(m.valuefile, base, sel, disc, "valuefile", m.valuefile, error)) return false;
                }
                if (!options.allow_memory) {
                    unsupported.push_back(Where(sel) + ": <memory> patches are not supported yet");
                }
                if (!try_push_back(tmp.memory, std::move(m)) ||
                    !try_push_back(tmp.order, PatchStep{PatchKind::Memory, tmp.memory.size() - 1})) {
                    return out_of_room();
                }
                break;
            }
            case PatchKind::Savegame: {
                if (step.index >= p.savegames.size()) { error = "corrupt patch order"; return false; }
                SavegamePatch s = p.savegames[step.index];
                if (!ResolveExternal(s.external, base, sel, disc, "external", s.external, error)) return false;
                if (!SavegameFolderAllowed(s.external)) {
                    error = Where(sel) + ": its <savegame> folder " + s.external +
                            " is the SD card's root, the packs' folder, or a folder RiftWii, the Homebrew Channel, "
                            "game images or other loaders' saves use; a save needs a folder of its own";
                    return false;
                }
                if (!options.allow_savegames) {
                    unsupported.push_back(Where(sel) + ": <savegame> redirection is not supported yet");
                }
                if (!budget.need(sizeof(SavegamePatch) + sizeof(PatchStep) + HeapBytes(s.external)) ||
                    !try_push_back(tmp.savegames, std::move(s)) ||
                    !try_push_back(tmp.order, PatchStep{PatchKind::Savegame, tmp.savegames.size() - 1})) {
                    return out_of_room();
                }
                break;
            }
            case PatchKind::Dlc: {
                if (step.index >= p.dlc.size()) { error = "corrupt patch order"; return false; }
                DlcPatch d = p.dlc[step.index];
                if (!ResolveExternal(d.external, base, sel, disc, "external", d.external, error)) return false;
                if (!options.allow_dlc) {
                    unsupported.push_back(Where(sel) + ": <dlc> redirection is not supported yet");
                }
                if (!budget.need(sizeof(DlcPatch) + sizeof(PatchStep) + HeapBytes(d.external)) ||
                    !try_push_back(tmp.dlc, std::move(d)) ||
                    !try_push_back(tmp.order, PatchStep{PatchKind::Dlc, tmp.dlc.size() - 1})) {
                    return out_of_room();
                }
                break;
            }
            case PatchKind::Shift: {
                if (step.index >= p.shifts.size()) { error = "corrupt patch order"; return false; }
                ShiftPatch s = p.shifts[step.index];
                for (std::string* path : {&s.source, &s.destination}) {
                    if (!substitute_params(*path, sel.params, disc, *path, error)) {
                        error = Where(sel) + ": " + error;
                        return false;
                    }
                    *path = TidyDiscPath(*path);
                    bool is_name = false;
                    std::string perr;
                    if (!CheckDiscPath(*path, false, true, is_name, perr) || is_name) {
                        error = Where(sel) + ": shift " + (perr.empty() ? "path must be absolute" : perr);
                        return false;
                    }
                }
                if (!budget.need(sizeof(ShiftPatch) + sizeof(PatchStep) + HeapBytes(s.source) +
                                 HeapBytes(s.destination)) ||
                    !try_push_back(tmp.shifts, std::move(s)) ||
                    !try_push_back(tmp.order, PatchStep{PatchKind::Shift, tmp.shifts.size() - 1})) {
                    return out_of_room();
                }
                break;
            }
            }
        }
    }
    if (!unsupported.empty()) {
        error = "cannot launch: ";
        for (std::size_t i = 0; i < unsupported.size(); ++i) {
            if (i > 0) error += "; ";
            error += unsupported[i];
        }
        return false;
    }
    output = std::move(tmp);
    error.clear();
    return true;
}
}  // namespace riftwii
