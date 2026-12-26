// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// CTGP-R's signed lists of file digests (riftwii/ctgphash.hpp). The lists here are
// small made-up ones, signed with a throwaway test key (CTGP's own key is not ours
// to sign with); the real key's signatures are covered in ctgpdsa_tests.
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "ctgphash_lists.hpp"
#include "riftwii/ctgphash.hpp"
#include "riftwii/sha1.hpp"
#include <array>
#include <map>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

static const std::uint8_t kDigestOne[20] = {0xFE, 0x05, 0xBC, 0xDC, 0xDC, 0x49, 0x28, 0x01, 0x27, 0x81, 0xA5, 0xF1, 0xA2, 0xA7, 0x7C, 0xBB, 0x53, 0x98, 0xE1, 0x06};
static const std::uint8_t kDigestTwo[20] = {0xAD, 0x78, 0x2E, 0xCD, 0xAC, 0x77, 0x0F, 0xC6, 0xEB, 0x9A, 0x62, 0xE4, 0x4F, 0x90, 0x87, 0x3F, 0xB9, 0x7F, 0xB2, 0x6B};
static const std::uint8_t kTestListBadSize[203] = {
    0x48, 0x61, 0x68, 0x30, 0x00, 0x00, 0x04, 0xD2, 0x00, 0x00, 0x00, 0x00,
    0xE2, 0x83, 0xB8, 0x1B, 0xDD, 0x64, 0x49, 0x79, 0x3B, 0x89, 0x42, 0xCF,
    0xCC, 0x08, 0x17, 0x6C, 0xD3, 0xC5, 0xB7, 0x36, 0x54, 0x45, 0x53, 0x54,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x00, 0x00, 0x00, 0x2E,
    0x30, 0x2C, 0x02, 0x14, 0x54, 0x80, 0x0E, 0xC8, 0xC4, 0xF3, 0xBF, 0xBB,
    0x98, 0xDA, 0x70, 0x02, 0x62, 0x5B, 0x84, 0x94, 0x99, 0x4B, 0x3A, 0x10,
    0x02, 0x14, 0x3F, 0x73, 0x38, 0xEC, 0x4B, 0x3C, 0xB5, 0x08, 0x5D, 0x3D,
    0x27, 0xAA, 0xF1, 0x77, 0x78, 0x3F, 0x5E, 0x9E, 0xCC, 0xB3, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04,
    0x01, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03,
    0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x43, 0x00, 0x00, 0x00, 0x14,
    0x00, 0x00, 0x00, 0x0B, 0x00, 0x00, 0x00, 0x57, 0x00, 0x00, 0x00, 0x14,
    0x00, 0x41, 0x00, 0x6F, 0x6E, 0x65, 0x2E, 0x62, 0x69, 0x6E, 0x00, 0x74,
    0x77, 0x6F, 0x2E, 0x62, 0x69, 0x6E, 0x00, 0xFE, 0x05, 0xBC, 0xDC, 0xDC,
    0x49, 0x28, 0x01, 0x27, 0x81, 0xA5, 0xF1, 0xA2, 0xA7, 0x7C, 0xBB, 0x53,
    0x98, 0xE1, 0x06, 0xAD, 0x78, 0x2E, 0xCD, 0xAC, 0x77, 0x0F, 0xC6, 0xEB,
    0x9A, 0x62, 0xE4, 0x4F, 0x90, 0x87, 0x3F, 0xB9, 0x7F, 0xB2, 0x6B,
};

static CtgpDsaKey test_key() {
    CtgpDsaKey k;
    std::memcpy(k.p, kTestP, 64);
    std::memcpy(k.q, kTestQ, 20);
    std::memcpy(k.g, kTestG, 64);
    std::memcpy(k.y, kTestY, 64);
    return k;
}

template <std::size_t N>
static CtgpBytes vec(const std::uint8_t (&a)[N]) { return CtgpBytes(a, a + N); }

static void test_core_roles() {
    std::array<std::uint8_t, 20> boot{}, boat{}, beat{};
    boot[0] = 1;
    boat[0] = 2;
    beat[0] = 3;
    const auto hashes = CtgpHashList::unverified_for_tests({
        {"/debug/bigfile1.big", boot}, {"/debug/bigfile7.big", boat}, {"/debug/bigfile6.big", beat}});
    EXPECT_TRUE(ctgp_core_digest_matches(hashes, "BOOT.BIN", boot));
    EXPECT_TRUE(ctgp_core_digest_matches(hashes, "BOAT.BIN", boat));
    EXPECT_TRUE(ctgp_core_digest_matches(hashes, "BEAT.BIN", beat));
    EXPECT_TRUE(!ctgp_core_digest_matches(hashes, "BOOT.BIN", boat));
    EXPECT_TRUE(!ctgp_core_digest_matches(hashes, "BOAT.BIN", beat));
    EXPECT_TRUE(!ctgp_core_digest_matches(hashes, "BEAT.BIN", boot));
    EXPECT_TRUE(!ctgp_core_digest_matches(hashes, "OTHER.BIN", boot));
}

int main() {
    test_core_roles();
    const CtgpDsaKey key = test_key();
    std::string error;
    CtgpHashList list;
    const auto good = vec(kTestList);
    EXPECT_TRUE(ctgp_load_hash_list(good, "TEST", 0x01020304, list, error, &key));
    EXPECT_TRUE(list.file_count() == 2);
    std::array<std::uint8_t, 20> d{};
    EXPECT_TRUE(list.find("/A/one.bin", d) && std::memcmp(d.data(), kDigestOne, 20) == 0);
    EXPECT_TRUE(list.find("/two.bin", d) && std::memcmp(d.data(), kDigestTwo, 20) == 0);
    EXPECT_TRUE(!list.find("/A/two.bin", d));
    EXPECT_TRUE(!list.find("/A", d));          // a directory has no digest
    EXPECT_TRUE(!list.find("/missing", d));
    EXPECT_TRUE(!list.find("/A/ONE.BIN", d));  // exact names only

    // The signature rule alone (shared with the game-update path): the test
    // key's own list passes with it, CTGP-R's key and a damaged header do not.
    EXPECT_TRUE(ctgp_hash_list_signature_ok(good.data(), good.size(), error, &key));
    EXPECT_TRUE(!ctgp_hash_list_signature_ok(good.data(), good.size(), error));
    auto header_damaged = good;
    header_damaged[0x10] ^= 1;
    EXPECT_TRUE(!ctgp_hash_list_signature_ok(header_damaged.data(), header_damaged.size(), error, &key));
    EXPECT_TRUE(!ctgp_hash_list_signature_ok(nullptr, 0, error, &key));

    // CTGP's own key does not accept a list signed with the test key
    CtgpHashList other;
    EXPECT_TRUE(!ctgp_load_hash_list(good, "TEST", 0x01020304, other, error));
    EXPECT_TRUE(error.find("signature") != std::string::npos);

    // The channel signs only the first 20 bytes, so relabelling the name
    // and version keeps a valid signature. A CTGPR or CORE list is accepted on
    // its signature when its label is the version PACKAGES.BIN names (CTGP-R
    // re-issues them under the same number), and refused when it is not.
    // CORE's fixed addresses are guarded by its code (ctgp_core_code_is_tested).
    auto relabelled_as = [&](const char* name, std::uint32_t label) {
        auto relabelled = good;
        std::memset(relabelled.data() + 0x20, 0, 8);
        std::memcpy(relabelled.data() + 0x20, name, std::strlen(name));
        for (unsigned i = 0; i < 4; ++i) relabelled[0x28 + i] = static_cast<std::uint8_t>(label >> (24 - 8 * i));
        return relabelled;
    };
    EXPECT_TRUE(ctgp_load_hash_list(relabelled_as("CORE", 0x01030412u), "CORE", 0x01030412u, other, error, &key));
    EXPECT_TRUE(!ctgp_load_hash_list(relabelled_as("CORE", 0x01030411u), "CORE", 0x01030412u, other, error, &key));
    EXPECT_TRUE(error.find("another version") != std::string::npos);
    // A list ahead of the pack (CTGP-R's update part-way): the refusal says
    // how to finish it.
    EXPECT_TRUE(!ctgp_load_hash_list(relabelled_as("CORE", 0x01030413u), "CORE", 0x01030412u, other, error, &key));
    EXPECT_TRUE(error.find("through its channel") != std::string::npos);
    // No version known (PACKAGES.BIN names no CORE): not called "newer".
    EXPECT_TRUE(!ctgp_load_hash_list(relabelled_as("CORE", 0x01030413u), "CORE", 0, other, error, &key));
    EXPECT_TRUE(error.find("another version") != std::string::npos);
    {
        // The tested core code, by its own SHA-1s; anything else is refused.
        std::array<std::uint8_t, 20> boot{0x79, 0x0E, 0x0F, 0xED, 0x88, 0x66, 0x36, 0x6D, 0x7B, 0xA0,
                                          0x07, 0xC6, 0xFF, 0x5E, 0x7A, 0x0D, 0x66, 0x67, 0x2F, 0x18};
        EXPECT_TRUE(ctgp_core_code_is_tested("BOOT.BIN", boot));
        EXPECT_TRUE(!ctgp_core_code_is_tested("BOAT.BIN", boot));
        EXPECT_TRUE(!ctgp_core_code_is_tested("OTHER.BIN", boot));
        boot[19] ^= 1;
        EXPECT_TRUE(!ctgp_core_code_is_tested("BOOT.BIN", boot));
        const std::array<std::uint8_t, 20> boat{0x21, 0x00, 0x02, 0x02, 0xCD, 0x21, 0xAD, 0x99, 0x3E, 0x2C,
                                                0x8F, 0xBA, 0x1D, 0x7A, 0x8E, 0x46, 0x26, 0xAE, 0x68, 0xC6};
        const std::array<std::uint8_t, 20> beat{0x9F, 0x4D, 0xA5, 0x13, 0x97, 0x99, 0xD8, 0xA9, 0x36, 0x05,
                                                0xC6, 0xF7, 0x98, 0xCE, 0xE3, 0xCC, 0x3E, 0x92, 0x25, 0x43};
        EXPECT_TRUE(ctgp_core_code_is_tested("BOAT.BIN", boat));
        EXPECT_TRUE(ctgp_core_code_is_tested("BEAT.BIN", beat));
        // each file's digest only in its own role
        EXPECT_TRUE(!ctgp_core_code_is_tested("BEAT.BIN", boat));
        EXPECT_TRUE(!ctgp_core_code_is_tested("BOOT.BIN", beat));
        auto boat_changed = boat, beat_changed = beat;
        boat_changed[0] ^= 0x80;
        beat_changed[10] ^= 0x01;
        EXPECT_TRUE(!ctgp_core_code_is_tested("BOAT.BIN", boat_changed));
        EXPECT_TRUE(!ctgp_core_code_is_tested("BEAT.BIN", beat_changed));
    }
    {
        CtgpHashList update;
        EXPECT_TRUE(ctgp_load_hash_list(relabelled_as("CTGPR", 0x01031200u), "CTGPR", 0x01031200u, update, error, &key));
        EXPECT_TRUE(update.file_count() == 2);
        // its label must still be PACKAGES.BIN's version
        EXPECT_TRUE(!ctgp_load_hash_list(relabelled_as("CTGPR", 0x01031199u), "CTGPR", 0x01031200u, update, error, &key));
        EXPECT_TRUE(error.find("another version") != std::string::npos);
        // and its signature must verify
        auto forged = relabelled_as("CTGPR", 0x01031200u);
        forged[0x34] ^= 0x01;
        EXPECT_TRUE(!ctgp_load_hash_list(forged, "CTGPR", 0x01031200u, update, error, &key));
        // A version that also has a known body (1.03.1192/1196) accepts a
        // different signed body with the same label: CTGP-R updated a 1196
        // card's tracks and CTGPR.HSH without changing its version.
        EXPECT_TRUE(ctgp_load_hash_list(relabelled_as("CTGPR", 0x01031192u), "CTGPR", 0x01031192u, update, error, &key));
        EXPECT_TRUE(ctgp_load_hash_list(relabelled_as("CTGPR", 0x01031196u), "CTGPR", 0x01031196u, update, error, &key));
        // but its label must still be PACKAGES.BIN's version
        EXPECT_TRUE(!ctgp_load_hash_list(relabelled_as("CTGPR", 0x01031192u), "CTGPR", 0x01031196u, update, error, &key));
        EXPECT_TRUE(error.find("another version") != std::string::npos);
        // Production passes no key: the signature is checked with CTGP-R's
        // built-in key, and that check alone decides. This list is signed
        // with the test key, so it is refused for its signature, never
        // because no key was passed (CTGP-R's own signatures are CTGP data,
        // not shipped here; ctgpdsa_tests checks the built-in key).
        EXPECT_TRUE(!ctgp_load_hash_list(relabelled_as("CTGPR", 0x01031200u), "CTGPR", 0x01031200u, update, error));
        EXPECT_TRUE(error.find("does not verify") != std::string::npos);
    }

    EXPECT_TRUE(ctgp_has_hash_reference("CORE", 0x01030412));
    // Both PACKAGES.BIN CTGPR builds (1192 and 1196) bind to the one CTGPR.HSH
    // body, since CTGP did not re-version the list between them.
    EXPECT_TRUE(ctgp_has_hash_reference("CTGPR", 0x01031192));
    EXPECT_TRUE(ctgp_has_hash_reference("CTGPR", 0x01031196));
    EXPECT_TRUE(!ctgp_has_hash_reference("CORE", 0x01030413));

    // The fix for the 1196 card: a list whose own version label (0x28) differs
    // from the PACKAGES.BIN version still loads when its body matches the signed
    // reference. A real card has PACKAGES.BIN CTGPR 0x01031196 but a CTGPR.HSH
    // still labelled 0x01031192. The reference is supplied here because the real
    // list body is CTGP data we do not ship; production uses the built-in
    // CTGPR/CORE references keyed on the PACKAGES.BIN version.
    {
        const Sha1Digest bd = sha1(good.data() + 0x60, good.size() - 0x60);
        std::array<std::uint8_t, 20> body{};
        std::memcpy(body.data(), bd.data(), 20);
        auto relabelled = good;
        const std::uint32_t label = 0x01031192u;  // the card's CTGPR.HSH 0x28 label
        for (unsigned i = 0; i < 4; ++i) relabelled[0x28 + i] = static_cast<std::uint8_t>(label >> (24 - 8 * i));
        // label (0x01031192) != requested PACKAGES.BIN version (0x01031196), but
        // the body matches the reference, so the list is accepted.
        CtgpHashList ok_list;
        EXPECT_TRUE(ctgp_load_hash_list(relabelled, "TEST", 0x01031196u, ok_list, error, &key, &body));
        EXPECT_TRUE(ok_list.file_count() == 2);
        // A relabelled older list whose body is not the reference is still
        // refused, label and version mismatch and all.
        auto wrong = body;
        wrong[0] ^= 0x01;
        CtgpHashList refused;
        EXPECT_TRUE(!ctgp_load_hash_list(relabelled, "TEST", 0x01031196u, refused, error, &key, &wrong));
    }

    // another package, another version
    EXPECT_TRUE(!ctgp_load_hash_list(good, "OTHER", 0x01020304, other, error, &key));
    EXPECT_TRUE(!ctgp_load_hash_list(good, "TEST", 0x01020305, other, error, &key));
    // a size field that is not the file's size (validly signed)
    EXPECT_TRUE(!ctgp_load_hash_list(vec(kTestListBadSize), "TEST", 0x01020304, other, error, &key));
    // the part of the body digest the signature does not cover, and the body itself
    for (std::size_t at : {std::size_t(20), std::size_t(31), std::size_t(0x60), good.size() - 1, good.size() - 25}) {
        auto bad = good;
        bad[at] ^= 0x01;
        EXPECT_TRUE(!ctgp_load_hash_list(bad, "TEST", 0x01020304, other, error, &key));
    }
    // the covered header bytes and the signature
    for (std::size_t at : {std::size_t(0), std::size_t(5), std::size_t(10), std::size_t(15), std::size_t(19), std::size_t(0x34), std::size_t(0x40)}) {
        auto bad = good;
        bad[at] ^= 0x01;
        EXPECT_TRUE(!ctgp_load_hash_list(bad, "TEST", 0x01020304, other, error, &key));
    }
    // truncated, empty, an oversize signature length
    EXPECT_TRUE(!ctgp_load_hash_list(CtgpBytes(good.begin(), good.begin() + 0x50), "TEST", 0x01020304, other, error, &key));
    EXPECT_TRUE(!ctgp_load_hash_list(CtgpBytes(), "TEST", 0x01020304, other, error, &key));
    auto longsig = good;
    longsig[0x2F] = 0x31;
    EXPECT_TRUE(!ctgp_load_hash_list(longsig, "TEST", 0x01020304, other, error, &key));
    // a name longer than eight characters cannot be a package
    EXPECT_TRUE(!ctgp_load_hash_list(good, "TOOLONGNAME", 0x01020304, other, error, &key));

    // Directly loaded track hashes need the channel's signed debug name.
    const CtgpBytes tracks(255 * 20, 0x5A);
    const auto tracks_digest = sha1(tracks.data(), tracks.size());
    const auto track_list = CtgpHashList::unverified_for_tests({{"/debug/smallfile.sml", tracks_digest}});
    EXPECT_TRUE(track_list.matches_digest("/debug/smallfile.sml", tracks_digest));
    auto changed_tracks = tracks;
    changed_tracks[100] ^= 1;
    EXPECT_TRUE(!track_list.matches_digest("/debug/smallfile.sml", sha1(changed_tracks.data(), changed_tracks.size())));
    EXPECT_TRUE(!track_list.matches_digest("/deyazhashes.hsh", tracks_digest));

    // Membership by digest (not by name): the native launch confirms directly
    // placed loader code this way, since it does not know the names CORE.HSH
    // gives those files. The digests of the verified list's two files are found;
    // a digest with one byte flipped is not.
    std::array<std::uint8_t, 20> probe{};
    std::memcpy(probe.data(), kDigestOne, 20);
    EXPECT_TRUE(list.contains_digest(probe));
    std::memcpy(probe.data(), kDigestTwo, 20);
    EXPECT_TRUE(list.contains_digest(probe));
    probe[0] ^= 0x01;
    EXPECT_TRUE(!list.contains_digest(probe));

    // Three blobs whose SHA-1s are in a (synthetic) list pass; flipping one byte
    // of one blob makes its digest absent, so that one fails.
    const std::vector<std::uint8_t> blob_a = {'c', 't', 'g', 'p', 'B', 'O', 'O', 'T'};
    const std::vector<std::uint8_t> blob_b = {'c', 't', 'g', 'p', 'B', 'O', 'A', 'T'};
    const std::vector<std::uint8_t> blob_c = {'c', 't', 'g', 'p', 'B', 'E', 'A', 'T'};
    std::map<std::string, std::array<std::uint8_t, 20>> code_digests;
    code_digests["/PACKAGES/CORE/BOOT.BIN"] = sha1(blob_a.data(), blob_a.size());
    code_digests["/PACKAGES/CORE/BOAT.BIN"] = sha1(blob_b.data(), blob_b.size());
    code_digests["/PACKAGES/CORE/BEAT.BIN"] = sha1(blob_c.data(), blob_c.size());
    const CtgpHashList core = CtgpHashList::unverified_for_tests(code_digests);
    EXPECT_TRUE(core.contains_digest(sha1(blob_a.data(), blob_a.size())));
    EXPECT_TRUE(core.contains_digest(sha1(blob_b.data(), blob_b.size())));
    EXPECT_TRUE(core.contains_digest(sha1(blob_c.data(), blob_c.size())));
    std::vector<std::uint8_t> tampered = blob_b;
    tampered[0] ^= 0x01;
    EXPECT_TRUE(!core.contains_digest(sha1(tampered.data(), tampered.size())));

    if (g_failures) {
        std::cerr << g_failures << " failures" << std::endl;
        return 1;
    }
    std::cout << "ctgphash tests passed" << std::endl;
    return 0;
}
