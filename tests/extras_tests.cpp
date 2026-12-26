// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The launch extras: HTTP for the downloads, cheat files and their GCT,
// the video mode patcher, and the settings file.
#include "riftwii/ca_riftwii_wfc.hpp"
#include "riftwii/cheats.hpp"
#include "riftwii/codehook.hpp"
#include "riftwii/coverart.hpp"
#include "riftwii/gamelang.hpp"
#include "riftwii/http.hpp"
#include "riftwii/langfile.hpp"
#include "riftwii/launch.hpp"
#include "riftwii/playhistory.hpp"
#include "riftwii/playtime.hpp"
#include "riftwii/returnto.hpp"
#include "riftwii/launchargs.hpp"
#include "riftwii/settingsfile.hpp"
#include "riftwii/update.hpp"
#include "riftwii/wfcpatch.hpp"
#include "riftwii/videopatch.hpp"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) do { if (cond) { std::cerr << "FAILED: false expected for " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

namespace {

std::vector<std::uint8_t> bytes(const std::string& s) { return std::vector<std::uint8_t>(s.begin(), s.end()); }

void TestReleaseAssetObjects() {
    const std::string url = "https://github.com/KakarottoCake/Riftwii/releases/download/v2610/";
    const std::string digest(64, 'a');
    const std::string next = "{\"name\":\"other.zip\",\"size\":99,\"digest\":\"sha256:" + digest +
                             "\",\"browser_download_url\":\"" + url + "other.zip\"}";
    ReleaseAsset asset;
    asset.url = "unchanged";
    asset.sha256 = "unchanged";
    asset.size = 17;

    // A missing field belongs to this asset, never the next asset or release.
    EXPECT_FALSE(release_asset_from_json(
        "{\"assets\":[{\"name\":\"riftwii.dol\"}," + next + "]}", "riftwii.dol", asset));
    EXPECT_EQ(asset.url, "unchanged");
    EXPECT_EQ(asset.sha256, "unchanged");
    EXPECT_TRUE(asset.size == 17);

    // GitHub's field order is not part of the asset's identity.
    const std::string reordered = "{\"assets\":[{\"browser_download_url\":\"" + url +
        "riftwii.dol\",\"digest\":\"sha256:" + digest + "\",\"size\":42,\"name\":\"riftwii.dol\"}]}";
    EXPECT_TRUE(release_asset_from_json(reordered, "riftwii.dol", asset));
    EXPECT_EQ(asset.url, url + "riftwii.dol");
    EXPECT_EQ(asset.sha256, digest);
    EXPECT_TRUE(asset.size == 42);

    // An uploader's members and braces in a string cannot become asset fields.
    const std::string nested = "{\"assets\":[{\"name\":\"riftwii.dol\",\"uploader\":{\"size\":999,"
        "\"digest\":\"sha256:" + std::string(64, 'b') + "\",\"note\":\"} \\\" {\","
        "\"browser_download_url\":\"" + url + "wrong.zip\"},\"size\":42,\"digest\":\"sha256:" + digest +
        "\",\"browser_download_url\":\"" + url + "riftwii.dol\"}]}";
    EXPECT_TRUE(release_asset_from_json(nested, "riftwii.dol", asset));
    EXPECT_EQ(asset.url, url + "riftwii.dol");
    EXPECT_EQ(asset.sha256, digest);
    EXPECT_TRUE(asset.size == 42);

    EXPECT_FALSE(release_asset_from_json("{\"name\":\"riftwii.dol\",\"assets\":[" + next + "]}",
                                         "riftwii.dol", asset));
    EXPECT_FALSE(release_asset_from_json("{\"assets\":[{\"uploader\":{\"name\":\"riftwii.dol\"},"
        "\"browser_download_url\":\"" + url + "other.zip\"}]}", "riftwii.dol", asset));

    // Optional metadata after the URL must still be retained.
    const std::string after_url = "[{\"assets\":[{\"name\":\"riftwii.dol\",\"browser_download_url\":\"" +
        url + "riftwii.dol\",\"size\":42,\"digest\":\"sha256:" + digest + "\"}]}]";
    EXPECT_TRUE(release_asset_from_json(after_url, "riftwii.dol", asset));
    EXPECT_EQ(asset.sha256, digest);
    EXPECT_TRUE(asset.size == 42);
    EXPECT_FALSE(release_asset_from_json(after_url.substr(0, after_url.size() - 3), "riftwii.dol", asset));
    EXPECT_FALSE(release_asset_from_json("[{\"assets\":[{\"name\":\"riftwii.dol\"}]}," +
        reordered + "]", "riftwii.dol", asset));
    EXPECT_TRUE(release_asset_from_json("[{\"assets\":[]}," + reordered + "]", "riftwii.dol", asset));

    // Skipped JSON values need no allocations and have a fixed depth limit.
    const std::string valid = "{\"ignored\":[true,false,null,-1.5e+2,{\"body\":\"\\u1234\"}],\"assets\":["
        "{\"name\":\"riftwii.dol\",\"browser_download_url\":\"" + url + "riftwii.dol\"}]}";
    EXPECT_TRUE(release_asset_from_json(valid, "riftwii.dol", asset));
    EXPECT_TRUE(asset.sha256.empty());
    EXPECT_TRUE(asset.size == 0);
    EXPECT_FALSE(release_asset_from_json(valid + " trailing", "riftwii.dol", asset));
    EXPECT_FALSE(release_asset_from_json("{\"ignored\":" + std::string(20, '[') + "0" +
        std::string(20, ']') + ",\"assets\":[]}", "riftwii.dol", asset));
    for (const char* invalid : {"", "{", "[}", "{\"assets\":[,]}", "{\"assets\":[],,}",
                                "{\"ignored\":01}", "{\"ignored\":1e+}", "{\"ignored\":\"\\q\"}",
                                "{\"ignored\":\"\\uXYZ0\"}"}) {
        EXPECT_FALSE(release_asset_from_json(invalid, "riftwii.dol", asset));
    }
}

void TestReleaseMetadataPolicy() {
    std::string tag;
    ReleaseAsset out;
    const std::string url = "https://github.com/KakarottoCake/Riftwii/releases/download/v1/riftwii.dol";
    auto asset_doc = [&](const std::string& digest_field, const std::string& size_field) {
        std::string doc = "{\"assets\":[{\"name\":\"riftwii.dol\",\"browser_download_url\":\"" + url + "\"";
        if (!digest_field.empty()) doc += "," + digest_field;
        if (!size_field.empty()) doc += "," + size_field;
        return doc + "}]}";
    };
    auto refused_asset = [&](const std::string& doc) {
        out.url = "unchanged";
        out.sha256 = "unchanged";
        out.size = 17ull;
        EXPECT_FALSE(release_asset_from_json(doc, "riftwii.dol", out));
        EXPECT_EQ(out.url, "unchanged");
        EXPECT_EQ(out.sha256, "unchanged");
        EXPECT_TRUE(out.size == 17ull);
    };
    auto refused_tag = [&](const std::string& doc) {
        tag = "unchanged";
        EXPECT_FALSE(release_tag_from_json(doc, tag));
        EXPECT_EQ(tag, "unchanged");
    };
    // Only the root object's own tag counts, never a nested one.
    EXPECT_TRUE(release_tag_from_json("{\"nested\":{\"tag_name\":\"vFake\"},\"tag_name\":\"vReal\"}", tag));
    EXPECT_EQ(tag, "vReal");
    refused_tag("{\"nested\":{\"tag_name\":\"v1\"}}");
    // A string value that looks like a key never counts.
    EXPECT_TRUE(release_tag_from_json("{\"body\":\"tag_name\",\"tag_name\":\"v2\"}", tag));
    EXPECT_EQ(tag, "v2");
    // An array answer reads the first release only, which must be an object.
    EXPECT_TRUE(release_tag_from_json("[{\"tag_name\":\"v1\"},{\"tag_name\":\"v2\"}]", tag));
    EXPECT_EQ(tag, "v1");
    refused_tag("[42,{\"tag_name\":\"v1\"}]");
    refused_tag("[\"v1\"]");
    // The whole document must parse with nothing after it.
    refused_tag("{\"tag_name\":\"v1\"} trailing");
    refused_tag("{\"tag_name\":\"v1\"} {}");
    // After decoding the tag is 1..64 bytes of the URL-safe set.
    const std::string ok64(64, 'x');
    EXPECT_TRUE(release_tag_from_json("{\"tag_name\":\"" + ok64 + "\"}", tag));
    EXPECT_EQ(tag, ok64);
    refused_tag("{\"tag_name\":\"" + std::string(65, 'x') + "\"}");
    refused_tag("{\"tag_name\":\"\"}");
    refused_tag("{\"tag_name\":\"a\\nb\"}");
    // tag_name null, 42, {} and missing.
    refused_tag("{\"tag_name\":null}");
    refused_tag("{\"tag_name\":42}");
    refused_tag("{\"tag_name\":{}}");
    refused_tag("{}");
    // Only A-Z a-z 0-9 . _ + - pass; anything else after decoding refuses the tag.
    refused_tag("{\"tag_name\":\"v1/2\"}");
    refused_tag("{\"tag_name\":\"v1?2\"}");
    refused_tag("{\"tag_name\":\"v1%2\"}");
    refused_tag("{\"tag_name\":\"v1 2\"}");
    refused_tag("{\"tag_name\":\"v1\\u002f2\"}");
    EXPECT_TRUE(release_tag_from_json("{\"tag_name\":\"v2610-691\"}", tag));
    EXPECT_EQ(tag, "v2610-691");
    EXPECT_TRUE(release_tag_from_json("{\"tag_name\":\"v1.2_3+4-5\"}", tag));
    EXPECT_EQ(tag, "v1.2_3+4-5");
    // Escapes decode before the length and character checks.
    EXPECT_TRUE(release_tag_from_json("{\"tag_name\":\"\\u0076\\u00312\"}", tag));
    EXPECT_EQ(tag, "v12");
    std::string a64_escaped;
    for (int i = 0; i < 64; ++i) a64_escaped += "\\u0061";
    EXPECT_TRUE(release_tag_from_json("{\"tag_name\":\"" + a64_escaped + "\"}", tag));
    EXPECT_EQ(tag, std::string(64, 'a'));
    std::string a65_escaped;
    for (int i = 0; i < 65; ++i) a65_escaped += "\\u0061";
    refused_tag("{\"tag_name\":\"" + a65_escaped + "\"}");
    // A surrogate pair is refused as a tag now; it still decodes elsewhere.
    refused_tag("{\"tag_name\":\"v\\uD83D\\uDE00\"}");
    EXPECT_TRUE(release_asset_from_json("{\"assets\":[{\"name\":\"riftwii\\uD83D\\uDE00.dol\",\"browser_download_url\":\"" + url + "\"}]}", "riftwii\xF0\x9F\x98\x80.dol", out));
    EXPECT_EQ(out.url, url);
    refused_tag("{\"tag_name\":\"\\uD83D\"}");
    refused_tag("{\"tag_name\":\"\\uDE00\\uD83D\"}");
    refused_tag("{\"tag_name\":\"a\\u0000b\"}");
    // Names and URLs match after decoding.
    EXPECT_TRUE(release_asset_from_json("{\"assets\":[{\"name\":\"riftwii\\u002edol\",\"browser_download_url\":\"" + url + "\"}]}", "riftwii.dol", out));
    EXPECT_EQ(out.url, url);
    const std::string slash_url = "https:\\/\\/github.com\\/KakarottoCake\\/Riftwii\\/releases\\/download\\/v1\\/riftwii.dol";
    EXPECT_TRUE(release_asset_from_json("{\"assets\":[{\"name\":\"riftwii.dol\",\"browser_download_url\":\"" + slash_url + "\"}]}", "riftwii.dol", out));
    EXPECT_EQ(out.url, url);
    // A NUL escape in a name means no match; in a URL or digest it refuses the asset.
    refused_asset("{\"assets\":[{\"name\":\"riftwii\\u0000.dol\",\"browser_download_url\":\"" + url + "\"}]}");
    refused_asset("{\"assets\":[{\"name\":\"riftwii.dol\",\"browser_download_url\":\"https://github.com/KakarottoCake/Riftwii/releases/download/v1/riftwii\\u0000.dol\"}]}");
    // A high surrogate not followed by a low surrogate refuses the asset.
    refused_asset("{\"assets\":[{\"name\":\"riftwii\\uD83DA.dol\",\"browser_download_url\":\"" + url + "\"}]}");
    // Hex digits in escapes are case-insensitive.
    EXPECT_TRUE(release_asset_from_json("{\"assets\":[{\"name\":\"riftwii\\uD83D\\uDe00.dol\",\"browser_download_url\":\"" + url + "\"}]}", "riftwii\xF0\x9F\x98\x80.dol", out));
    EXPECT_EQ(out.url, url);
    // Missing or null digest leaves sha256 empty.
    EXPECT_TRUE(release_asset_from_json(asset_doc("", ""), "riftwii.dol", out));
    EXPECT_TRUE(out.sha256.empty());
    EXPECT_TRUE(release_asset_from_json(asset_doc("\"digest\":null", ""), "riftwii.dol", out));
    EXPECT_TRUE(out.sha256.empty());
    const std::string hex(64, 'a');
    EXPECT_TRUE(release_asset_from_json(asset_doc("\"digest\":\"sha256:" + hex + "\"", ""), "riftwii.dol", out));
    EXPECT_EQ(out.sha256, hex);
    const std::string upper(64, 'A');
    EXPECT_TRUE(release_asset_from_json(asset_doc("\"digest\":\"sha256:" + upper + "\"", ""), "riftwii.dol", out));
    EXPECT_EQ(out.sha256, hex);
    refused_asset(asset_doc("\"digest\":\"sha256:" + std::string(10, 'a') + "\\u0000" + std::string(53, 'a') + "\"", ""));
    // Any other present digest refuses the asset.
    refused_asset(asset_doc("\"digest\":\"sha256:" + std::string(63, 'a') + "\"", ""));
    refused_asset(asset_doc("\"digest\":\"sha256:" + std::string(64, 'a') + "b\"", ""));
    std::string nonhex = hex;
    nonhex[0] = 'z';
    refused_asset(asset_doc("\"digest\":\"sha256:" + nonhex + "\"", ""));
    refused_asset(asset_doc("\"digest\":\"sha512:" + hex + "\"", ""));
    refused_asset(asset_doc("\"digest\":42", ""));
    refused_asset(asset_doc("\"digest\":true", ""));
    refused_asset(asset_doc("\"digest\":false", ""));
    refused_asset(asset_doc("\"digest\":{}", ""));
    // Missing or null size leaves size unknown.
    EXPECT_TRUE(release_asset_from_json(asset_doc("", ""), "riftwii.dol", out));
    EXPECT_TRUE(out.size == 0ull);
    EXPECT_TRUE(release_asset_from_json(asset_doc("", "\"size\":null"), "riftwii.dol", out));
    EXPECT_TRUE(out.size == 0ull);
    EXPECT_TRUE(release_asset_from_json(asset_doc("", "\"size\":42"), "riftwii.dol", out));
    EXPECT_TRUE(out.size == 42ull);
    EXPECT_TRUE(release_asset_from_json(asset_doc("", "\"size\":18446744073709551615"), "riftwii.dol", out));
    EXPECT_TRUE(out.size == 18446744073709551615ull);
    EXPECT_TRUE(release_asset_from_json("{\"assets\":[{\"name\":\"riftwii.dol\",\"browser_download_url\":\"" + url + "\",\"size\" : 42 }]}", "riftwii.dol", out));
    EXPECT_TRUE(out.size == 42ull);
    // Anything but a plain 1..2^64-1 integer refuses the asset.
    refused_asset(asset_doc("", "\"size\":0"));
    refused_asset(asset_doc("", "\"size\":-1"));
    refused_asset(asset_doc("", "\"size\":01"));
    refused_asset(asset_doc("", "\"size\":1.5"));
    refused_asset(asset_doc("", "\"size\":1e3"));
    refused_asset(asset_doc("", "\"size\":\"42\""));
    refused_asset(asset_doc("", "\"size\":true"));
    refused_asset(asset_doc("", "\"size\":18446744073709551616"));
    // A refused first match is never replaced by an older release.
    {
        const std::string bad_digest = "{\"assets\":[{\"name\":\"riftwii.dol\",\"browser_download_url\":\"" + url + "\",\"digest\":\"sha256:" + std::string(63, 'a') + "\"}]}";
        const std::string good_digest = "{\"assets\":[{\"name\":\"riftwii.dol\",\"browser_download_url\":\"" + url + "\",\"digest\":\"sha256:" + hex + "\"}]}";
        refused_asset("[" + bad_digest + "," + good_digest + "]");
        const std::string size_zero = "{\"assets\":[{\"name\":\"riftwii.dol\",\"browser_download_url\":\"" + url + "\",\"size\":0}]}";
        const std::string size_ok = "{\"assets\":[{\"name\":\"riftwii.dol\",\"browser_download_url\":\"" + url + "\"}]}";
        refused_asset("[" + size_zero + "," + size_ok + "]");
    }
    // A realistic /releases/latest object: extra members are skipped.
    {
        const std::string real_url = "https://github.com/KakarottoCake/Riftwii/releases/download/v2610-691/riftwii.dol";
        const std::string latest =
            "{\"url\":\"https://api.github.com/repos/KakarottoCake/Riftwii/releases/1\","
            "\"id\":1,"
            "\"tag_name\":\"v2610-691\","
            "\"name\":\"v2610-691\","
            "\"author\":{\"login\":\"someone\",\"id\":2,\"type\":\"User\"},"
            "\"uploader\":{\"login\":\"someone\",\"id\":2,\"type\":\"User\"},"
            "\"assets\":[{"
            "\"id\":10,"
            "\"name\":\"riftwii.dol\","
            "\"label\":null,"
            "\"content_type\":\"application/octet-stream\","
            "\"state\":\"uploaded\","
            "\"size\":12345,"
            "\"digest\":null,"
            "\"download_count\":7,"
            "\"created_at\":\"2026-01-01T00:00:00Z\","
            "\"browser_download_url\":\"" + real_url + "\","
            "\"uploader\":{\"login\":\"someone\",\"id\":2,\"type\":\"User\"}"
            "}],"
            "\"reactions\":{\"total_count\":0}}";
        EXPECT_TRUE(release_tag_from_json(latest, tag));
        EXPECT_EQ(tag, "v2610-691");
        EXPECT_TRUE(release_asset_from_json(latest, "riftwii.dol", out));
        EXPECT_EQ(out.url, real_url);
        EXPECT_TRUE(out.size == 12345ull);
        EXPECT_TRUE(out.sha256.empty());
    }
    // "." and ".." would climb out of tags/ in the API address.
    refused_tag("{\"tag_name\":\".\"}");
    refused_tag("{\"tag_name\":\"..\"}");
    EXPECT_TRUE(release_tag_from_json("{\"tag_name\":\"v1.0\"}", tag));
    EXPECT_EQ(tag, "v1.0");
}

void TestReleaseMonthAndHttpDate() {
    // 2026-10-01 00:00 UTC, 2026-11-01, 2028-02-01 and 2028-03-01.
    EXPECT_EQ(release_month_start("2610-810"), static_cast<std::time_t>(1790812800));
    EXPECT_EQ(release_month_start("2610"), static_cast<std::time_t>(1790812800));
    EXPECT_EQ(release_month_start("2611-3"), static_cast<std::time_t>(1793491200));
    EXPECT_EQ(release_month_start("2802-1"), static_cast<std::time_t>(1832976000));
    EXPECT_EQ(release_month_start("2803-1"), static_cast<std::time_t>(1835481600));
    // Not YYMM-N.
    EXPECT_EQ(release_month_start("test"), static_cast<std::time_t>(0));
    EXPECT_EQ(release_month_start("2613-1"), static_cast<std::time_t>(0));
    EXPECT_EQ(release_month_start("26100"), static_cast<std::time_t>(0));
    EXPECT_EQ(release_month_start("261"), static_cast<std::time_t>(0));

    std::time_t date = 0;
    EXPECT_TRUE(http_date_parse("Tue, 03 Nov 2026 08:41:22 GMT", date));
    EXPECT_EQ(date, static_cast<std::time_t>(1793695282));
    EXPECT_TRUE(http_date_parse("Tue, 29 Feb 2028 00:00:00 GMT", date));
    EXPECT_EQ(date, static_cast<std::time_t>(1835395200));
    EXPECT_TRUE(http_date_parse("Thu, 01 Jan 1970 00:00:00 GMT", date));
    EXPECT_EQ(date, static_cast<std::time_t>(0));
    EXPECT_FALSE(http_date_parse("Tue, 03 Nov 2026 08:41:22 UTC", date));
    EXPECT_FALSE(http_date_parse("Tue, 03 Now 2026 08:41:22 GMT", date));
    EXPECT_FALSE(http_date_parse("Tue, 3 Nov 2026 08:41:22 GMT", date));
    EXPECT_FALSE(http_date_parse("Tuesday, 03-Nov-26 08:41:22 GMT", date));
    EXPECT_FALSE(http_date_parse("Tue, 03 Nov 2026 24:00:00 GMT", date));
    EXPECT_FALSE(http_date_parse("Bad, 03 Nov 2026 08:41:22 GMT", date));
    EXPECT_FALSE(http_date_parse("Wed, 03 Nov 2026 08:41:22 GMT", date));
    EXPECT_FALSE(http_date_parse("Tue, 31 Nov 2026 08:41:22 GMT", date));
    EXPECT_FALSE(http_date_parse("Sun, 29 Feb 2026 00:00:00 GMT", date));
    EXPECT_TRUE(http_date_parse("Tue, 29 Feb 2000 00:00:00 GMT", date));
    EXPECT_FALSE(http_date_parse("Fri, 29 Feb 2100 00:00:00 GMT", date));
    EXPECT_FALSE(http_date_parse("", date));
}

void TestTlsFailureReason() {
    EXPECT_EQ(tls_failure_reason(31, 0), "");
    EXPECT_EQ(tls_failure_reason(0, 0), "");
    EXPECT_EQ(tls_failure_reason(32, 0), "");
    EXPECT_EQ(tls_failure_reason(33, 0), "the certificate was not accepted");
    EXPECT_EQ(tls_failure_reason(63, 0), "the certificate was not accepted");
    EXPECT_EQ(tls_failure_reason(64, 0), "");
    EXPECT_EQ(tls_failure_reason(100, 0), "");
    EXPECT_EQ(tls_failure_reason(256 + 40, 0), "");
    EXPECT_EQ(tls_failure_reason(512 + 40, 0), "");
    EXPECT_EQ(tls_failure_reason(54, 0),
              "the certificate is outside its valid dates; the Wii's clock says "
              "1970-01-01; if that date is wrong, set it in Wii Settings");
    EXPECT_EQ(tls_failure_reason(54, 951782400),
              "the certificate is outside its valid dates; the Wii's clock says "
              "2000-02-29; if that date is wrong, set it in Wii Settings");
    EXPECT_EQ(tls_failure_reason(53, 0),
              "the certificate is outside its valid dates; the Wii's clock says "
              "1970-01-01; if that date is wrong, set it in Wii Settings");
    EXPECT_EQ(tls_failure_reason(56, 0),
              "the certificate is for a different server; something on the network may be "
              "redirecting the connection");
    EXPECT_EQ(tls_failure_reason(52, 0),
              "the server's certificate chain does not check out; something on the network may be "
              "intercepting the connection");
    EXPECT_EQ(tls_failure_reason(55, 0),
              "the server's certificate chain does not check out; something on the network may be "
              "intercepting the connection");
    EXPECT_EQ(tls_failure_reason(58, 0),
              "the server's certificate chain does not check out; something on the network may be "
              "intercepting the connection");
    EXPECT_EQ(tls_failure_reason(62, 0),
              "the certificate's issuer is not in RiftWii's list of trusted authorities; the "
              "list may be out of date, or something on the network is intercepting the connection");
    EXPECT_EQ(tls_failure_reason(49, 0),
              "the server's certificate is of a kind RiftWii cannot check");
    EXPECT_EQ(tls_failure_reason(51, 0),
              "the server's certificate is of a kind RiftWii cannot check");
    EXPECT_EQ(tls_failure_reason(60, 0),
              "the server's certificate is of a kind RiftWii cannot check");
}

void TestHttp() {
    HttpUrl url;
    std::string error;
    EXPECT_TRUE(parse_http_url("http://codes.rc24.xyz/txt.php?txt=SB4E01", url, error));
    EXPECT_EQ(url.host, "codes.rc24.xyz");
    EXPECT_EQ(url.port, 80);
    EXPECT_EQ(url.path, "/txt.php?txt=SB4E01");
    EXPECT_TRUE(parse_http_url("http://192.168.1.2:8080", url, error));
    EXPECT_EQ(url.port, 8080);
    EXPECT_EQ(url.path, "/");
    EXPECT_TRUE(http_get_request(url).find("Host: 192.168.1.2:8080\r\n") != std::string::npos);
    EXPECT_TRUE(parse_http_url("https://api.github.com/repos/a/b/releases?per_page=1", url, error));
    EXPECT_TRUE(url.tls);
    EXPECT_EQ(url.port, 443);
    EXPECT_EQ(url.host, "api.github.com");
    EXPECT_TRUE(http_get_request(url).find("Host: api.github.com\r\n") != std::string::npos);
    EXPECT_FALSE(parse_http_url("ftp://www.gametdb.com/", url, error));
    // The problem report's POST: headers, one blank line, then the body.
    EXPECT_TRUE(parse_http_url("https://paste.rs/", url, error));
    EXPECT_EQ(http_post_request(url, "text/plain; charset=utf-8", "ab\ncd"),
              std::string("POST / HTTP/1.1\r\nHost: paste.rs\r\nUser-Agent: RiftWii\r\nAccept: */*\r\n"
                          "Connection: close\r\nContent-Type: text/plain; charset=utf-8\r\n"
                          "Content-Length: 5\r\n\r\nab\ncd"));
    EXPECT_EQ(http_get_request(url), std::string("GET / HTTP/1.1\r\nHost: paste.rs\r\nUser-Agent: RiftWii\r\n"
                                                 "Accept: */*\r\nConnection: close\r\n\r\n"));

    // The update check.
    std::string tag;
    EXPECT_TRUE(release_tag_from_json("[{\"url\":\"x\",\"tag_name\" : \"v2.0.1-beta\",\"tag_name\":\"old\"}]", tag));
    EXPECT_EQ(tag, "v2.0.1-beta");
    EXPECT_FALSE(release_tag_from_json("[]", tag));
    EXPECT_FALSE(release_tag_from_json("{\"tag_name\":3}", tag));
    {
        // The shape of GitHub's answer: the release's own "name", then the
        // assets, each with an "uploader" object inside.
        const std::string json =
            "[{\"tag_name\":\"v2.0.3-beta\",\"name\":\"RiftWii 2.0.3 Beta\",\"assets\":["
            "{\"id\":1,\"name\":\"riftwii-v2.0.3-beta.zip\",\"uploader\":{\"login\":\"x\"},\"size\":900,"
            "\"digest\":\"sha256:1111111111111111111111111111111111111111111111111111111111111111\","
            "\"browser_download_url\":\"https://github.com/KakarottoCake/Riftwii/releases/download/v2.0.3-beta/riftwii-v2.0.3-beta.zip\"},"
            "{\"id\":2,\"name\" : \"riftwii.dol\",\"uploader\":{\"login\":\"x\",\"id\":5},\"size\": 4526176,"
            "\"digest\":\"sha256:ABCDEF0123456789abcdef0123456789ABCDEF0123456789abcdef0123456789\",\"download_count\":3,"
            "\"browser_download_url\":\"https://github.com/KakarottoCake/Riftwii/releases/download/v2.0.3-beta/riftwii.dol\"}]}]";
        ReleaseAsset dol;
        EXPECT_TRUE(release_asset_from_json(json, "riftwii.dol", dol));
        EXPECT_EQ(dol.url, "https://github.com/KakarottoCake/Riftwii/releases/download/v2.0.3-beta/riftwii.dol");
        EXPECT_EQ(dol.sha256, "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");
        EXPECT_TRUE(dol.size == 4526176ull);
        ReleaseAsset none;
        EXPECT_FALSE(release_asset_from_json(json, "boot.dol", none));
        // An older answer without digests: the URL alone.
        const std::string old = "[{\"assets\":[{\"name\":\"riftwii.dol\",\"size\":7,\"digest\":null,"
                                "\"browser_download_url\":\"https://github.com/RiftWii/Riftwii/releases/download/v1/riftwii.dol\"}]}]";
        EXPECT_TRUE(release_asset_from_json(old, "riftwii.dol", dol));
        EXPECT_EQ(dol.url, "https://github.com/RiftWii/Riftwii/releases/download/v1/riftwii.dol");
        EXPECT_TRUE(dol.sha256.empty());
        EXPECT_TRUE(dol.size == 7ull);
        // Only RiftWii's own release files are taken (SEC-03): another
        // repository, another host, plain http, or a path that climbs out.
        for (const char* url : {"https://github.com/someone/Riftwii/releases/download/v1/riftwii.dol",
                                "https://evil.example/KakarottoCake/Riftwii/releases/download/v1/riftwii.dol",
                                "http://github.com/KakarottoCake/Riftwii/releases/download/v1/riftwii.dol",
                                "https://github.com/KakarottoCake/Riftwii/releases/download/../../x/riftwii.dol",
                                "https://github.com/KakarottoCake/Riftwii/releases/download/",
                                "https://github.com/KakarottoCake/Riftwii/releases/download/v1",
                                "https://github.com/KakarottoCake/Riftwii/releases/download/v1/",
                                "https://github.com/KakarottoCake/Riftwii/releases/download//riftwii.dol",
                                "https://github.com/KakarottoCake/Riftwii/releases/download/v1/x/riftwii.dol",
                                "https://github.com.evil.example/KakarottoCake/Riftwii/releases/download/v1/a"}) {
            const std::string forged = "[{\"assets\":[{\"name\":\"riftwii.dol\",\"browser_download_url\":\"" +
                                       std::string(url) + "\"}]}]";
            EXPECT_FALSE(release_asset_from_json(forged, "riftwii.dol", dol));
        }
        EXPECT_TRUE(riftwii_release_asset_url("https://github.com/kakarottocake/RIFTWII/releases/download/v2/a.zip"));
    }
    EXPECT_EQ(compare_versions("v1.0.9-beta", "2.0.0-beta"), -1);
    EXPECT_EQ(compare_versions("2.0.0", "2.0.0-beta"), 1);
    EXPECT_EQ(compare_versions("v2.0.0-beta", "2.0.0-beta"), 0);
    EXPECT_EQ(compare_versions("2.0.0-rc1", "2.0.0-beta"), 1);
    EXPECT_EQ(compare_versions("2.0", "2.0.0"), 0);
    EXPECT_EQ(compare_versions("2.0.10", "2.0.9"), 1);
    EXPECT_EQ(compare_versions("1.0.5 Beta", "1.0.5-beta"), 0);
    EXPECT_EQ(compare_versions("2.1.0", "2.1.0-rc1"), 1);
    // Numbers in the suffix count as numbers.
    EXPECT_EQ(compare_versions("v2.7.0-rc10", "2.7.0-rc9"), 1);
    EXPECT_EQ(compare_versions("v2.7.0-rc9.1", "2.7.0-rc9"), 1);
    EXPECT_EQ(compare_versions("v2.7.0-rc10", "2.7.0-rc9.1"), 1);
    EXPECT_EQ(compare_versions("v2.7.0-rc9", "2.7.0-rc9.1"), -1);
    EXPECT_EQ(compare_versions("v2.7.0-rc09", "2.7.0-rc9"), 0);
    EXPECT_EQ(compare_versions("2.7.0", "2.7.0-rc9.1"), 1);
    // Year and month, then the commits since that release.
    EXPECT_EQ(compare_versions("2610-123", "2610"), 1);
    EXPECT_EQ(compare_versions("v2610", "2610-1"), -1);
    EXPECT_EQ(compare_versions("2610-123", "v2610-99"), 1);
    EXPECT_EQ(compare_versions("2610-10", "2610-9"), 1);
    EXPECT_EQ(compare_versions("2611", "2610-500"), 1);
    EXPECT_EQ(compare_versions("2610-123", "3.3.9-beta"), 1);
    EXPECT_EQ(compare_versions("v2610-5", "2.7.0"), 1);

    const std::string plain = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 5\r\n\r\nhello";
    EXPECT_FALSE(http_response_complete(bytes(plain.substr(0, plain.size() - 1))));
    EXPECT_TRUE(http_response_complete(bytes(plain)));
    HttpResponse r;
    EXPECT_TRUE(parse_http_response(bytes(plain), r, error));
    EXPECT_EQ(r.status, 200);
    EXPECT_EQ(std::string(r.body.begin(), r.body.end()), "hello");
    EXPECT_EQ(r.headers["content-type"], "text/plain");

    // A HEAD's answer: whole once its headers are in, although its
    // Content-Length names a body that never comes.
    const std::string head_answer = "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: 83638\r\n\r\n";
    HttpReadState head_reading;
    head_reading.head = true;
    EXPECT_FALSE(http_response_complete(bytes(head_answer.substr(0, head_answer.size() - 2)), head_reading));
    EXPECT_TRUE(http_response_complete(bytes(head_answer), head_reading));
    HttpReadState get_reading;
    EXPECT_FALSE(http_response_complete(bytes(head_answer), get_reading));
    HttpResponse head_response;
    EXPECT_TRUE(parse_http_response(bytes(head_answer), head_response, error, true));
    EXPECT_EQ(head_response.status, 200);
    EXPECT_TRUE(head_response.body.empty());
    EXPECT_FALSE(parse_http_response(bytes(head_answer), head_response, error));  // as a GET's: cut short

    const std::string chunked =
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nWiki\r\n6\r\npedia \r\nE\r\nin \r\n\r\nchunks.\r\n0\r\n\r\n";
    EXPECT_FALSE(http_response_complete(bytes(chunked.substr(0, 40))));
    EXPECT_TRUE(http_response_complete(bytes(chunked)));
    EXPECT_TRUE(parse_http_response(bytes(chunked), r, error));
    EXPECT_EQ(std::string(r.body.begin(), r.body.end()), "Wikipedia in \r\n\r\nchunks.");
    EXPECT_FALSE(parse_http_response(bytes(chunked.substr(0, 60)), r, error));

    const std::string chunked_head = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
    // Neither framing byte may be borrowed from the next size line. A
    // last chunk may have several zero digits, so these all fooled the reader.
    for (const char* body : {"1\r\nAXY0\r\n\r\n", "1\r\nA\r00\r\n\r\n", "1\r\nA\n00\r\n\r\n"}) {
        const auto raw = bytes(chunked_head + body);
        HttpReadState reading;
        EXPECT_TRUE(http_response_complete(raw, reading));  // stop reading on an error
        EXPECT_FALSE(parse_http_response(raw, r, error));
        EXPECT_EQ(error, "the response's chunked body is malformed");
        EXPECT_TRUE(r.body.empty());  // the invalid chunk was never appended
    }
    {
        // A bad terminator stops the socket loop even without a last chunk.
        const auto raw = bytes(chunked_head + "1\r\nAXY");
        HttpReadState reading;
        EXPECT_TRUE(http_response_complete(raw, reading));
        EXPECT_FALSE(parse_http_response(raw, r, error));
        EXPECT_EQ(error, "the response's chunked body is malformed");
    }
    {
        // CR at the end of one arrival is incomplete, not malformed. The
        // same state must resume when LF and the following chunks arrive.
        auto raw = bytes(chunked_head + "1\r\nA\r");
        HttpReadState reading;
        EXPECT_FALSE(http_response_complete(raw, reading));
        EXPECT_FALSE(parse_http_response(raw, r, error));
        EXPECT_EQ(error, "the response's chunked body is cut short");
        const std::string rest = "\n2\r\nBC\r\n3\r\nDEF\r\n0\r\n\r\n";
        raw.insert(raw.end(), rest.begin(), rest.end());
        EXPECT_TRUE(http_response_complete(raw, reading));
        EXPECT_TRUE(parse_http_response(raw, r, error));
        EXPECT_EQ(std::string(r.body.begin(), r.body.end()), "ABCDEF");
    }
    // A zero size line is followed by optional trailer fields and a final
    // empty line. Every prefix is incomplete, including a split final CRLF.
    for (const char* ending : {"0\r\n\r\n", "00;ext=1\r\nX-Check: yes\r\nX-Empty:\r\n\r\n"}) {
        const std::string response = chunked_head + "1\r\nA\r\n" + ending;
        HttpReadState reading;
        for (std::size_t size = chunked_head.size(); size < response.size(); ++size) {
            const auto raw = bytes(response.substr(0, size));
            EXPECT_FALSE(http_response_complete(raw, reading));
            EXPECT_FALSE(parse_http_response(raw, r, error));
            EXPECT_EQ(error, "the response's chunked body is cut short");
        }
        EXPECT_TRUE(http_response_complete(bytes(response), reading));
        EXPECT_TRUE(parse_http_response(bytes(response), r, error));
        EXPECT_EQ(std::string(r.body.begin(), r.body.end()), "A");
        EXPECT_TRUE(r.headers.find("x-check") == r.headers.end());
    }
    // Trailer fields are ignored, but arbitrary text, invalid names and
    // control characters before the final empty line are not field lines.
    for (const char* trailer : {"XY", ": value", "Bad Name: value", "Name : value",
                                "X-Check: bad\nvalue", "X-Check: bad\rvalue", "X-Check: \x7F"}) {
        const auto raw = bytes(chunked_head + "0\r\n" + trailer + "\r\n\r\n");
        HttpReadState reading;
        EXPECT_TRUE(http_response_complete(raw, reading));
        EXPECT_FALSE(parse_http_response(raw, r, error));
        EXPECT_EQ(error, "the response's chunked body is malformed");
    }

    const std::string moved = "HTTP/1.1 301 Moved\r\nLocation: http://example.org/x\r\nContent-Length: 0\r\n\r\n";
    EXPECT_TRUE(parse_http_response(bytes(moved), r, error));
    EXPECT_EQ(r.status, 301);
    EXPECT_EQ(r.headers["location"], "http://example.org/x");
    // No length: the body runs to the connection's close.
    EXPECT_TRUE(parse_http_response(bytes("HTTP/1.0 200 OK\r\n\r\nall of it"), r, error));
    EXPECT_EQ(r.body.size(), 9u);
    EXPECT_EQ(url_encode("Mario Kart/Wii"), "Mario%20Kart%2FWii");

    // A response read 4 KiB at a time with HttpReadState: complete only at
    // the end, and parsed to the same body (the reader resumes rather
    // than re-reading every chunk on each piece).
    {
        std::string big = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
        std::string want;
        for (int i = 0; i < 3000; ++i) {
            const std::string data(200 + i % 50, static_cast<char>('a' + i % 26));
            char size[16];
            std::snprintf(size, sizeof(size), "%x;ext=1\r\n", static_cast<unsigned>(data.size()));
            big += size + data + "\r\n";
            want += data;
        }
        big += "0\r\n\r\n";
        std::vector<std::uint8_t> raw;
        HttpReadState reading;
        int complete_at = -1, pieces = 0;
        for (std::size_t at = 0; at < big.size(); at += 4096, ++pieces) {
            raw.insert(raw.end(), big.begin() + static_cast<std::ptrdiff_t>(at),
                       big.begin() + static_cast<std::ptrdiff_t>(std::min(big.size(), at + 4096)));
            if (http_response_complete(raw, reading) && complete_at < 0) complete_at = pieces;
        }
        EXPECT_EQ(complete_at, pieces - 1);
        EXPECT_TRUE(parse_http_response(raw, r, error));
        EXPECT_TRUE(std::string(r.body.begin(), r.body.end()) == want);
        // The same with a Content-Length, the blank line split across reads.
        const std::string sized = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello";
        HttpReadState p2;
        std::vector<std::uint8_t> part = bytes(sized.substr(0, 36));
        EXPECT_FALSE(http_response_complete(part, p2));
        part = bytes(sized.substr(0, 40));
        EXPECT_FALSE(http_response_complete(part, p2));
        part = bytes(sized);
        EXPECT_TRUE(http_response_complete(part, p2));
    }
    // A length that is not a number, or a chunk size that is not hex, is an
    // error rather than an empty body.
    EXPECT_TRUE(http_response_complete(bytes("HTTP/1.1 200 OK\r\nContent-Length: abc\r\n\r\nxyz")));
    EXPECT_FALSE(parse_http_response(bytes("HTTP/1.1 200 OK\r\nContent-Length: abc\r\n\r\nxyz"), r, error));
    EXPECT_FALSE(parse_http_response(bytes("HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\nxyz"), r, error));
    EXPECT_TRUE(http_response_complete(bytes("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\nab\r\n")));
    EXPECT_FALSE(parse_http_response(bytes("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\nab\r\n0\r\n\r\n"), r, error));

    // Headers past 64 KiB or 128 lines are an error, and the read stops there
    // instead of taking the rest.
    {
        const std::string start = "HTTP/1.1 200 OK\r\n";
        const std::string end = "Content-Length: 2\r\n\r\nok";
        const auto lines = [](int count) {
            std::string text;
            for (int i = 0; i < count; ++i) text += "X-" + std::to_string(i) + ": 1\r\n";
            return text;
        };
        EXPECT_TRUE(parse_http_response(bytes(start + lines(127) + end), r, error));
        EXPECT_EQ(std::string(r.body.begin(), r.body.end()), "ok");
        const auto many = bytes(start + lines(128) + end);
        EXPECT_TRUE(http_response_complete(many));
        EXPECT_FALSE(parse_http_response(many, r, error));
        EXPECT_EQ(error, "the response has too many header lines");

        EXPECT_TRUE(parse_http_response(bytes(start + "X: " + std::string(60000, 'a') + "\r\n" + end), r, error));
        const std::string endless = start + "X: " + std::string(70000, 'a');
        HttpReadState reading;
        EXPECT_FALSE(http_response_complete(bytes(endless.substr(0, 65536)), reading));
        EXPECT_TRUE(http_response_complete(bytes(endless), reading));
        EXPECT_FALSE(parse_http_response(bytes(endless), r, error));
        EXPECT_EQ(error, "the response's headers are too long");
        EXPECT_FALSE(parse_http_response(bytes(endless + "\r\n" + end), r, error));
        EXPECT_EQ(error, "the response's headers are too long");
    }

    // Addresses: no user info, a numeric port, the query kept as the path,
    // the fragment left out, and never a key in a message.
    EXPECT_FALSE(parse_http_url("http://user@evil@example.org/", url, error));
    EXPECT_FALSE(parse_http_url("http://example.org:80abc/", url, error));
    EXPECT_TRUE(parse_http_url("http://example.org?x=1#top", url, error));
    EXPECT_EQ(url.host, "example.org");
    EXPECT_EQ(url.path, "/?x=1");
    EXPECT_FALSE(parse_http_url("ftp://riitag.example/wii?game=RMCP01&key=SECRET", url, error));
    EXPECT_TRUE(error.find("SECRET") == std::string::npos);
    EXPECT_EQ(http_url_for_messages("https://a.b/wii?key=SECRET"), "https://a.b/wii?...");

    // Redirects stay on https; paths stay on the same server.
    HttpUrl from, to;
    EXPECT_TRUE(parse_http_url("https://github.com/x/y/file.dol?raw=1", from, error));
    EXPECT_FALSE(http_redirect(from, "http://evil.example/file.dol", to, error));
    EXPECT_TRUE(http_redirect(from, "https://objects.githubusercontent.com/z", to, error));
    EXPECT_EQ(to.host, "objects.githubusercontent.com");
    EXPECT_TRUE(to.tls);
    EXPECT_TRUE(http_redirect(from, "/a/b", to, error));
    EXPECT_EQ(to.host, "github.com");
    EXPECT_EQ(to.path, "/a/b");
    EXPECT_TRUE(to.tls);
    EXPECT_TRUE(http_redirect(from, "other.dol", to, error));
    EXPECT_EQ(to.path, "/x/y/other.dol");
    // A query-only redirect replaces the query of the current resource;
    // a fragment-only one keeps both the resource and its existing query.
    EXPECT_TRUE(http_redirect(from, "?raw=2", to, error));
    EXPECT_EQ(to.path, "/x/y/file.dol?raw=2");
    EXPECT_TRUE(http_redirect(from, "?", to, error));
    EXPECT_EQ(to.path, "/x/y/file.dol?");
    EXPECT_TRUE(http_redirect(from, "#top", to, error));
    EXPECT_EQ(to.path, "/x/y/file.dol?raw=1");
    EXPECT_TRUE(http_redirect(from, "?raw=2#top", to, error));
    EXPECT_EQ(to.path, "/x/y/file.dol?raw=2");
    // A colon in a query, fragment or later path segment is data, not a scheme.
    EXPECT_TRUE(http_redirect(from, "?next=https://example.test", to, error));
    EXPECT_EQ(to.host, "github.com");
    EXPECT_EQ(to.path, "/x/y/file.dol?next=https://example.test");
    EXPECT_TRUE(to.tls);
    EXPECT_TRUE(http_redirect(from, "#section:part", to, error));
    EXPECT_EQ(to.path, "/x/y/file.dol?raw=1");
    EXPECT_TRUE(http_redirect(from, "folder/file:part", to, error));
    EXPECT_EQ(to.path, "/x/y/folder/file:part");
    EXPECT_FALSE(http_redirect(from, "ftp:x", to, error));
    EXPECT_FALSE(http_redirect(from, "http://other.host/file.dol", to, error));
    EXPECT_TRUE(http_redirect(from, "//cdn.example/f", to, error));
    EXPECT_TRUE(to.tls);
    EXPECT_EQ(to.host, "cdn.example");
    EXPECT_FALSE(http_redirect(from, "ftp://cdn.example/f", to, error));
    // A Location with a bare LF, a CR or a space inside would put text of
    // its own into the request (SEC-06): refused in every form.
    EXPECT_FALSE(http_redirect(from, "/a\nX-Injected: 1", to, error));
    EXPECT_FALSE(http_redirect(from, "other\r.dol", to, error));
    EXPECT_FALSE(http_redirect(from, "/a b", to, error));
    EXPECT_FALSE(http_redirect(from, "https://cdn.example/f\nX: 1", to, error));
    EXPECT_FALSE(http_redirect(from, "https://cdn\t.example/f", to, error));
    EXPECT_FALSE(parse_http_url("http://example.org/a\x7f", url, error));
    EXPECT_TRUE(http_redirect(from, "/a%0Ab", to, error));  // escaped, it is only text
    HttpUrl plain_from;
    EXPECT_TRUE(parse_http_url("http://www.gametdb.com/x", plain_from, error));
    EXPECT_TRUE(http_redirect(plain_from, "https://www.gametdb.com/x", to, error));  // up to https is fine
    EXPECT_TRUE(http_redirect(plain_from, "http://art.gametdb.com/x", to, error));

    // Which redirects a download takes: any (the default), on the same
    // server only, or none (the GameCube banners: a 301 is a miss).
    HttpUrl banner, same_path, same_upper, other_host, other_port, to_https;
    EXPECT_TRUE(parse_http_url("http://banner.rc24.xyz/GMSE04.bnr", banner, error));
    EXPECT_TRUE(http_redirect(banner, "/GMS.bnr", same_path, error));
    EXPECT_TRUE(http_redirect(banner, "http://BANNER.rc24.xyz/x.bnr", same_upper, error));
    EXPECT_TRUE(http_redirect(banner, "http://evil.example/GMSE04.bnr", other_host, error));
    EXPECT_TRUE(http_redirect(banner, "http://banner.rc24.xyz:8080/GMSE04.bnr", other_port, error));
    EXPECT_TRUE(http_redirect(banner, "https://banner.rc24.xyz/GMSE04.bnr", to_https, error));
    for (const HttpUrl* next : {&same_path, &same_upper, &other_host, &other_port, &to_https}) {
        EXPECT_TRUE(http_redirect_allowed(HttpRedirects::Follow, banner, *next));
        EXPECT_FALSE(http_redirect_allowed(HttpRedirects::Never, banner, *next));
    }
    EXPECT_TRUE(http_redirect_allowed(HttpRedirects::SameHost, banner, same_path));
    EXPECT_TRUE(http_redirect_allowed(HttpRedirects::SameHost, banner, same_upper));
    EXPECT_FALSE(http_redirect_allowed(HttpRedirects::SameHost, banner, other_host));
    // Follow goes anywhere but from the internet into the player's own
    // network (CAV-04): private and loopback addresses, written as such.
    {
        HttpUrl local;
        for (const char* url : {"http://192.168.1.1/admin", "http://10.0.0.2/", "http://127.0.0.1:8080/x",
                                "http://172.20.3.4/", "http://169.254.0.1/", "http://localhost/", "http://0.0.0.0/"}) {
            EXPECT_TRUE(parse_http_url(url, local, error));
            EXPECT_FALSE(http_redirect_allowed(HttpRedirects::Follow, banner, local));
            EXPECT_TRUE(http_redirect_allowed(HttpRedirects::Follow, local, local));  // from a local server: fine
        }
        // The same test on an address a name resolved to.
        EXPECT_TRUE(http_local_ipv4(0xC0A80101u));   // 192.168.1.1
        EXPECT_TRUE(http_local_ipv4(0x7F000001u));   // 127.0.0.1
        EXPECT_TRUE(http_local_ipv4(0xAC1F0001u));   // 172.31.0.1
        EXPECT_FALSE(http_local_ipv4(0xAC200001u));  // 172.32.0.1
        EXPECT_FALSE(http_local_ipv4(0x08080808u));  // 8.8.8.8
        for (const char* url : {"http://172.32.0.1/", "http://192.169.0.1/", "http://11.0.0.1/",
                                "http://10.0.0.1.example.com/", "http://1270.0.0.1/"}) {
            EXPECT_TRUE(parse_http_url(url, local, error));
            EXPECT_TRUE(http_redirect_allowed(HttpRedirects::Follow, banner, local));
        }
    }
    EXPECT_FALSE(http_redirect_allowed(HttpRedirects::SameHost, banner, other_port));
    EXPECT_FALSE(http_redirect_allowed(HttpRedirects::SameHost, banner, to_https));
    // An update's redirects (SEC-03): GitHub's release file servers over
    // https, nothing else.
    {
        HttpUrl release, assets, objects, elsewhere, plain;
        EXPECT_TRUE(parse_http_url("https://github.com/KakarottoCake/Riftwii/releases/download/v1/riftwii.dol",
                                   release, error));
        EXPECT_TRUE(parse_http_url("https://release-assets.githubusercontent.com/github-production/x", assets, error));
        EXPECT_TRUE(parse_http_url("https://objects.githubusercontent.com/x", objects, error));
        EXPECT_TRUE(parse_http_url("https://evil.example/riftwii.dol", elsewhere, error));
        EXPECT_TRUE(parse_http_url("http://release-assets.githubusercontent.com/x", plain, error));
        EXPECT_TRUE(http_redirect_allowed(HttpRedirects::GitHubRelease, release, assets));
        EXPECT_TRUE(http_redirect_allowed(HttpRedirects::GitHubRelease, release, objects));
        EXPECT_FALSE(http_redirect_allowed(HttpRedirects::GitHubRelease, release, elsewhere));
        EXPECT_FALSE(http_redirect_allowed(HttpRedirects::GitHubRelease, release, plain));
    }
}

void TestCheats() {
    const std::string text =
        "\xEF\xBB\xBFSB4E01\r\n"
        "Super Mario Galaxy 2\r\n"
        "\r\n"
        "infinite health [wiiztec]\r\n"
        "043CA24C 60000000\r\n"
        "\r\n"
        "infinite starbits [wiiztec]\r\n"
        "04A75CF8 000003E6\r\n"
        "C24C9050 00000002\r\n"
        "386003E6 907F004C\r\n"
        "60000000 00000000\r\n"
        "Keeps star bits at 998.\r\n"
        "\r\n"
        "Moon jump [someone]\r\n"
        "28XXXXXX YYYY0000\r\n"
        "\r\n"
        "infinite health [wiiztec]\r\n"
        "043CA24C 60000000\r\n";
    CheatFile file;
    std::string error;
    EXPECT_TRUE(parse_cheat_text(text, file, error));
    EXPECT_EQ(file.game_id, "SB4E01");
    EXPECT_EQ(file.title, "Super Mario Galaxy 2");
    EXPECT_EQ(file.cheats.size(), 4u);
    if (file.cheats.size() != 4) return;
    EXPECT_EQ(file.cheats[0].name, "infinite health [wiiztec]");
    EXPECT_EQ(file.cheats[0].words.size(), 2u);
    EXPECT_EQ(file.cheats[1].words.size(), 8u);
    EXPECT_EQ(file.cheats[1].notes.size(), 1u);
    EXPECT_TRUE(file.cheats[2].needs_values);
    EXPECT_EQ(file.cheats[3].name, "infinite health [wiiztec] (2)");

    std::size_t count = 0;
    const std::vector<std::uint8_t> gct =
        build_gct(file, {"infinite starbits [wiiztec]", "Moon jump [someone]", "missing"}, count);
    EXPECT_EQ(count, 1u);
    EXPECT_EQ(gct.size(), 8u + 32u + 8u);
    EXPECT_EQ(gct[0], 0x00);
    EXPECT_EQ(gct[1], 0xD0);
    EXPECT_EQ(gct[8], 0x04);
    EXPECT_EQ(gct[gct.size() - 8], 0xF0);

    // A download over a file with the player's own work in it: a cheat
    // added by hand and values filled in stay; the rest is the download's.
    const std::string old_text =
        "SB4E01\r\nSuper Mario Galaxy 2\r\n\r\n"
        "infinite health [wiiztec]\r\n043CA24C 60000000\r\n\r\n"
        "Moon jump [someone]\r\n28123456 00010000\r\n\r\n"
        "My own cheat\r\n04000000 00000001\r\nMade by me\r\n";
    const std::string fresh_text =
        "SB4E01\nSuper Mario Galaxy 2\n\n"
        "infinite health [wiiztec]\n043CA24C 60000001\n\n"
        "Moon jump [someone]\n28XXXXXX YYYY0000\n\n"
        "New one\n04000004 00000002\n";
    std::size_t kept = 0;
    const std::string merged = merge_cheat_text(fresh_text, old_text, kept);
    EXPECT_EQ(kept, 2u);
    EXPECT_TRUE(parse_cheat_text(merged, file, error));
    EXPECT_EQ(file.game_id, "SB4E01");
    EXPECT_EQ(file.cheats.size(), 4u);
    if (file.cheats.size() == 4) {
        EXPECT_EQ(file.cheats[0].words[1], 0x60000001u);  // the download's update
        EXPECT_FALSE(file.cheats[1].needs_values);         // filled in by hand, kept
        EXPECT_EQ(file.cheats[1].words[0], 0x28123456u);
        EXPECT_EQ(file.cheats[2].name, "New one");
        EXPECT_EQ(file.cheats[3].name, "My own cheat");
        EXPECT_EQ(file.cheats[3].notes.size(), 1u);
    }
    // The same download with "infinite health" turned on: its code stays
    // the player's (SEC-02), and only that one is counted as held.
    std::size_t held = 0;
    const std::string guarded =
        merge_cheat_text(fresh_text, old_text, kept, {"infinite health [wiiztec]"}, &held);
    EXPECT_EQ(kept, 3u);
    EXPECT_EQ(held, 1u);
    EXPECT_TRUE(parse_cheat_text(guarded, file, error));
    if (file.cheats.size() == 4) {
        EXPECT_EQ(file.cheats[0].words[1], 0x60000000u);  // turned on: the old code
        EXPECT_EQ(file.cheats[2].name, "New one");        // new to the file: the download's
    }
    // Only the listed name counts: the old file has one "infinite health",
    // so "... (2)" turned on names none of its blocks.
    merge_cheat_text(fresh_text, old_text, kept, {"infinite health [wiiztec] (2)"}, &held);
    EXPECT_EQ(held, 0u);
    // Two cheats of one name, the second turned on: each pairs with the
    // download's block in the same place, and only the second keeps its code.
    {
        const std::string two_old =
            "SB4E01\nSuper Mario Galaxy 2\n\nTwin\n04000000 00000001\n\nTwin\n04000000 00000002\n";
        const std::string two_new =
            "SB4E01\nSuper Mario Galaxy 2\n\nTwin\n04000000 00000011\n\nTwin\n04000000 00000012\n";
        const std::string mixed = merge_cheat_text(two_new, two_old, kept, {"Twin (2)"}, &held);
        EXPECT_EQ(held, 1u);
        EXPECT_TRUE(parse_cheat_text(mixed, file, error));
        if (file.cheats.size() == 2) {
            EXPECT_EQ(file.cheats[0].words[1], 0x00000011u);  // not turned on: the download's
            EXPECT_EQ(file.cheats[1].words[1], 0x00000002u);  // turned on: the player's
        }
    }
    // A download that adds a cheat of a turned-on one's name ahead of it
    // (FU-02): the player's block would become "Inf (2)" and the name
    // turned on, "Inf", would run the download's code. The download is not
    // taken; the old file comes back as it was. Under a heading too, and
    // the same addition with nothing turned on is taken.
    {
        const std::string inf_old =
            "SB4E01\nSuper Mario Galaxy 2\n\nVersion 1.0\n\nInf\n04000000 00000001\n";
        const std::string inf_new =
            "SB4E01\nSuper Mario Galaxy 2\n\nInf\nC0000000 00000002\n\nVersion 1.0\n\nInf\n04000000 00000001\n";
        bool kept_old = false;
        std::string merged_inf = merge_cheat_text(inf_new, inf_old, kept, {"Inf"}, &held, &kept_old);
        EXPECT_TRUE(kept_old);
        EXPECT_EQ(merged_inf, inf_old);
        EXPECT_EQ(held, 0u);
        merged_inf = merge_cheat_text(inf_new, inf_old, kept, {}, &held, &kept_old);
        EXPECT_FALSE(kept_old);
        EXPECT_TRUE(merged_inf.find("C0000000 00000002") != std::string::npos);
        // Before any heading, the new one ahead of the player's: the first
        // "Inf" pairs with the player's and keeps its code, so the name
        // still runs it and the rest of the download is taken.
        const std::string flat_old = "SB4E01\nSuper Mario Galaxy 2\n\nInf\n04000000 00000001\n";
        const std::string flat_new =
            "SB4E01\nSuper Mario Galaxy 2\n\nInf\nC0000000 00000002\n\nInf\n04000000 00000001\n";
        merged_inf = merge_cheat_text(flat_new, flat_old, kept, {"Inf"}, &held, &kept_old);
        EXPECT_FALSE(kept_old);
        EXPECT_EQ(held, 1u);
        EXPECT_TRUE(merged_inf.find("C0000000") == std::string::npos);
        // A name turned on that the old file has under no revision (kept
        // from a file for another release): the download would decide its
        // code, so it is not taken. A name the old file has for one release
        // may come for another: a download adding that heading is taken.
        const std::string other_old = "SB4E01\nSuper Mario Galaxy 2\n\nOther\n04000000 00000003\n";
        merged_inf = merge_cheat_text(flat_new, other_old, kept, {"Inf"}, &held, &kept_old);
        EXPECT_TRUE(kept_old);
        EXPECT_EQ(merged_inf, other_old);
        const std::string release_new = inf_old + "\nVersion 1.01\n\nInf\nC0000000 00000002\n";
        merged_inf = merge_cheat_text(release_new, inf_old, kept, {"Inf"}, &held, &kept_old);
        EXPECT_FALSE(kept_old);
        EXPECT_TRUE(merged_inf.find("Version 1.01") != std::string::npos);
        // The same name added after the player's: its number stays, taken.
        const std::string after_new =
            "SB4E01\nSuper Mario Galaxy 2\n\nInf\n04000000 00000001\n\nInf\nC0000000 00000002\n";
        merged_inf = merge_cheat_text(after_new, flat_old, kept, {"Inf"}, &held, &kept_old);
        EXPECT_FALSE(kept_old);
        EXPECT_TRUE(merged_inf.find("C0000000 00000002") != std::string::npos);
    }
    // Notes alone changing on a turned-on cheat: the download's block.
    {
        const std::string noted_old = "SB4E01\nSuper Mario Galaxy 2\n\nNoted\n04000000 00000001\nold note\n";
        const std::string noted_new = "SB4E01\nSuper Mario Galaxy 2\n\nNoted\n04000000 00000001\nnew note\n";
        const std::string noted = merge_cheat_text(noted_new, noted_old, kept, {"Noted"}, &held);
        EXPECT_EQ(held, 0u);
        EXPECT_TRUE(noted.find("new note") != std::string::npos);
    }
    // Values filled in on the Wii: the template stays, so they can change.
    std::string valued =
        "SB4E01\nSuper Mario Galaxy 2\n\n"
        "Moon jump [someone]\n28XXXXXX YYYY0000\nC2000000 0000XXXX\nX is the button, Y the height\n";
    std::vector<CheatField> fields = cheat_fields(valued, "Moon jump [someone]");
    EXPECT_EQ(fields.size(), 2u);
    if (fields.size() == 2) {
        EXPECT_EQ(fields[0].letter, 'X');
        EXPECT_EQ(fields[0].digits, 6u);
        EXPECT_TRUE(fields[0].value.empty());
        EXPECT_EQ(fields[1].digits, 4u);
        fields[0].value = "1a2b";
        fields[1].value = "ff";
        EXPECT_TRUE(fill_cheat_values(valued, "Moon jump [someone]", fields, error));
        EXPECT_TRUE(parse_cheat_text(valued, file, error));
        EXPECT_EQ(file.cheats.size(), 1u);
        EXPECT_FALSE(file.cheats[0].needs_values);
        EXPECT_TRUE(file.cheats[0].has_template);
        EXPECT_EQ(file.cheats[0].notes.size(), 1u);
        EXPECT_EQ(file.cheats[0].words.size(), 4u);
        if (file.cheats[0].words.size() == 4) {
            EXPECT_EQ(file.cheats[0].words[0], 0x28001A2Bu);
            EXPECT_EQ(file.cheats[0].words[1], 0x00FF0000u);
            EXPECT_EQ(file.cheats[0].words[3], 0x00001A2Bu);  // X's last 4 digits
        }
        // Read back, and changed again from the template.
        fields = cheat_fields(valued, "Moon jump [someone]");
        EXPECT_EQ(fields.size(), 2u);
        if (fields.size() == 2) {
            EXPECT_EQ(fields[0].value, "001A2B");
            EXPECT_EQ(fields[1].value, "00FF");
            fields[1].value = "10";
            EXPECT_TRUE(fill_cheat_values(valued, "Moon jump [someone]", fields, error));
            EXPECT_TRUE(parse_cheat_text(valued, file, error));
            EXPECT_EQ(file.cheats[0].words[1], 0x00100000u);
            fields[1].value = "12345";  // too long
            EXPECT_FALSE(fill_cheat_values(valued, "Moon jump [someone]", fields, error));
            fields[1].value = "zz";
            EXPECT_FALSE(fill_cheat_values(valued, "Moon jump [someone]", fields, error));
        }
        // A download later keeps the filled-in values.
        const std::string again = merge_cheat_text(
            "SB4E01\nSuper Mario Galaxy 2\n\nMoon jump [someone]\n28XXXXXX YYYY0000\nC2000000 0000XXXX\n", valued, kept);
        EXPECT_TRUE(parse_cheat_text(again, file, error));
        EXPECT_FALSE(file.cheats[0].needs_values);
        EXPECT_TRUE(file.cheats[0].has_template);
    }
    EXPECT_TRUE(cheat_fields(old_text, "infinite health [wiiztec]").empty());

    // Together over what RiftWii reads back: the player's file stays.
    {
        std::string big = "SB4E01\nSuper Mario Galaxy 2\n\nBig\n04000000 00000001\n";
        while (big.size() < kMaxCheatText - 200) big += "* a note to fill the file up with some text\n";
        std::string mine = "SB4E01\nSuper Mario Galaxy 2\n";
        for (int i = 0; i < 20; ++i) mine += "\nMine " + std::to_string(i) + "\n04000000 00000002\n";
        bool kept_old = false, too_big = false;
        EXPECT_TRUE(big.size() <= kMaxCheatText);
        EXPECT_EQ(merge_cheat_text(big, mine, kept, {}, nullptr, &kept_old, &too_big), mine);
        EXPECT_TRUE(kept_old && too_big);
        EXPECT_EQ(kept, 0u);
        // One that fits is merged as before.
        const std::string small = merge_cheat_text(fresh_text, mine, kept, {}, nullptr, &kept_old, &too_big);
        EXPECT_TRUE(!kept_old && !too_big && small != mine);
        EXPECT_EQ(kept, 20u);
    }

    // Nothing before: the download as it came.
    EXPECT_TRUE(parse_cheat_text(merge_cheat_text(fresh_text, "", kept), file, error));
    EXPECT_EQ(kept, 0u);
    EXPECT_EQ(file.cheats.size(), 3u);

    EXPECT_FALSE(parse_cheat_text("SB4E01\nSuper Mario Galaxy 2\n\n", file, error));
    // No header: the file is only cheats.
    EXPECT_TRUE(parse_cheat_text("Cheat\n04000000 00000001\n", file, error));
    EXPECT_EQ(file.cheats.size(), 1u);
    // No header, and the first cheat's name has an ID's length: it is a
    // cheat, not the game's ID (its code line was taken as the title).
    EXPECT_TRUE(parse_cheat_text("Speed2\n04000000 00000001\n\nMoon\n04000004 00000002\n", file, error));
    EXPECT_EQ(file.cheats.size(), 2u);
    EXPECT_TRUE(file.game_id.empty());
    if (file.cheats.size() == 2) EXPECT_EQ(file.cheats[0].name, "Speed2");
    EXPECT_TRUE(parse_cheat_text("SPEED2\n04000000 00000001\n", file, error));
    EXPECT_EQ(file.cheats.size(), 1u);
    // A real header still reads as one.
    EXPECT_TRUE(parse_cheat_text("RMCP01\nMario Kart Wii\n\nSpeed\n04000000 00000001\n", file, error));
    EXPECT_EQ(file.game_id, "RMCP01");
    EXPECT_EQ(file.title, "Mario Kart Wii");
    // The merge and the value filling read the header the same way: a
    // player's own file starting with "Speed2" keeps that cheat through a
    // download, and "MoonJp" can have its values filled in.
    const std::string own = "Speed2\n04000000 00000001\n\nMoon Jump\n04000004 00000002\n";
    const std::string merged_own = merge_cheat_text(
        "RMCE01\nMario Kart Wii\n\nItem Hack\n04000008 00000003\n", own, kept);
    EXPECT_EQ(kept, 2u);
    EXPECT_TRUE(parse_cheat_text(merged_own, file, error));
    EXPECT_EQ(file.game_id, "RMCE01");
    EXPECT_EQ(file.cheats.size(), 3u);
    bool speed2 = false;
    for (const auto& c : file.cheats) speed2 = speed2 || c.name == "Speed2";
    EXPECT_TRUE(speed2);
    std::string moon = "MoonJp\n28XXXXXX 00000000\n";
    fields = cheat_fields(moon, "MoonJp");
    EXPECT_EQ(fields.size(), 1u);
    if (fields.size() == 1) {
        fields[0].value = "1";
        EXPECT_TRUE(fill_cheat_values(moon, "MoonJp", fields, error));
        EXPECT_TRUE(parse_cheat_text(moon, file, error));
        EXPECT_EQ(file.cheats.size(), 1u);
        if (file.cheats.size() == 1) EXPECT_EQ(file.cheats[0].words[0], 0x28000001u);
    }
}

// Long cheat files: many cheats of one name keep the names they had, and a
// file with more lines or cheats than any real one is refused, not read.
void TestLongCheatFiles() {
    CheatFile file;
    std::string error;
    const std::string code = "\n04000000 00000001\n\n";
    // 2,000 cheats named "A (2)" to "A (2001)", then 2,000 named "A".
    std::string text;
    for (int i = 0; i < 2000; ++i) text += "A (" + std::to_string(i + 2) + ")" + code;
    for (int i = 0; i < 2000; ++i) text += "A" + code;
    EXPECT_TRUE(parse_cheat_text(text, file, error));
    EXPECT_EQ(file.cheats.size(), 4000u);
    if (file.cheats.size() == 4000) {
        EXPECT_EQ(file.cheats[0].name, "A (2)");
        EXPECT_EQ(file.cheats[2000].name, "A");
        EXPECT_EQ(file.cheats[2001].name, "A (2002)");
        EXPECT_EQ(file.cheats[3999].name, "A (4000)");
    }
    std::string many;
    for (std::size_t i = 0; i < kMaxCheatsInFile; ++i) many += "Cheat " + std::to_string(i) + code;
    EXPECT_TRUE(parse_cheat_text(many, file, error));
    EXPECT_EQ(file.cheats.size(), kMaxCheatsInFile);
    EXPECT_FALSE(parse_cheat_text(many + "One more" + code, file, error));
    EXPECT_EQ(error, "the cheat file has more than 4096 cheats");
    EXPECT_TRUE(file.cheats.empty());
    EXPECT_FALSE(parse_cheat_text(std::string(kMaxCheatText, '\n'), file, error));
    EXPECT_EQ(error, "the cheat file has too many lines");

    // Two files that are each read, but not together: the download is not
    // taken and the player's file comes back as it was.
    const auto numbered = [&code](const char* name, int count) {
        std::string out;
        for (int i = 0; i < count; ++i) out += name + std::to_string(i) + code;
        return out;
    };
    const auto noted = [](const char* name, int lines) {
        std::string out = std::string(name) + "\n04000000 00000001\n";
        for (int i = 0; i < lines; ++i) out += "n\n";
        return out;
    };
    const auto expect_refused = [&](const std::string& fresh, const std::string& old) {
        std::size_t kept = 9, held = 9;
        bool kept_old = false, too_big = false;
        EXPECT_TRUE(parse_cheat_text(fresh, file, error));
        EXPECT_TRUE(parse_cheat_text(old, file, error));
        EXPECT_TRUE(merge_cheat_text(fresh, old, kept, {}, &held, &kept_old, &too_big) == old);
        EXPECT_TRUE(kept_old && too_big);
        EXPECT_EQ(kept, 0u);
        EXPECT_EQ(held, 0u);
    };
    expect_refused(numbered("New ", 2200), numbered("Mine ", 2200));  // cheats
    expect_refused(noted("New", 60000), noted("Mine", 60000));        // lines
    expect_refused("New\n04000000 00000001\n" + std::string(600000, 'n') + "\n",
                   "Mine\n04000000 00000001\n" + std::string(600000, 'n') + "\n");  // bytes
    // Exactly at the limit is a file like any other.
    std::size_t kept = 0;
    bool kept_old = true, too_big = true;
    const std::string full = merge_cheat_text(numbered("New ", 2048), numbered("Mine ", 2048), kept, {}, nullptr,
                                              &kept_old, &too_big);
    EXPECT_FALSE(kept_old || too_big);
    EXPECT_EQ(kept, 2048u);
    EXPECT_TRUE(parse_cheat_text(full, file, error));
    EXPECT_EQ(file.cheats.size(), kMaxCheatsInFile);
}

// A cheat file with a section per release of the game, in the shape the
// GeckoCodes archive serves Super Smash Bros. Melee's (GALE01): the
// header, then "Version 1.0" and "Version 1.1" headings, each followed by
// the same cheats at that release's addresses. Hand-written: the names
// and codes are made up.
void TestCheatRevisions() {
    const std::string text =
        "GALE01\r\n"
        "A Fighting Game\r\n"
        "\r\n"
        "Shared speed [tester]\r\n"
        "04001000 00000001\r\n"
        "\r\n"
        "Version 1.0\r\n"
        "\r\n"
        "Endless timer [tester]\r\n"
        "04100000 38030000\r\n"
        "\r\n"
        "Wide camera [tester]\r\n"
        "04200000 42000000\r\n"
        "04200004 42000000\r\n"
        "Co-author: someone\r\n"
        "\r\n"
        "Version 1.1\r\n"
        "\r\n"
        "Endless timer [tester]\r\n"
        "04100964 38030000\r\n"
        "\r\n"
        "Wide camera [tester]\r\n"
        "042012DC 42000000\r\n"
        "042012E0 42000000\r\n"
        "Co-author: someone\r\n";
    CheatFile file;
    std::string error;

    // Every revision, as before: the second release's cheats are told
    // apart by number, and the headings are not cheats.
    EXPECT_TRUE(parse_cheat_text(text, file, error));
    EXPECT_EQ(file.cheats.size(), 5u);
    EXPECT_EQ(file.revisions.size(), 2u);
    EXPECT_EQ(file.other_revision_cheats, 0u);
    if (file.cheats.size() == 5) EXPECT_EQ(file.cheats[3].name, "Endless timer [tester] (2)");

    // Revision 0 (the disc header's byte 7): the shared cheat and 1.0's.
    EXPECT_TRUE(parse_cheat_text(text, file, error, 0));
    EXPECT_EQ(file.cheats.size(), 3u);
    EXPECT_EQ(file.other_revision_cheats, 2u);
    if (file.cheats.size() == 3) {
        EXPECT_EQ(file.cheats[0].name, "Shared speed [tester]");
        EXPECT_EQ(file.cheats[1].name, "Endless timer [tester]");
        EXPECT_EQ(file.cheats[1].words[0], 0x04100000u);
        EXPECT_EQ(file.cheats[2].words.size(), 4u);
    }
    // Revision 1: 1.1's addresses, under the same names.
    EXPECT_TRUE(parse_cheat_text(text, file, error, 1));
    EXPECT_EQ(file.cheats.size(), 3u);
    if (file.cheats.size() == 3) {
        EXPECT_EQ(file.cheats[1].name, "Endless timer [tester]");
        EXPECT_EQ(file.cheats[1].words[0], 0x04100964u);
        EXPECT_EQ(file.cheats[2].words[0], 0x042012DCu);
    }
    const std::set<std::string> picked{"Endless timer [tester]"};
    std::size_t count = 0;
    const std::vector<std::uint8_t> gct = build_gct(file, picked, count);
    EXPECT_EQ(count, 1u);
    EXPECT_EQ(gct.size(), 24u);
    if (gct.size() == 24) EXPECT_EQ(gct[11], 0x64);  // 04100964, 1.1's address
    // A revision the file has no heading for: only the shared cheat.
    EXPECT_TRUE(parse_cheat_text(text, file, error, 2));
    EXPECT_EQ(file.cheats.size(), 1u);
    EXPECT_EQ(file.other_revision_cheats, 4u);
    // ...and with nothing shared, no cheats for it at all.
    const std::string no_shared = text.substr(text.find("Version 1.0"));
    EXPECT_FALSE(parse_cheat_text(no_shared, file, error, 2));
    EXPECT_EQ(file.revisions.size(), 2u);
    EXPECT_TRUE(parse_cheat_text(no_shared, file, error, 1));
    EXPECT_EQ(file.cheats.size(), 2u);

    // A file without headings is read whole, whatever the revision.
    EXPECT_TRUE(parse_cheat_text("GMSE01\nA Platformer\n\nJump\n04000000 00000001\n", file, error, 1));
    EXPECT_EQ(file.cheats.size(), 1u);
    EXPECT_TRUE(file.revisions.empty());

    // The forms a heading is written in.
    EXPECT_EQ(cheat_revision_heading("Version 1.0"), 0);
    EXPECT_EQ(cheat_revision_heading("Version 1.1"), 1);
    EXPECT_EQ(cheat_revision_heading("version 1.00"), 0);
    EXPECT_EQ(cheat_revision_heading("v1.02"), 2);
    EXPECT_EQ(cheat_revision_heading("V1.01"), 1);
    EXPECT_EQ(cheat_revision_heading("Ver. 1.1"), 1);
    EXPECT_EQ(cheat_revision_heading("NTSC 1.00"), 0);
    EXPECT_EQ(cheat_revision_heading("NTSC-U v1.02"), 2);
    EXPECT_EQ(cheat_revision_heading("PAL Version 1.1"), 1);
    EXPECT_EQ(cheat_revision_heading("Rev 1"), 1);
    EXPECT_EQ(cheat_revision_heading("Revision 2"), 2);
    EXPECT_EQ(cheat_revision_heading("-- Version 1.1 --"), 1);
    EXPECT_EQ(cheat_revision_heading("[Version 1.0]"), 0);
    EXPECT_EQ(cheat_revision_heading("Version 1.0:"), 0);
    // Not headings: notes, names, numbers without a word, other majors.
    EXPECT_EQ(cheat_revision_heading("1.02"), -1);
    EXPECT_EQ(cheat_revision_heading("v1"), -1);
    EXPECT_EQ(cheat_revision_heading("Version 2.0"), -1);
    EXPECT_EQ(cheat_revision_heading("Version 1.0 codes by someone"), -1);
    EXPECT_EQ(cheat_revision_heading("Item Modifiers"), -1);
    EXPECT_EQ(cheat_revision_heading("Vehicle Modifier"), -1);
    EXPECT_EQ(cheat_revision_heading("Rev 999"), -1);
    EXPECT_EQ(cheat_revision_heading("Version 1.123"), -1);
    EXPECT_EQ(cheat_revision_heading(""), -1);
    EXPECT_EQ(cheat_revision_heading(std::string(200, 'v')), -1);
    // A cheat named like a heading, with its codes under it, is a cheat.
    EXPECT_TRUE(parse_cheat_text("Rev 1\n04000000 00000001\n", file, error, 0));
    EXPECT_EQ(file.cheats.size(), 1u);
    EXPECT_TRUE(file.revisions.empty());

    // Values are filled in in the disc's own section.
    std::string valued =
        "GALE01\nA Fighting Game\n\nVersion 1.0\n\nStock count\n0410000X 00000000\n\n"
        "Version 1.1\n\nStock count\n0410096X 00000000\n";
    std::vector<CheatField> fields = cheat_fields(valued, "Stock count", 1);
    EXPECT_EQ(fields.size(), 1u);
    if (fields.size() == 1) {
        fields[0].value = "4";
        EXPECT_TRUE(fill_cheat_values(valued, "Stock count", fields, error, 1));
        EXPECT_TRUE(parse_cheat_text(valued, file, error, 1));
        EXPECT_EQ(file.cheats.size(), 1u);
        if (file.cheats.size() == 1) EXPECT_EQ(file.cheats[0].words[0], 0x04100964u);
        EXPECT_TRUE(parse_cheat_text(valued, file, error, 0));
        if (file.cheats.size() == 1) EXPECT_TRUE(file.cheats[0].needs_values);  // 1.0's still to fill
    }

    // A download keeps the player's work in its own section: 1.1's filled
    // values stay with 1.1, and a cheat they added under 1.0 stays under
    // 1.0, as does one they added before any heading.
    std::string own = valued + "\nMy 1.1 cheat\n04300000 00000001\n";
    own.insert(own.find("Version 1.1"), "My 1.0 cheat\n04300000 00000002\n\n");
    own.insert(own.find("Version 1.0"), "My shared cheat\n04300000 00000003\n\n");
    const std::string fresh =
        "GALE01\nA Fighting Game\n\nVersion 1.0\n\nStock count\n0410000X 00000000\n\n"
        "Version 1.1\n\nStock count\n0410096X 00000000\n";
    std::size_t kept = 0;
    const std::string merged = merge_cheat_text(fresh, own, kept);
    EXPECT_EQ(kept, 4u);
    EXPECT_TRUE(parse_cheat_text(merged, file, error, 0));
    EXPECT_EQ(file.cheats.size(), 3u);
    bool own_first = false, own_shared = false;
    for (const Cheat& c : file.cheats) {
        own_first = own_first || c.name == "My 1.0 cheat";
        own_shared = own_shared || c.name == "My shared cheat";
    }
    EXPECT_TRUE(own_first);
    EXPECT_TRUE(own_shared);
    EXPECT_TRUE(parse_cheat_text(merged, file, error, 1));
    EXPECT_EQ(file.cheats.size(), 3u);
    if (file.cheats.size() == 3) {
        EXPECT_EQ(file.cheats[0].name, "My shared cheat");
        EXPECT_FALSE(file.cheats[1].needs_values);  // filled in by hand, kept
        EXPECT_EQ(file.cheats[2].name, "My 1.1 cheat");
    }
    // A download with no headings at all over a file that had them: the
    // player's cheats keep their heading.
    const std::string flat = merge_cheat_text("GALE01\nA Fighting Game\n\nNew\n04000000 00000001\n", own, kept);
    EXPECT_TRUE(parse_cheat_text(flat, file, error, 1));
    bool leaked = false;
    for (const Cheat& c : file.cheats) leaked = leaked || c.name == "My 1.0 cheat";
    EXPECT_FALSE(leaked);
}

// A render mode table as the SDK lays it out (GXRModeObj, 60 bytes).
void put_mode(std::vector<std::uint8_t>& b, std::size_t at, std::uint32_t tv, unsigned fb, unsigned efb, unsigned xfb,
              unsigned x, unsigned y, unsigned w, unsigned h, const std::uint8_t filter[7]) {
    auto p16 = [&](std::size_t o, unsigned v) {
        b[at + o] = static_cast<std::uint8_t>(v >> 8);
        b[at + o + 1] = static_cast<std::uint8_t>(v);
    };
    for (std::size_t i = 0; i < 60; ++i) b[at + i] = 0;
    b[at + 3] = static_cast<std::uint8_t>(tv);
    p16(4, fb);
    p16(6, efb);
    p16(8, xfb);
    p16(10, x);
    p16(12, y);
    p16(14, w);
    p16(16, h);
    b[at + 23] = 1;  // xfbMode double field
    b[at + 24] = 1;
    for (int i = 0; i < 24; ++i) b[at + 26 + i] = 6;
    for (int i = 0; i < 7; ++i) b[at + 50 + i] = filter[i];
}

unsigned get16(const std::vector<std::uint8_t>& b, std::size_t at) { return (unsigned(b[at]) << 8) | b[at + 1]; }

void TestVideo() {
    const std::uint8_t deflicker[7] = {7, 7, 12, 12, 12, 7, 7};
    const std::uint8_t sharp[7] = {0, 0, 21, 22, 21, 0, 0};
    std::vector<std::uint8_t> data(1024, 0x11);
    put_mode(data, 100, 0, 640, 456, 456, 40, 12, 640, 456, deflicker);  // NTSC 480i with borders
    put_mode(data, 200, 2, 640, 480, 480, 8, 0, 704, 480, sharp);        // NTSC 480p, 704 wide
    put_mode(data, 400, 4, 640, 528, 574, 40, 0, 640, 574, deflicker);   // PAL 576i
    // Near misses: filter taps that do not sum to 64, a width past the line.
    const std::uint8_t bad[7] = {1, 1, 1, 1, 1, 1, 1};
    put_mode(data, 600, 0, 640, 480, 480, 40, 0, 640, 480, bad);
    put_mode(data, 700, 0, 640, 480, 480, 100, 0, 640, 480, deflicker);

    std::vector<std::uint8_t> copy = data;
    VideoPatchReport report;
    patch_video_modes(copy.data(), copy.size(), VideoSettings{}, report);
    EXPECT_EQ(report.modes, 3u);
    EXPECT_EQ(report.patched, 0u);
    EXPECT_TRUE(report.side_borders);
    EXPECT_TRUE(report.top_borders);
    EXPECT_TRUE(copy == data);

    VideoSettings s;
    s.width = VideoWidth::W704;
    s.deflicker = Deflicker::Off;
    copy = data;
    report = VideoPatchReport{};
    patch_video_modes(copy.data(), copy.size(), s, report);
    EXPECT_EQ(report.patched, 2u);  // the 480p table is already 704 wide and sharp
    EXPECT_EQ(get16(copy, 114), 704u);
    EXPECT_EQ(get16(copy, 110), 8u);
    EXPECT_EQ(copy[100 + 50 + 3], 22);
    EXPECT_EQ(copy[100 + 50 + 0], 0);
    EXPECT_EQ(get16(copy, 614), 640u);  // not a table: untouched

    s = VideoSettings{};
    s.remove_borders = true;  // the sides only: the heights stay the game's
    copy = data;
    report = VideoPatchReport{};
    patch_video_modes(copy.data(), copy.size(), s, report);
    EXPECT_EQ(get16(copy, 114), 720u);
    EXPECT_EQ(get16(copy, 110), 0u);
    EXPECT_EQ(get16(copy, 116), get16(data, 116));
    EXPECT_EQ(get16(copy, 108), get16(data, 108));
    EXPECT_EQ(get16(copy, 112), get16(data, 112));
    EXPECT_EQ(get16(copy, 416), get16(data, 416));

    s.remove_top_bottom = true;  // "remove all"
    copy = data;
    report = VideoPatchReport{};
    patch_video_modes(copy.data(), copy.size(), s, report);
    EXPECT_EQ(get16(copy, 114), 720u);
    EXPECT_EQ(get16(copy, 110), 0u);
    EXPECT_EQ(get16(copy, 116), 480u);  // full height
    EXPECT_EQ(get16(copy, 108), 480u);  // xfbHeight follows
    EXPECT_EQ(get16(copy, 112), 0u);
    EXPECT_EQ(get16(copy, 416), 574u);
    EXPECT_EQ(get16(copy, 414), 720u);

    s = VideoSettings{};
    s.width = VideoWidth::Framebuffer;
    copy = data;
    report = VideoPatchReport{};
    patch_video_modes(copy.data(), copy.size(), s, report);
    EXPECT_EQ(get16(copy, 214), 640u);
    EXPECT_EQ(get16(copy, 210), 40u);
    EXPECT_EQ(report.patched, 1u);
}

void TestKeepsPictureWidth() {
    EXPECT_TRUE(game_keeps_picture_width("RMBE01"));
    EXPECT_TRUE(game_keeps_picture_width("RMBP01"));
    EXPECT_FALSE(game_keeps_picture_width("RMCE01"));
    EXPECT_FALSE(game_keeps_picture_width(""));
    EXPECT_TRUE(game_keeps_picture_height("SUKE01"));  // Kirby's Return to Dream Land (#13)
    EXPECT_TRUE(game_keeps_picture_height("SUZP01"));
    EXPECT_TRUE(game_keeps_picture_height("RM8E01"));  // Mario Party 8 (#15)
    EXPECT_TRUE(game_keeps_picture_height("RB4E08"));
    EXPECT_TRUE(game_keeps_picture_height("RZPE01"));
    EXPECT_FALSE(game_keeps_picture_height("RMCE01"));
    EXPECT_FALSE(game_keeps_picture_height(""));
}

void TestVideoModes() {
    const std::uint8_t deflicker[7] = {7, 7, 12, 12, 12, 7, 7};
    const std::uint8_t sharp[7] = {0, 0, 21, 22, 21, 0, 0};
    std::vector<std::uint8_t> data(1024, 0x11);
    put_mode(data, 0, 0, 640, 480, 480, 40, 0, 640, 480, deflicker);    // TVNtsc480IntDf
    put_mode(data, 100, 0, 640, 242, 480, 40, 0, 640, 480, deflicker);  // TVNtsc480IntAa
    put_mode(data, 200, 1, 640, 240, 240, 40, 0, 640, 480, deflicker);  // TVNtsc240Ds
    put_mode(data, 300, 0, 640, 456, 456, 40, 12, 640, 456, deflicker); // custom heights
    put_mode(data, 400, 2, 640, 480, 480, 40, 0, 640, 480, sharp);      // TVNtsc480Prog
    put_mode(data, 500, 4, 640, 528, 528, 40, 23, 640, 528, deflicker); // TVPal528IntDf
    put_mode(data, 600, 4, 640, 480, 576, 40, 0, 640, 576, deflicker);  // TVPal576IntDfScale
    for (std::size_t at : {0, 100, 200, 300, 500, 600}) data[at + 24] = 0;  // not field rendered
    data[400 + 23] = 0;  // single field
    data[400 + 24] = 0;
    data[200 + 23] = 0;
    data[100 + 25] = 1;  // aa

    VideoMode m = VideoMode::Game;
    EXPECT_TRUE(parse_video_mode("pal60", m));
    EXPECT_TRUE(m == VideoMode::Pal60);
    EXPECT_TRUE(parse_video_mode("480p", m));
    EXPECT_TRUE(m == VideoMode::Progressive);
    EXPECT_TRUE(parse_video_mode("240p", m));
    EXPECT_TRUE(m == VideoMode::Line240);
    EXPECT_EQ(std::string(to_string(VideoMode::Line240)), "240p");
    EXPECT_FALSE(parse_video_mode("PAL", m));
    EXPECT_EQ(std::string(to_string(VideoMode::System)), "system");

    // A mode alone is nothing to do until it is resolved to a target.
    VideoSettings s;
    s.mode = VideoMode::Pal50;
    EXPECT_FALSE(s.any());

    // PAL 50 Hz: 480-line tables take the SDK's 576-line heights.
    s.target.format = kViPal;
    EXPECT_TRUE(s.any());
    std::vector<std::uint8_t> copy = data;
    VideoPatchReport report;
    patch_video_modes(copy.data(), copy.size(), s, report);
    EXPECT_EQ(report.modes, 7u);
    EXPECT_EQ(copy[3], 4);
    EXPECT_EQ(get16(copy, 6), 528u);
    EXPECT_EQ(get16(copy, 12), 23u);
    EXPECT_EQ(get16(copy, 16), 528u);
    EXPECT_EQ(get16(copy, 106), 264u);
    EXPECT_EQ(get16(copy, 108), 524u);
    EXPECT_EQ(copy[203], 5);  // PAL double strike
    EXPECT_EQ(get16(copy, 212), 11u);
    EXPECT_EQ(copy[303], 0);  // unknown heights: left as they were
    EXPECT_EQ(get16(copy, 306), 456u);
    EXPECT_EQ(copy[403], 4);  // 576p does not exist: interlaced
    EXPECT_EQ(copy[423], 1);
    EXPECT_EQ(copy[503], 4);  // already PAL
    EXPECT_EQ(report.converted, 4u);

    // PAL 60 Hz: 576-line tables go back to 480, EuRGB60.
    s.target.format = kViEurgb60;
    copy = data;
    report = VideoPatchReport{};
    patch_video_modes(copy.data(), copy.size(), s, report);
    EXPECT_EQ(copy[3], 20);
    EXPECT_EQ(copy[503], 20);
    EXPECT_EQ(get16(copy, 506), 480u);
    EXPECT_EQ(get16(copy, 512), 0u);
    EXPECT_EQ(get16(copy, 516), 480u);
    EXPECT_EQ(copy[603], 20);  // the scaled table too
    EXPECT_EQ(get16(copy, 608), 480u);
    EXPECT_EQ(copy[403], 20);  // 480p off
    EXPECT_EQ(copy[303], 20);  // same lines: just the format

    // 480p: full interlaced tables become progressive ones.
    s.target.format = kViNtsc;
    s.target.progressive = true;
    copy = data;
    report = VideoPatchReport{};
    patch_video_modes(copy.data(), copy.size(), s, report);
    EXPECT_EQ(copy[3], 2);
    EXPECT_EQ(copy[23], 0);
    EXPECT_EQ(copy[50], 0);
    EXPECT_EQ(copy[103], 2);
    EXPECT_EQ(copy[203], 1);  // double strike stays
    EXPECT_EQ(copy[503], 2);  // PAL: to 480 lines, then progressive
    EXPECT_EQ(get16(copy, 506), 480u);
    EXPECT_EQ(copy[403], 2);

    // 240p (NTSC): whole 480-line frames, interlaced or 480p, become
    // double-strike tables that keep the whole 480-line picture in a
    // double-field frame buffer (the VI shows every other line), with the
    // filter off.
    s = VideoSettings{};
    s.target.format = kViNtsc;
    s.target.line240 = true;
    s.deflicker = Deflicker::High;  // ignored on the 240p tables
    EXPECT_TRUE(s.any());
    copy = data;
    report = VideoPatchReport{};
    patch_video_modes(copy.data(), copy.size(), s, report);
    EXPECT_EQ(report.modes, 7u);
    EXPECT_EQ(copy[3], 1);                // TVNtsc480IntDf: double strike
    EXPECT_EQ(get16(copy, 6), 480u);      // the game still draws its 480 lines
    EXPECT_EQ(get16(copy, 8), 480u);      // and copies them all
    EXPECT_EQ(get16(copy, 12), 0u);
    EXPECT_EQ(get16(copy, 16), 480u);
    EXPECT_EQ(copy[23], 1);               // double field: the VI reads every other line
    for (std::size_t i = 0; i < 7; ++i) EXPECT_EQ(copy[50 + i], sharp[i]);
    EXPECT_EQ(copy[103], 1);              // the anti-aliased one too, its own heights kept
    EXPECT_EQ(get16(copy, 106), 242u);
    EXPECT_EQ(get16(copy, 108), 480u);
    EXPECT_EQ(get16(copy, 116), 480u);
    EXPECT_EQ(copy[123], 1);
    EXPECT_EQ(copy[403], 1);              // TVNtsc480Prog
    EXPECT_EQ(get16(copy, 406), 480u);
    EXPECT_EQ(get16(copy, 408), 480u);
    EXPECT_EQ(copy[423], 1);              // its single-field buffer becomes double field
    EXPECT_EQ(copy[203], 1);              // already double strike: as made but its filter
    EXPECT_EQ(get16(copy, 208), 240u);
    EXPECT_EQ(copy[250], deflicker[0]);   // not given Deflicker's High either
    EXPECT_EQ(copy[303], 0);              // unusual heights: the format only, interlaced
    EXPECT_EQ(get16(copy, 308), 456u);
    EXPECT_EQ(copy[503], 1);              // PAL 528: to 480 lines, then 240p
    EXPECT_EQ(get16(copy, 506), 480u);
    EXPECT_EQ(get16(copy, 508), 480u);
    EXPECT_EQ(get16(copy, 512), 0u);
    EXPECT_EQ(get16(copy, 516), 480u);
    EXPECT_EQ(copy[603], 1);              // the scaled PAL table too
    EXPECT_EQ(get16(copy, 606), 480u);
    EXPECT_EQ(get16(copy, 608), 480u);

    // 240p with no format (a GameCube game): each table keeps its own
    // format; 576-line ones have no 240p and stay interlaced.
    s.target.format = -1;
    s.deflicker = Deflicker::Game;
    copy = data;
    report = VideoPatchReport{};
    patch_video_modes(copy.data(), copy.size(), s, report);
    EXPECT_EQ(copy[3], 1);
    EXPECT_EQ(get16(copy, 6), 480u);
    EXPECT_EQ(get16(copy, 8), 480u);
    EXPECT_EQ(copy[23], 1);
    EXPECT_EQ(copy[403], 1);
    EXPECT_EQ(copy[503], 4);              // PAL: as made
    EXPECT_EQ(get16(copy, 506), 528u);
    EXPECT_EQ(get16(copy, 508), 528u);
    EXPECT_EQ(copy[303], 0);              // unusual heights: as made
    EXPECT_EQ(copy[203], 1);
    EXPECT_EQ(report.converted, 3u);      // the two NTSC 480i tables and 480p

    // EuRGB60 (a PAL game's 240p): 60 Hz double strike.
    s.target.format = kViEurgb60;
    copy = data;
    report = VideoPatchReport{};
    patch_video_modes(copy.data(), copy.size(), s, report);
    EXPECT_EQ(copy[3], 21);
    EXPECT_EQ(copy[503], 21);
    EXPECT_EQ(get16(copy, 508), 480u);
}

// Settings > Games on the SD card: sd_games = on|off.
void TestSettingsSdGames() {
    LoaderSettings s;
    EXPECT_EQ(s.sd_games, "on");
    s.parse("sd_games = off\n");
    EXPECT_EQ(s.sd_games, "off");
    EXPECT_TRUE(s.serialize().find("sd_games = off\n") != std::string::npos);
    s.parse("sd_games = maybe\n");
    EXPECT_EQ(s.sd_games, "off");
    s.parse("sd_games = on\n");
    EXPECT_EQ(s.sd_games, "on");
}

// Settings > Look for games at start: start_scan = on|off.
void TestSettingsStartScan() {
    LoaderSettings s;
    EXPECT_EQ(s.start_scan, "on");
    s.parse("start_scan = off\n");
    EXPECT_EQ(s.start_scan, "off");
    EXPECT_TRUE(s.serialize().find("start_scan = off\n") != std::string::npos);
    s.parse("start_scan = maybe\n");
    EXPECT_EQ(s.start_scan, "off");
    s.parse("start_scan = on\n");
    EXPECT_EQ(s.start_scan, "on");
}

// Settings > Games on a USB drive: usb_games = on|off, on its own line,
// apart from the SD card's.
void TestSettingsUsbGames() {
    LoaderSettings s;
    EXPECT_EQ(s.usb_games, "on");
    s.parse("usb_games = off\n");
    EXPECT_EQ(s.usb_games, "off");
    EXPECT_EQ(s.sd_games, "on");
    EXPECT_TRUE(s.serialize().find("usb_games = off\n") != std::string::npos);
    s.parse("usb_games = maybe\n");
    EXPECT_EQ(s.usb_games, "off");
    s.parse("usb_games = on\n");
    EXPECT_EQ(s.usb_games, "on");
    // Games from = USB with the drive off would list nothing: All, in
    // either order. GameCube stays (network shares can hold those).
    LoaderSettings usbFirst;
    usbFirst.parse("usb_games = off\nhome_source = usb\n");
    EXPECT_EQ(usbFirst.home_source, "all");
    LoaderSettings sourceFirst;
    sourceFirst.parse("home_source = usb\nusb_games = off\n");
    EXPECT_EQ(sourceFirst.home_source, "all");
    LoaderSettings gamecube;
    gamecube.parse("home_source = gamecube\nusb_games = off\n");
    EXPECT_EQ(gamecube.home_source, "gamecube");
    LoaderSettings kept;
    kept.parse("home_source = usb\n");
    EXPECT_EQ(kept.home_source, "usb");
}

// The menu's music settings: menu_music and launch_music (Music while the
// menu is open, and whether it plays on under a launch or fades out).
void TestSettingsMusic() {
    LoaderSettings s;
    EXPECT_EQ(s.menu_music, "on");
    s.parse("menu_music = off\n");
    EXPECT_EQ(s.menu_music, "off");
    s.parse("menu_music = loud\n");
    EXPECT_EQ(s.menu_music, "off");
    EXPECT_EQ(s.launch_music, "off");
    // Old files had the old default, launch_music = on, written in them:
    // ignored, so the music stops on the launch screen for everyone. A
    // choice made since is kept under its new name.
    LoaderSettings old;
    old.parse_saved("menu_music = on\nlaunch_music = on\n");
    EXPECT_EQ(old.launch_music, "off");
    LoaderSettings kept;
    kept.parse_saved("launch_music_keep = on\n");
    EXPECT_EQ(kept.launch_music, "on");
    LoaderSettings saved;
    saved.parse_saved(kept.serialize());
    EXPECT_EQ(saved.launch_music, "on");
    EXPECT_TRUE(kept.serialize().find("launch_music_keep = on\n") != std::string::npos);
    s.parse("launch_music_keep = off\n");
    EXPECT_EQ(s.launch_music, "off");
    EXPECT_TRUE(s.serialize().find("launch_music_keep = off\n") != std::string::npos);
    s.parse("launch_music_keep = loud\n");
    EXPECT_EQ(s.launch_music, "off");
    // The launch screen: the game's box unless the log was asked for.
    EXPECT_EQ(s.launch_log, "off");
    s.parse("launch_log = on\n");
    EXPECT_EQ(s.launch_log, "on");
    EXPECT_TRUE(s.serialize().find("launch_log = on\n") != std::string::npos);
    s.parse("launch_log = maybe\n");
    EXPECT_EQ(s.launch_log, "on");
    // A game page's banner sound and disc art: off until turned on.
    EXPECT_EQ(s.page_banner_sound, "off");
    EXPECT_EQ(s.disc_art, "off");
    s.parse("page_banner_sound = on\ndisc_art = on\n");
    EXPECT_EQ(s.page_banner_sound, "on");
    EXPECT_EQ(s.disc_art, "on");
    EXPECT_TRUE(s.serialize().find("page_banner_sound = on\n") != std::string::npos);
    EXPECT_TRUE(s.serialize().find("disc_art = on\n") != std::string::npos);
    s.parse("page_banner_sound = loud\ndisc_art = big\n");
    EXPECT_EQ(s.page_banner_sound, "on");
    EXPECT_EQ(s.disc_art, "on");
}

void TestSettings() {
    LoaderSettings s;
    s.parse("# c\nlanguage = ja\nvideo_width=704\ndeflicker = bogus\nborders = remove\nonline = off\nfuture = 1\n");
    EXPECT_EQ(s.language, "ja");
    EXPECT_EQ(s.video_width, "704");
    EXPECT_EQ(s.deflicker, "game");
    EXPECT_EQ(s.borders, "remove");
    EXPECT_FALSE(s.online);
    LoaderSettings again;
    again.parse(s.serialize());
    EXPECT_EQ(again.language, "ja");
    again.parse("language = ko\n");
    EXPECT_EQ(again.language, "ko");
    again.parse("language = fr\n");
    EXPECT_EQ(again.language, "fr");
    EXPECT_EQ(again.aspect, "game");
    again.parse("aspect = 16:9\n");
    EXPECT_EQ(again.aspect, "16:9");
    EXPECT_TRUE(again.serialize().find("aspect = 16:9\n") != std::string::npos);
    again.parse("aspect = wide\n");
    EXPECT_EQ(again.aspect, "16:9");
    EXPECT_EQ(again.other["future"], "1");
    EXPECT_EQ(again.gc_adapter, "auto");  // the default
    LoaderSettings adapter;
    adapter.parse("gc_adapter = on\n");
    EXPECT_EQ(adapter.gc_adapter, "on");
    adapter.parse("gc_adapter = sometimes\n");  // unknown values are ignored
    EXPECT_EQ(adapter.gc_adapter, "on");
    LoaderSettings adapterAgain;
    adapterAgain.parse(adapter.serialize());
    EXPECT_EQ(adapterAgain.gc_adapter, "on");
    EXPECT_EQ(adapterAgain.other.count("gc_adapter"), 0u);
    LoaderSettings usb;
    EXPECT_EQ(usb.usb_input, "on");  // the default
    usb.parse("usb_input = off\n");
    EXPECT_EQ(usb.usb_input, "off");
    usb.parse("usb_input = maybe\n");  // unknown values are ignored
    EXPECT_EQ(usb.usb_input, "off");
    LoaderSettings usbAgain;
    usbAgain.parse(usb.serialize());
    EXPECT_EQ(usbAgain.usb_input, "off");
    EXPECT_EQ(usbAgain.other.count("usb_input"), 0u);

    GameSettings g;
    VideoSettings v = effective_video(g, s);
    EXPECT_TRUE(v.width == VideoWidth::W704);
    EXPECT_TRUE(v.remove_borders);
    EXPECT_FALSE(v.remove_top_bottom);
    g.borders = "remove_all";
    v = effective_video(g, s);
    EXPECT_TRUE(v.remove_borders);
    EXPECT_TRUE(v.remove_top_bottom);
    g.video_width = "game";
    g.borders = "keep";
    g.deflicker = "off";
    v = effective_video(g, s);
    EXPECT_TRUE(v.width == VideoWidth::Game);
    EXPECT_FALSE(v.remove_borders);
    EXPECT_TRUE(v.deflicker == Deflicker::Off);

    LaunchModel m;
    m.game.cheats = true;
    m.game.cheat_names = {"infinite health [wiiztec]", "b"};
    m.game.video_width = "720";
    m.game.deflicker = "off";
    m.game.borders = "remove";
    LaunchModel back;
    back.restore(m.save());
    EXPECT_TRUE(back.game.cheats);
    EXPECT_EQ(back.game.cheat_names.size(), 2u);
    EXPECT_EQ(back.game.video_width, "720");
    EXPECT_EQ(back.game.deflicker, "off");
    EXPECT_EQ(back.game.borders, "remove");

    // Video mode, game language and cIOS: global defaults, game choices.
    LoaderSettings global;
    global.parse("video_mode = pal60\ngame_language = de\ngame_cios = 252\n");
    EXPECT_EQ(global.video_mode, "pal60");
    global.parse("video_mode = secam\ngame_language = xx\ngame_cios = 247\n");  // ignored
    EXPECT_EQ(global.video_mode, "pal60");
    EXPECT_EQ(global.game_language, "de");
    EXPECT_EQ(global.game_cios, "252");
    LoaderSettings globalAgain;
    globalAgain.parse(global.serialize());
    EXPECT_EQ(globalAgain.game_cios, "252");
    EXPECT_EQ(globalAgain.other.size(), 0u);
    GameSettings pick;
    EXPECT_TRUE(effective_video(pick, global).mode == VideoMode::Pal60);
    EXPECT_EQ(effective_game_language(pick, global), 2);
    EXPECT_EQ(effective_game_cios(pick, global), 252);
    EXPECT_EQ(effective_game_language(pick, LoaderSettings{}), -1);
    EXPECT_EQ(effective_game_cios(pick, LoaderSettings{}), 0);
    pick.video_mode = "480p";
    pick.language = "console";
    pick.cios = "auto";
    EXPECT_TRUE(effective_video(pick, global).mode == VideoMode::Progressive);
    EXPECT_EQ(effective_game_language(pick, global), -1);
    EXPECT_EQ(effective_game_cios(pick, global), 0);
    // The game's own Automatic keeps Settings' slot from being used: said on
    // the game's page and in the log.
    EXPECT_TRUE(automatic_cios_overrides(pick, global));
    EXPECT_FALSE(automatic_cios_overrides(pick, LoaderSettings{}));
    EXPECT_FALSE(automatic_cios_overrides(GameSettings{}, global));
    const std::string not_used =
        "SMNE01's own cIOS option is Automatic, so the IOS252 chosen in Settings (Game cIOS) is not used for it";
    EXPECT_EQ(cios_choice_note("SMNE01", pick, global, 0), not_used);
    EXPECT_EQ(cios_choice_note("SMNE01", pick, global, 249),
              not_used + "; IOS249 is the cIOS the menu runs under");
    EXPECT_EQ(cios_choice_note("SMNE01", GameSettings{}, global, 249),
              std::string("IOS252 is the choice in Settings (Game cIOS)"));
    EXPECT_EQ(cios_choice_note("SMNE01", GameSettings{}, LoaderSettings{}, 249),
              std::string("IOS249 is the cIOS the menu runs under"));
    EXPECT_EQ(cios_choice_note("SMNE01", GameSettings{}, LoaderSettings{}, 0), std::string());
    EXPECT_EQ(cios_choice_note("SMNE01", pick, LoaderSettings{}, 0), std::string());
    pick.cios = "248";
    EXPECT_EQ(effective_game_cios(pick, global), 248);
    EXPECT_FALSE(automatic_cios_overrides(pick, global));
    EXPECT_EQ(cios_choice_note("SMNE01", pick, global, 249),
              std::string("IOS248 is SMNE01's own choice (cIOS in the game's Options)"));
    int slot = 0;
    EXPECT_FALSE(parse_cios_choice("25a", slot));
    EXPECT_FALSE(parse_cios_choice("253", slot));
    LaunchModel withPick;
    withPick.game = pick;
    LaunchModel pickBack;
    pickBack.restore(withPick.save());
    EXPECT_EQ(pickBack.game.video_mode, "480p");
    EXPECT_EQ(pickBack.game.language, "console");
    EXPECT_EQ(pickBack.game.cios, "248");

    LoaderSettings fav;
    fav.parse("favorites = SB4E01, RMCE01,,bad id,R8PE01\n");
    EXPECT_EQ(fav.favorites.size(), 3u);
    EXPECT_EQ(fav.favorites.count("RMCE01"), 1u);
    LoaderSettings favAgain;
    favAgain.parse(fav.serialize());
    EXPECT_TRUE(favAgain.favorites == fav.favorites);
    EXPECT_EQ(favAgain.other.count("favorites"), 0u);
    EXPECT_TRUE(LoaderSettings{}.serialize().find("favorites") == std::string::npos);

    fav.parse("favorites = RMCE01,RMCE01@retro,app:sd:/apps/scummvm,app:sd:/apps/My%2CApp,"
              "app:sd:/apps/..,app:sd:/apps/a/b,app:sd:/apps/%00,app:sd:/apps/%gg\n");
    EXPECT_EQ(fav.favorites.size(), 4u);
    EXPECT_EQ(fav.favorites.count("app:sd:/apps/scummvm"), 1u);
    EXPECT_EQ(fav.favorites.count("app:sd:/apps/My%2CApp"), 1u);
    favAgain.parse(fav.serialize());
    EXPECT_TRUE(favAgain.favorites == fav.favorites);
    fav.favorites.erase("app:sd:/apps/scummvm");
    fav.favorites.insert("app:sd:/apps/bad\nonline = off");
    favAgain.parse(fav.serialize());
    EXPECT_EQ(favAgain.favorites.count("app:sd:/apps/scummvm"), 0u);
    EXPECT_EQ(favAgain.favorites.size(), 3u);
    EXPECT_TRUE(favAgain.online);

    // A folder holding ';' cannot come back from the file whole: the file
    // joins folders with ';', so saving leaves it out instead of writing
    // two folders in its place.
    LoaderSettings folders;
    folders.game_folders = {"/Wii;Games", "/ok"};
    const std::string foldersText = folders.serialize();
    EXPECT_TRUE(foldersText.find(";Games") == std::string::npos);
    EXPECT_TRUE(foldersText.find("game_folders = /ok\n") != std::string::npos);
    LoaderSettings foldersAgain;
    foldersAgain.parse(foldersText);
    EXPECT_EQ(foldersAgain.game_folders.size(), 1u);
    EXPECT_EQ(foldersAgain.game_folders[0], "/ok");
    LoaderSettings foldersThird;
    foldersThird.parse(foldersAgain.serialize());
    EXPECT_TRUE(foldersThird.game_folders == foldersAgain.game_folders);

    // Nor can one holding a line break: written out, the rest of its name
    // would be a settings line of its own (here, as the last folder, one
    // that turns the SD card's games off). Saving leaves it out too.
    LoaderSettings brokenLine;
    brokenLine.game_folders = {"/ok", "sd:/Games\nsd_games = off"};
    const std::string brokenLineText = brokenLine.serialize();
    EXPECT_TRUE(brokenLineText.find("game_folders = /ok\n") != std::string::npos);
    EXPECT_TRUE(brokenLineText.find("sd_games = off") == std::string::npos);
    LoaderSettings brokenLineAgain;
    brokenLineAgain.parse(brokenLineText);
    EXPECT_EQ(brokenLineAgain.sd_games, LoaderSettings{}.sd_games);
    EXPECT_EQ(brokenLineAgain.game_folders.size(), 1u);
    // The same for the other two names that come from the drive: the
    // menu's music and the theme's folder. RiftWii's own are saved instead.
    LoaderSettings brokenNames;
    brokenNames.music_file = "usb:/music/a\nsd_games = off/";
    brokenNames.theme = "night\nsd_games = off";
    const std::string brokenNamesText = brokenNames.serialize();
    EXPECT_TRUE(brokenNamesText.find("sd_games = off") == std::string::npos);
    EXPECT_TRUE(brokenNamesText.find("music_file = \n") != std::string::npos);
    EXPECT_TRUE(brokenNamesText.find("theme = default\n") != std::string::npos);
    LoaderSettings brokenNamesAgain;
    brokenNamesAgain.parse(brokenNamesText);
    EXPECT_EQ(brokenNamesAgain.sd_games, LoaderSettings{}.sd_games);
    EXPECT_TRUE(brokenNamesAgain.other.empty());
    // Names the line keeps are written as before, spaces inside included.
    LoaderSettings keptNames;
    keptNames.music_file = "usb:/My Music/Wii Shop.ogg";
    keptNames.theme = "Night Sky";
    LoaderSettings keptNamesAgain;
    keptNamesAgain.parse(keptNames.serialize());
    EXPECT_EQ(keptNamesAgain.music_file, keptNames.music_file);
    EXPECT_EQ(keptNamesAgain.theme, keptNames.theme);
}

void TestPackFolders() {
    LoaderSettings settings;
    EXPECT_TRUE(settings.pack_folder.empty());
    EXPECT_TRUE(pack_folders(settings) == std::vector<std::string>({"sd:/riivolution", "sd:/apps/riivolution"}));
    settings.parse("pack_folder = usb:/mods/riivolution\n");
    EXPECT_EQ(settings.pack_folder, "usb:/mods/riivolution");
    EXPECT_EQ(settings.other.count("pack_folder"), 0u);
    LoaderSettings again;
    again.parse(settings.serialize());
    EXPECT_EQ(again.pack_folder, settings.pack_folder);
    EXPECT_TRUE(pack_folders(again, {"usb:/", "usb2:/"}) == std::vector<std::string>({
        "sd:/riivolution", "sd:/apps/riivolution", "usb:/riivolution", "usb:/apps/riivolution",
        "usb2:/riivolution", "usb2:/apps/riivolution", "usb:/mods/riivolution"}));
    EXPECT_TRUE(set_pack_folder(settings, "USB2:\\My Mods\\XML/"));
    EXPECT_EQ(settings.pack_folder, "usb2:/My Mods/XML");
    again.parse(settings.serialize());
    EXPECT_EQ(again.pack_folder, settings.pack_folder);
    EXPECT_TRUE(set_pack_folder(settings, "SD:/RIIVOLUTION/"));
    EXPECT_TRUE(pack_folders(settings) == std::vector<std::string>({"sd:/riivolution", "sd:/apps/riivolution"}));
    EXPECT_TRUE(set_pack_folder(settings, "usb:/apps/riivolution"));
    EXPECT_TRUE(pack_folders(settings, {"usb:/"}) == std::vector<std::string>({
        "sd:/riivolution", "sd:/apps/riivolution", "usb:/riivolution", "usb:/apps/riivolution"}));
    EXPECT_TRUE(settings_after_reset(settings).pack_folder == settings.pack_folder);
    // Games on a USB drive set to Don't look: no folder on a drive, even a
    // mounted one or the chosen one; a chosen SD folder stays.
    LoaderSettings usbOff;
    usbOff.parse("usb_games = off\npack_folder = usb:/mods/riivolution\n");
    EXPECT_TRUE(pack_folders(usbOff, {"usb:/", "usb2:/"}) ==
                std::vector<std::string>({"sd:/riivolution", "sd:/apps/riivolution"}));
    usbOff.parse("pack_folder = sd:/mods/riivolution\n");
    EXPECT_TRUE(pack_folders(usbOff, {"usb:/"}) ==
                std::vector<std::string>({"sd:/riivolution", "sd:/apps/riivolution", "sd:/mods/riivolution"}));

    const std::vector<std::string> bad = {
        "../mods", "/mods", "mods", "sd:mods", "sd:/", "usb:/", "ntfs:/mods", "usb0:/mods",
        "usb999999:/mods", "sd:/mods/../other", "usb:/../../mods", "sd:/mods;usb:/other",
        "sd:/mods\nonline = off", "sd:/mods\rbroken", "sd:/mods\tbad", "sd:/mods ",
        "sd:/mods//xml", "sd:/./mods", "sd:/mods/.", "sd:/mods:other", std::string("sd:/a\0b", 7),
        "sd:/" + std::string(197, 'x')
    };
    for (const std::string& path : bad) {
        LoaderSettings rejected;
        EXPECT_FALSE(set_pack_folder(rejected, path));
        EXPECT_TRUE(rejected.pack_folder.empty());
        // Saving a value supplied by code must be as safe as reading one.
        rejected.pack_folder = path;
        LoaderSettings reread;
        reread.parse(rejected.serialize());
        EXPECT_TRUE(reread.pack_folder.empty());
        EXPECT_TRUE(reread.online);
        // A single settings line cannot contain a line break; values on
        // one line still go through the same path checks when parsed.
        if (path.find_first_of("\n\r\t") == std::string::npos && path.back() != ' ') {
            LoaderSettings parsed;
            parsed.parse("pack_folder = " + path + "\n");
            EXPECT_TRUE(parsed.pack_folder.empty());
        }
    }
    settings.pack_folder = "sd:/kept";
    settings.parse("pack_folder = usb:/../bad\n");
    EXPECT_EQ(settings.pack_folder, "sd:/kept");
    settings.parse("pack_folder = sd:/" + std::string(197, 'x') + "\n");
    EXPECT_EQ(settings.pack_folder, "sd:/kept");
    EXPECT_TRUE(set_pack_folder(settings, "sd:/" + std::string(196, 'x')));
    EXPECT_EQ(settings.pack_folder.size(), 200u);
    settings.parse("pack_folder =\n");
    EXPECT_TRUE(settings.pack_folder.empty());
    EXPECT_TRUE(set_pack_folder(settings, "sd:/My Mods/XML"));
    settings.parse("pack_folder = \n");
    EXPECT_TRUE(settings.pack_folder.empty());
}

void TestWfc() {
    WfcServer server = WfcServer::Off;
    EXPECT_TRUE(parse_wfc_server("wiilink", server));
    EXPECT_TRUE(server == WfcServer::WiiLink);
    EXPECT_FALSE(parse_wfc_server("nintendo", server));
    EXPECT_EQ(wfc_domain(WfcServer::Wiimmfi, ""), "wiimmfi.de");
    EXPECT_EQ(wfc_domain(WfcServer::Custom, "wfc.example"), "wfc.example");
    EXPECT_TRUE(valid_wfc_domain("zwei.moe"));
    EXPECT_FALSE(valid_wfc_domain("far-too-long.example.org"));
    EXPECT_FALSE(valid_wfc_domain("no_dot"));
    EXPECT_FALSE(valid_wfc_domain("a b.cd"));

    const char text[] = "xx\0https://naswii.nintendowifi.net/ac\0gamespy.nintendowifi.net\0https://\0end";
    std::vector<std::uint8_t> b(text, text + sizeof(text));
    EXPECT_EQ(patch_https_to_http(b.data(), b.size()), 1u);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(b.data() + 3)), "http://naswii.nintendowifi.net/ac");
    EXPECT_EQ(b[3 + 34], 0);
    EXPECT_EQ(patch_wfc_domain(b.data(), b.size(), "wiimmfi.de"), 2u);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(b.data() + 3)), "http://naswii.wiimmfi.de/ac");
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(b.data() + 38)), "gamespy.wiimmfi.de");
    EXPECT_EQ(b[38 + 24], 0);                     // the old tail is zeroed
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(b.data() + 63)), "https://");  // empty: left alone
    EXPECT_EQ(patch_wfc_domain(b.data(), b.size(), "much-too-long.domain.example"), 0u);

    const char ua[] = "..User-Agent\0\0RVL SDK/1.0\0";
    std::vector<std::uint8_t> u(ua, ua + sizeof(ua));
    EXPECT_EQ(patch_wiimmfi_generic(u.data(), u.size()), 0);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(u.data() + 14)), "G-3-0");
    // The GT2 bug twice is refused; once without its code, reported.
    std::string two = std::string("<GT2> RECV-0x%02x <- [--------:-----] [pid=%u]") + '\0';
    two += two;
    std::vector<std::uint8_t> t(two.begin(), two.end());
    EXPECT_EQ(patch_wiimmfi_generic(t.data(), t.size()), 1);
    t.resize(t.size() / 2);
    EXPECT_EQ(patch_wiimmfi_generic(t.data(), t.size()), 2);

    LoaderSettings global;
    global.parse("wfc_server = custom\nwfc_domain = bad domain\n");
    GameSettings game;
    EXPECT_TRUE(effective_wfc_server(game, global) == WfcServer::Off);  // no valid domain
    global.parse("wfc_domain = wfc.example\n");
    EXPECT_TRUE(effective_wfc_server(game, global) == WfcServer::Custom);
    game.server = "wiimmfi";
    EXPECT_TRUE(effective_wfc_server(game, global) == WfcServer::Wiimmfi);
    LoaderSettings again;
    again.parse(global.serialize());
    EXPECT_EQ(again.wfc_domain, "wfc.example");
    EXPECT_EQ(again.wfc_server, "custom");
    LaunchModel m;
    m.game.server = "wiilink";
    LaunchModel back;
    back.restore(m.save());
    EXPECT_EQ(back.game.server, "wiilink");
}

// NoSSL: its name round-trips through settings, per-game choices and headless
// arguments without needing a wfc_domain, and patching turns https into http
// while leaving every server name untouched.
void TestWfcNoSsl() {
    WfcServer server = WfcServer::Off;
    EXPECT_TRUE(parse_wfc_server("nossl", server));
    EXPECT_TRUE(server == WfcServer::NoSsl);
    EXPECT_EQ(std::string(to_string(WfcServer::NoSsl)), "nossl");
    EXPECT_EQ(wfc_domain(WfcServer::NoSsl, "ignored.example"), "");

    LoaderSettings global;
    global.parse("wfc_server = nossl\n");
    GameSettings game;
    EXPECT_TRUE(effective_wfc_server(game, global) == WfcServer::NoSsl);
    LoaderSettings again;
    again.parse(global.serialize());
    EXPECT_EQ(again.wfc_server, "nossl");

    LaunchModel m;
    m.game.server = "nossl";
    LaunchModel back;
    back.restore(m.save());
    EXPECT_EQ(back.game.server, "nossl");
    LoaderSettings off_global;
    EXPECT_TRUE(effective_wfc_server(back.game, off_global) == WfcServer::NoSsl);

    HeadlessLaunch h;
    std::string error;
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=RMCP01", "server=nossl"}, h, error));
    EXPECT_EQ(h.settings.server, "nossl");

    const char text[] = "https://naswii.nintendowifi.net/ac\0gamespy.nintendowifi.net\0https://custom.example.org/ac";
    std::vector<std::uint8_t> b(text, text + sizeof(text));
    EXPECT_EQ(patch_https_to_http(b.data(), b.size()), 2u);
    EXPECT_EQ(patch_wfc_domain(b.data(), b.size(), wfc_domain(WfcServer::NoSsl, "ignored.example")), 0u);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(b.data())), "http://naswii.nintendowifi.net/ac");
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(b.data() + 35)), "gamespy.nintendowifi.net");
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(b.data() + 60)), "http://custom.example.org/ac");
}

// RiftWii's own server: its name and domain, a setting that keeps it (it
// needs no wfc_domain), and the finder for the SDK's SSL root CA calls that
// Mario Kart Wii's patch uses, on small made-up code.
void TestWfcRiftWii() {
    WfcServer server = WfcServer::Off;
    EXPECT_TRUE(parse_wfc_server("riftwii", server));
    EXPECT_TRUE(server == WfcServer::RiftWii);
    EXPECT_EQ(std::string(to_string(WfcServer::RiftWii)), "riftwii");
    EXPECT_EQ(wfc_domain(WfcServer::RiftWii, "ignored.example"), "wfc.riftwii.com");
    EXPECT_TRUE(valid_wfc_domain(wfc_domain(WfcServer::RiftWii, "")));
    LoaderSettings global;
    global.parse("wfc_server = riftwii\n");
    GameSettings game;
    EXPECT_TRUE(effective_wfc_server(game, global) == WfcServer::RiftWii);
    LoaderSettings again;
    again.parse(global.serialize());
    EXPECT_EQ(again.wfc_server, "riftwii");
    HeadlessLaunch h;
    std::string error;
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=RMCP01", "server=riftwii"}, h, error));

    // The name becomes ours with https kept: "https://naswii." + our domain.
    const char text[] = "https://naswii.nintendowifi.net/ac";
    std::vector<std::uint8_t> names(text, text + sizeof(text));
    EXPECT_EQ(patch_wfc_domain(names.data(), names.size(), wfc_domain(WfcServer::RiftWii, "")), 1u);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(names.data())), "https://naswii.wfc.riftwii.com/ac");

    // The root is a whole DER certificate: a SEQUENCE whose length is the rest.
    EXPECT_EQ(kRiftWiiWfcCaDerLen, 856u);
    EXPECT_EQ(kRiftWiiWfcCaDer[0], 0x30);
    EXPECT_EQ(kRiftWiiWfcCaDer[1], 0x82);
    EXPECT_EQ(((kRiftWiiWfcCaDer[2] << 8) | kRiftWiiWfcCaDer[3]) + 4u, kRiftWiiWfcCaDerLen);

    // Data: the device name at 0x8030A598, so lis takes 0x8031 and addi a
    // negative 0xA598. Every copy is found, across calls.
    std::vector<std::uint8_t> data(0x5B0, 0xEE);
    std::memcpy(data.data() + 0x598, "/dev/net/ssl", 13);
    const std::uint32_t data_base = 0x8030A000;
    SslDeviceNames ssl_names;
    find_ssl_device_names(data.data(), data.size(), data_base, ssl_names);
    EXPECT_EQ(ssl_names.count, 1u);
    EXPECT_EQ(ssl_names.at[0], 0x8030A598u);
    SslDeviceNames cut;
    find_ssl_device_names(data.data(), 0x598, data_base, cut);
    EXPECT_EQ(cut.count, 0u);
    std::vector<std::uint8_t> two_names(data);
    std::memcpy(two_names.data() + 0x100, "/dev/net/ssl", 13);
    std::memcpy(two_names.data() + 0x200, "/dev/net/sslx", 14);  // a longer name is not it
    SslDeviceNames both;
    find_ssl_device_names(two_names.data(), two_names.size(), data_base, both);
    EXPECT_EQ(both.count, 2u);
    EXPECT_EQ(both.at[0], 0x8030A100u);
    EXPECT_EQ(both.at[1], 0x8030A598u);
    SslDeviceNames many;
    for (int i = 0; i < 10; ++i) find_ssl_device_names(data.data(), data.size(), data_base, many);
    EXPECT_EQ(many.count, 8u);
    EXPECT_EQ(many.overflow, 2u);

    // Code. ssl_call is shaped like the SDK's: a frame, the device name
    // into r3 by lis/addi, IOS_Open, then the ioctl number and the buffer
    // counts, IOS_Ioctlv, blr. aligned_call sets its frame up the SDK's
    // aligned way, as Mario Kart Wii's two functions do.
    const auto ssl_call = [](std::uint32_t ioctl, std::uint32_t name_high, std::uint32_t name_low) {
        return std::vector<std::uint32_t>{0x9421FFE0, 0x3CA00000 | name_high, 0x38650000 | name_low, 0x38800000,
                                          0x48000001, 0x38800000 | ioctl,     0x38A00001,            0x38C00002,
                                          0x48000001, 0x4E800020};
    };
    const auto aligned_call = [](std::uint32_t ioctl, std::uint32_t name_high, std::uint32_t name_low) {
        return std::vector<std::uint32_t>{0x542B06FE, 0x7C2C0B78, 0x216BFF40, 0x7C21596E, 0x7C0802A6,
                                          0x3CA00000 | name_high, 0x7C9E2378, 0x38800000, 0x38650000 | name_low,
                                          0x48000001, 0x3880FFFF, 0x38800000 | ioctl, 0x38A00001, 0x38C00002,
                                          0x48000001, 0x7D415378, 0x4E800020};
    };
    const auto to_bytes = [](const std::vector<std::uint32_t>& words) {
        std::vector<std::uint8_t> bytes;
        for (std::uint32_t w : words) {
            for (int shift = 24; shift >= 0; shift -= 8) bytes.push_back(static_cast<std::uint8_t>(w >> shift));
        }
        return bytes;
    };
    const auto append = [](std::vector<std::uint32_t>& to, const std::vector<std::uint32_t>& more) {
        to.insert(to.end(), more.begin(), more.end());
    };
    const std::uint32_t code_base = 0x80100000;
    const auto find = [&](const std::vector<std::uint32_t>& words) {
        SslRootCaCalls found;
        const std::vector<std::uint8_t> code = to_bytes(words);
        find_ssl_root_ca_calls(code.data(), code.size(), code_base, ssl_names, found);
        return found;
    };

    // SSLSetRootCA-like (10), padding, SSLSetBuiltinRootCA-like (13), one
    // that ssl_names the device with another ioctl (an SSLRead), and one with
    // ioctl 13 that opens something else.
    std::vector<std::uint32_t> words;
    append(words, ssl_call(10, 0x8031, 0xA598));
    words.push_back(0);
    append(words, ssl_call(13, 0x8031, 0xA598));
    append(words, ssl_call(4, 0x8031, 0xA598));
    append(words, ssl_call(13, 0x8031, 0xA5B0));
    SslRootCaCalls calls = find(words);
    EXPECT_EQ(calls.root_ca_matches, 1u);
    EXPECT_EQ(calls.builtin_matches, 1u);
    EXPECT_EQ(calls.unclear_matches, 0u);
    EXPECT_EQ(calls.set_root_ca, 0x80100000u);
    EXPECT_EQ(calls.set_builtin_root_ca, 0x8010002Cu);  // after 10 words and the padding
    // Without a device name nothing counts; a second region adds up, so a
    // second copy of the code shows as two matches.
    {
        const std::vector<std::uint8_t> code = to_bytes(words);
        SslRootCaCalls none;
        find_ssl_root_ca_calls(code.data(), code.size(), code_base, SslDeviceNames{}, none);
        EXPECT_EQ(none.builtin_matches, 0u);
        SslRootCaCalls twice = calls;
        find_ssl_root_ca_calls(code.data(), code.size(), 0x80200000, ssl_names, twice);
        EXPECT_EQ(twice.builtin_matches, 2u);
        // A second copy of the name is accepted as well.
        SslDeviceNames other;
        other.at[0] = 0x80400000;
        other.at[1] = 0x8030A598;
        other.count = 2;
        SslRootCaCalls via_second;
        find_ssl_root_ca_calls(code.data(), code.size(), code_base, other, via_second);
        EXPECT_EQ(via_second.builtin_matches, 1u);
    }

    // The aligned frame is a function start too.
    {
        std::vector<std::uint32_t> real;
        append(real, aligned_call(10, 0x8031, 0xA598));
        append(real, aligned_call(13, 0x8031, 0xA598));
        const SslRootCaCalls found = find(real);
        EXPECT_EQ(found.root_ca_matches, 1u);
        EXPECT_EQ(found.builtin_matches, 1u);
        EXPECT_EQ(found.unclear_matches, 0u);
        EXPECT_EQ(found.set_builtin_root_ca, 0x80100044u);  // 17 words in
    }

    // The ioctl's arguments are read at the call (CodeRabbit): r4, r5 or r6
    // written between the li and the call is not the ioctl made; a write
    // after the call changes nothing. The unchanged wrapper is found.
    {
        EXPECT_EQ(find(ssl_call(13, 0x8031, 0xA598)).builtin_matches, 1u);
        for (std::uint32_t clobber : {0x38800005u,    // li r4, 5
                                      0x38A00000u,    // li r5, 0
                                      0x7CC33378u}) { // mr r3, r6: writes only r3, so still found
            std::vector<std::uint32_t> before = ssl_call(13, 0x8031, 0xA598);
            before.insert(before.begin() + 8, clobber);  // after li r6,2, before the bl
            const SslRootCaCalls found = find(before);
            EXPECT_EQ(found.builtin_matches, clobber == 0x7CC33378u ? 1u : 0u);
            EXPECT_EQ(found.unclear_matches, 0u);
        }
        std::vector<std::uint32_t> after = ssl_call(13, 0x8031, 0xA598);
        after.insert(after.end() - 1, 0x38800005);  // li r4, 5 after the call, before the blr
        EXPECT_EQ(find(after).builtin_matches, 1u);
        // r6 = 2 written by something other than an li (lwz r6) isn't known.
        std::vector<std::uint32_t> loaded = ssl_call(13, 0x8031, 0xA598);
        loaded[7] = 0x80C10008;  // lwz r6, 8(r1)
        EXPECT_EQ(find(loaded).builtin_matches, 0u);
    }

    // Something else written to the lis register before the addi: the
    // address is not the name's.
    for (std::uint32_t clobber : {0x38A00000u,    // li r5, 0
                                  0x80A10008u,    // lwz r5, 8(r1)
                                  0x7C651B78u,    // mr r5, r3
                                  0x54A5103Au,    // slwi r5, r5, 2
                                  0x60A50000u,    // ori r5, r5, 0
                                  0x7CA50214u,    // add r5, r5, r0
                                  0x48000001u}) { // bl: r5 is the callee's
        std::vector<std::uint32_t> broken = ssl_call(13, 0x8031, 0xA598);
        broken.insert(broken.begin() + 2, clobber);
        EXPECT_EQ(find(broken).builtin_matches, 0u);
    }
    // A store from it, or a write to another register, keeps it.
    for (std::uint32_t harmless : {0x90A10008u,    // stw r5, 8(r1)
                                   0x7C7A1B78u,    // mr r26, r3
                                   0x3BFF7260u}) { // addi r31, r31, ...
        std::vector<std::uint32_t> fine = ssl_call(13, 0x8031, 0xA598);
        fine.insert(fine.begin() + 2, harmless);
        EXPECT_EQ(find(fine).builtin_matches, 1u);
    }

    // Starts that can't be told for sure are counted as unclear, not found.
    {
        // An early return (cmpwi, blr) inside the function, before the
        // work: what follows has no frame.
        std::vector<std::uint32_t> early = ssl_call(13, 0x8031, 0xA598);
        early.insert(early.begin() + 1, {0x2C030000, 0x4E800020});
        SslRootCaCalls found = find(early);
        EXPECT_EQ(found.builtin_matches, 0u);
        EXPECT_EQ(found.unclear_matches, 1u);
        // No frame at all.
        std::vector<std::uint32_t> bare = ssl_call(13, 0x8031, 0xA598);
        bare[0] = 0x60000000;  // nop
        found = find(bare);
        EXPECT_EQ(found.builtin_matches, 0u);
        EXPECT_EQ(found.unclear_matches, 1u);
        // A function before it that ends in a tail call's b, not a blr: two
        // frames between the blr, so the first word isn't its start.
        std::vector<std::uint32_t> tail{0x9421FFF0, 0x38600000, 0x38210010, 0x4BFFF000};
        append(tail, ssl_call(13, 0x8031, 0xA598));
        found = find(tail);
        EXPECT_EQ(found.builtin_matches, 0u);
        EXPECT_EQ(found.unclear_matches, 1u);
        // ... and a leaf one with no frame of its own.
        std::vector<std::uint32_t> leaf{0x38600000, 0x4BFFF000};
        append(leaf, ssl_call(13, 0x8031, 0xA598));
        found = find(leaf);
        EXPECT_EQ(found.builtin_matches, 0u);
        EXPECT_EQ(found.unclear_matches, 1u);
    }

    // The redirect: lis/addi of a MEM2 address whose low half is negative,
    // the length, and a branch back to SSLSetRootCA.
    std::uint32_t out[4] = {};
    ssl_builtin_root_ca_redirect(0x8010002C, 0x80100000, 0x9377FCA0, 856, out);
    EXPECT_EQ(out[0], 0x3C809378u);
    EXPECT_EQ(out[1], 0x3884FCA0u);
    EXPECT_EQ(out[2], 0x38A00358u);
    EXPECT_EQ(out[3], 0x4BFFFFC8u);

    // The plan: everything found once and room in MEM2.
    SslRootCaPlan plan;
    EXPECT_TRUE(plan_ssl_root_ca(calls, ssl_names, 0x90100000, 0x933E0000, 856, plan) == nullptr);
    EXPECT_EQ(plan.ca, (0x933E0000u - 856u) & ~31u);
    EXPECT_EQ(plan.builtin_at, 0x8010002Cu);
    EXPECT_EQ(plan.redirect[2], 0x38A00358u);
    EXPECT_EQ(plan.redirect[3], 0x4BFFFFC8u);
    // ... and each way it is refused.
    SslRootCaPlan refused;
    EXPECT_TRUE(plan_ssl_root_ca(calls, SslDeviceNames{}, 0x90100000, 0x933E0000, 856, refused) != nullptr);
    EXPECT_TRUE(plan_ssl_root_ca(calls, both, 0x90100000, 0x933E0000, 856, refused) != nullptr);
    EXPECT_TRUE(plan_ssl_root_ca(calls, many, 0x90100000, 0x933E0000, 856, refused) != nullptr);
    SslRootCaCalls bad = calls;
    bad.builtin_matches = 2;
    EXPECT_TRUE(plan_ssl_root_ca(bad, ssl_names, 0x90100000, 0x933E0000, 856, refused) != nullptr);
    bad = calls;
    bad.root_ca_matches = 0;
    EXPECT_TRUE(plan_ssl_root_ca(bad, ssl_names, 0x90100000, 0x933E0000, 856, refused) != nullptr);
    bad = calls;
    bad.unclear_matches = 1;
    EXPECT_TRUE(plan_ssl_root_ca(bad, ssl_names, 0x90100000, 0x933E0000, 856, refused) != nullptr);
    EXPECT_TRUE(plan_ssl_root_ca(calls, ssl_names, 0x90100000, 0x817FFFFF, 856, refused) != nullptr);  // MEM1
    EXPECT_TRUE(plan_ssl_root_ca(calls, ssl_names, 0x90100000, 0x94000100, 856, refused) != nullptr);  // past MEM2
    EXPECT_TRUE(plan_ssl_root_ca(calls, ssl_names, 0x80003000, 0x933E0000, 856, refused) != nullptr);  // lo in MEM1
    EXPECT_TRUE(plan_ssl_root_ca(calls, ssl_names, 0x933E0000, 0x933E0000, 856, refused) != nullptr);  // empty
    EXPECT_TRUE(plan_ssl_root_ca(calls, ssl_names, 0x933DFD00, 0x933E0000, 856, refused) != nullptr);  // 768 bytes
    EXPECT_TRUE(plan_ssl_root_ca(calls, ssl_names, 0x933DFCA4, 0x933E0000, 856, refused) != nullptr);  // no room to align
    EXPECT_TRUE(plan_ssl_root_ca(calls, ssl_names, 0x933DFC80, 0x933E0000, 856, plan) == nullptr);    // just fits
    EXPECT_EQ(plan.ca, 0x933DFCA0u);
    EXPECT_TRUE(plan_ssl_root_ca(calls, ssl_names, 0x90100000, 0x933E0000, 0x8000, refused) != nullptr);
    bad = calls;
    bad.set_root_ca = 0x80100000;
    bad.set_builtin_root_ca = 0x82100000;  // 32 MB away
    EXPECT_TRUE(plan_ssl_root_ca(bad, ssl_names, 0x90100000, 0x933E0000, 856, refused) != nullptr);
    bad.set_builtin_root_ca = 0x820FFFF4;  // the branch, 12 bytes in, is exactly 32 MB back: fits
    EXPECT_TRUE(plan_ssl_root_ca(bad, ssl_names, 0x90100000, 0x933E0000, 856, plan) == nullptr);
    EXPECT_EQ(plan.redirect[3], 0x4A000000u);  // b -0x2000000
    bad.set_root_ca = 0x82100000;
    bad.set_builtin_root_ca = 0x80100000;  // forward 32 MB less 12: fits; past 32 MB does not
    EXPECT_TRUE(plan_ssl_root_ca(bad, ssl_names, 0x90100000, 0x933E0000, 856, plan) == nullptr);
    bad.set_root_ca = 0x82100010;
    EXPECT_TRUE(plan_ssl_root_ca(bad, ssl_names, 0x90100000, 0x933E0000, 856, refused) != nullptr);

    // What the game gets: the root when it can go in; plain http, as other
    // games on this server get, when it can't; nothing when no Nintendo
    // name was changed.
    EXPECT_TRUE(mkw_riftwii_path(3, true) == MkwRiftWiiPath::RootCa);
    EXPECT_TRUE(mkw_riftwii_path(3, false) == MkwRiftWiiPath::PlainHttp);
    EXPECT_TRUE(mkw_riftwii_path(0, true) == MkwRiftWiiPath::NoNames);
    EXPECT_TRUE(mkw_riftwii_path(0, false) == MkwRiftWiiPath::NoNames);
    // The other servers keep their domains (their paths in wii/launch/wfc.cpp
    // come before RiftWii's and are unchanged).
    EXPECT_EQ(wfc_domain(WfcServer::Wiimmfi, ""), "wiimmfi.de");
    EXPECT_EQ(wfc_domain(WfcServer::WiiLink, "x.example"), "");
    EXPECT_EQ(wfc_domain(WfcServer::AltWfc, ""), "zwei.moe");
    EXPECT_EQ(wfc_domain(WfcServer::Custom, "wfc.example"), "wfc.example");
}

// A license that was online on another server: the DWC login's profile id
// check, the registration's NAS userid call and its copy of the pseudo login
// id, as synthetic code shaped like the library's (other registers, offsets
// and addresses than any game's), and what goes over the error block.
namespace {
struct DwcCodeShape {
    unsigned error_nops = 9;          // filler in the error block (12+ words in all with 9)
    bool reports_60000 = true;
    bool state3_asks_profile = true;  // the state-3 block puts lc 2's profile id in r4
    unsigned info_reg = 30;           // where lc 2's info is (a register a call keeps)
    unsigned user_reg = 3;            // the check's user data and stored id
    unsigned lc_reg = 0;              // the check's copy of lc 2's profile id
    bool state3_clobbers_r4 = false;  // li r4,0 after the profile id load, before the call
    bool state3_reads_volatile = false;  // the state-3 block reads r9, which the new words don't keep
    bool falls_into_error = false;    // the word before the error block is not a b
    bool getter = true;
    bool getter_reads_r3 = false;     // the getter takes an argument in r3
    std::int16_t getter_control = -0x5000;
    bool copy = true;
    std::uint16_t copy_temp = 80;
};
struct DwcCode {
    std::vector<std::uint8_t> bytes;
    std::uint32_t error_at = 0, state3_at = 0, getter_at = 0;
};
DwcCode dwc_code(const DwcCodeShape& shape, std::uint32_t base) {
    std::vector<std::uint32_t> w;
    const auto here = [&] { return base + static_cast<std::uint32_t>(w.size() * 4); };
    const auto branch = [](std::uint32_t op, std::uint32_t from, std::uint32_t to) {
        return op | ((to - from) & (op >> 26 == 16 ? 0xFFFCu : 0x03FFFFFCu));
    };
    DwcCode code;
    // The check, in a function with a frame. Labels are patched once known.
    w.push_back(0x9421FFC0);  // stwu r1,-64(r1)
    w.push_back(0x7C0802A6);  // mflr r0
    w.push_back(0x806DB000);  // lwz  r3,-0x5000(r13)
    w.push_back(0x80030008);  // lwz  r0,8(r3): state
    w.push_back(0x2C000002);  // cmpwi r0,2
    const std::size_t state_bne = w.size();
    w.push_back(0);           // bne  state3 check
    const auto lwz = [](unsigned rd, unsigned ra, std::uint32_t d) { return 0x80000000u | rd << 21 | ra << 16 | d; };
    w.push_back(lwz(shape.user_reg, 3, 32));                         // lwz  rU,32(r3): user data
    w.push_back(lwz(shape.lc_reg, shape.info_reg, 4));               // lwz  rL,4(rI): lc 2's profile id
    w.push_back(lwz(shape.user_reg, shape.user_reg, 28));            // lwz  rU,28(rU): the stored one
    w.push_back(0x7C000000u | shape.user_reg << 16 | shape.lc_reg << 11);  // cmpw rU,rL
    const std::size_t mismatch_bne = w.size();
    w.push_back(0);           // bne  error
    const std::size_t match_path = w.size();
    w.push_back(0x38600000);  // li   r3,0
    const std::size_t match_b = w.size();
    w.push_back(0);           // b    end
    code.error_at = here();
    w.push_back(0x38600020);                          // li   r3,32
    w.push_back(branch(0x48000001, here(), base));    // bl   (a report)
    w.push_back(0x3C80FFFF);                          // lis  r4,-1
    w.push_back(0x38600006);                          // li   r3,6
    w.push_back(shape.reports_60000 ? 0x388415A0 : 0x388415A4);  // addi r4,r4,0x15A0: -60000
    for (unsigned i = 0; i < shape.error_nops; ++i) w.push_back(0x60000000);
    const std::size_t error_b = w.size();
    w.push_back(0);           // b    end
    const std::uint32_t state3_check = here();
    w.push_back(0x2C000003);  // cmpwi r0,3
    const std::size_t state3_bne = w.size();
    w.push_back(0);           // bne  end
    code.state3_at = here();
    w.push_back(0x3CE08010);  // lis  r7,0x8010
    w.push_back((shape.state3_asks_profile ? 0x80800004 : 0x80800008) | (shape.info_reg << 16));  // lwz r4,4(rI)
    if (shape.state3_clobbers_r4) w.push_back(0x38800000);  // li r4,0
    w.push_back(shape.state3_reads_volatile ? 0x7D234B78 : 0x7FA3EB78);  // mr r3,r9 / mr r3,r29
    w.push_back(branch(0x48000001, here(), base));  // bl (ask for the profile)
    const std::uint32_t end = here();
    w.push_back(0x80010044);  // lwz  r0,68(r1)
    w.push_back(0x7C0803A6);  // mtlr r0
    w.push_back(0x38210040);  // addi r1,r1,64
    w.push_back(0x4E800020);  // blr
    w[state_bne] = branch(0x40820000, base + static_cast<std::uint32_t>(state_bne * 4), state3_check);
    w[mismatch_bne] = branch(0x40820000, base + static_cast<std::uint32_t>(mismatch_bne * 4), code.error_at);
    w[match_b] = branch(0x48000000, base + static_cast<std::uint32_t>(match_b * 4), end);
    w[error_b] = branch(0x48000000, base + static_cast<std::uint32_t>(error_b * 4), end);
    w[state3_bne] = branch(0x40820000, base + static_cast<std::uint32_t>(state3_bne * 4), end);
    (void)match_path;
    if (shape.falls_into_error) w[match_b] = 0x60000000;  // nop: the match path runs on into the error block

    // The NAS userid getter: r3:r4 from a global.
    code.getter_at = here();
    if (shape.getter_reads_r3) w.push_back(0x80630000);  // lwz r3,0(r3): an argument
    w.push_back(0x3C808030);  // lis  r4,0x8030
    w.push_back(0x80640100);  // lwz  r3,0x100(r4)
    w.push_back(0x80840104);  // lwz  r4,0x104(r4)
    w.push_back(0x4E800020);  // blr
    // The registration: the userid into the temporary login id, and the
    // copy of the pseudo login id.
    w.push_back(0x9421FFF0);  // stwu r1,-16(r1)
    if (shape.getter) {
        w.push_back(branch(0x48000001, here(), code.getter_at));  // bl getter
        w.push_back(0x80ED0000 | static_cast<std::uint16_t>(shape.getter_control));  // lwz r7,control(r13)
        w.push_back(0x7C651B78);  // mr   r5,r3
        w.push_back(0x7C862378);  // mr   r6,r4
        w.push_back(0x38670050);  // addi r3,r7,80
        w.push_back(branch(0x48000001, here(), base));  // bl (set the userid)
    }
    if (shape.copy) {
        w.push_back(0x80ADB000);                         // lwz  r5,-0x5000(r13)
        w.push_back(0x80850020);                         // lwz  r4,32(r5)
        w.push_back(0x80640004);                         // lwz  r3,4(r4)
        w.push_back(0x80040008);                         // lwz  r0,8(r4)
        w.push_back(0x90650000 | shape.copy_temp);       // stw  r3,temp(r5)
        w.push_back(0x90050000 | (shape.copy_temp + 4)); // stw  r0,temp+4(r5)
        w.push_back(0x8004000C);                         // lwz  r0,12(r4)
        w.push_back(0x90050000 | (shape.copy_temp + 8)); // stw  r0,temp+8(r5)
    }
    w.push_back(0x4E800020);  // blr
    for (std::uint32_t x : w) {
        for (int shift = 24; shift >= 0; shift -= 8) code.bytes.push_back(static_cast<std::uint8_t>(x >> shift));
    }
    return code;
}
DwcReregisterSites find_dwc(const DwcCode& code, std::uint32_t base) {
    DwcReregisterSites sites;
    find_dwc_reregister_sites(code.bytes.data(), code.bytes.size(), base, sites);
    count_dwc_block_entries(code.bytes.data(), code.bytes.size(), base, sites);
    return sites;
}
std::vector<std::uint8_t> one_word(std::uint32_t x) {
    return {static_cast<std::uint8_t>(x >> 24), static_cast<std::uint8_t>(x >> 16), static_cast<std::uint8_t>(x >> 8),
            static_cast<std::uint8_t>(x)};
}
}  // namespace

void TestWfcOldLicense() {
    const std::uint32_t base = 0x80100000;
    const DwcCode code = dwc_code(DwcCodeShape{}, base);
    DwcReregisterSites sites = find_dwc(code, base);
    EXPECT_EQ(sites.check_matches, 1u);
    EXPECT_EQ(sites.unclear_checks, 0u);
    EXPECT_EQ(sites.error_at, code.error_at);
    EXPECT_EQ(sites.error_words, 15u);
    EXPECT_EQ(sites.state3_at, code.state3_at);
    EXPECT_EQ(sites.control, -0x5000);
    EXPECT_EQ(sites.state_field, 8u);
    EXPECT_EQ(sites.user_data_field, 32u);
    EXPECT_EQ(sites.getter_matches, 1u);
    EXPECT_EQ(sites.userid_getter, code.getter_at);
    EXPECT_EQ(sites.getter_temp_field, 80u);
    EXPECT_EQ(sites.copy_matches, 1u);
    EXPECT_EQ(sites.copy_temp_field, 80u);
    EXPECT_EQ(sites.pseudo_field, 4u);
    EXPECT_EQ(sites.getter_unclear, 0u);
    EXPECT_EQ(sites.block_entries, 0u);
    // The login control is in r3 at the check, as in the game: allowed,
    // since the new words load it again from r13.

    DwcReregisterPlan plan;
    EXPECT_TRUE(plan_dwc_reregister(sites, plan) == nullptr);
    EXPECT_EQ(plan.at, code.error_at);
    // bl getter, from the block's first word (backwards here).
    EXPECT_EQ(plan.words[0], 0x48000001u | ((code.getter_at - code.error_at) & 0x03FFFFFCu));
    EXPECT_EQ(plan.words[1], 0x80ADB000u);  // lwz  r5,-0x5000(r13)
    EXPECT_EQ(plan.words[2], 0x80C50020u);  // lwz  r6,32(r5)
    EXPECT_EQ(plan.words[3], 0x5467057Eu);  // rlwinm r7,r3,0,21,31
    EXPECT_EQ(plan.words[4], 0x60E70800u);  // ori  r7,r7,0x800
    EXPECT_EQ(plan.words[5], 0x90E50050u);  // stw  r7,80(r5)
    EXPECT_EQ(plan.words[6], 0x90850054u);  // stw  r4,84(r5)
    EXPECT_EQ(plan.words[7], 0x8006000Cu);  // lwz  r0,12(r6): the pseudo id's player id
    EXPECT_EQ(plan.words[8], 0x90050058u);  // stw  r0,88(r5)
    EXPECT_EQ(plan.words[9], 0x38000003u);  // li   r0,3
    EXPECT_EQ(plan.words[10], 0x90050008u); // stw  r0,8(r5): the state
    const std::uint32_t last = code.error_at + 44;
    EXPECT_EQ(plan.words[11], 0x48000000u | ((code.state3_at - last) & 0x03FFFFFCu));  // b state 3

    // Refused, with nothing planned: an error block that does not report
    // -60000, a state-3 block that does not ask for lc 2's profile.
    DwcCodeShape no_60000;
    no_60000.reports_60000 = false;
    sites = find_dwc(dwc_code(no_60000, base), base);
    EXPECT_EQ(sites.check_matches, 0u);
    EXPECT_EQ(sites.unclear_checks, 1u);
    DwcReregisterPlan refused;
    EXPECT_TRUE(plan_dwc_reregister(sites, refused) != nullptr);
    EXPECT_EQ(refused.at, 0u);
    DwcCodeShape no_profile;
    no_profile.state3_asks_profile = false;
    sites = find_dwc(dwc_code(no_profile, base), base);
    EXPECT_EQ(sites.unclear_checks, 1u);
    EXPECT_TRUE(plan_dwc_reregister(sites, refused) != nullptr);
    // lc 2's info in a register the getter call may change.
    DwcCodeShape volatile_info;
    volatile_info.info_reg = 9;
    sites = find_dwc(dwc_code(volatile_info, base), base);
    EXPECT_EQ(sites.unclear_checks, 1u);
    EXPECT_TRUE(plan_dwc_reregister(sites, refused) != nullptr);
    // A state-3 block that reads a volatile register (r9) before setting it.
    DwcCodeShape reads_volatile;
    reads_volatile.state3_reads_volatile = true;
    sites = find_dwc(dwc_code(reads_volatile, base), base);
    EXPECT_EQ(sites.unclear_checks, 1u);
    EXPECT_TRUE(plan_dwc_reregister(sites, refused) != nullptr);
    // r4 written again after the profile id load, before the call.
    DwcCodeShape clobbers_r4;
    clobbers_r4.state3_clobbers_r4 = true;
    sites = find_dwc(dwc_code(clobbers_r4, base), base);
    EXPECT_EQ(sites.unclear_checks, 1u);
    EXPECT_TRUE(plan_dwc_reregister(sites, refused) != nullptr);
    // The check's loads land in the info register (its user data, or lc 2's
    // id): the state-3 block would get that, not the info pointer. Not
    // found as a check at all. The same registers elsewhere are fine.
    for (unsigned which = 0; which < 2; ++which) {
        DwcCodeShape alias;
        if (which == 0) alias.user_reg = 30; else alias.lc_reg = 30;
        sites = find_dwc(dwc_code(alias, base), base);
        EXPECT_EQ(sites.check_matches, 0u);
        EXPECT_TRUE(plan_dwc_reregister(sites, refused) != nullptr);
    }
    {
        DwcCodeShape other_regs;
        other_regs.user_reg = 29;
        other_regs.lc_reg = 28;
        EXPECT_TRUE(plan_dwc_reregister(find_dwc(dwc_code(other_regs, base), base), refused) == nullptr);
    }
    // A state field inside the temporary login id (80..91), or not aligned.
    for (std::uint32_t state : {80u, 84u, 88u, 78u, 6u}) {
        sites = find_dwc(code, base);
        sites.state_field = state;
        EXPECT_TRUE(plan_dwc_reregister(sites, refused) != nullptr);
    }
    sites = find_dwc(code, base);
    sites.state_field = 92;  // just after it: fine
    EXPECT_TRUE(plan_dwc_reregister(sites, refused) == nullptr);
    sites.state_field = 76;  // just before it: fine
    EXPECT_TRUE(plan_dwc_reregister(sites, refused) == nullptr);
    // Code before the error block that runs on into it.
    DwcCodeShape falls;
    falls.falls_into_error = true;
    sites = find_dwc(dwc_code(falls, base), base);
    EXPECT_EQ(sites.unclear_checks, 1u);
    EXPECT_TRUE(plan_dwc_reregister(sites, refused) != nullptr);
    // A getter that reads r3 before setting it: it takes an argument.
    DwcCodeShape getter_argument;
    getter_argument.getter_reads_r3 = true;
    sites = find_dwc(dwc_code(getter_argument, base), base);
    EXPECT_EQ(sites.getter_matches, 1u);
    EXPECT_EQ(sites.getter_unclear, 1u);
    EXPECT_TRUE(plan_dwc_reregister(sites, refused) != nullptr);
    // A jump into the error block's middle from another region; a branch
    // there that lands elsewhere does not count, nor does the check's bne.
    const std::uint32_t elsewhere = 0x80500000;
    const std::uint32_t into = code.error_at + 8;
    sites = find_dwc(code, base);
    const std::vector<std::uint8_t> outside = one_word(0x48000000u);  // b . (lands on itself)
    count_dwc_block_entries(outside.data(), outside.size(), elsewhere, sites);
    EXPECT_EQ(sites.block_entries, 0u);
    const std::vector<std::uint8_t> jump = one_word(0x48000000u | ((into - elsewhere) & 0x03FFFFFCu));  // b error+8
    count_dwc_block_entries(jump.data(), jump.size(), elsewhere, sites);
    EXPECT_EQ(sites.block_entries, 1u);
    EXPECT_TRUE(plan_dwc_reregister(sites, refused) != nullptr);
    // Each signature is read only as far as it goes: the copy is the last
    // thing in a region and still found; one word less and it is not.
    {
        const std::size_t without_blr = code.bytes.size() - 4;
        DwcReregisterSites cut;
        find_dwc_reregister_sites(code.bytes.data(), without_blr, base, cut);
        EXPECT_EQ(cut.copy_matches, 1u);
        DwcReregisterSites shorter;
        find_dwc_reregister_sites(code.bytes.data(), without_blr - 4, base, shorter);
        EXPECT_EQ(shorter.copy_matches, 0u);
    }
    // Too short an error block for the twelve words.
    DwcCodeShape short_block;
    short_block.error_nops = 5;
    sites = find_dwc(dwc_code(short_block, base), base);
    EXPECT_EQ(sites.check_matches, 1u);
    EXPECT_EQ(sites.error_words, 11u);
    EXPECT_TRUE(plan_dwc_reregister(sites, refused) != nullptr);
    // A missing getter or copy, or one that uses another control or field.
    DwcCodeShape no_getter;
    no_getter.getter = false;
    EXPECT_TRUE(plan_dwc_reregister(find_dwc(dwc_code(no_getter, base), base), refused) != nullptr);
    DwcCodeShape no_copy;
    no_copy.copy = false;
    EXPECT_TRUE(plan_dwc_reregister(find_dwc(dwc_code(no_copy, base), base), refused) != nullptr);
    DwcCodeShape other_control;
    other_control.getter_control = -0x4FFC;
    EXPECT_TRUE(plan_dwc_reregister(find_dwc(dwc_code(other_control, base), base), refused) != nullptr);
    DwcCodeShape other_temp;
    other_temp.copy_temp = 96;
    EXPECT_TRUE(plan_dwc_reregister(find_dwc(dwc_code(other_temp, base), base), refused) != nullptr);
    // Found twice (the same code in two regions): not exactly once.
    sites = find_dwc(code, base);
    find_dwc_reregister_sites(code.bytes.data(), code.bytes.size(), 0x80400000, sites);
    EXPECT_EQ(sites.check_matches, 2u);
    EXPECT_TRUE(plan_dwc_reregister(sites, refused) != nullptr);
    // Nothing at all: refused.
    EXPECT_TRUE(plan_dwc_reregister(DwcReregisterSites{}, refused) != nullptr);
    // A getter more than 32 MB away can't be called.
    sites = find_dwc(code, base);
    sites.userid_getter = code.error_at + 0x2000000;
    EXPECT_TRUE(plan_dwc_reregister(sites, refused) != nullptr);
}

// Issue #130: a game with no GameTDB cover (some titles have no entry)
// stopped every download after it. Only a run of downloads with no answer,
// or a card that cannot store one, stops them now.
void TestCoverDownloads() {
    EXPECT_EQ(http_answered_status("art.gametdb.com answered 404"), 404);
    EXPECT_EQ(http_answered_status("art.gametdb.com answered 301 (a redirect, not followed for this download)"), 301);
    EXPECT_EQ(http_answered_status("art.gametdb.com answered 503"), 503);
    EXPECT_EQ(http_answered_status("no answer from art.gametdb.com (TLS error -5)"), 0);
    EXPECT_EQ(http_answered_status("art.gametdb.com is answering too slowly; given up after 32 s"), 0);
    EXPECT_EQ(http_answered_status("art.gametdb.com answered 4040"), 0);
    EXPECT_EQ(http_answered_status("art.gametdb.com answered 40"), 0);

    EXPECT_TRUE(cover_answer_means_missing(404));
    EXPECT_TRUE(cover_answer_means_missing(403));
    EXPECT_TRUE(cover_answer_means_missing(410));
    EXPECT_TRUE(cover_answer_means_missing(302));
    EXPECT_FALSE(cover_answer_means_missing(408));
    EXPECT_FALSE(cover_answer_means_missing(429));
    EXPECT_FALSE(cover_answer_means_missing(500));
    EXPECT_FALSE(cover_answer_means_missing(0));

    // Missing covers among stored ones never stop the downloads.
    CoverDownloads run;
    EXPECT_EQ(run.take_summary(), std::string());
    EXPECT_FALSE(run.count(CoverOutcome::Stored));
    EXPECT_FALSE(run.count(CoverOutcome::NotFound));
    EXPECT_FALSE(run.count(CoverOutcome::NotFound));
    EXPECT_FALSE(run.count(CoverOutcome::Stored));
    EXPECT_EQ(run.stored(), 2u);
    EXPECT_EQ(run.not_found(), 2u);

    // One or two downloads with no answer are passed over; an answer
    // between them starts the count again.
    EXPECT_FALSE(run.count(CoverOutcome::NoAnswer));
    EXPECT_FALSE(run.count(CoverOutcome::NoAnswer));
    EXPECT_FALSE(run.count(CoverOutcome::NotFound));
    EXPECT_FALSE(run.count(CoverOutcome::NoAnswer));
    EXPECT_FALSE(run.count(CoverOutcome::NoAnswer));
    EXPECT_EQ(run.no_answer(), 4u);
    EXPECT_EQ(run.take_summary(),
              std::string("Covers: 2 downloaded this session; GameTDB has no cover for 3 game(s) (asked again in a "
                          "week); 4 got no answer and were passed over (tried again after Look for games again or a "
                          "restart)."));
    EXPECT_EQ(run.take_summary(), std::string());  // said once

    // The third in a row stops them: the network is down.
    EXPECT_TRUE(run.count(CoverOutcome::NoAnswer));
    // Started again after a pause, one more failure alone doesn't stop
    // them: it takes three in a row again.
    EXPECT_TRUE(run.count(CoverOutcome::NoAnswer));
    run.forgive_failures();
    EXPECT_FALSE(run.count(CoverOutcome::NoAnswer));
    EXPECT_FALSE(run.count(CoverOutcome::NoAnswer));
    EXPECT_TRUE(run.count(CoverOutcome::NoAnswer));
    EXPECT_EQ(run.no_answer(), 9u);
    run.take_summary();

    // A card that cannot store a cover stops them at once.
    run.reset();
    EXPECT_EQ(run.stored(), 0u);
    EXPECT_TRUE(run.count(CoverOutcome::CannotStore));
    run.reset();
    EXPECT_FALSE(run.count(CoverOutcome::Stored));
    EXPECT_EQ(run.take_summary(), std::string("Covers: 1 downloaded this session; GameTDB has no cover for 0 game(s) "
                                              "(asked again in a week)."));

    // The shelf's boxes and the 3D covers keep a count of their own, under
    // their own names, which a reset keeps.
    CoverDownloads boxes("Shelf", "full cover");
    EXPECT_FALSE(boxes.count(CoverOutcome::NotFound));
    EXPECT_FALSE(boxes.count(CoverOutcome::NoAnswer));
    EXPECT_FALSE(boxes.count(CoverOutcome::NoAnswer));
    EXPECT_TRUE(boxes.count(CoverOutcome::NoAnswer));
    boxes.reset();
    EXPECT_EQ(boxes.log_name(), std::string("Shelf"));
    EXPECT_FALSE(boxes.count(CoverOutcome::NotFound));
    EXPECT_EQ(boxes.take_summary(), std::string("Shelf: 0 downloaded this session; GameTDB has no full cover for 1 "
                                                "game(s) (asked again in a week)."));

    // "Come back later" is waited for, longer each time, and is not "no
    // answer": it never adds up with those to stop the downloads.
    EXPECT_TRUE(cover_answer_means_busy(429));
    EXPECT_TRUE(cover_answer_means_busy(503));
    EXPECT_FALSE(cover_answer_means_busy(404));
    EXPECT_FALSE(cover_answer_means_busy(500));
    EXPECT_FALSE(cover_answer_means_busy(0));
    CoverDownloads busy;
    EXPECT_EQ(busy.busy_wait_seconds(), 0u);
    EXPECT_FALSE(busy.count(CoverOutcome::NoAnswer));
    EXPECT_FALSE(busy.count(CoverOutcome::NoAnswer));
    EXPECT_FALSE(busy.count(CoverOutcome::Busy));
    EXPECT_EQ(busy.busy_wait_seconds(), 5u);
    EXPECT_FALSE(busy.count(CoverOutcome::NoAnswer));  // the two before it no longer count
    EXPECT_FALSE(busy.count(CoverOutcome::Busy));
    EXPECT_EQ(busy.busy_wait_seconds(), 5u);  // a NoAnswer between: the waits start over
    EXPECT_FALSE(busy.count(CoverOutcome::Busy));
    EXPECT_EQ(busy.busy_wait_seconds(), 10u);
    EXPECT_FALSE(busy.count(CoverOutcome::Busy));
    EXPECT_EQ(busy.busy_wait_seconds(), 20u);
    EXPECT_FALSE(busy.count(CoverOutcome::Busy));
    EXPECT_EQ(busy.busy_wait_seconds(), 40u);
    EXPECT_FALSE(busy.count(CoverOutcome::Busy));
    EXPECT_EQ(busy.busy_wait_seconds(), 60u);
    // The sixth in a row stops them.
    EXPECT_TRUE(busy.count(CoverOutcome::Busy));
    EXPECT_EQ(busy.busy_wait_seconds(), 60u);
    busy.reset();
    EXPECT_FALSE(busy.count(CoverOutcome::Busy));
    EXPECT_FALSE(busy.count(CoverOutcome::Stored));
    EXPECT_EQ(busy.busy_wait_seconds(), 0u);
    EXPECT_EQ(busy.busy(), 1u);
    EXPECT_EQ(busy.take_summary(), std::string("Covers: 1 downloaded this session; GameTDB has no cover for 0 game(s) "
                                               "(asked again in a week); GameTDB asked to wait 1 time(s)."));
}

void TestCoverArt() {
    EXPECT_EQ(cover_url("US", "RSBE01"), std::string("https://art.gametdb.com/wii/cover/US/RSBE01.png"));
    EXPECT_EQ(cover_url("US", "RSBE01", true), std::string("https://art.gametdb.com/wii/coverB/US/RSBE01.png"));
    const std::vector<std::string> us = cover_regions("RMCE01", "en");
    EXPECT_EQ(us.size(), 3u);
    EXPECT_EQ(us[0], "US");
    EXPECT_EQ(us[1], "EN");
    EXPECT_EQ(cover_regions("RMCP01", "es")[0], "ES");
    EXPECT_EQ(cover_regions("RMCP01", "fr")[0], "FR");
    EXPECT_EQ(cover_regions("RMCP01", "ja")[0], "EN");
    EXPECT_EQ(cover_regions("RMCJ01", "en")[0], "JA");
    EXPECT_EQ(cover_regions("RMCJ01", "en").size(), 3u);  // JA once
    // A homebrew app's code: US first whatever its last letter or the menu's language.
    const std::vector<std::string> homebrew = cover_regions("9XGX", "fr");
    EXPECT_EQ(homebrew.size(), 3u);
    EXPECT_EQ(homebrew[0], "US");
    EXPECT_EQ(homebrew[1], "EN");
    EXPECT_EQ(cover_regions("D01A", "en")[0], "US");
    EXPECT_EQ(cover_url("US", "RMCE01"), "https://art.gametdb.com/wii/cover/US/RMCE01.png");
    // WiiWare and Virtual Console art is under the four-letter code, a
    // disc's under its six characters; a GameCube disc that looks like a
    // channel ("PZLE01") still gets its own ID after the code.
    EXPECT_TRUE(gametdb_art_ids("RMCE01") == (std::vector<std::string>{"RMCE01"}));
    EXPECT_TRUE(gametdb_art_ids("NAAE01") == (std::vector<std::string>{"NAAE", "NAAE01"}));
    EXPECT_TRUE(gametdb_art_ids("WGOE01") == (std::vector<std::string>{"WGOE", "WGOE01"}));
    EXPECT_TRUE(gametdb_art_ids("FAAE01") == (std::vector<std::string>{"FAAE", "FAAE01"}));
    EXPECT_TRUE(gametdb_art_ids("PZLE01") == (std::vector<std::string>{"PZLE", "PZLE01"}));
    EXPECT_TRUE(gametdb_art_ids("HAAA01") == (std::vector<std::string>{"HAAA01"}));

    // 2x2 averages to 1x1; 1 pixel spreads to 3x3.
    const std::uint8_t four[16] = {0, 0, 0, 255, 100, 100, 100, 255, 200, 200, 200, 255, 100, 100, 100, 255};
    const std::vector<std::uint8_t> one = scale_rgba(four, 2, 2, 1, 1);
    EXPECT_EQ(one[0], 100);
    EXPECT_EQ(one[3], 255);
    const std::uint8_t red[4] = {255, 0, 0, 255};
    const std::vector<std::uint8_t> nine = scale_rgba(red, 1, 1, 3, 3);
    EXPECT_EQ(nine[8 * 4], 255);
    EXPECT_EQ(nine[8 * 4 + 1], 0);

    // A white 160x224 cover: opaque white inside, clear at the corners.
    std::vector<std::uint8_t> white(160 * 224 * 4, 255);
    const std::vector<std::uint8_t> file = make_cover_file(white.data(), 160, 224);
    EXPECT_EQ(file.size(), kCoverFileSize);
    EXPECT_TRUE(cover_header_valid(file.data()));
    // Tile 0, pixel (0,0): the corner, fully clear. Pixel (40,56) in
    // tile (10,14), row 0, column 0: opaque white 0xFFFF.
    EXPECT_EQ(file[8] & 0x80, 0);
    const std::size_t tile = (14 * (kCoverWidth / 4) + 10) * 32;
    EXPECT_EQ(file[8 + tile], 0xFF);
    EXPECT_EQ(file[8 + tile + 1], 0xFF);
    EXPECT_TRUE(make_cover_file(white.data(), 4, 4).empty());
    // The shelf's box from a full cover: the spine between back and front.
    EXPECT_EQ(coverfull_url("US", "RMCE01"), "https://art.gametdb.com/wii/coverfull/US/RMCE01.png");
    int sx0 = 0, sx1 = 0;
    EXPECT_TRUE(spine_strip(1024, 680, sx0, sx1));
    EXPECT_EQ(sx0, 483);
    EXPECT_EQ(sx1, 541);
    // A picture with no room for a spine where it should be: 14 mm in the middle.
    EXPECT_TRUE(spine_strip(1200, 680, sx0, sx1));
    EXPECT_EQ(sx1 - sx0, 50);
    EXPECT_FALSE(spine_strip(160, 224, sx0, sx1));
    {
        // Back red, spine green, front blue: the box's columns follow.
        std::vector<std::uint8_t> full(1024 * 680 * 4, 0);
        for (int y = 0; y < 680; ++y)
            for (int x = 0; x < 1024; ++x) {
                std::uint8_t* p = &full[(static_cast<std::size_t>(y) * 1024 + x) * 4];
                p[x < 483 ? 0 : x < 541 ? 1 : 2] = 255;
                p[3] = 255;
            }
        const std::vector<std::uint8_t> box = make_box_file(full.data(), 1024, 680);
        EXPECT_EQ(box.size(), kBoxFileSize);
        EXPECT_TRUE(box_header_valid(box.data()));
        // First tile (spine, top left): green, opaque (RGB5A3 0x83E0).
        EXPECT_EQ((box[8] << 8) | box[9], 0x83E0);
        // The tile at column 16 (the front): blue (0x801F).
        EXPECT_EQ((box[8 + 4 * 32] << 8) | box[8 + 4 * 32 + 1], 0x801F);
        // The tile at column 144 (the back): red (0xFC00).
        EXPECT_EQ((box[8 + 36 * 32] << 8) | box[8 + 36 * 32 + 1], 0xFC00);
        EXPECT_TRUE(make_box_file(full.data(), 160, 224).empty());
        // The backdrop from the box's front (columns 16..144): all blue, opaque.
        std::vector<std::uint8_t> back(kBackdropBytes, 0);
        make_backdrop(box.data() + 8, kBoxWidth, kBoxHeight, kBoxSpineWidth, kBoxSpineWidth + kBoxFrontWidth,
                      back.data());
        EXPECT_EQ((back[0] << 8) | back[1], 0x801F);
        EXPECT_EQ((back[kBackdropBytes - 2] << 8) | back[kBackdropBytes - 1], 0x801F);
        // From GX RGBA8 tiles (a painted picture): all red, opaque.
        std::vector<std::uint8_t> rgba8(128 * 176 * 4, 0);
        for (std::size_t t = 0; t < rgba8.size(); t += 64)
            for (int i = 0; i < 16; ++i) {
                rgba8[t + i * 2] = 255;      // alpha
                rgba8[t + i * 2 + 1] = 255;  // red
            }
        make_backdrop(rgba8.data(), 128, 176, 0, 128, back.data(), true);
        EXPECT_EQ((back[0] << 8) | back[1], 0xFC00);

        // The game page's box: the front with its corners rounded off.
        std::vector<std::uint8_t> front(static_cast<std::size_t>(kBoxFrontWidth) * kBoxHeight * 2, 0);
        EXPECT_TRUE(round_corners(box.data() + 8, kBoxWidth, kBoxHeight, kBoxSpineWidth,
                                  kBoxSpineWidth + kBoxFrontWidth, 6.0f, front.data()));
        const auto texel = [&](int x, int y) {
            const std::size_t at = (static_cast<std::size_t>(y / 4) * (kBoxFrontWidth / 4) + x / 4) * 32 +
                                   static_cast<std::size_t>((y % 4) * 4 + x % 4) * 2;
            return (front[at] << 8) | front[at + 1];
        };
        const auto alpha = [](int v) { return (v & 0x8000) ? 7 : (v >> 12) & 7; };
        // Each corner texel gone, the middle and the edges' middles kept whole.
        EXPECT_EQ(alpha(texel(0, 0)), 0);
        EXPECT_EQ(alpha(texel(kBoxFrontWidth - 1, 0)), 0);
        EXPECT_EQ(alpha(texel(0, kBoxHeight - 1)), 0);
        EXPECT_EQ(alpha(texel(kBoxFrontWidth - 1, kBoxHeight - 1)), 0);
        EXPECT_EQ(texel(64, 88), 0x801F);
        EXPECT_EQ(texel(0, 88), 0x801F);
        EXPECT_EQ(texel(64, 0), 0x801F);
        // On the curve: partly see-through, still blue.
        const int edge = texel(1, 2);
        EXPECT_TRUE(alpha(edge) > 0 && alpha(edge) < 7);
        EXPECT_EQ(edge & 0x000F, 0x000F);
        // Columns that aren't whole tiles are refused.
        EXPECT_FALSE(round_corners(box.data() + 8, kBoxWidth, kBoxHeight, 2, 130, 6.0f, front.data()));
    }
    std::uint8_t bad[8] = {'R', 'W', 'C', '1', 0, 40, 0, 112};
    EXPECT_FALSE(cover_header_valid(bad));

    // A 3D cover: GameTDB's 176x248 kept as it is, see-through parts and all.
    {
        EXPECT_EQ(cover3d_url("US", "RSBE01"), "https://art.gametdb.com/wii/cover3D/US/RSBE01.png");
        std::vector<std::uint8_t> pic(176 * 248 * 4, 0);  // see-through
        for (int y = 100; y < 248; ++y)
            for (int x = 20; x < 156; ++x) {
                std::uint8_t* p = &pic[(static_cast<std::size_t>(y) * 176 + x) * 4];
                p[0] = 255;  // opaque red
                p[3] = 255;
            }
        const std::vector<std::uint8_t> file = make_cover3d_file(pic.data(), 176, 248);
        EXPECT_EQ(file.size(), kCover3dHeaderSize + kCover3dPixelBytes);
        EXPECT_TRUE(cover3d_header_valid(file.data()));
        const auto texel = [&](int x, int y) {
            const std::size_t at = kCover3dHeaderSize +
                                   (static_cast<std::size_t>(y / 4) * (kCover3dWidth / 4) + x / 4) * 32 +
                                   static_cast<std::size_t>((y % 4) * 4 + x % 4) * 2;
            return (file[at] << 8) | file[at + 1];
        };
        EXPECT_EQ(texel(0, 0) & 0xF000, 0);  // see-through: alpha 0
        EXPECT_EQ(texel(88, 200), 0xFC00);   // opaque red
        // A picture of another shape fits inside, standing on the bottom:
        // 88x248 drawn 88 wide in the middle, the sides see-through.
        std::vector<std::uint8_t> narrow(88 * 248 * 4, 255);
        const std::vector<std::uint8_t> fitted = make_cover3d_file(narrow.data(), 88, 248);
        const auto at = [&](int x, int y) {
            const std::size_t i = kCover3dHeaderSize +
                                  (static_cast<std::size_t>(y / 4) * (kCover3dWidth / 4) + x / 4) * 32 +
                                  static_cast<std::size_t>((y % 4) * 4 + x % 4) * 2;
            return (fitted[i] << 8) | fitted[i + 1];
        };
        EXPECT_EQ(at(10, 200) & 0xF000, 0);
        EXPECT_EQ(at(88, 200), 0xFFFF);
        EXPECT_TRUE(make_cover3d_file(narrow.data(), 4, 4).empty());
        std::uint8_t wrong[8] = {'R', 'W', '3', 'D', 0, 176, 0, 200};
        EXPECT_FALSE(cover3d_header_valid(wrong));
    }

    // Disc art: GameTDB's picture made a texture at its own size, its
    // see-through corners kept; a size that isn't whole tiles is padded.
    {
        EXPECT_EQ(disc_art_url("EN", "RMCP01"), "https://art.gametdb.com/wii/disc/EN/RMCP01.png");
        std::vector<std::uint8_t> pic(160 * 160 * 4, 0);  // see-through
        for (int y = 40; y < 120; ++y)
            for (int x = 40; x < 120; ++x) {
                std::uint8_t* p = &pic[(static_cast<std::size_t>(y) * 160 + x) * 4];
                p[2] = 255;  // opaque blue
                p[3] = 255;
            }
        int tw = 0, th = 0;
        const std::vector<std::uint8_t> tex = disc_art_texture(pic.data(), 160, 160, tw, th);
        EXPECT_EQ(tw, 160);
        EXPECT_EQ(th, 160);
        EXPECT_EQ(tex.size(), static_cast<std::size_t>(160 * 160 * 2));
        const auto texel = [](const std::vector<std::uint8_t>& t, int width, int x, int y) {
            const std::size_t at = (static_cast<std::size_t>(y / 4) * (width / 4) + x / 4) * 32 +
                                   static_cast<std::size_t>((y % 4) * 4 + x % 4) * 2;
            return (t[at] << 8) | t[at + 1];
        };
        EXPECT_EQ(texel(tex, 160, 0, 0) & 0xF000, 0);  // see-through: alpha 0
        EXPECT_EQ(texel(tex, 160, 80, 80), 0x801F);    // opaque blue
        std::vector<std::uint8_t> odd(150 * 150 * 4, 255);
        const std::vector<std::uint8_t> padded = disc_art_texture(odd.data(), 150, 150, tw, th);
        EXPECT_EQ(tw, 152);
        EXPECT_EQ(texel(padded, 152, 149, 149), 0xFFFF);
        EXPECT_EQ(texel(padded, 152, 151, 10) & 0xF000, 0);
        EXPECT_TRUE(disc_art_texture(odd.data(), 4, 4, tw, th).empty());
        EXPECT_TRUE(disc_art_texture(odd.data(), 1024, 8, tw, th).empty());
    }

    LoaderSettings s;
    EXPECT_EQ(s.home_tiles, "covers");
    s.parse("home_tiles = names\n");
    EXPECT_EQ(s.home_tiles, "names");
    s.parse("home_tiles = huge\n");
    EXPECT_EQ(s.home_tiles, "names");
    s.parse("home_tiles = shelf\n");
    EXPECT_EQ(s.home_tiles, "shelf");
    s.parse("home_tiles = channels\n");
    EXPECT_EQ(s.home_tiles, "channels");
    // The Channels view's corners: the theme's unless the player chose.
    EXPECT_EQ(s.channel_corners, "theme");
    EXPECT_TRUE(channel_corner_scale(s.channel_corners, 1.5f) == 1.5f);
    s.parse("channel_corners = square\n");
    EXPECT_EQ(s.channel_corners, "square");
    EXPECT_TRUE(channel_corner_scale(s.channel_corners, 1.5f) == 0.0f);
    s.parse("channel_corners = pointy\n");
    EXPECT_EQ(s.channel_corners, "square");
    s.parse("channel_corners = rounder\n");
    EXPECT_TRUE(s.serialize().find("channel_corners = rounder\n") != std::string::npos);
    EXPECT_TRUE(channel_corner_scale(s.channel_corners, 0.0f) == 2.0f);
    EXPECT_TRUE(channel_corner_scale("slight", 1.0f) == 0.5f);
    EXPECT_TRUE(channel_corner_scale("round", 0.0f) == 1.0f);
    EXPECT_TRUE(channel_corner_scale("unknown", 0.25f) == 0.25f);
    s.channel_corners = "theme";
    EXPECT_EQ(s.grid_spacing, "normal");
    s.parse("grid_spacing = roomy\n");
    EXPECT_EQ(s.grid_spacing, "roomy");
    s.parse("grid_spacing = vast\n");
    EXPECT_EQ(s.grid_spacing, "roomy");
    EXPECT_TRUE(s.serialize().find("grid_spacing = roomy\n") != std::string::npos);
    s.grid_spacing = "normal";
    EXPECT_EQ(s.page_peek, "on");
    s.parse("page_peek = off\n");
    EXPECT_EQ(s.page_peek, "off");
    EXPECT_TRUE(s.serialize().find("page_peek = off\n") != std::string::npos);
    s.parse("page_peek = wide\n");
    EXPECT_EQ(s.page_peek, "off");
    s.page_peek = "on";
    EXPECT_EQ(s.menu_widescreen, "auto");
    {
        // A saved file from before the key keeps its 4:3 menu; one with the
        // key keeps what it says.
        LoaderSettings old;
        old.parse_saved("page_peek = on\n");
        EXPECT_EQ(old.menu_widescreen, "off");
        LoaderSettings saved;
        saved.parse_saved("menu_widescreen = auto\n");
        EXPECT_EQ(saved.menu_widescreen, "auto");
    }
    EXPECT_EQ(s.play_history, "on");
    s.parse("play_history = off\n");
    EXPECT_EQ(s.play_history, "off");
    EXPECT_TRUE(s.serialize().find("play_history = off\n") != std::string::npos);
    s.play_history = "on";
    EXPECT_EQ(s.home_source, "all");
    s.parse("home_source = usb\n");
    EXPECT_EQ(s.home_source, "usb");
    s.parse("home_source = disc\n");
    EXPECT_EQ(s.home_source, "usb");
    EXPECT_TRUE(s.serialize().find("home_source = usb\n") != std::string::npos);
    s.parse("home_source = gamecube\n");
    EXPECT_EQ(s.home_source, "gamecube");
    s.parse("home_source = wii\n");
    EXPECT_EQ(s.home_source, "wii");
    s.home_source = "all";
    EXPECT_EQ(s.gc_rumble, "on");
    s.parse("gc_rumble = off\n");
    EXPECT_EQ(s.gc_rumble, "off");
    EXPECT_TRUE(s.serialize().find("gc_rumble = off\n") != std::string::npos);
    s.parse("gc_rumble = loud\n");
    EXPECT_EQ(s.gc_rumble, "off");
    // Save backups: on by default, off kept, anything else ignored.
    EXPECT_EQ(s.gc_backups, "on");
    s.parse("gc_backups = off\n");
    EXPECT_EQ(s.gc_backups, "off");
    EXPECT_TRUE(s.serialize().find("gc_backups = off\n") != std::string::npos);
    s.parse("gc_backups = maybe\n");
    EXPECT_EQ(s.gc_backups, "off");
    // Leaving a game: the button combo is on by default; off (HOME only)
    // is kept, anything else ignored.
    EXPECT_EQ(s.leave_buttons, "on");
    s.parse("leave_buttons = off\n");
    EXPECT_EQ(s.leave_buttons, "off");
    EXPECT_TRUE(s.serialize().find("leave_buttons = off\n") != std::string::npos);
    s.parse("leave_buttons = sometimes\n");
    EXPECT_EQ(s.leave_buttons, "off");
    s.parse("leave_buttons = on\n");
    EXPECT_EQ(s.leave_buttons, "on");
    // Nintendont's saves: asked once; the answer (Not now too) is kept, anything else ignored.
    EXPECT_EQ(s.nintendont_saves, "ask");
    s.parse("nintendont_saves = asked\n");
    EXPECT_EQ(s.nintendont_saves, "asked");
    EXPECT_TRUE(s.serialize().find("nintendont_saves = asked\n") != std::string::npos);
    s.parse("nintendont_saves = sometimes\n");
    EXPECT_EQ(s.nintendont_saves, "asked");
    // The USB Gecko log and the WiiRD debugger: off by default, the known
    // values kept, anything else ignored, and a reset turns them off.
    EXPECT_EQ(s.usb_gecko_log, "off");
    EXPECT_EQ(s.wiird_debugger, "off");
    s.parse("usb_gecko_log = on\nwiird_debugger = pause\n");
    EXPECT_EQ(s.usb_gecko_log, "on");
    EXPECT_EQ(s.wiird_debugger, "pause");
    EXPECT_TRUE(s.serialize().find("usb_gecko_log = on\n") != std::string::npos);
    EXPECT_TRUE(s.serialize().find("wiird_debugger = pause\n") != std::string::npos);
    s.parse("usb_gecko_log = wifi\nwiird_debugger = slot_a\n");
    EXPECT_EQ(s.usb_gecko_log, "on");
    EXPECT_EQ(s.wiird_debugger, "pause");
    EXPECT_EQ(settings_after_reset(s).usb_gecko_log, "off");
    EXPECT_EQ(settings_after_reset(s).wiird_debugger, "off");
    s.usb_gecko_log = "off";
    s.wiird_debugger = "off";
    s.gc_rumble = "on";
    EXPECT_EQ(s.wiimote_rumble, "on");
    s.parse("wiimote_rumble = off\n");
    EXPECT_EQ(s.wiimote_rumble, "off");
    EXPECT_TRUE(s.serialize().find("wiimote_rumble = off\n") != std::string::npos);
    s.wiimote_rumble = "on";
    EXPECT_EQ(s.home_sort, "az");
    s.parse("home_sort = most\n");
    EXPECT_EQ(s.home_sort, "most");
    s.parse("home_sort = shuffle\n");
    EXPECT_EQ(s.home_sort, "most");
    EXPECT_TRUE(s.serialize().find("home_sort = most\n") != std::string::npos);
    s.parse("home_sort = custom\n");
    EXPECT_EQ(s.home_sort, "custom");
    EXPECT_TRUE(s.serialize().find("home_sort = custom\n") != std::string::npos);
    s.home_sort = "az";
    EXPECT_EQ(s.home_disc, "on");
    s.parse("home_disc = off\n");
    EXPECT_EQ(s.home_disc, "off");
    EXPECT_TRUE(s.serialize().find("home_disc = off\n") != std::string::npos);
    s.parse("home_disc = maybe\n");
    EXPECT_EQ(s.home_disc, "off");
    s.home_disc = "on";
    EXPECT_EQ(s.screen_size, 100);
    s.parse("menu_widescreen = on\nscreen_size = 90\n");
    EXPECT_EQ(s.menu_widescreen, "on");
    EXPECT_EQ(s.screen_size, 90);
    s.parse("menu_widescreen = sideways\nscreen_size = 50\n");
    EXPECT_EQ(s.menu_widescreen, "on");
    EXPECT_EQ(s.screen_size, 90);
    EXPECT_TRUE(s.serialize().find("screen_size = 90\n") != std::string::npos);
    // A row of digits too long for a number is left alone, here and for
    // the parental age, without being added up past what an int holds
    // (which is undefined: the sanitizer build stops on it).
    {
        LoaderSettings longNumbers;
        longNumbers.parse("screen_size = 90\nparental_age = 7\n");
        longNumbers.parse("screen_size = 99999999999999999999\nparental_age = 99999999999999999999\n");
        EXPECT_EQ(longNumbers.screen_size, 90);
        EXPECT_EQ(longNumbers.parental_age, 7);
    }
    EXPECT_EQ(s.menu_sounds, "quiet");
    s.parse("menu_sounds = off\n");
    EXPECT_EQ(s.menu_sounds, "off");
    s.parse("menu_sounds = loud\n");
    EXPECT_EQ(s.menu_sounds, "off");
    EXPECT_EQ(s.menu_font, "riftwii");
    EXPECT_EQ(s.clock, "auto");
    s.parse("clock = 24\n");
    EXPECT_EQ(s.clock, "24");
    s.parse("clock = 25\n");
    EXPECT_EQ(s.clock, "24");
    s.parse("menu_font = wii\n");
    EXPECT_EQ(s.menu_font, "wii");
    s.parse("menu_font = comic\n");
    EXPECT_EQ(s.menu_font, "wii");
    EXPECT_EQ(s.return_to, "riftwii");
    s.parse("return_to = menu\n");
    EXPECT_EQ(s.return_to, "menu");

    EXPECT_TRUE(s.game_folders.empty());
    s.parse("game_folders = /Wii Games/ ; usb:\\iso\\wii; SD:/sd only; /WBFS; /../up; /Wii Games\n");
    EXPECT_EQ(s.game_folders.size(), 5u);
    const std::vector<std::string> usb = game_folders_on(s, "usb");
    EXPECT_EQ(usb.size(), 2u);
    if (usb.size() == 2) {
        EXPECT_EQ(usb[0], "/Wii Games");
        EXPECT_EQ(usb[1], "/iso/wii");
    }
    const std::vector<std::string> sd = game_folders_on(s, "sd");
    EXPECT_EQ(sd.size(), 2u);
    if (sd.size() == 2) EXPECT_EQ(sd[1], "/sd only");
    LoaderSettings back;
    back.parse(s.serialize());
    EXPECT_EQ(back.game_folders.size(), 5u);

    // The Game folders page: a plain entry is both drives', a named one
    // that drive's, whatever its case or slashes.
    const GameFolderPlace both = game_folder_place("/Wii Games/");
    EXPECT_EQ(both.drive, "");
    EXPECT_EQ(both.path, "/Wii Games");
    const GameFolderPlace usb2 = game_folder_place("USB2:\\iso\\wii");
    EXPECT_EQ(usb2.drive, "usb2");
    EXPECT_EQ(usb2.path, "/iso/wii");
    EXPECT_EQ(game_folder_place("sd:").path, "/");

    LoaderSettings pick;
    EXPECT_TRUE(add_game_folder(pick, "sd:/Wii Games") == GameFolderAdd::Added);
    EXPECT_TRUE(add_game_folder(pick, "SD:/wii games/") == GameFolderAdd::AlreadyListed);
    EXPECT_TRUE(add_game_folder(pick, "usb:/Wii Games") == GameFolderAdd::Added);
    EXPECT_TRUE(add_game_folder(pick, "usb2:/iso") == GameFolderAdd::Added);
    EXPECT_TRUE(add_game_folder(pick, "usb:/WBFS") == GameFolderAdd::AlwaysSearched);
    EXPECT_TRUE(add_game_folder(pick, "usb:/games/") == GameFolderAdd::AlwaysSearched);
    EXPECT_TRUE(add_game_folder(pick, "usb2:/") == GameFolderAdd::NotAFolder);
    // The longest entry the file keeps: "sd:" and 197 more; one more is too long.
    {
        LoaderSettings longest;
        const std::string fits = "sd:/" + std::string(196, 'a');
        EXPECT_TRUE(add_game_folder(longest, fits) == GameFolderAdd::Added);
        EXPECT_TRUE(add_game_folder(longest, fits + "b") == GameFolderAdd::NotAFolder);
        LoaderSettings back;
        back.parse(longest.serialize());
        EXPECT_TRUE(back.game_folders == longest.game_folders);
    }
    // A folder inside a listed one (or inside games) is its own entry: a
    // scan reads one level of folders, so the outer one doesn't reach the
    // inner one's game folders (the scan drops a game found twice).
    EXPECT_TRUE(add_game_folder(pick, "sd:/Wii Games/USB Loader GX") == GameFolderAdd::Added);
    EXPECT_TRUE(add_game_folder(pick, "usb:/games/Wii backups") == GameFolderAdd::Added);
    pick.game_folders.pop_back();
    pick.game_folders.pop_back();
    EXPECT_TRUE(add_game_folder(pick, "usb:/") == GameFolderAdd::NotAFolder);
    EXPECT_TRUE(add_game_folder(pick, "/no drive") == GameFolderAdd::NotAFolder);
    EXPECT_TRUE(add_game_folder(pick, "nand:/title") == GameFolderAdd::NotAFolder);
    EXPECT_TRUE(add_game_folder(pick, "usbx:/games2") == GameFolderAdd::NotAFolder);
    // No scan reads a usb0 or a partition past the last one.
    EXPECT_TRUE(add_game_folder(pick, "usb0:/games2") == GameFolderAdd::NotAFolder);
    EXPECT_TRUE(add_game_folder(pick, "usb999:/games2") == GameFolderAdd::NotAFolder);

    // Which folder finds a game, after one is taken off the list.
    EXPECT_TRUE(game_folder_finds("sd:/Wii Games", "sd:/wii games/X/a.iso"));
    EXPECT_TRUE(game_folder_finds("/Wii Games", "usb2:/Wii Games/a.iso"));
    EXPECT_FALSE(game_folder_finds("sd:/Wii Games", "usb:/Wii Games/a.iso"));
    EXPECT_FALSE(game_folder_finds("sd:/Wii Games", "sd:/Wii Games/X/Y/a.iso"));
    EXPECT_FALSE(game_folder_finds("sd:/", "sd:/a.iso"));
    // wbfs and games are read anyway: taking a hand-written "sd:/wbfs" or a
    // folder inside wbfs off the list leaves those games.
    EXPECT_TRUE(game_still_found({}, "sd:/wbfs/Game [RMCE01]/RMCE01.wbfs", false));
    EXPECT_TRUE(game_still_found({}, "usb2:/WBFS/Backups/a.iso", false));
    EXPECT_TRUE(game_still_found({}, "sd:/games/a.iso", false));
    EXPECT_FALSE(game_still_found({}, "sd:/games/x/a.iso", false));
    // GameCube games are read one level down in games (games/Zelda/game.iso).
    EXPECT_TRUE(game_still_found({}, "sd:/games/Zelda/game.iso", true));
    // ...and a top folder of game.iso folders is looked in anyway.
    EXPECT_TRUE(game_still_found({}, "sd:/Wii Games/Zelda/game.iso", true));
    EXPECT_FALSE(game_still_found({}, "sd:/Wii Games/Zelda/game.iso", false));
    EXPECT_FALSE(game_still_found({}, "sd:/Wii Games/More/Zelda/game.iso", true));
    // An outer folder keeps only what it reaches one level down.
    EXPECT_TRUE(game_still_found({"sd:/Wii Games"}, "sd:/Wii Games/USB Loader GX/a.iso", false));
    EXPECT_FALSE(game_still_found({"sd:/Wii Games"}, "sd:/Wii Games/USB Loader GX/Alpha/a.iso", false));
    EXPECT_TRUE(add_game_folder(pick, "sd:/a;b") == GameFolderAdd::NotAFolder);
    EXPECT_TRUE(add_game_folder(pick, "sd:/x/../y") == GameFolderAdd::NotAFolder);
    // A name with a line break in it (NTFS allows one) would leave the
    // rest of the name as a settings line of its own in settings.txt, and
    // a space at the end is trimmed off when the file is read.
    EXPECT_TRUE(add_game_folder(pick, "sd:/Games\nsd_games = off") == GameFolderAdd::NotAFolder);
    EXPECT_TRUE(add_game_folder(pick, "usb:/Games\r") == GameFolderAdd::NotAFolder);
    EXPECT_TRUE(add_game_folder(pick, "usb:/Wii Games ") == GameFolderAdd::NotAFolder);
    // A space inside a name, or at the end of a folder on the way, is kept.
    {
        LoaderSettings spaced;
        EXPECT_TRUE(add_game_folder(spaced, "usb:/My Games /Wii") == GameFolderAdd::Added);
        LoaderSettings spacedBack;
        spacedBack.parse(spaced.serialize());
        EXPECT_TRUE(spacedBack.game_folders == spaced.game_folders);
    }
    EXPECT_EQ(pick.game_folders.size(), 3u);
    if (pick.game_folders.size() == 3) {
        EXPECT_EQ(pick.game_folders[0], "sd:/Wii Games");
        EXPECT_EQ(pick.game_folders[2], "usb2:/iso");
    }
    // What the page adds is what a scan reads, and it survives a save.
    const std::vector<std::string> pickedUsb2 = game_folders_on(pick, "usb2");
    EXPECT_EQ(pickedUsb2.size(), 1u);
    LoaderSettings pickBack;
    pickBack.parse(pick.serialize());
    EXPECT_TRUE(pickBack.game_folders == pick.game_folders);
    // WADs are looked for in wiiware and then in the drive's game folders;
    // a game folder that is wiiware (any case) is read once.
    {
        LoaderSettings wads;
        wads.parse("game_folders = sd:/roms/wii - wiiware; /WiiWare/; usb2:/vc; /Wii Games\n");
        const std::vector<std::string> sdWads = wad_folders_on(wads, "sd");
        EXPECT_EQ(sdWads.size(), 3u);
        if (sdWads.size() == 3) {
            EXPECT_EQ(sdWads[0], "/wiiware");
            EXPECT_EQ(sdWads[1], "/roms/wii - wiiware");
            EXPECT_EQ(sdWads[2], "/Wii Games");
        }
        const std::vector<std::string> usb2Wads = wad_folders_on(wads, "usb2");
        EXPECT_EQ(usb2Wads.size(), 3u);
        if (usb2Wads.size() == 3) EXPECT_EQ(usb2Wads[1], "/vc");
        EXPECT_EQ(wad_folders_on(LoaderSettings(), "usb").size(), 1u);
        // The disc scan reads games and wbfs anyway; the WAD scan only when listed.
        LoaderSettings discFolders;
        discFolders.parse("game_folders = sd:/games; sd:/WBFS\n");
        EXPECT_EQ(game_folders_on(discFolders, "sd").size(), 0u);
        EXPECT_EQ(wad_folders_on(discFolders, "sd").size(), 3u);
    }
    // A hand-written list keeps a folder inside another: its games may be
    // two levels below the outer one, which a scan doesn't reach.
    LoaderSettings nested;
    nested.parse("game_folders = /Wii Games; /Wii Games/USB Loader GX; /games/Wii backups; /wii games\n");
    // ...and the same folder in another case is one folder (FAT ignores case).
    EXPECT_EQ(game_folders_on(nested, "sd").size(), 3u);
    // A folder settings.txt lists for both drives covers a pick on either.
    LoaderSettings plain;
    plain.game_folders = {"/Wii Games"};
    EXPECT_TRUE(add_game_folder(plain, "usb:/Wii Games") == GameFolderAdd::AlreadyListed);
    LoaderSettings full;
    for (std::size_t i = 0; i < kMaxGameFolders; ++i) full.game_folders.push_back("sd:/f" + std::to_string(i));
    EXPECT_TRUE(add_game_folder(full, "sd:/one more") == GameFolderAdd::Full);
    EXPECT_EQ(full.game_folders.size(), kMaxGameFolders);
}

void TestHeadlessImageMatch() {
    HeadlessLaunch request;
    std::string error;
    const std::string path = "usb:/games/Example/game.iso";
    std::string id = "GABC01";
    unsigned reads = 0;
    const auto unreadable = [&] {
        ++reads;
        return false;
    };
    const auto replaced = [&] {
        ++reads;
        id = "GXYZ01";
        return true;
    };
    using Match = HeadlessImageMatch;
    EXPECT_TRUE(parse_headless_launch({"--launch", "path=usb:/games/example/GAME.ISO"}, request, error));
    EXPECT_EQ(request.from, std::string("usb"));
    EXPECT_TRUE(headless_image_match(request, path, id, true, unreadable) == Match::Unreadable);
    EXPECT_TRUE(headless_image_match(request, "usb:/games/other.iso", id, true, unreadable) == Match::Skip);
    EXPECT_EQ(reads, 1u);
    request.game = "GXYZ";
    EXPECT_TRUE(headless_image_match(request, path, id, true, replaced) == Match::Match);
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=GABC"}, request, error));
    EXPECT_TRUE(headless_image_match(request, path, id, true, unreadable) == Match::Skip);
    EXPECT_EQ(reads, 2u);
    id = "GABC01";
    EXPECT_TRUE(headless_image_match(request, path, id, false, unreadable) == Match::Match);
    EXPECT_TRUE(headless_image_match(request, path, id, true, replaced) == Match::Skip);
    EXPECT_EQ(reads, 3u);
    EXPECT_FALSE(parse_headless_launch({"--launch", "path=sd:/games/game.iso", "from=disc"}, request, error));
}

void TestHeadlessArguments() {
    HeadlessLaunch h;
    std::string error;
    EXPECT_FALSE(is_headless_launch({"game=RMCE01"}));
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=RMCE01", "from=usb", "xml=sd:/riivolution/ctgp.xml",
                                       "video_mode=pal60", "language=en", "cios=249", "server=wiimmfi",
                                       "gct=sd:/codes/RMCE01.gct", "return_to=00010001-47584C44"}, h, error));
    EXPECT_EQ(h.game, "RMCE01");
    EXPECT_EQ(h.from, "usb");
    EXPECT_TRUE(h.packs_given);
    EXPECT_EQ(h.xmls.size(), 1u);
    EXPECT_EQ(h.settings.video_mode, "pal60");
    EXPECT_EQ(h.settings.language, "en");
    EXPECT_EQ(h.settings.cios, "249");
    EXPECT_EQ(h.settings.server, "wiimmfi");
    EXPECT_EQ(h.settings.deflicker, "global");
    EXPECT_EQ(h.gct, "sd:/codes/RMCE01.gct");
    EXPECT_TRUE(h.return_to == 0x0001000147584C44ULL);
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=RSBE01", "xml=none", "return_to=menu"}, h, error));
    EXPECT_TRUE(h.packs_given);
    EXPECT_TRUE(h.xmls.empty());
    EXPECT_TRUE(h.return_to_menu);
    EXPECT_FALSE(parse_headless_launch({"--launch", "from=usb"}, h, error));
    EXPECT_TRUE(error.find("game=") != std::string::npos);
    // A code build by its folder, its name or its code file; never from USB.
    h = HeadlessLaunch{};
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=RSBE01", "code_build=sd:/projectplus"}, h, error));
    EXPECT_TRUE(h.packs_given);
    EXPECT_EQ(h.code_builds.size(), static_cast<std::size_t>(1));
    EXPECT_EQ(h.code_builds[0], std::string("sd:/projectplus"));
    h = HeadlessLaunch{};
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=RSBE01", "code_build=projectplus"}, h, error));
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=RSBE01", "code_build=sd:/projectplus/codes/RSBE01.gct"}, h, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=RSBE01", "code_build=usb:/projectplus"}, h, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=RSBE01", "code_build="}, h, error));
    // One inside an SD image, as RiftWii keeps it; never an absolute path elsewhere.
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=RSBE01", "code_build=Project+.raw/Project+/RSBE01.gct"}, h, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=RSBE01", "code_build=/Project+"}, h, error));
    // Every value USB Loader GX's hand-off sends (its RiftWii.cpp tables):
    // a value it sends that RiftWii no longer takes stops every GX launch.
    for (const char* v : {"system", "game", "pal50", "pal60", "ntsc", "480p", "240p"})
        EXPECT_TRUE(parse_headless_launch({"--launch", "game=RMCE01", std::string("video_mode=") + v}, h, error));
    for (const char* v : {"game", "off", "low", "medium", "high"})
        EXPECT_TRUE(parse_headless_launch({"--launch", "game=RMCE01", std::string("deflicker=") + v}, h, error));
    for (const char* v : {"game", "framebuffer"})
        EXPECT_TRUE(parse_headless_launch({"--launch", "game=RMCE01", std::string("video_width=") + v}, h, error));
    for (const char* v : {"ja", "en", "de", "fr", "es", "it", "nl", "zh-hans", "zh-hant", "ko", "console"})
        EXPECT_TRUE(parse_headless_launch({"--launch", "game=RMCE01", std::string("language=") + v}, h, error));
    for (const char* v : {"off", "wiimmfi", "altwfc", "custom", "riftwii", "nossl"})
        EXPECT_TRUE(parse_headless_launch({"--launch", "game=RMCE01", std::string("server=") + v}, h, error));
    for (const char* v : {"auto", "248", "249", "250", "251", "252"})
        EXPECT_TRUE(parse_headless_launch({"--launch", "game=RMCE01", std::string("cios=") + v}, h, error));
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=RMCE01", "from=usb", "path=usb:/wbfs/Mario Kart Wii [RMCE01]/RMCE01.wbfs",
                                       "xml=sd:/riivolution/RetroRewind6.xml", "wfc_domain=wiimmfi.de", "gct=none",
                                       "return_to=menu"},
                                      h, error));
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=RMCE01", "gct=sd:/codes/RMCE01.gct", "return_to=0001000147584c44"}, h,
                                      error));
    EXPECT_TRUE(parse_headless_launch({"--launch", "path=usb2:/wbfs/RMCE01.wbfs", "xml=usb1:/riivolution/a.xml"}, h, error));
    EXPECT_EQ(h.from, std::string("usb"));
    EXPECT_EQ(h.path, std::string("usb2:/wbfs/RMCE01.wbfs"));
    EXPECT_FALSE(parse_headless_launch({"--launch", "path=usb02:/wbfs/RMCE01.wbfs"}, h, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=RMCE01", "video_mode=pal70"}, h, error));
    EXPECT_TRUE(error.find("video_mode") != std::string::npos);
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=RMCE01", "speed=fast"}, h, error));
    EXPECT_TRUE(error.find("speed") != std::string::npos);
    // A GameCube program switch, as the blob writes it (exec.txt).
    EXPECT_TRUE(parse_headless_launch({"--launch", "path=sd:/games/Sonic Gems Collection [G2XE8P]/Game.iso",
                                       "game=G2XE8P", "gc_dol=123456768", "gc_restart=3221225472", "gc_arg=cd",
                                       "gc_arg=-x 1"},
                                      h, error));
    EXPECT_TRUE(h.gc_exec);
    EXPECT_EQ(h.gc_dol, 123456768u);
    EXPECT_EQ(h.gc_restart, 3221225472u);
    EXPECT_EQ(h.gc_args.size(), static_cast<std::size_t>(2));
    EXPECT_EQ(h.gc_args[1], std::string("-x 1"));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=G2XE8P", "gc_dol=4294967296"}, h, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=G2XE8P", "gc_dol=-1"}, h, error));
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=RMCE01"}, h, error));
    EXPECT_FALSE(h.gc_exec);
    EXPECT_EQ(h.gc_tgc, 0u);
    // A bonus disc's menu starting a game from a TGC (exec.txt): the
    // TGC's offset, never 0, and not mixed with an OSExec switch.
    EXPECT_TRUE(parse_headless_launch({"--launch", "path=sd:/games/Zelda Bonus [D43E01]/game.iso", "game=D43E01",
                                       "gc_tgc=1610612736"},
                                      h, error));
    EXPECT_EQ(h.gc_tgc, 1610612736u);
    EXPECT_FALSE(h.gc_exec);
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=D43E01", "gc_tgc=0"}, h, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=D43E01", "gc_tgc=0x6000"}, h, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=D43E01", "gc_tgc=4294967296"}, h, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=D43E01", "gc_tgc=4096", "gc_dol=0"}, h, error));
    EXPECT_TRUE(error.find("gc_tgc") != std::string::npos);
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=D43E01", "gc_tgc=4096", "gc_restart=1"}, h, error));
    // With gc_tgc=, gc_arg= lines are the arguments the menu gave the game
    // (the Zelda disc's emulator: its ROM and options), not a switch.
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=D43E01", "gc_tgc=4096", "gc_arg=zle_f.n64", "gc_arg=-V1",
                                       "gc_arg=-P0", "gc_arg=-C1"},
                                      h, error));
    EXPECT_FALSE(h.gc_exec);
    EXPECT_EQ(h.gc_tgc, 4096u);
    EXPECT_EQ(h.gc_args.size(), static_cast<std::size_t>(4));
    EXPECT_EQ(h.gc_args[0], std::string("zle_f.n64"));
    EXPECT_EQ(h.gc_args[3], std::string("-C1"));
    // The menu's list, there but left out, is noted, and only with gc_tgc=.
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=D43E01", "gc_tgc=4096", "gc_tgc_args=dropped"}, h, error));
    EXPECT_TRUE(h.gc_tgc_args_dropped);
    EXPECT_TRUE(h.gc_args.empty());
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=D43E01", "gc_tgc=4096", "gc_tgc_args=yes"}, h, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=D43E01", "gc_tgc_args=dropped"}, h, error));
    // Without it, gc_arg= alone is still a switch to the disc's own program.
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=G2XE8P", "gc_arg=cd"}, h, error));
    EXPECT_TRUE(h.gc_exec);
    EXPECT_EQ(h.gc_dol, 0u);
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=rmce01"}, h, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=RMCE01", "gct=usb:/codes/x.gct"}, h, error));
    // An image by its path, a four-character ID, packs by file name or all.
    EXPECT_TRUE(parse_headless_launch({"--launch", "path=usb:/wbfs/Mario Kart Wii [RMCE01]/RMCE01.wbfs", "game=RMCE",
                                       "xml=ctgp.xml"}, h, error));
    EXPECT_EQ(h.from, "usb");
    EXPECT_EQ(h.game, "RMCE");
    EXPECT_EQ(h.xmls.size(), 1u);
    EXPECT_TRUE(parse_headless_launch({"--launch", "path=sd:/games/x.iso", "xml=all"}, h, error));
    EXPECT_EQ(h.from, "sd");
    EXPECT_TRUE(h.all_packs);
    EXPECT_TRUE(parse_headless_launch({"--launch", "from=disc"}, h, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "path=sd:/games/x.iso", "from=usb"}, h, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "path=/games/x.iso"}, h, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=RMC"}, h, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=RMCE01", "xml=../ctgp.xml"}, h, error));
}

// A Wii game's own Reset names the cIOS its launch ran on when the request
// leaves the choice to RiftWii: the restart starts without the menu, and on
// a Wii U with the GameCube adapter Automatic chose IOS251 only from what
// the menu saw (a Wii U, Kamen Rider: Super Climax Heroes from the SD card:
// the restart came back on IOS249, the adapter off).
void TestPinLaunchCios() {
    HeadlessLaunch h;
    h.game = "SKHJAF";
    h.from = "sd";
    h.path = "sd:/wbfs/Kamen Rider [SKHJAF]/SKHJAF.wbfs";
    h.choices = "SKHJAF.txt";
    h.packs_given = true;
    h.xmls = {"krsch_gcpad.xml"};
    h.gct = "sd:/codes/SKHJAF.gct";
    h.reset = true;
    // No cios key (the game's setting is the global one): one is added,
    // before the keys that end a request, and reads back.
    std::vector<std::string> args = headless_launch_arguments(h);
    EXPECT_TRUE(pin_launch_cios(args, 251));
    HeadlessLaunch back;
    std::string error;
    EXPECT_TRUE(parse_headless_launch(args, back, error));
    EXPECT_EQ(back.settings.cios, std::string("251"));
    EXPECT_EQ(back.gct, h.gct);
    EXPECT_TRUE(back.reset);
    EXPECT_EQ(args.back(), std::string("reset=1"));
    EXPECT_TRUE(std::find(args.begin(), args.end(), std::string("cios=251")) + 3 == args.end());  // then gct, reset
    // Once is enough: the request now names it.
    EXPECT_FALSE(pin_launch_cios(args, 251));

    // A Reset of a code build started with RiftWii's extras (#386) says so,
    // just before reset=, and reads back; the cios goes before both.
    HeadlessLaunch with = h;
    with.code_build_extras = true;
    std::vector<std::string> with_args = headless_launch_arguments(with);
    EXPECT_EQ(with_args.back(), std::string("reset=1"));
    EXPECT_EQ(with_args[with_args.size() - 2], std::string("extras=with"));
    EXPECT_TRUE(pin_launch_cios(with_args, 251));
    HeadlessLaunch with_back;
    EXPECT_TRUE(parse_headless_launch(with_args, with_back, error));
    EXPECT_TRUE(with_back.code_build_extras);
    EXPECT_FALSE(with_back.code_build_crash_logs);  // off unless switched on (#496)
    EXPECT_EQ(with_back.settings.cios, std::string("251"));
    EXPECT_TRUE(std::find(with_args.begin(), with_args.end(), std::string("cios=251")) + 4 == with_args.end());
    // Only "with" is a value for it.
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SKHJAF", "extras=without"}, with_back, error));
    // Its crash logs (#496) come back too, and only "on" is a value.
    HeadlessLaunch logs = h;
    logs.code_build_extras = true;
    logs.code_build_crash_logs = true;
    const std::vector<std::string> logs_args = headless_launch_arguments(logs);
    EXPECT_TRUE(std::find(logs_args.begin(), logs_args.end(), std::string("crashlogs=on")) != logs_args.end());
    EXPECT_EQ(logs_args.back(), std::string("reset=1"));
    HeadlessLaunch logs_back;
    EXPECT_TRUE(parse_headless_launch(logs_args, logs_back, error));
    EXPECT_TRUE(logs_back.code_build_crash_logs && logs_back.code_build_extras);
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SKHJAF", "crashlogs=off"}, logs_back, error));
    // "auto" becomes the slot.
    h.settings.cios = "auto";
    args = headless_launch_arguments(h);
    EXPECT_TRUE(pin_launch_cios(args, 249));
    EXPECT_TRUE(parse_headless_launch(args, back, error));
    EXPECT_EQ(back.settings.cios, std::string("249"));
    // A slot the player chose stays.
    h.settings.cios = "250";
    args = headless_launch_arguments(h);
    const std::vector<std::string> chosen = args;
    EXPECT_FALSE(pin_launch_cios(args, 251));
    EXPECT_TRUE(args == chosen);
    // Not a cIOS a launch can name: IOS 58 (a disc game, the adapter's IOS)
    // or a slot outside 248 ... 252.
    h.settings.cios = "global";
    args = headless_launch_arguments(h);
    const std::vector<std::string> plain = args;
    EXPECT_FALSE(pin_launch_cios(args, 58));
    EXPECT_FALSE(pin_launch_cios(args, 236));
    EXPECT_FALSE(pin_launch_cios(args, 253));
    EXPECT_TRUE(args == plain);
    // A request with nothing after the settings still gets it at the end.
    std::vector<std::string> bare = {"--launch", "game=RMCE01", "from=usb"};
    EXPECT_TRUE(pin_launch_cios(bare, 248));
    EXPECT_EQ(bare.back(), std::string("cios=248"));
}

// The Reset request's two sectors with the cIOS pinned, and a request that
// fits only without the extra line: it keeps its packs and leaves the cIOS
// to the restart, rather than losing the Reset hook (CodeRabbit on #225).
void TestRestartRequestSectors() {
    constexpr std::size_t kSector = 512;
    std::vector<std::uint8_t> armed;
    std::vector<std::uint8_t> idle;
    RestartCios cios = RestartCios::Unchanged;
    std::string why;
    auto text_of = [](const std::vector<std::uint8_t>& sector) {
        return std::string(reinterpret_cast<const char*>(sector.data()));
    };

    // An ordinary request: pinned, in both sectors.
    const std::vector<std::string> ordinary = {"--launch", "game=SKHJAF", "from=sd", "xml=krsch_gcpad.xml", "reset=1"};
    EXPECT_TRUE(restart_request_sectors(ordinary, 251, kSector, armed, idle, cios, why));
    EXPECT_TRUE(cios == RestartCios::Pinned);
    EXPECT_EQ(armed.size(), kSector);
    EXPECT_TRUE(text_of(armed).find("cios=251\n") != std::string::npos);
    EXPECT_TRUE(text_of(armed).compare(0, 9, "--launch\n") == 0);
    EXPECT_TRUE(text_of(idle).compare(0, 9, "--idle--\n") == 0);
    EXPECT_TRUE(text_of(idle).find("cios=251\n") != std::string::npos);

    // A request that already names a slot, or a launch on IOS 58: unchanged.
    std::vector<std::string> chosen = ordinary;
    chosen.insert(chosen.end() - 1, "cios=250");
    EXPECT_TRUE(restart_request_sectors(chosen, 251, kSector, armed, idle, cios, why));
    EXPECT_TRUE(cios == RestartCios::Unchanged);
    EXPECT_TRUE(text_of(armed).find("cios=250\n") != std::string::npos);
    EXPECT_TRUE(restart_request_sectors(ordinary, 58, kSector, armed, idle, cios, why));
    EXPECT_TRUE(cios == RestartCios::Unchanged);
    EXPECT_TRUE(text_of(armed).find("cios=") == std::string::npos);

    // Grown to 505 bytes of text: fits a sector, but not with "cios=251\n"
    // (9 more). The request goes as it was, the packs kept.
    std::vector<std::string> near_full = ordinary;
    std::string path = "path=sd:/wbfs/";
    near_full.insert(near_full.begin() + 3, path);
    auto text_bytes = [](const std::vector<std::string>& args) {
        std::size_t n = 0;
        for (const std::string& a : args) n += a.size() + 1;
        return n;
    };
    while (text_bytes(near_full) < 505) near_full[3] += "x";
    EXPECT_EQ(text_bytes(near_full), static_cast<std::size_t>(505));
    EXPECT_TRUE(restart_request_sectors(near_full, 251, kSector, armed, idle, cios, why));
    EXPECT_TRUE(cios == RestartCios::DidNotFit);
    EXPECT_TRUE(text_of(armed).find("cios=") == std::string::npos);
    EXPECT_TRUE(text_of(armed).find("xml=krsch_gcpad.xml\n") != std::string::npos);
    EXPECT_TRUE(text_of(idle).compare(0, 9, "--idle--\n") == 0);

    // Too long even without it: refused, as launch_request_sector refuses it.
    std::vector<std::string> too_long = near_full;
    too_long[3] += std::string(20, 'y');
    why.clear();
    EXPECT_FALSE(restart_request_sectors(too_long, 251, kSector, armed, idle, cios, why));
    EXPECT_TRUE(!why.empty());
}

// A Wii game's own Reset (docs/HEADLESS.md): the launch RiftWii leaves for
// itself, written by headless_launch_arguments and read back by the same
// parser every other launch goes through.
void TestResetRequest() {
    HeadlessLaunch h;
    h.game = "SMNP03";
    h.from = "usb";
    h.path = "usb:/wbfs/Newer SMBW [SMNP03]/SMNP03.wbfs";
    h.choices = "SMNP03.txt";
    h.packs_given = true;
    h.xmls = {"NewerSMBW.xml", "sd:/riftwii/riifs/extra pack.xml"};
    h.settings.video_mode = "pal60";
    h.settings.cios = "249";
    h.settings.server = "custom";
    h.wfc_domain = "wfc.example.org";
    h.gct = "sd:/codes/SMNP03.gct";
    h.return_to = 0x0001000147584C44ULL;
    h.reset = true;
    const std::vector<std::string> args = headless_launch_arguments(h);
    EXPECT_EQ(args.front(), std::string("--launch"));
    EXPECT_TRUE(is_headless_launch(args));
    HeadlessLaunch back;
    std::string error;
    EXPECT_TRUE(parse_headless_launch(args, back, error));
    EXPECT_EQ(back.game, h.game);
    EXPECT_EQ(back.from, h.from);
    EXPECT_EQ(back.path, h.path);
    EXPECT_EQ(back.choices, h.choices);
    EXPECT_TRUE(back.packs_given);
    EXPECT_FALSE(back.all_packs);
    EXPECT_TRUE(back.xmls == h.xmls);
    EXPECT_EQ(back.settings.video_mode, std::string("pal60"));
    EXPECT_EQ(back.settings.cios, std::string("249"));
    EXPECT_EQ(back.settings.server, std::string("custom"));
    EXPECT_EQ(back.settings.language, std::string("global"));  // unset keys stay unset
    EXPECT_EQ(back.wfc_domain, h.wfc_domain);
    EXPECT_EQ(back.gct, h.gct);
    EXPECT_TRUE(back.return_to == h.return_to);
    EXPECT_TRUE(back.reset);
    // And the same arguments again from what was read.
    EXPECT_TRUE(headless_launch_arguments(back) == args);

    // No pack on says so (xml=none), or the saved choices would come back;
    // a code build alone is the whole choice.
    HeadlessLaunch plain;
    plain.game = "RSBE01";
    plain.from = "disc";
    plain.packs_given = true;
    plain.return_to_menu = true;
    HeadlessLaunch plain_back;
    EXPECT_TRUE(parse_headless_launch(headless_launch_arguments(plain), plain_back, error));
    EXPECT_TRUE(plain_back.packs_given);
    EXPECT_TRUE(plain_back.xmls.empty());
    EXPECT_TRUE(plain_back.return_to_menu);
    EXPECT_FALSE(plain_back.reset);
    plain.code_builds = {"sd:/projectplus"};
    EXPECT_TRUE(parse_headless_launch(headless_launch_arguments(plain), plain_back, error));
    EXPECT_TRUE(plain_back.code_builds.size() == 1u && plain_back.xmls.empty());

    // Checked like any other launch input: names that climb out of their
    // folder, values and counts past a bound, a choices file that is not a
    // file name, a reset that is not 1.
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SMNP03", "path=sd:/games/../../x.iso"}, back, error));
    EXPECT_TRUE(error.find("..") != std::string::npos);
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SMNP03", "xml=sd:/riivolution/../../x.xml"}, back, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SMNP03", "xml=sd:/riivolution\\..\\x.xml"}, back, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SMNP03", "code_build=sd:/a/../b"}, back, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SMNP03", "gct=sd:/codes/../x.gct"}, back, error));
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=SMNP03", "xml=sd:/riivolution/my..pack.xml"}, back, error));
    EXPECT_TRUE(launch_path_stays_put("sd:/a/b..c/d"));
    EXPECT_FALSE(launch_path_stays_put(".."));
    EXPECT_FALSE(launch_path_stays_put("a/.."));
    EXPECT_FALSE(launch_path_stays_put("../a"));
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=SMNP03", "choices=SMNP03.txt"}, back, error));
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=SMNP03", "choices=prof+1_a-b.txt"}, back, error));
    // A game's extra Home tile keeps its choices in <ID>@<tile>.txt; the Reset restart passes that name.
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=SUPE01", "choices=SUPE01@combined.txt"}, back, error));
    EXPECT_EQ(headless_choices_file(back, "SUPE01"), std::string("SUPE01@combined.txt"));
    // The same for a GameCube game, whose launch looks there for the yes to a mod from a PC.
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=GMSE01", "xml=mod.xml", "choices=GMSE01@eclipse.txt"}, back, error));
    EXPECT_EQ(headless_choices_file(back, "GMSE01"), std::string("GMSE01@eclipse.txt"));
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=GMSE01", "xml=mod.xml"}, back, error));
    EXPECT_EQ(headless_choices_file(back, "GMSE01"), std::string("GMSE01.txt"));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SUPE01", "choices=SUPE01@a/b.txt"}, back, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SUPE01", "choices=SUPE01@..x.txt"}, back, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SMNP03", "choices=../SMNP03.txt"}, back, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SMNP03", "choices=sd:/x.txt"}, back, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SMNP03", "choices=a/b.txt"}, back, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SMNP03", "choices=.hidden.txt"}, back, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SMNP03", "choices=x..y.txt"}, back, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SMNP03", "choices=SMNP03"}, back, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SMNP03", "reset=0"}, back, error));
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SMNP03", "reset=yes"}, back, error));
    const std::string long_path = "sd:/" + std::string(kMaxLaunchValueBytes, 'a');
    EXPECT_FALSE(parse_headless_launch({"--launch", "game=SMNP03", "xml=" + long_path}, back, error));
    EXPECT_TRUE(error.find("longer") != std::string::npos);
    EXPECT_TRUE(parse_headless_launch({"--launch", "game=SMNP03",
                                       "xml=sd:/" + std::string(kMaxLaunchValueBytes - 4, 'a')}, back, error));
    std::vector<std::string> many = {"--launch", "game=SMNP03"};
    for (std::size_t i = 0; i < kMaxLaunchPacks; ++i) many.push_back("xml=pack" + std::to_string(i) + ".xml");
    EXPECT_TRUE(parse_headless_launch(many, back, error));
    EXPECT_EQ(back.xmls.size(), kMaxLaunchPacks);
    many.push_back("xml=one-too-many.xml");
    EXPECT_FALSE(parse_headless_launch(many, back, error));
    std::vector<std::string> builds = {"--launch", "game=SMNP03"};
    for (std::size_t i = 0; i < kMaxLaunchCodeBuilds + 1; ++i) builds.push_back("code_build=build" + std::to_string(i));
    EXPECT_FALSE(parse_headless_launch(builds, back, error));

    // The sector the loader makes and the Reset arms: the same text, "--idle--"
    // or "--launch" first, NUL-filled. The next start takes up only the second.
    std::vector<std::uint8_t> idle, armed;
    std::string why;
    EXPECT_TRUE(launch_request_sector(args, false, 512, idle, why));
    EXPECT_TRUE(launch_request_sector(args, true, 512, armed, why));
    EXPECT_EQ(idle.size(), static_cast<std::size_t>(512));
    EXPECT_EQ(armed.size(), static_cast<std::size_t>(512));
    EXPECT_EQ(std::memcmp(idle.data(), "--idle--\n", 9), 0);
    EXPECT_EQ(std::memcmp(armed.data(), "--launch\n", 9), 0);
    EXPECT_EQ(std::memcmp(idle.data() + 8, armed.data() + 8, 120), 0);  // after the first line: the same
    std::vector<std::string> read_back;
    EXPECT_FALSE(launch_lines_from_text(std::string(idle.begin(), idle.end()), read_back));
    EXPECT_TRUE(read_back.empty());
    EXPECT_TRUE(launch_lines_from_text(std::string(armed.begin(), armed.end()), read_back));
    EXPECT_TRUE(read_back == args);
    // A launch too long for one sector is not made.
    std::vector<std::string> huge = {"--launch"};
    for (int i = 0; i < 20; ++i) huge.push_back("xml=sd:/riivolution/" + std::string(40, 'a' + i % 20) + ".xml");
    EXPECT_FALSE(launch_request_sector(huge, true, 512, armed, why));
    EXPECT_TRUE(why.find("sector holds 511") != std::string::npos);
    // A made-up Newer request, the longest kind in practice: a path on USB,
    // two packs, settings and a custom server.
    HeadlessLaunch newer;
    newer.game = "SMNP03";
    newer.from = "usb";
    newer.path = "usb:/wbfs/New Super Mario Bros. Wii - Newer Super Mario Bros. Wii [SMNP03]/SMNP03.wbfs";
    newer.choices = "SMNP03.txt";
    newer.packs_given = true;
    newer.xmls = {"NewerSMBW.xml", "NewerSMBW-widescreen.xml"};
    newer.settings.video_mode = "pal60";
    newer.settings.language = "en";
    newer.settings.cios = "249";
    newer.return_to_menu = true;
    newer.reset = true;
    EXPECT_TRUE(launch_request_sector(headless_launch_arguments(newer), true, 512, armed, why));
    // The reader takes the lines of a file as a real file has them.
    EXPECT_TRUE(launch_lines_from_text("--launch\r\ngame=SMNP03  \n\n  \nfrom=disc\n", read_back));
    EXPECT_EQ(read_back.size(), static_cast<std::size_t>(3));
    EXPECT_EQ(read_back[1], std::string("game=SMNP03"));
    EXPECT_FALSE(launch_lines_from_text("game=SMNP03\n", read_back));  // no "--launch"
    EXPECT_FALSE(launch_lines_from_text("--launch\ngame=" + std::string(kMaxLaunchLineBytes, 'A') + "\n", read_back));
    std::string lines = "--launch\n";
    for (std::size_t i = 0; i < kMaxLaunchLines; ++i) lines += "xml=a.xml\n";
    EXPECT_FALSE(launch_lines_from_text(lines, read_back));
    EXPECT_TRUE(read_back.empty());
}

// Friivolution's FRIIV_CFG, laid out the way a loader builds it.
std::vector<std::uint8_t> FriivConfig(std::uint32_t flags, const char* id, const char* path, const char* xml) {
    std::vector<std::uint8_t> b(384, 0);
    const auto put = [&b](std::size_t at, std::uint32_t v) {
        for (int i = 0; i < 4; ++i) b[at + i] = static_cast<std::uint8_t>(v >> (24 - 8 * i));
    };
    put(0, 0x46524956);
    put(4, 1);
    put(8, flags);
    std::memcpy(&b[12], id, std::strlen(id));
    std::memcpy(&b[16], path, std::strlen(path));
    std::memcpy(&b[271], xml, std::strlen(xml));
    return b;
}

void TestFriivolutionArguments() {
    std::vector<std::string> args;
    auto cfg = FriivConfig(1 | 2, "SB4E", "/wbfs/Super Mario Galaxy 2 [SB4E01]/SB4E01.wbfs", "smg2-mod.xml");
    EXPECT_TRUE(friiv_launch_args(cfg.data(), cfg.size(), args));
    const std::vector<std::string> want = {"--launch", "path=usb:/wbfs/Super Mario Galaxy 2 [SB4E01]/SB4E01.wbfs",
                                           "game=SB4E", "xml=smg2-mod.xml"};
    EXPECT_TRUE(args == want);
    HeadlessLaunch h;
    std::string error;
    EXPECT_TRUE(parse_headless_launch(args, h, error));
    EXPECT_EQ(h.from, "usb");
    // SD, no ID given, every pack for the game.
    cfg = FriivConfig(1, "", "games/game.iso", "");
    EXPECT_TRUE(friiv_launch_args(cfg.data(), cfg.size(), args));
    EXPECT_TRUE(args == (std::vector<std::string>{"--launch", "path=sd:/games/game.iso", "xml=all"}));
    EXPECT_TRUE(parse_headless_launch(args, h, error));
    // The disc, without patches.
    cfg = FriivConfig(1 | 4, "RMCE", "", "ignored.xml");
    EXPECT_TRUE(friiv_launch_args(cfg.data(), cfg.size(), args));
    EXPECT_TRUE(args == (std::vector<std::string>{"--launch", "from=disc", "game=RMCE", "xml=none"}));
    EXPECT_TRUE(parse_headless_launch(args, h, error));
    // Not a boot request, not the magic, too short: the menu opens.
    cfg = FriivConfig(0, "RMCE", "/wbfs/x.wbfs", "");
    EXPECT_FALSE(friiv_launch_args(cfg.data(), cfg.size(), args));
    cfg = FriivConfig(1, "RMCE", "/wbfs/x.wbfs", "");
    cfg[0] = 'X';
    EXPECT_FALSE(friiv_launch_args(cfg.data(), cfg.size(), args));
    cfg = FriivConfig(1, "RMCE", "/wbfs/x.wbfs", "");
    EXPECT_FALSE(friiv_launch_args(cfg.data(), 383, args));
    // A path filling its whole field, with no NUL, stays inside it.
    std::string longPath(255, 'a');
    longPath[0] = '/';
    cfg = FriivConfig(1, "RMCE", longPath.c_str(), "");
    EXPECT_TRUE(friiv_launch_args(cfg.data(), cfg.size(), args));
    EXPECT_EQ(args[1].size(), std::string("path=sd:").size() + 255);
    // A path that names its device already keeps it, once.
    cfg = FriivConfig(1 | 2, "SB4E", "usb:/wbfs/SB4E01.wbfs", "");
    EXPECT_TRUE(friiv_launch_args(cfg.data(), cfg.size(), args));
    EXPECT_EQ(args[1], "path=usb:/wbfs/SB4E01.wbfs");
    cfg = FriivConfig(1, "SB4E", "SD:/games/x.iso", "");
    EXPECT_TRUE(friiv_launch_args(cfg.data(), cfg.size(), args));
    EXPECT_EQ(args[1], "path=sd:/games/x.iso");
    cfg = FriivConfig(1, "SB4E", "usb:wbfs/x.wbfs", "");
    EXPECT_TRUE(friiv_launch_args(cfg.data(), cfg.size(), args));
    EXPECT_EQ(args[1], "path=usb:/wbfs/x.wbfs");
}

void TestReturnPlans() {
    const std::uint32_t arena1_top = 0x817E0000;
    const ReturnStubPlan ordinary = plan_return_stub(arena1_top, true, false);
    EXPECT_EQ(ordinary.address, arena1_top - kReturnStubBytes);
    EXPECT_EQ(ordinary.arena1_hi, ordinary.address);
    EXPECT_EQ(ordinary.code_list_end, kCodeListEnd);
    EXPECT_EQ(plan_return_stub(arena1_top + 15, true, false).address, ordinary.address);

    // RE4 and code builds keep every byte of their MEM1 arena. The stub
    // survives a clear from the game's start to its FST, and normal cheats
    // cannot fill those last 32 bytes of low memory.
    const ReturnStubPlan low = plan_return_stub(arena1_top, true, true);
    EXPECT_EQ(low.address, kLowReturnStub);
    EXPECT_EQ(low.arena1_hi, arena1_top);
    EXPECT_EQ(low.code_list_end, low.address);
    EXPECT_EQ(kCodeListEnd - low.code_list_end, kReturnStubBytes);
    EXPECT_TRUE(low.address + kReturnStubBytes <= 0x80003000);
    EXPECT_TRUE(low.address < 0x80004000);

    for (bool needs_low_memory : {false, true}) {
        const ReturnStubPlan disabled = plan_return_stub(arena1_top, false, needs_low_memory);
        EXPECT_EQ(disabled.address, 0u);
        EXPECT_EQ(disabled.arena1_hi, arena1_top);
        EXPECT_EQ(disabled.code_list_end, kCodeListEnd);
    }
    EXPECT_EQ(plan_return_stub(16, true, false).address, 0u);

    // A channel's cheats may fill the ordinary area when return is off.
    // Enabling its low-memory stub reserves exactly the last 32 bytes.
    const std::size_t full_gct_bytes = kCodeListEnd - kCodeListAddress;
    const ReturnStubPlan channel_return_off = plan_return_stub(arena1_top, false, true);
    const ReturnStubPlan channel_return_on = plan_return_stub(arena1_top, true, true);
    EXPECT_EQ(full_gct_bytes, channel_return_off.code_list_end - kCodeListAddress);
    EXPECT_TRUE(full_gct_bytes > channel_return_on.code_list_end - kCodeListAddress);
    EXPECT_EQ(full_gct_bytes - kReturnStubBytes, channel_return_on.code_list_end - kCodeListAddress);

    constexpr std::uint64_t channel = 0x0001000155465457ull;
    constexpr std::uint64_t legacy_channel = 0x0001000152465457ull;
    constexpr std::uint64_t hbc = 0x000100014C554C5Aull;
    constexpr std::uint64_t menu = 0x0000000100000002ull;
    // A failed channel ticket leaves HBC next, even with both installed.
    EXPECT_TRUE(gamecube_return_titles(true, true, channel, hbc) ==
                (std::vector<std::uint64_t>{channel, hbc, menu}));
    EXPECT_TRUE(gamecube_return_titles(true, true, legacy_channel, hbc) ==
                (std::vector<std::uint64_t>{legacy_channel, hbc, menu}));
    EXPECT_TRUE(gamecube_return_titles(true, true, channel, 0) == (std::vector<std::uint64_t>{channel, menu}));
    EXPECT_TRUE(gamecube_return_titles(true, true, 0, hbc) == (std::vector<std::uint64_t>{hbc, menu}));
    EXPECT_TRUE(gamecube_return_titles(true, true, 0, 0) == (std::vector<std::uint64_t>{menu}));
    // HBC is not a fallback when another app started RiftWii.
    EXPECT_TRUE(gamecube_return_titles(true, false, channel, hbc) == (std::vector<std::uint64_t>{channel, menu}));
    EXPECT_TRUE(gamecube_return_titles(true, false, 0, hbc) == (std::vector<std::uint64_t>{menu}));
    EXPECT_TRUE(gamecube_return_titles(false, true, channel, hbc) == (std::vector<std::uint64_t>{menu}));
}

void TestReturnTo() {
    auto put = [](std::vector<std::uint8_t>& b, std::size_t at, std::uint32_t v) {
        b[at] = v >> 24; b[at + 1] = (v >> 16) & 0xFF; b[at + 2] = (v >> 8) & 0xFF; b[at + 3] = v & 0xFF;
    };
    auto get = [](const std::vector<std::uint8_t>& b, std::size_t at) {
        return (std::uint32_t(b[at]) << 24) | (std::uint32_t(b[at + 1]) << 16) | (std::uint32_t(b[at + 2]) << 8) | b[at + 3];
    };
    std::vector<std::uint8_t> text(0x1000, 0), stub(32, 0);
    // __OSLaunchMenu's three places: li r4,2; li r3,1 (li r5,0 after the first).
    for (std::size_t at : {0x100u, 0x180u, 0x200u}) {
        put(text, at, 0x38800002);
        put(text, at + 4, 0x38600001);
    }
    put(text, 0x108, 0x38A00000);
    // The stub near MEM1's top, the places low in it (a backward call).
    const std::uint32_t stub_address = 0x817E0000;
    const std::vector<std::uint8_t> pristine = text;
    std::vector<CodeSpan> spans = {{text.data(), text.size(), 0x80004000}};
    const ReturnToReport r = patch_return_to(spans, 0x55465457, stub.data(), stub_address);
    EXPECT_TRUE(r.patched);
    EXPECT_EQ(r.sites, 3u);
    EXPECT_EQ(get(stub, 0x0), 0x3C600001u);
    EXPECT_EQ(get(stub, 0x4), 0x60630001u);
    EXPECT_EQ(get(stub, 0x8), 0x3C805546u);
    EXPECT_EQ(get(stub, 0xC), 0x60845457u);
    EXPECT_EQ(get(stub, 0x10), 0x4E800020u);
    // Each place calls it and the second word is a nop.
    for (std::size_t at : {0x100u, 0x180u, 0x200u}) {
        const std::uint32_t bl = get(text, at);
        EXPECT_EQ(bl & 0xFC000003u, 0x48000001u);
        EXPECT_EQ(0x80004000u + static_cast<std::uint32_t>(at) + (bl & 0x03FFFFFCu), stub_address);
        EXPECT_EQ(get(text, at + 4), 0x60000000u);
    }
    EXPECT_EQ(get(text, 0x108), 0x38A00000u);
    // A call from above the stub (a negative offset).
    std::vector<std::uint8_t> high(0x400, 0), stub2(32, 0);
    for (std::size_t at : {0x100u, 0x180u, 0x200u}) {
        put(high, at, 0x38800002);
        put(high, at + 4, 0x38600001);
    }
    put(high, 0x108, 0x38A00000);
    EXPECT_TRUE(patch_return_to({{high.data(), high.size(), 0x81000000}}, 0x55465457, stub2.data(), 0x80F00000).patched);
    EXPECT_EQ(0x81000100u + (get(high, 0x100) & 0x03FFFFFCu) - 0x04000000u, 0x80F00000u);
    // The low-memory slot is behind the callers, in both SDK layouts.
    // Only its five instructions are written; the rest of the reserved
    // cache line remains intact for the before/after memory comparison.
    for (bool old_sdk : {false, true}) {
        std::vector<std::uint8_t> low_text(0x400, 0);
        std::vector<std::uint8_t> low_stub(kReturnStubBytes, 0xCC);
        for (std::size_t at : {0x100u, 0x180u, 0x200u}) {
            put(low_text, at, old_sdk ? 0x38C00002 : 0x38800002);
            put(low_text, at + 4, old_sdk ? 0x38A00001 : 0x38600001);
        }
        put(low_text, 0x108, old_sdk ? 0x38E00000 : 0x38A00000);
        const ReturnStubPlan plan = plan_return_stub(0x817E0000, true, true);
        const ReturnToReport low_report = patch_return_to(
            {{low_text.data(), low_text.size(), 0x80004000}}, 0x55465457, low_stub.data(), plan.address);
        EXPECT_TRUE(low_report.patched);
        EXPECT_EQ(low_report.old_sdk, old_sdk);
        EXPECT_EQ(get(low_stub, 0), old_sdk ? 0x3CA00001u : 0x3C600001u);
        EXPECT_EQ(get(low_stub, 8), old_sdk ? 0x3CC05546u : 0x3C805546u);
        EXPECT_EQ(get(low_stub, 16), 0x4E800020u);
        for (std::size_t at : {0x100u, 0x180u, 0x200u}) {
            const std::uint32_t call = get(low_text, at);
            EXPECT_EQ(call & 0xFC000003u, 0x48000001u);
            const std::uint32_t signed_displacement = (call & 0x03FFFFFCu) | 0xFC000000u;
            EXPECT_EQ(0x80004000u + static_cast<std::uint32_t>(at) + signed_displacement, plan.address);
        }
        for (std::size_t at = 20; at < low_stub.size(); ++at) {
            EXPECT_EQ(low_stub[at], 0xCC);
        }
    }
    // Two places only, or no stub: nothing written.
    std::vector<std::uint8_t> short_text(0x400, 0), short_stub(32, 0);
    for (std::size_t at : {0x100u, 0x180u}) {
        put(short_text, at, 0x38800002);
        put(short_text, at + 4, 0x38600001);
    }
    put(short_text, 0x108, 0x38A00000);
    const std::vector<std::uint8_t> before = short_text;
    const ReturnToReport s = patch_return_to({{short_text.data(), short_text.size(), 0x80004000}}, 0x55465457,
                                             short_stub.data(), stub_address);
    EXPECT_FALSE(s.patched);
    EXPECT_TRUE(short_text == before);
    EXPECT_TRUE(short_stub == std::vector<std::uint8_t>(32, 0));
    std::vector<std::uint8_t> t3 = pristine;
    EXPECT_FALSE(patch_return_to({{t3.data(), t3.size(), 0x80004000}}, 0x55465457, nullptr, 0).patched);
    EXPECT_TRUE(t3 == pristine);
}

void TestPlayLogRecord() {
    const std::vector<std::uint8_t> r = play_log_record("Mario \xC3\xA9", "RMGE01", 0x0102030405060708ULL);
    EXPECT_EQ(r.size(), kPlayLogBytes);
    if (r.size() != kPlayLogBytes) return;
    EXPECT_EQ(r[4], 0);
    EXPECT_EQ(r[5], 'M');
    EXPECT_EQ(r[4 + 2 * 6], 0x00);
    EXPECT_EQ(r[5 + 2 * 6], 0xE9);  // é
    EXPECT_EQ(r[4 + 2 * 7] | r[5 + 2 * 7], 0);
    EXPECT_EQ(r[0x58], 0x01);
    EXPECT_EQ(r[0x5F], 0x08);
    EXPECT_EQ(r[0x60], 0x01);
    EXPECT_EQ(std::string(r.begin() + 0x68, r.begin() + 0x6E), "RMGE01");
    std::uint32_t sum = 0;
    for (std::size_t at = 4; at < kPlayLogBytes; at += 4) {
        sum += (std::uint32_t(r[at]) << 24) | (std::uint32_t(r[at + 1]) << 16) | (std::uint32_t(r[at + 2]) << 8) | r[at + 3];
    }
    const std::uint32_t stored = (std::uint32_t(r[0]) << 24) | (std::uint32_t(r[1]) << 16) | (std::uint32_t(r[2]) << 8) | r[3];
    EXPECT_EQ(stored, sum);
    // Not characters (MIN-06): an overlong '/', a surrogate half written in
    // UTF-8, and a code point past U+10FFFF each become one '?'; a real
    // four-byte character stays a surrogate pair.
    {
        const std::vector<std::uint8_t> bad =
            play_log_record("\xC0\xAF" "\xED\xA0\x80" "\xF4\x90\x80\x80" "\xF0\x9F\x98\x80", "RMGE01", 1);
        const auto unit = [&](int i) { return (bad[4 + 2 * i] << 8) | bad[5 + 2 * i]; };
        EXPECT_EQ(unit(0), int('?'));
        EXPECT_EQ(unit(1), int('?'));
        EXPECT_EQ(unit(2), int('?'));
        EXPECT_EQ(unit(3), 0xD83D);
        EXPECT_EQ(unit(4), 0xDE00);
        EXPECT_EQ(unit(5), 0);
    }
    // A long name keeps its terminator.
    const std::vector<std::uint8_t> l = play_log_record(std::string(60, 'x'), "RMGE01", 1);
    EXPECT_EQ(l[4 + 2 * 38 + 1], 'x');
    EXPECT_EQ(l[4 + 2 * 39] | l[4 + 2 * 39 + 1], 0);
}

void TestGameLanguage() {
    int code = 0;
    EXPECT_TRUE(parse_game_language("zh-hant", code));
    EXPECT_EQ(code, 8);
    EXPECT_TRUE(parse_game_language("console", code));
    EXPECT_EQ(code, -1);
    EXPECT_FALSE(parse_game_language("EN", code));
    EXPECT_EQ(std::string(game_language_name(9)), "ko");

    EXPECT_EQ(resolve_disc_language(-1, 0, 'E'), 1);  // Japanese Wii, US disc
    EXPECT_EQ(resolve_disc_language(-1, 2, 'E'), 1);  // German Wii, US disc
    EXPECT_EQ(resolve_disc_language(-1, 1, 'E'), -1);
    EXPECT_EQ(resolve_disc_language(-1, 3, 'E'), -1);
    EXPECT_EQ(resolve_disc_language(-1, 4, 'E'), -1);
    EXPECT_EQ(resolve_disc_language(-1, 0, 'P'), 1);
    EXPECT_EQ(resolve_disc_language(-1, 2, 'P'), -1);
    EXPECT_EQ(resolve_disc_language(-1, 6, 'P'), -1);
    EXPECT_EQ(resolve_disc_language(-1, 1, 'J'), 0);
    EXPECT_EQ(resolve_disc_language(-1, 0, 'J'), -1);
    EXPECT_EQ(resolve_disc_language(-1, 1, 'K'), 9);
    EXPECT_EQ(resolve_disc_language(-1, 9, 'K'), -1);
    EXPECT_EQ(resolve_disc_language(-1, 0, '\0'), -1);
    EXPECT_EQ(resolve_disc_language(-1, -1, 'E'), -1);
    EXPECT_EQ(resolve_disc_language(2, 0, 'E'), 2);  // explicit choice wins

    // SCGetLanguage's shape: the check, then the load a few words on.
    const std::uint32_t words[] = {0x60000000, 0x7C600775, 0x40820010, 0x38000000, 0x98010008,
                                   0x48000008, 0x60000000, 0x88610008, 0x4E800020, 0x88610008};
    std::vector<std::uint8_t> code_bytes;
    for (std::uint32_t w : words) {
        for (int shift = 24; shift >= 0; shift -= 8) code_bytes.push_back(static_cast<std::uint8_t>(w >> shift));
    }
    std::vector<std::uint8_t> copy = code_bytes;
    EXPECT_EQ(patch_game_language(copy.data(), copy.size(), -1), 0u);
    EXPECT_TRUE(copy == code_bytes);
    EXPECT_EQ(patch_game_language(copy.data(), copy.size(), 3), 1u);
    EXPECT_EQ(copy[28], 0x38);  // li r3,3
    EXPECT_EQ(copy[29], 0x60);
    EXPECT_EQ(copy[31], 3);
    EXPECT_EQ(copy[39], 0x08);  // only the first load after the check
    // No check, no patch.
    copy.assign(code_bytes.begin() + 28, code_bytes.end());
    EXPECT_EQ(patch_game_language(copy.data(), copy.size(), 1), 0u);
}

void TestLang() {
    riftwii::Translations t;
    const std::string po =
        "\xEF\xBB\xBF# Spanish\r\n"
        "msgid \"\"\n"
        "msgstr \"Content-Type: text/plain; charset=UTF-8\\n\"\n"
        "\n"
        "#: rift_menu.cpp\n"
        "msgid \"Back\"\n"
        "msgstr \"Atr\xC3\xA1s\"\n"
        "\n"
        "msgid \"On, {1} picked\"\n"
        "msgstr \"S\xC3\xAD, \"\n"
        "  \"{1} elegidos\"\n"
        "\n"
        "msgid \"Say \\\"hi\\\"\"\n"
        "msgstr \"\"\n"
        "\n"
        "msgctxt \"x\"\n"
        "msgid \"Ignored\"\n"
        "msgstr \"No\"\n"
        "msgid \"Two\\nlines\"\n"
        "msgstr \"Dos\\nl\xC3\xADneas\"\n";
    EXPECT_EQ(riftwii::parse_po(po, t), 3u);
    EXPECT_EQ(t["Back"], "Atr\xC3\xA1s");
    EXPECT_EQ(t["On, {1} picked"], "S\xC3\xAD, {1} elegidos");
    EXPECT_EQ(t["Two\nlines"], "Dos\nl\xC3\xADneas");
    EXPECT_TRUE(t.count("") == 0);            // the header entry
    EXPECT_TRUE(t.count("Say \"hi\"") == 0);  // untranslated
    EXPECT_TRUE(t.count("Ignored") == 0);     // has a context

    EXPECT_EQ(riftwii::fill_placeholders("{2} of {1}", {"a", "b"}), "b of a");
    EXPECT_EQ(riftwii::fill_placeholders("{3} {} {x", {"a"}), "{3} {} {x");

    const std::vector<char32_t> cps = riftwii::decode_utf8("A\xC3\xB1\xE6\x97\xA5\xF0\x9F\x98\x80\xE9z\xC0\xAF");
    const std::vector<char32_t> want = {U'A', 0xF1, 0x65E5, 0x1F600, 0xE9, U'z', 0xC0, 0xAF};
    EXPECT_TRUE(cps == want);
}

void TestPlayTime() {
    constexpr std::uint64_t kTick = kWiiTicksPerSecond;
    constexpr std::int64_t kLaunch = 1800000000;  // Unix time of the launch
    const std::uint64_t base = (static_cast<std::uint64_t>(kLaunch) + 10 - kWiiEpochUnix) * kTick;  // 10 s after it
    // A record the writer above makes, then the two times set as a game's SDK does.
    std::vector<std::uint8_t> rec = play_log_record("Mario", "RMCE01", 0);
    const auto put64 = [&](std::size_t at, std::uint64_t v) {
        for (int i = 7; i >= 0; --i, v >>= 8) rec[at + i] = static_cast<std::uint8_t>(v & 0xFF);
    };
    put64(0x58, base);
    put64(0x60, base + 3725 * kTick + 123);
    PlayLogSession s;
    EXPECT_TRUE(parse_play_log(rec.data(), rec.size(), s));
    EXPECT_EQ(s.game_id, "RMCE01");
    EXPECT_EQ(s.start, base);
    std::uint64_t secs = 99;
    EXPECT_TRUE(judge_play_session(s, "RMCE01", 0, kLaunch, secs) == SessionVerdict::counted);
    EXPECT_EQ(secs, 3725u);
    // A profile's tile of the same game takes it; another game does not.
    EXPECT_TRUE(judge_play_session(s, "RMCE01@retro", 0, kLaunch, secs) == SessionVerdict::counted);
    EXPECT_TRUE(judge_play_session(s, "SB4E01", 0, kLaunch, secs) == SessionVerdict::other_game);
    EXPECT_EQ(secs, 0u);
    EXPECT_TRUE(judge_play_session(s, "RMCE01", base, kLaunch, secs) == SessionVerdict::counted_already);
    EXPECT_TRUE(judge_play_session(s, "RMCE01", 5 * kTick, kLaunch, secs) == SessionVerdict::counted);
    // A record from before the launch is an older play's (message_board off writes none): not credited.
    EXPECT_TRUE(judge_play_session(s, "RMCE01", 0, kLaunch + 3600, secs) == SessionVerdict::before_launch);
    // Within the clock tolerance it counts; just outside it does not.
    EXPECT_TRUE(judge_play_session(s, "RMCE01", 0, kLaunch + 10 + kLaunchToleranceSeconds, secs) == SessionVerdict::counted);
    EXPECT_TRUE(judge_play_session(s, "RMCE01", 0, kLaunch + 11 + kLaunchToleranceSeconds, secs) == SessionVerdict::before_launch);
    // A record with no start (0) is refused, so a zero never reads as "none counted" twice.
    PlayLogSession nostart = s;
    nostart.start = 0;
    nostart.last = kTick;
    EXPECT_TRUE(judge_play_session(nostart, "RMCE01", 0, 0, secs) == SessionVerdict::no_start);
    EXPECT_EQ(secs, 0u);
    // A clock jumped forwards: a record over 24 hours after the launch is no play of it.
    EXPECT_TRUE(judge_play_session(s, "RMCE01", 0, kLaunch - kLaunchWindowSeconds - 100, secs) == SessionVerdict::after_launch);
    EXPECT_TRUE(judge_play_session(s, "RMCE01", 0, kLaunch - kLaunchWindowSeconds + 10, secs) == SessionVerdict::counted);
    // Limits: ends before it starts, over 24 hours; exactly 24 hours counts.
    PlayLogSession back = s;
    back.last = back.start - 1;
    EXPECT_TRUE(judge_play_session(back, "RMCE01", 0, kLaunch, secs) == SessionVerdict::backwards);
    PlayLogSession edge = s;
    edge.last = edge.start + kMaxSessionSeconds * kTick;
    EXPECT_TRUE(judge_play_session(edge, "RMCE01", 0, kLaunch, secs) == SessionVerdict::counted);
    EXPECT_EQ(secs, kMaxSessionSeconds);
    edge.last += kTick;
    EXPECT_TRUE(judge_play_session(edge, "RMCE01", 0, kLaunch, secs) == SessionVerdict::too_long);
    // Not a record: short, or an ID that is not six letters and digits.
    EXPECT_FALSE(parse_play_log(rec.data(), 0x7F, s));
    std::vector<std::uint8_t> zero(0x80, 0);
    EXPECT_FALSE(parse_play_log(zero.data(), zero.size(), s));

    // The totals live in their own file; it round-trips, and history.txt is untouched by them.
    PlayTotals t;
    t.add("RMCE01", 3725, 1000 * kTick);
    t.add("RMCE01", 75, 2000 * kTick);
    t.add("RMCE01@retro", 60, 7);
    PlayTotals back2;
    back2.parse(t.serialize());
    EXPECT_EQ(back2.size(), 2u);
    EXPECT_EQ(back2.find("RMCE01")->seconds, 3800u);
    EXPECT_EQ(back2.find("RMCE01")->session_start, 2000 * kTick);
    EXPECT_EQ(back2.find("RMCE01@retro")->seconds, 60u);
    EXPECT_TRUE(back2.find("SB4E01") == nullptr);
    PlayHistory h;
    h.record("RMCE01", 1790000000);
    EXPECT_TRUE(h.serialize().find("playtime") == std::string::npos);
    // Bad lines are left out; forgetting drops a tile.
    PlayTotals bad;
    bad.parse("# c\nRMCE01\tx\t1\nRMCE01\t-5\t1\nRMCE01\t7\nbad\t1\t1\nSB4E01\t5\t6\r\n");
    EXPECT_EQ(bad.size(), 1u);
    EXPECT_EQ(bad.find("SB4E01")->seconds, 5u);
    back2.forget("RMCE01");
    EXPECT_TRUE(back2.find("RMCE01") == nullptr);
    // A number past 64 bits is no number; the largest one is kept.
    PlayTotals huge;
    huge.parse("RMCE01\t18446744073709551616\t1\nSB4E01\t18446744073709551615\t1\nR2SE18\t1\t18446744073709551616\n");
    EXPECT_TRUE(huge.find("RMCE01") == nullptr);
    EXPECT_TRUE(huge.find("R2SE18") == nullptr);
    EXPECT_EQ(huge.find("SB4E01")->seconds, 0xFFFFFFFFFFFFFFFFull);
    PlayHistory over;
    over.parse("RMCE01\t1\t99999999999999999999\nSB4E01\t99999999999999999999\t5\n");
    // An overflowing time is clamped, not a reason to drop the game from the history.
    EXPECT_TRUE(over.find("RMCE01") != nullptr && over.find("RMCE01")->last > 0);
    EXPECT_EQ(over.find("SB4E01")->count, 0xFFFFFFFFu);
    // Saturates instead of wrapping.
    PlayTotals big;
    big.add("RMCE01", 0xFFFFFFFFFFFFFFF0ull, 1);
    big.add("RMCE01", 100, 2);
    EXPECT_EQ(big.find("RMCE01")->seconds, 0xFFFFFFFFFFFFFFFFull);

    // The launch note round-trips; a bad key or time is refused; the emulated NAND line is optional.
    PlayMarker m, mo;
    m.key = "RMCE01@retro";
    m.launch = kLaunch;
    m.emu_nand = "sd:/nands/a";
    EXPECT_TRUE(parse_play_marker(serialize_play_marker(m), mo));
    EXPECT_EQ(mo.key, "RMCE01@retro");
    EXPECT_EQ(mo.launch, kLaunch);
    EXPECT_EQ(mo.emu_nand, "sd:/nands/a");
    EXPECT_TRUE(parse_play_marker("RMCE01\n1800000000\n", mo) && mo.emu_nand.empty());
    EXPECT_FALSE(parse_play_marker("rmce01\n1800000000\n", mo));
    EXPECT_FALSE(parse_play_marker("RMCE01\nsoon\n", mo));
    EXPECT_FALSE(parse_play_marker("RMCE01\n", mo));
    EXPECT_FALSE(parse_play_marker("RMCE01\n0\n", mo));   // no launch time
    EXPECT_FALSE(parse_play_marker("RMCE01\n-5\n", mo));
    EXPECT_FALSE(parse_play_marker("", mo));

    // The lifecycle the Wii side follows: a launch writes the note; the next start parses it once and
    // (the file being removed) a second start finds none. A restart before the game ever ran finds only an
    // older record: refused, and the totals do not move. Then the game runs and the next launch is credited.
    PlayTotals totals;
    PlayMarker note;
    note.key = "RMCE01";
    note.launch = kLaunch;
    std::string file = serialize_play_marker(note);  // launch 1 written
    PlayMarker got;
    EXPECT_TRUE(parse_play_marker(file, got));
    file.clear();  // consumed: removed before anything else
    EXPECT_FALSE(parse_play_marker(file, got));  // a second start has nothing to read
    PlayLogSession older = s;  // the record of an earlier play, long before the launch
    older.start = (static_cast<std::uint64_t>(kLaunch) - 5000 - kWiiEpochUnix) * kTick;
    older.last = older.start + 600 * kTick;
    EXPECT_TRUE(judge_play_session(older, got.key, 0, got.launch, secs) == SessionVerdict::before_launch);
    EXPECT_TRUE(totals.find("RMCE01") == nullptr);
    note.launch = kLaunch + 7200;  // launch 2, the game then runs 3725 s
    PlayLogSession ran = s;
    ran.start = (static_cast<std::uint64_t>(note.launch) + 20 - kWiiEpochUnix) * kTick;
    ran.last = ran.start + 3725 * kTick;
    EXPECT_TRUE(parse_play_marker(serialize_play_marker(note), got));
    EXPECT_TRUE(judge_play_session(ran, got.key, 0, got.launch, secs) == SessionVerdict::counted);
    totals.add(got.key, secs, ran.start);
    // The same record read again (a second note for the same launch is never written, but if it were) is counted once.
    EXPECT_TRUE(judge_play_session(ran, got.key, totals.find("RMCE01")->session_start, got.launch, secs) ==
                SessionVerdict::counted_already);
    EXPECT_EQ(totals.find("RMCE01")->seconds, 3725u);

    // A Reset continuation (headless.cpp): the interval before the Reset is collected from the record
    // while it is still that launch's, then the note is re-armed (the original launch's emulated NAND kept,
    // no new play) and the time after the Reset, from the record the new launch writes, is added on top.
    PlayTotals reset_totals;
    PlayMarker first;
    first.key = "RMCE01";
    first.launch = kLaunch;
    first.emu_nand = "sd:/nand/RMCE01";
    PlayMarker pending;
    EXPECT_TRUE(parse_play_marker(serialize_play_marker(first), pending));
    PlayLogSession before_reset = s;
    before_reset.start = (static_cast<std::uint64_t>(kLaunch) + 30 - kWiiEpochUnix) * kTick;
    before_reset.last = before_reset.start + 900 * kTick;
    EXPECT_TRUE(judge_play_session(before_reset, pending.key, 0, pending.launch, secs) == SessionVerdict::counted);
    reset_totals.add(pending.key, secs, before_reset.start);
    PlayMarker rearmed;
    rearmed.key = pending.key;
    rearmed.launch = kLaunch + 950;
    rearmed.emu_nand = pending.emu_nand;
    EXPECT_TRUE(parse_play_marker(serialize_play_marker(rearmed), got));
    EXPECT_EQ(got.emu_nand, std::string("sd:/nand/RMCE01"));
    PlayLogSession after_reset = s;  // the record boot_game wrote at the continuation's launch
    after_reset.start = (static_cast<std::uint64_t>(got.launch) + 10 - kWiiEpochUnix) * kTick;
    after_reset.last = after_reset.start + 600 * kTick;
    EXPECT_TRUE(judge_play_session(after_reset, got.key, reset_totals.find("RMCE01")->session_start, got.launch,
                                   secs) == SessionVerdict::counted);
    reset_totals.add(got.key, secs, after_reset.start);
    EXPECT_EQ(reset_totals.find("RMCE01")->seconds, 1500u);
}

void TestHistory() {
    PlayHistory h;
    h.parse("# comment\r\nSB4E01\t3\t1790000000\nRMCE01\t1\t1790000500\nbad line\nrmce01\t1\t5\nSMNE01\tx\t1\n");
    EXPECT_EQ(h.size(), 2u);
    EXPECT_TRUE(h.find("SB4E01") && h.find("SB4E01")->count == 3);
    EXPECT_TRUE(h.find("rmce01") == nullptr);  // not an ID
    std::vector<std::string> recent = h.recent();
    EXPECT_TRUE(recent.size() == 2 && recent[0] == "RMCE01");
    h.record("SB4E01", 1790001000);
    h.record("R2SE18", 1790000800);
    h.record("", 1790002000);  // ignored
    recent = h.recent(2);
    EXPECT_TRUE(recent.size() == 2 && recent[0] == "SB4E01" && recent[1] == "R2SE18");
    EXPECT_EQ(h.find("SB4E01")->count, 4u);
    PlayHistory back;
    back.parse(h.serialize());
    EXPECT_EQ(back.size(), 3u);
    EXPECT_EQ(back.find("R2SE18")->last, 1790000800);
    // An emulator game's key is kept; a malformed one is not.
    const std::string emu = "emu-" + std::string(64, 'a');
    back.record(emu, 1790003000);
    back.record("emu-" + std::string(64, 'G'), 1790003000);
    back.record("emu-abc", 1790003000);
    PlayHistory again;
    again.parse(back.serialize());
    EXPECT_EQ(again.size(), 4u);
    EXPECT_TRUE(again.find(emu) != nullptr && again.recent(1)[0] == emu);
}

}  // namespace

// Settings > Home starts on, and where Home puts the focus while the drives
// are read (include/riftwii/settingsfile.hpp).
static HomeStartPart start_part(const std::string& start_on, const std::vector<std::string>& games, bool disc_tile,
                                const std::string& last_key) {
    HomeStartPart part;
    part.start_on = start_on;
    part.last_game_key = last_key;
    if (disc_tile) {
        part.identities.push_back("disc");
        part.keys.push_back("");
    }
    for (const std::string& g : games) {
        part.identities.push_back("sd:" + g);
        part.keys.push_back(g);
    }
    return part;
}

void TestHomeStart() {
    // The setting: Last game by default, an unknown value keeps what was set.
    LoaderSettings s;
    EXPECT_EQ(s.home_start, "last");
    s.parse("home_start = first\n");
    EXPECT_EQ(s.home_start, "first");
    EXPECT_TRUE(s.serialize().find("home_start = first\n") != std::string::npos);
    s.parse("home_start = middle\n");
    EXPECT_EQ(s.home_start, "first");
    LoaderSettings reloaded;
    reloaded.parse(s.serialize());
    EXPECT_EQ(reloaded.home_start, "first");
    EXPECT_EQ(settings_after_reset(reloaded).home_start, "last");

    // The action.
    EXPECT_TRUE(home_start_action("last", false, true) == HomeStartAction::LastGame);
    EXPECT_TRUE(home_start_action("last", false, false) == HomeStartAction::FirstTile);
    EXPECT_TRUE(home_start_action("first", false, true) == HomeStartAction::FirstTile);
    EXPECT_TRUE(home_start_action("last", true, true) == HomeStartAction::KeepTile);
    EXPECT_TRUE(home_start_action("first", true, false) == HomeStartAction::KeepTile);

    // Last game, the SD card's part lacks it and the USB drive's part (however
    // late) has it: Home stays on tile 0 until then, and goes there.
    std::vector<std::string> sd = {"AAAA01", "CCCC01", "EEEE01"};
    bool decided = false;
    HomeStartPart part = start_part("last", sd, true, "DDDD01");
    part.focused_identity = "disc";
    EXPECT_EQ(home_start_focus(part, decided), 0);
    EXPECT_TRUE(!decided);
    std::vector<std::string> both = {"AAAA01", "CCCC01", "DDDD01", "EEEE01"};
    part = start_part("last", both, true, "DDDD01");
    part.focused_identity = "disc";
    part.last_part = true;
    EXPECT_EQ(home_start_focus(part, decided), 3);  // the Disc drive tile, then A C D
    EXPECT_TRUE(decided);

    // The last game in the first part, a later part sorts games in before it:
    // it is focused again, still undecided.
    decided = false;
    part = start_part("last", {"CCCC01", "DDDD01"}, false, "DDDD01");
    EXPECT_EQ(home_start_focus(part, decided), 1);
    EXPECT_TRUE(!decided);
    part = start_part("last", {"AAAA01", "BBBB01", "CCCC01", "DDDD01"}, false, "DDDD01");
    part.last_part = true;
    EXPECT_EQ(home_start_focus(part, decided), 3);
    EXPECT_TRUE(decided);

    // The last game is in no part (removed): tile 0, decided with the last part.
    decided = false;
    part = start_part("last", sd, false, "ZZZZ01");
    part.last_part = true;
    EXPECT_EQ(home_start_focus(part, decided), 0);
    EXPECT_TRUE(decided);

    // The last game is missing from this part (not the last), and the player
    // has moved: their tile is kept and the decision is final, though more
    // parts may follow.
    decided = false;
    part = start_part("last", sd, true, "DDDD01");
    part.player_moved = true;
    part.focused_identity = "sd:CCCC01";
    EXPECT_EQ(home_start_focus(part, decided), 2);  // disc, A, C
    EXPECT_TRUE(decided);

    // No history at all.
    decided = false;
    part = start_part("last", sd, true, "");
    EXPECT_EQ(home_start_focus(part, decided), 0);

    // First page: tile 0 whatever joins in, the last game is not looked for.
    decided = false;
    part = start_part("first", both, true, "DDDD01");
    part.focused_identity = "sd:CCCC01";
    EXPECT_EQ(home_start_focus(part, decided), 0);
    EXPECT_TRUE(!decided);

    // A player who moved keeps their tile, wherever the new games put it, and
    // is never moved again (the Disc tile and the last game do not matter).
    decided = false;
    part = start_part("last", both, true, "DDDD01");
    part.player_moved = true;
    part.focused_identity = "sd:EEEE01";
    EXPECT_EQ(home_start_focus(part, decided), 4);
    EXPECT_TRUE(decided);
    part = start_part("first", both, true, "DDDD01");
    part.player_moved = true;
    part.focused_identity = "sd:AAAA01";
    EXPECT_EQ(home_start_focus(part, decided), 1);
    // Their tile is gone (a search or view changed under it): the same place.
    part.focused_identity = "sd:GONE01";
    part.index_before = 9;
    EXPECT_EQ(home_start_focus(part, decided), 4);  // clamped to the last tile

    // An action of the player's (a view change, a search, Settings) ended it.
    decided = false;
    part = start_part("last", both, true, "DDDD01");
    part.already_decided = true;
    part.focused_identity = "sd:CCCC01";
    EXPECT_EQ(home_start_focus(part, decided), 2);
    EXPECT_TRUE(decided);
}

void TestPlayerActed() {
    // What counts as input: a button, or a stick past its dead zone. The
    // pointer moving is neither (it presses no button and pushes no stick).
    EXPECT_TRUE(!counts_as_player_action(0, false));
    EXPECT_TRUE(counts_as_player_action(0x0100, false));  // any button bit
    EXPECT_TRUE(counts_as_player_action(0, true));        // the stick
    EXPECT_TRUE(counts_as_player_action(0x8000, true));

    // The flag is told about input only. A hover or the menu's own focus never
    // reaches it, so it stays down until a button or the stick is seen.
    PlayerActed acted;
    EXPECT_TRUE(!acted.acted());
    for (int frame = 0; frame < 100; ++frame) acted.see(counts_as_player_action(0, false));
    EXPECT_TRUE(!acted.acted());
    acted.see(counts_as_player_action(0x0008, false));
    EXPECT_TRUE(acted.acted());
    acted.see(counts_as_player_action(0, false));  // and stays, away and back
    EXPECT_TRUE(acted.acted());

    // A stick resting past the dead zone from the first frame (a worn pad, an
    // idle GamePad) never counts; one that crosses it does, each time.
    StickEdge worn;
    PlayerActed idle;
    for (int frame = 0; frame < 100; ++frame) idle.see(counts_as_player_action(0, worn.crossed(true)));
    EXPECT_TRUE(!idle.acted());
    StickEdge pad;
    EXPECT_TRUE(!pad.crossed(false));
    EXPECT_TRUE(pad.crossed(true));    // pushed out
    EXPECT_TRUE(!pad.crossed(true));   // held
    EXPECT_TRUE(!pad.crossed(false));  // let go
    EXPECT_TRUE(pad.crossed(true));    // pushed again

    // The stick alone sets it; so do the player's other actions.
    PlayerActed stick;
    stick.see(counts_as_player_action(0, true));
    EXPECT_TRUE(stick.acted());
    PlayerActed marked;
    marked.mark();
    EXPECT_TRUE(marked.acted());
}

static void test_last_game_countdown() {
    using namespace riftwii;
    LoaderSettings settings;
    EXPECT_FALSE(settings.start_last_game);
    settings.parse("start_last_game = on\n");
    EXPECT_TRUE(settings.start_last_game);
    settings.parse("start_last_game = invalid\n");
    EXPECT_TRUE(settings.start_last_game);
    LoaderSettings restored;
    restored.parse(settings.serialize());
    EXPECT_TRUE(restored.start_last_game);
    restored.parse("start_last_game = off\n");
    EXPECT_FALSE(restored.start_last_game);
    LastGameCountdown countdown;
    EXPECT_EQ(countdown.update(0, false), 5);
    EXPECT_EQ(countdown.update(999, false), 5);
    EXPECT_EQ(countdown.update(1000, false), 4);
    EXPECT_EQ(countdown.update(4999, false), 1);
    EXPECT_EQ(countdown.update(5000, false), 0);
    LastGameCountdown cancelled;
    EXPECT_EQ(cancelled.update(5000, true), -1);
    EXPECT_EQ(cancelled.update(6000, false), -1);
    LastGameCountdown early;
    EXPECT_EQ(early.update(2000, true), -1);
    EXPECT_EQ(early.update(5000, false), -1);
}

static void test_last_game_key() {
    using namespace riftwii;
    PlayHistory history;
    history.record("RMCE01", 100);
    history.record("SB4E01", 200);
    EXPECT_EQ(last_game_key(history, true, "RMCE01\n"), "SB4E01");
    EXPECT_EQ(last_game_key(history, true, ""), "SB4E01");
    EXPECT_EQ(last_game_key(history, false, "RMCE01\n"), "RMCE01");
    EXPECT_EQ(last_game_key(history, false, "RMCE01@retro-rewind\r\nSB4E01\n"), "RMCE01@retro-rewind");
    const std::string emulator = "emu-" + std::string(64, 'a');
    EXPECT_EQ(last_game_key(history, false, emulator + "\n"), emulator);
    EXPECT_EQ(last_game_key(history, false, ""), "");
    EXPECT_EQ(last_game_key(history, false, "../RMCE01\n"), "");
    EXPECT_EQ(last_game_key(history, false, "\nRMCE01\n"), "");
    EXPECT_EQ(last_game_key(PlayHistory{}, true, "RMCE01\n"), "");
    EXPECT_EQ(last_game_key(PlayHistory{}, false, "RMCE01"), "RMCE01");
}

static void TestUpdatePackMemory() {
    riftwii::UpdatePackMemory memory;
    constexpr std::size_t kTlsBytes = 33001;
    EXPECT_TRUE(riftwii::update_pack_memory_size(7520256, kTlsBytes, memory));
    // Headers, and a 32nd of the body for a chunked answer's framing.
    EXPECT_EQ(memory.response_bytes, 7520256u + (64u << 10) + 7520256u / 32);
    EXPECT_EQ(memory.tls_offset % 32, 0u);
    EXPECT_TRUE(memory.tls_offset >= memory.response_bytes);
    EXPECT_EQ(memory.total_bytes, memory.tls_offset + kTlsBytes);

    // The TLS region stays aligned even for a body with an odd size.
    EXPECT_TRUE(riftwii::update_pack_memory_size(1, kTlsBytes, memory));
    EXPECT_EQ(memory.tls_offset - memory.response_bytes, 31u);
    EXPECT_TRUE(riftwii::update_pack_memory_size(riftwii::kMaxUpdatePackBytes, 0, memory));
    EXPECT_TRUE(!riftwii::update_pack_memory_size(0, kTlsBytes, memory));
    EXPECT_EQ(memory.total_bytes, 0u);
    EXPECT_TRUE(!riftwii::update_pack_memory_size(riftwii::kMaxUpdatePackBytes + 1, kTlsBytes, memory));
    EXPECT_TRUE(!riftwii::update_pack_memory_size(~0ull, kTlsBytes, memory));
    EXPECT_TRUE(!riftwii::update_pack_memory_size(1, ~std::size_t(0), memory));
    EXPECT_EQ(memory.total_bytes, 0u);
}

static void TestCheatFileChoices() {
    using namespace riftwii;
    const std::string main = "sd:/riftwii/cheats/RMCE01.txt";
    const std::string online = "sd:/riftwii/cheats/RMCE01 online.txt";
    const std::string usb = "usb2:/txtcodes/RMCE01-alt.TXT";
    auto files = sort_cheat_sources("RMCE01", {usb, online, main, main, "sd:/riftwii/cheats/RMCE01.TXT",
        "sd:/codes/RMCP01.txt", "sd:/codes/RMCE01/evil.txt", "sd:/codes/RMCE01../evil.txt"});
    EXPECT_EQ(files.size(), 3u);
    if (files.size() == 3) {
        EXPECT_EQ(files[0], main);
        EXPECT_EQ(files[1], online);
        EXPECT_EQ(files[2], usb);
    }
    EXPECT_TRUE(cheat_file_name("RMCE01", "RMCE01custom.txt"));
    EXPECT_TRUE(cheat_file_name("RMCE01", "RMCE01 online.txt"));
    EXPECT_TRUE(cheat_file_name("RMCE01", "RMCE01-alt.TXT"));
    EXPECT_TRUE(cheat_file_name("HABE", "HABE.txt"));
    for (const char* name : {"RMCE01.txt.bak", "RMCE01.txt/evil.txt", "RMCE01..txt",
                                   "RMCE01\\evil.txt", "RMCE01:evil.txt", "RMCE01\tevil.txt", "RMCE01*.txt"})
        EXPECT_FALSE(cheat_file_name("RMCE01", name));
    EXPECT_FALSE(cheat_file_name("../bad", "../bad.txt"));
    EXPECT_FALSE(cheat_file_name("RMCE01", "RMCE01" + std::string(128, 'a') + ".txt"));
    EXPECT_TRUE(valid_cheat_source("usb:/codes/RMCE01.txt"));
    EXPECT_FALSE(valid_cheat_source("usb0:/codes/RMCE01.txt"));
    EXPECT_FALSE(valid_cheat_source("sd:/other/RMCE01.txt"));
    EXPECT_FALSE(valid_cheat_source("sd:/codes/../RMCE01.txt"));
    EXPECT_FALSE(valid_cheat_source("sd:/codes/RMCE01.txt\n"));
    EXPECT_FALSE(valid_cheat_source("sd://codes/RMCE01.txt"));
    std::vector<std::string> many;
    for (std::size_t i = 0; i < kMaxCheatFiles + 20; ++i)
        many.push_back("sd:/riftwii/cheats/RMCE01-" + std::to_string(i) + ".txt");
    many.push_back(main);
    files = sort_cheat_sources("RMCE01", many);
    EXPECT_EQ(files.size(), kMaxCheatFiles);
    EXPECT_EQ(files.front(), main);
    std::reverse(many.begin(), many.end());
    EXPECT_TRUE(files == sort_cheat_sources("RMCE01", many));

    bool missing = true;
    EXPECT_EQ(resolve_cheat_source("RMCE01", "", {online}, missing), main);
    EXPECT_FALSE(missing);  // unattended starts still use the main file
    EXPECT_EQ(resolve_cheat_source("RMCE01", online, {main, online}, missing), online);
    EXPECT_FALSE(missing);
    EXPECT_EQ(resolve_cheat_source("RMCE01", online, {main, usb}, missing), main);
    EXPECT_TRUE(missing);
    // The main file chosen and deleted: the file that is left is used.
    EXPECT_EQ(resolve_cheat_source("RMCE01", main, {usb}, missing), usb);
    EXPECT_TRUE(missing);
    EXPECT_EQ(resolve_cheat_source("RMCE01", online, {usb}, missing), usb);
    EXPECT_TRUE(missing);
    // Nothing on the card yet (before the first download): the main file.
    EXPECT_EQ(resolve_cheat_source("RMCE01", main, {}, missing), main);
    EXPECT_TRUE(missing);

    LaunchModel game;
    game.game.cheats = true;
    game.game.cheat_source = main;
    game.game.cheat_names = {"Same name", "Main only"};
    game.game.select_cheat_source(online);
    EXPECT_TRUE(game.game.cheat_names.empty());
    game.game.cheat_names = {"Same name", "Online only"};
    LaunchModel profile;
    profile.game.cheat_source = usb;
    profile.game.cheat_names = {"Profile only"};
    LaunchModel restored, restored_profile;
    restored.restore(game.save());
    restored_profile.restore(profile.save());
    EXPECT_EQ(restored.game.cheat_source, online);
    EXPECT_EQ(restored_profile.game.cheat_source, usb);
    EXPECT_EQ(restored_profile.game.cheat_names.count("Profile only"), 1u);
    const std::string fallback = resolve_cheat_source("RMCE01", restored.game.cheat_source, {main}, missing);
    restored.game.select_cheat_source(fallback);
    EXPECT_TRUE(missing);
    EXPECT_EQ(restored.game.cheat_names.count("Main only"), 1u);
    EXPECT_EQ(restored.game.cheat_names.count("Online only"), 0u);
    restored.game.select_cheat_source(online);
    EXPECT_EQ(restored.game.cheat_names.count("Online only"), 1u);
    EXPECT_EQ(restored.game.cheat_names.count("Main only"), 0u);
    EXPECT_EQ(restored_profile.game.cheat_names.count("Online only"), 0u);
    GameSettings bad;
    EXPECT_TRUE(restore_cheat_choice(bad, "cheat_source", "sd:/codes/../RMCE01.txt"));
    EXPECT_TRUE(bad.cheat_source.empty());
    EXPECT_TRUE(restore_cheat_choice(bad, "cheat_pick", main + "\tBad\tname"));
    EXPECT_TRUE(bad.cheat_picks.empty());
}

static void TestCheatCodeEditing() {
    using namespace riftwii;
    const std::string original =
        "\xEF\xBB\xBF" "RMCE01\r\nMario Kart Wii\n\r\n"
        "Same name\r\n  04000000 00000001 \t\r\nKeep this note.\n"
        "04000004 12345678\r\nTemplate: 04000000 XXXXXXXX\r\n\r\n"
        "Same name\n04000008 ABCDEF01\nOther note.\n\n"
        "Version 1.1\r\n\r\nSame name\r\n0400000C 00000003";
    std::string text = original;
    std::string error;
    CheatFile parsed;
    EXPECT_TRUE(parse_cheat_text(text, parsed, error, 0, true));
    EXPECT_EQ(parsed.cheats.size(), 2u);
    if (parsed.cheats.size() == 2) {
        EXPECT_EQ(parsed.cheats[0].code_lines.size(), 2u);
        for (const auto& line : parsed.cheats[0].code_lines)
            EXPECT_EQ(text.substr(line.offset, 17), line.text);
    }
    EXPECT_TRUE(replace_cheat_code_lines(text, "Same name", {"04000000 00000002", "04000004 12345678"}, error, 0));
    std::string expected = original;
    expected.replace(expected.find("04000000 00000001"), 17, "04000000 00000002");
    EXPECT_EQ(text, expected);  // includes BOM, indentation, notes, CRLF and LF
    EXPECT_TRUE(replace_cheat_code_lines(text, "Same name (2)", {"04000008 abcdef02"}, error, 0));
    expected.replace(expected.find("04000008 ABCDEF01"), 17, "04000008 abcdef02");
    EXPECT_EQ(text, expected);
    EXPECT_TRUE(replace_cheat_code_lines(text, "Same name", {"04000000 00000002", "04000004 12345678"}, error, 1));
    EXPECT_EQ(text, expected);  // the shared section is still the first cheat
    EXPECT_TRUE(replace_cheat_code_lines(text, "Same name (3)", {"0400000C FFFFFFFF"}, error, 1));
    expected.replace(expected.find("0400000C 00000003"), 17, "0400000C FFFFFFFF");
    EXPECT_EQ(text, expected);  // final line had no newline
    for (const char* invalid : {"04000000 1234567", "0400000012345678", "04000000 XXXXXXXX",
                                      "04000000 1234567!", "04000000 123456789", "04000000\t12345678"}) {
        EXPECT_FALSE(replace_cheat_code_lines(text, "Same name", {"04000000 00000002", invalid}, error, 0));
        EXPECT_EQ(text, expected);  // validation completes before the first replacement
    }
    EXPECT_FALSE(replace_cheat_code_lines(text, "Same name", {"04000000 00000000"}, error, 0));
    EXPECT_FALSE(replace_cheat_code_lines(text, "Not here", {"04000000 00000000"}, error, 0));
    EXPECT_EQ(text, expected);
    std::string placeholder = "Value\n04000000 XXXXXXXX\n";
    EXPECT_TRUE(replace_cheat_code_lines(placeholder, "Value", {"04000000 00000007"}, error));
    EXPECT_EQ(placeholder, "Value\n04000000 00000007\n");
    placeholder = "Value\r\n04000000 XXXXXXXX\r\n04000004 YYYYYYYY\r\n";
    EXPECT_TRUE(replace_cheat_code_lines(placeholder, "Value", {"04000000 00000007", "04000004 YYYYYYYY"}, error));
    EXPECT_EQ(placeholder, "Value\r\n04000000 00000007\r\n04000004 YYYYYYYY\r\n");
    EXPECT_FALSE(parse_cheat_text("Bad\n04000000 1234567!\n", parsed, error, 0, true));

    // A cheat titled like another's number: every block still has a name
    // of its own, and the name the list shows writes that block.
    const std::string clash = "A\n04000000 00000001\n\nA\n04000004 00000002\n\nA (2)\n04000008 00000003\n";
    EXPECT_TRUE(parse_cheat_text(clash, parsed, error, 0, true));
    EXPECT_EQ(parsed.cheats.size(), 3u);
    if (parsed.cheats.size() == 3) {
        EXPECT_EQ(parsed.cheats[0].name, "A");
        EXPECT_EQ(parsed.cheats[1].name, "A (2)");
        EXPECT_EQ(parsed.cheats[2].name, "A (2) (2)");
        text = clash;
        EXPECT_TRUE(replace_cheat_code_lines(text, parsed.cheats[2].name, {"04000008 00000009"}, error, 0));
        EXPECT_EQ(text, "A\n04000000 00000001\n\nA\n04000004 00000002\n\nA (2)\n04000008 00000009\n");
        text = clash;
        EXPECT_TRUE(replace_cheat_code_lines(text, parsed.cheats[1].name, {"04000004 00000009"}, error, 0));
        EXPECT_EQ(text, "A\n04000000 00000001\n\nA\n04000004 00000009\n\nA (2)\n04000008 00000003\n");
    }
}

int main() {
    TestCheatFileChoices();
    TestCheatCodeEditing();
    TestUpdatePackMemory();
    test_last_game_key();
    test_last_game_countdown();
    TestPlayLogRecord();
    TestReturnPlans();
    TestReturnTo();
    TestHeadlessImageMatch();
    TestHeadlessArguments();
    TestResetRequest();
    TestPinLaunchCios();
    TestRestartRequestSectors();
    TestFriivolutionArguments();
    TestHttp();
    TestReleaseMonthAndHttpDate();
    TestTlsFailureReason();
    TestReleaseAssetObjects();
    TestReleaseMetadataPolicy();
    TestCheats();
    TestCheatRevisions();
    TestLongCheatFiles();
    TestVideo();
    TestVideoModes();
    TestKeepsPictureWidth();
    TestSettings();
    TestPackFolders();
    TestSettingsSdGames();
    TestSettingsUsbGames();
    TestSettingsStartScan();
    TestSettingsMusic();
    TestGameLanguage();
    TestWfc();
    TestWfcNoSsl();
    TestWfcRiftWii();
    TestWfcOldLicense();
    TestCoverArt();
    TestHomeStart();
    TestPlayerActed();
    TestCoverDownloads();
    TestLang();
    TestHistory();
    TestPlayTime();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "extras: all tests passed" << std::endl;
    return 0;
}
