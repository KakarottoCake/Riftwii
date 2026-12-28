// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/parental.hpp"

#include <cstring>
#include <vector>

#include "riftwii/sha256.hpp"
#include "riftwii/textlines.hpp"

namespace riftwii {
namespace {

constexpr const char* kScheme = "pbkdf2-sha256";
// A Wii gets through 10,000 rounds in well under a second; a record asking
// for far more than that was not written by RiftWii.
constexpr unsigned kMaxRounds = 200000;

// Lower-case hex of exactly `size` bytes.
bool FromHex(const std::string& text, std::uint8_t* out, std::size_t size) {
    if (text.size() != size * 2) return false;
    for (std::size_t i = 0; i < size; ++i) {
        const int high = lower_hex_digit(text[2 * i]);
        const int low = lower_hex_digit(text[2 * i + 1]);
        if (high < 0 || low < 0) return false;
        out[i] = static_cast<std::uint8_t>(high * 16 + low);
    }
    return true;
}

// HMAC-SHA256 (RFC 2104) with a key shorter than a block, its two padded
// key blocks hashed once and copied for every message.
class HmacSha256 {
public:
    HmacSha256(const std::uint8_t* key, std::size_t size) {
        std::uint8_t inner[64], outer[64];
        for (std::size_t i = 0; i < 64; ++i) {
            const std::uint8_t k = i < size ? key[i] : 0;
            inner[i] = static_cast<std::uint8_t>(k ^ 0x36);
            outer[i] = static_cast<std::uint8_t>(k ^ 0x5c);
        }
        inner_.update(inner, sizeof inner);
        outer_.update(outer, sizeof outer);
    }
    Sha256Digest mac(const std::uint8_t* message, std::size_t size) const {
        Sha256 inner = inner_;
        inner.update(message, size);
        const Sha256Digest innerDigest = inner.finish();
        Sha256 outer = outer_;
        outer.update(innerDigest.data(), innerDigest.size());
        return outer.finish();
    }

private:
    Sha256 inner_;
    Sha256 outer_;
};

// PBKDF2's first (and only, for 32 bytes) block: RFC 8018, section 5.2.
Sha256Digest Pbkdf2(const std::string& pin, const std::uint8_t* salt, std::size_t saltSize, unsigned rounds) {
    const HmacSha256 hmac(reinterpret_cast<const std::uint8_t*>(pin.data()), pin.size());
    std::vector<std::uint8_t> first(salt, salt + saltSize);
    const std::uint8_t blockIndex[4] = {0, 0, 0, 1};
    first.insert(first.end(), blockIndex, blockIndex + 4);
    Sha256Digest u = hmac.mac(first.data(), first.size());
    Sha256Digest result = u;
    for (unsigned round = 1; round < rounds; ++round) {
        u = hmac.mac(u.data(), u.size());
        for (std::size_t i = 0; i < result.size(); ++i) result[i] ^= u[i];
    }
    return result;
}

struct Record {
    unsigned rounds = 0;
    std::uint8_t salt[kParentalSaltSize];
    Sha256Digest hash;
};

bool ParseRecord(const std::string& text, Record& out) {
    // scheme$rounds$salt$hash
    std::vector<std::string> parts;
    std::size_t at = 0;
    while (parts.size() < 5) {
        const std::size_t dollar = text.find('$', at);
        parts.push_back(text.substr(at, dollar == std::string::npos ? std::string::npos : dollar - at));
        if (dollar == std::string::npos) break;
        at = dollar + 1;
    }
    if (parts.size() != 4 || parts[0] != kScheme) return false;
    const std::string& rounds = parts[1];
    std::uint64_t value;
    if (rounds.size() > 6 || !decimal_value(rounds, kMaxRounds, value) || value == 0) return false;
    out.rounds = static_cast<unsigned>(value);
    return FromHex(parts[2], out.salt, kParentalSaltSize) && FromHex(parts[3], out.hash.data(), out.hash.size());
}

}  // namespace

bool parental_age_valid(int age) {
    for (int allowed : kParentalAges) {
        if (age == allowed) return true;
    }
    return false;
}

bool parental_pin_valid(const std::string& pin) {
    if (pin.size() != 4) return false;
    for (char c : pin) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

std::string parental_pin_record(const std::string& pin, const std::uint8_t (&salt)[kParentalSaltSize],
                                 unsigned rounds) {
    return parental_pin_valid(pin) ? password_record(pin, salt, rounds) : "";
}

std::string password_record(const std::string& pin, const std::uint8_t (&salt)[kParentalSaltSize],
                            unsigned rounds) {
    if (pin.empty() || pin.size() > 64 || rounds == 0 || rounds > kMaxRounds) return "";
    const Sha256Digest hash = Pbkdf2(pin, salt, kParentalSaltSize, rounds);
    return std::string(kScheme) + "$" + std::to_string(rounds) + "$" + hex_bytes(salt, kParentalSaltSize) + "$" +
           hex_bytes(hash.data(), hash.size());
}

bool parental_record_valid(const std::string& record) {
    Record parsed;
    return ParseRecord(record, parsed);
}

bool parental_pin_matches(const std::string& record, const std::string& pin) {
    return parental_pin_valid(pin) && password_matches(record, pin);
}

bool password_matches(const std::string& record, const std::string& pin) {
    Record parsed;
    if (!ParseRecord(record, parsed) || pin.empty() || pin.size() > 64) return false;
    const Sha256Digest hash = Pbkdf2(pin, parsed.salt, kParentalSaltSize, parsed.rounds);
    // Every byte compared, so the time taken says nothing about how close a guess was.
    std::uint8_t difference = 0;
    for (std::size_t i = 0; i < hash.size(); ++i) difference |= static_cast<std::uint8_t>(hash[i] ^ parsed.hash[i]);
    return difference == 0;
}

ParentalVerdict parental_verdict(const ParentalRules& rules, int minimum_age) {
    if (!rules.active) return ParentalVerdict::Allowed;
    const bool known = minimum_age >= 0;
    const bool restricted = known ? minimum_age > rules.highest_age : rules.restrict_unrated;
    if (!restricted) return ParentalVerdict::Allowed;
    return rules.hide ? ParentalVerdict::Hidden : ParentalVerdict::Locked;
}

}  // namespace riftwii
