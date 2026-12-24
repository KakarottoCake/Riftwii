// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "packcatalog.hpp"

namespace {
int failures = 0;
std::vector<riftwii::wii::PackFile> files;
std::map<std::string, std::string> contents;
std::vector<std::string> reads;
unsigned enumerations = 0;
unsigned build_listings = 0;
bool usb_drive = false;
bool images_listed = true;  // every virtual SD card could be mounted
// The list an earlier catalog of the same look handed to the listing.
const std::vector<riftwii::wii::PackFile>* earlier_files_given = nullptr;
std::vector<riftwii::wii::CodeBuildFile> builds = {
    {"mod/codes/RMGE01.gct", "mod", "sd:/mod/codes", "sd:/mod/codes/RMGE01.gct", "RMGE01", true}};

void expect(bool condition, const char* message) {
    if (condition) return;
    std::cerr << "FAILED: " << message << '\n';
    ++failures;
}
}

namespace riftwii::wii {
void logf(const char*, ...) {}

std::vector<PackFile> ListPackFiles(std::size_t limit, bool& limited, bool keep_text,
                                    const std::vector<PackFile>* earlier, std::vector<NetworkXmlFolder>* network) {
    expect(limit == 256 && keep_text, "Home's full index is retained with its already-read text");
    expect(network != nullptr, "the folders read whole are kept for the network packs refresh");
    if (network) network->push_back({"sd:/riivolution", {"server.xml"}});
    earlier_files_given = earlier;
    ++enumerations;
    limited = false;
    return files;
}

std::string ReadPackText(const std::string& path) {
    reads.push_back(path);
    return contents[path];
}

std::vector<CodeBuildFile> ListCodeBuilds(bool* complete) {
    ++build_listings;
    if (complete) *complete = images_listed;
    return builds;
}

bool usb_volume_ready() {
    return usb_drive;
}
}

int main() {
    using namespace riftwii::wii;

    files = {{"local.xml", "sd:/riivolution/local.xml", "already read", true},
             {"remote.xml", "sd:/riftwii/riifs/server/remote.xml", "", false}};
    contents[files[1].path] = "remote pack";
    const PackageCatalog first = ReadPackageCatalog();
    expect(first.ready, "a finished snapshot is marked ready");
    expect(reads.size() == 1 && reads[0] == files[1].path, "local XMLs are not opened twice");
    expect(first.files[0].text == "already read" && first.files[1].text == "remote pack",
           "local and network packs keep their exact text");
    expect(first.code_builds.size() == 1 && first.code_builds[0].picked,
           "code mods and hand-picked mods survive the handover");

    reads.clear();
    files = {{"full.xml", "full", std::string(kPackTextCacheBytes - 4, 'x'), true},
             {"large.xml", "large", "", false},
             {"small.xml", "small", "", false}};
    contents["large"] = std::string(20, 'y');
    contents["small"] = "fits";
    const PackageCatalog bounded = ReadPackageCatalog();
    expect(bounded.files.size() == 3, "a full text cache never removes a pack from the list");
    expect(!bounded.files[1].text_cached && bounded.files[1].path == "large",
           "a pack past the memory limit remains available for a fresh read");
    expect(bounded.files[2].text_cached && bounded.files[2].text == "fits",
           "a smaller later pack can fill the remaining cache space");
    std::size_t cached_bytes = 0;
    for (const PackFile& file : bounded.files) cached_bytes += file.text.size();
    expect(cached_bytes == kPackTextCacheBytes, "the retained XML text stays within the memory limit");

    files.clear();
    const PackageCatalog empty = ReadPackageCatalog();
    expect(empty.ready && empty.files.empty(), "an empty card is a known snapshot, not a reason to scan again");
    expect(first.files.size() == 2 && first.files[1].text == "remote pack",
           "a new drive scan cannot mutate a snapshot already handed to the menu");
    expect(enumerations == 3, "each explicit scan reads a fresh catalog");

    // A pack that does not fit must still give Home its badge without a
    // second read; cached text must keep the same game filters too.
    reads.clear();
    files = {{"cached.xml", "cached", "<wiidisc><id game=\"RMG\"/></wiidisc>", true},
             {"oversized.xml", "oversized", "", false}};
    contents["oversized"] = "<wiidisc><id game=\"RMC\"/></wiidisc>" + std::string(kPackTextCacheBytes, ' ');
    riftwii::PackIndex index;
    const PackageCatalog indexed = ReadPackageCatalog(&index);
    expect(index.has_packs("RMGE01") && index.has_packs("RMCE01"),
           "Home indexes both retained and uncached packs");
    expect(reads.size() == 1 && !indexed.files[1].text_cached,
           "indexing a pack beyond the cache limit reads it only once");

    // Match the old full parse's visibility and details, including
    // revision/region filters, invalid packs and packs for every game.
    builds.clear();
    const std::string options = "<options><section name=\"Test\"><option name=\"Mode\">"
                                "<choice name=\"On\"><patch id=\"p\"/></choice></option></section></options>"
                                "<patch id=\"p\"><memory offset=\"0x80004000\" value=\"60000000\"/></patch>";
    const std::vector<std::string> xmls = {
        "<wiidisc version=\"1\"><id game=\"RMG\"/>" + options + "</wiidisc>",
        "<wiidisc version=\"1\"><id game=\"RMC\"/>" + options + "</wiidisc>",
        "<wiidisc version=\"1\"><id game=\"RMG\" revision=\"1\"/>" + options + "</wiidisc>",
        "<wiidisc version=\"1\"><id game=\"RMG\" developer=\"02\"><region type=\"P\"/></id>" + options + "</wiidisc>",
        "<wiidisc version=\"1\">" + options + "</wiidisc>",
        "<wiidisc><id game=\"RMG\"/><broken>",
        "<wiidisc><id game=\"RMC\"/><broken>",
        "<unrelated/>"};
    files.clear();
    for (std::size_t i = 0; i < xmls.size(); ++i) {
        const std::string name = "pack-" + std::to_string(i) + ".xml";
        files.push_back({name, name, xmls[i], true});
    }
    PackageCatalog summarized = ReadPackageCatalog();
    riftwii::DiscIdentity disc;
    disc.id = "RMGE01";
    riftwii::LaunchModel expected, actual;
    for (const PackFile& pack : files) expected.add(pack.file, pack.path, pack.text, &disc);
    AddCatalogPackages(summarized, actual, &disc);
    expect(actual.packages.size() == expected.packages.size(), "summaries preserve the full pack list");
    for (std::size_t i = 0; i < actual.packages.size(); ++i) {
        const auto& got = actual.packages[i];
        const auto& want = expected.packages[i];
        expect(got.file == want.file && got.valid == want.valid && got.for_disc == want.for_disc &&
               got.detail == want.detail, "a summary preserves validity, visibility and the displayed reason");
        if (want.for_disc) {
            expect(got.package.options.size() == want.package.options.size() &&
                   got.package.patches.size() == want.package.patches.size(),
                   "matching and universal packs retain their complete options and patches");
        } else if (want.valid) {
            expect(got.package.options.empty() && got.package.patches.empty(),
                   "an unrelated pack does not build unused options and patches");
        }
    }

    // Even a pack beyond the text limit requires no card access when it
    // belongs to another game. A matching pack still reads its full text.
    summarized.files[1].text.clear();
    summarized.files[1].text_cached = false;
    contents[summarized.files[1].path] = xmls[1];
    reads.clear();
    actual.packages.clear();
    AddCatalogPackages(summarized, actual, &disc);
    expect(reads.empty(), "unrelated packs beyond the text cache do not touch storage");
    disc.id = "RMCE01";
    actual.packages.clear();
    AddCatalogPackages(summarized, actual, &disc);
    expect(reads.size() == 1 && reads[0] == summarized.files[1].path,
           "an uncached pack is read when its own game is selected");

    // The USB drive's part of a look lists every pack again, the SD card's
    // among them: a pack the card's part read and parsed a moment ago is
    // taken from its catalog. The summary is marked here, as nothing else
    // tells a summary taken over from one parsed again.
    files = {{"card.xml", "sd:/riivolution/card.xml", xmls[0], true},
             {"changed.xml", "sd:/riivolution/changed.xml", xmls[1], true},
             {"renamed.xml", "sd:/riivolution/renamed.xml", xmls[0], true},
             {"uncached.xml", "sd:/riivolution/uncached.xml", "", false},
             {"broken.xml", "sd:/riivolution/broken.xml", xmls[6], true}};
    contents["sd:/riivolution/uncached.xml"] = xmls[1];
    earlier_files_given = &files;
    riftwii::PackIndex card_index;
    PackageCatalog card = ReadPackageCatalog(&card_index);
    expect(earlier_files_given == nullptr, "a look's first catalog has no earlier one to take from");
    expect(card.packages.size() == 5, "the card's catalog lists every pack");
    expect(card.network_xmls.size() == 1 && card.network_xmls[0].folder == "sd:/riivolution" &&
               card.network_xmls[0].names == std::vector<std::string>{"server.xml"},
           "the catalog keeps the folders the listing read whole, with their XMLs that name a server");
    for (CatalogPackage& package : card.packages) package.summary.detail = "taken over";
    files[1].text = xmls[0];              // the file changed since
    files[2].file = "apps/renamed.xml";   // the same path under another name
    files.push_back({"drive.xml @ USB", "usb:/riivolution/drive.xml", "", false});
    contents["usb:/riivolution/drive.xml"] = xmls[1];
    reads.clear();
    riftwii::PackIndex both_index, fresh_index;
    const PackageCatalog both = ReadPackageCatalog(&both_index, &card);
    expect(earlier_files_given == &card.files, "the listing is given the earlier catalog's files");
    expect(both.packages.size() == 6 && both.files.size() == 6, "the second catalog lists the card's packs and the drive's");
    expect(both.packages[0].summary.detail == "taken over", "an unchanged pack's summary is taken from the earlier catalog");
    expect(both.packages[1].summary.detail != "taken over", "a pack whose text changed is parsed again");
    expect(both.packages[2].summary.detail != "taken over", "a pack listed under another name is parsed again");
    expect(both.packages[4].summary.detail == "taken over" && !both.packages[4].summary.valid,
           "a pack that does not parse is taken over as it was");
    expect(both.packages[5].summary.detail != "taken over" && both.packages[5].listed,
           "a pack the earlier catalog does not have is parsed");
    // What the index says is the same as with every pack parsed afresh.
    const PackageCatalog fresh = ReadPackageCatalog(&fresh_index);
    expect(both_index.size() == fresh_index.size(), "a taken-over summary adds the same to Home's index");
    for (const char* id : {"RMGE01", "RMCE01", "SMNE01"}) {
        expect(both_index.has_packs(id) == fresh_index.has_packs(id), "the index answers the same for each game");
    }
    expect(both_index.has_packs("RMGE01") && both_index.has_packs("RMCE01") && !both_index.has_packs("SMNE01"),
           "the taken-over packs still mark their games");
    for (std::size_t i = 0; i < both.packages.size() && i < fresh.packages.size(); ++i) {
        expect(both.packages[i].listed == fresh.packages[i].listed &&
               both.packages[i].summary.valid == fresh.packages[i].summary.valid &&
               both.packages[i].summary.package.filter.game == fresh.packages[i].summary.package.filter.game,
               "a taken-over summary lists, validates and filters as a fresh one");
    }

    files = {{"folder.xml", "folder", "<wiidisc version=\"1\" root=\"/MoD/\">" + options + "</wiidisc>", true}};
    builds = {{"auto", "mod", "sd:/mod/codes", "sd:/mod/codes/RMGE01.gct", "RMGE01", false},
              {"picked", "mod", "sd:/mod/codes", "sd:/mod/codes/RMGE01.gct", "RMGE01", true}};
    const PackageCatalog filtered = ReadPackageCatalog();
    expect(filtered.code_builds.size() == 1 && filtered.code_builds[0].picked,
           "folder checks ignore case and retain a code build chosen by hand");

    // Riivolution's codes.xml has no game ID and reads the cheats in
    // sd:/codes. Those files are no code builds, so a game that only has a
    // cheat file there isn't a modded one on Home; a real code build is.
    files = {{"codes.xml", "sd:/riivolution/codes.xml",
              "<wiidisc version=\"1\"><options><section name=\"Cheats\"><option name=\"Ocarina\"><choice name=\"On\">"
              "<patch id=\"codes\"/></choice></option></section></options><patch id=\"codes\">"
              "<memory offset=\"0x800028B8\" valuefile=\"/codes/{$__gameid}{$__region}{$__maker}.gct\"/></patch></wiidisc>",
              true}};
    builds = {{"codes/GHQP7D.gct", "codes", "sd:/codes", "sd:/codes/GHQP7D.gct", "GHQP7D", false},
              {"projectplus/RSBE01.gct", "projectplus", "sd:/projectplus", "sd:/projectplus/RSBE01.gct", "RSBE01", false}};
    riftwii::PackIndex cheats_index;
    const PackageCatalog cheats = ReadPackageCatalog(&cheats_index);
    expect(cheats.code_builds.size() == 1 && cheats.code_builds[0].game_id == "RSBE01",
           "a cheat file codes.xml reads is not listed as a code build");
    expect(!cheats_index.has_packs("GHQP7D"), "a cheat file codes.xml reads does not mark its game as modded");
    expect(cheats_index.has_packs("RSBE01"), "a code build in its own folder still marks its game");

    // The USB drive's part takes the code builds the card's part listed, as
    // they were before packs left any out, when no USB drive was mounted for
    // either part: only a drive could add a virtual SD card holding one.
    files = {{"card.xml", "sd:/riivolution/card.xml", "<wiidisc version=\"1\" root=\"/mod/\">" + options + "</wiidisc>", true}};
    builds = {{"mod/codes/RMGE01.gct", "mod", "sd:/mod/codes", "sd:/mod/codes/RMGE01.gct", "RMGE01", false},
              {"rex_/RSBE01.GCT", "rex_", "vsd:/rex_", "vsd:/rex_/RSBE01.GCT", "RSBE01", false}};
    usb_drive = false;
    build_listings = 0;
    const PackageCatalog card_part = ReadPackageCatalog();
    expect(build_listings == 1 && card_part.code_builds.size() == 1, "the card's part lists the builds and a pack's folder leaves one out");
    expect(card_part.found_code_builds.size() == 2 && card_part.builds_reusable,
           "the card's part keeps the builds as listed, before packs left any out");
    files.push_back({"other.xml", "sd:/riftwii/riifs/server/other.xml", "<wiidisc><id game=\"RMC\"/></wiidisc>", true});
    files[0].text = "<wiidisc><id game=\"RMC\"/></wiidisc>";  // the pack no longer reads sd:/mod
    riftwii::PackIndex reused_index;
    const PackageCatalog reused = ReadPackageCatalog(&reused_index, &card_part);
    expect(build_listings == 1, "with no USB drive the second part does not list the builds again");
    expect(reused.code_builds.size() == 2, "the packs of the second part decide which builds are left out");
    expect(reused.found_code_builds.empty(), "only a look's first catalog keeps the found builds");
    expect(reused_index.has_packs("RMGE01") && reused_index.has_packs("RSBE01"), "the reused builds mark their games");

    usb_drive = true;
    ReadPackageCatalog(nullptr, &card_part);
    expect(build_listings == 2, "a USB drive mounted since the card's part means a fresh list");
    const PackageCatalog card_with_drive = ReadPackageCatalog();
    expect(build_listings == 3 && !card_with_drive.builds_reusable, "the card's part notes a USB drive mounted then");
    usb_drive = false;
    ReadPackageCatalog(nullptr, &card_with_drive);
    expect(build_listings == 4, "a USB drive mounted for the card's part means a fresh list");
    PackageCatalog unfinished = card_part;
    unfinished.ready = false;
    ReadPackageCatalog(nullptr, &unfinished);
    expect(build_listings == 5, "an unfinished earlier catalog is not taken from");
    PackageCatalog released = card_part;
    std::vector<CodeBuildFile>().swap(released.found_code_builds);
    released.builds_reusable = false;
    const PackageCatalog after_release = ReadPackageCatalog(nullptr, &released);
    expect(build_listings == 6 && after_release.code_builds.size() == 2,
           "a catalog that let go of its found builds is listed afresh, not taken as having none");
    // A virtual SD card that would not mount for the card's part: its builds
    // may be found once it does, so the USB drive's part looks again. A
    // complete listing that found nothing is still taken over.
    images_listed = false;
    const PackageCatalog incomplete = ReadPackageCatalog();
    expect(build_listings == 7 && !incomplete.builds_reusable, "a listing that missed a virtual SD card is not reusable");
    images_listed = true;
    ReadPackageCatalog(nullptr, &incomplete);
    expect(build_listings == 8, "after a missed virtual SD card the USB drive's part lists again");
    builds.clear();
    const PackageCatalog none_found = ReadPackageCatalog();
    expect(none_found.builds_reusable && none_found.found_code_builds.empty(),
           "a complete listing that found no builds is reusable");
    ReadPackageCatalog(nullptr, &none_found);
    expect(build_listings == 9, "and the USB drive's part takes the empty list over");
    return failures == 0 ? 0 : 1;
}
