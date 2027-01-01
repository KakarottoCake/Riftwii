// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

// The player's own menu music (settings.txt music_file): one song, a
// playlist, or a whole folder played in a shuffled order. The songs are
// the kinds other Wii loaders' music players take: Ogg Vorbis (.ogg) and
// MP3 (.mp3), and a playlist is an .m3u (or .m3u8) list of them, one path
// a line, as a PC's music player writes it.
namespace riftwii {

enum class MusicFormat { None, Ogg, Mp3 };

// Most songs read from one folder (and its folders) or one playlist: each
// is a path kept in memory, and the menu walks the list.
constexpr std::size_t kMaxMusicSongs = 1000;
// How many folders down a folder's songs are looked for: "Music" finds
// "Music/Artist/Album/song.mp3", and no deeper.
constexpr unsigned kMaxMusicDepth = 3;
// Playlists larger than this are rejected whole on either device.
constexpr std::size_t kMaxMusicPlaylistBytes = 256 * 1024;

// Reads an open SD playlist through EOF without keeping a partial file.
// The caller closes the file. False on a read error or an oversized file.
bool music_read_playlist(std::FILE* file, std::string& text);

// The format by the name's extension, any case; None for anything else.
MusicFormat music_format(const std::string& name);

// What became of one song.
enum class MusicTry {
    Playing,
    SongFailed,     // this song can't be played; another one may
    Mp3Unavailable  // the MP3 decoder can't be used, so no MP3 can be played now
};

// One look through a list for a song that plays, done in batches.
struct MusicScan {
    std::size_t remaining = 0;  // songs this scan has not come to yet
    // The MP3 decoder could not be used, so this scan skips its other MP3s.
    // Only for this scan: the next one asks for the decoder again.
    bool mp3_unavailable = false;
};

// Starts a new scan of `song_count` songs, with nothing remembered from the
// last one.
void music_begin_scan(MusicScan& scan, std::size_t song_count);

// Tries at most eight songs, from songs[song_at] on and round to the start,
// so one menu service call is not held up by a long list of failing songs.
// `play` reads a song and starts it. An MP3 skipped because the decoder is
// unavailable is not read and does not count as one of the eight. True once
// a song plays: song_at is that song and the scan is over. False with
// scan.remaining > 0 means try another batch.
using MusicPlayer = std::function<MusicTry(const std::string& song)>;
bool music_try_song_batch(MusicScan& scan, const std::vector<std::string>& songs, std::size_t& song_at,
                          const MusicPlayer& play);
// An .m3u or .m3u8 playlist, by the name's extension.
bool music_is_playlist(const std::string& name);
// A folder pick ends in '/' ("sd:/music/"), so it is told from a file
// without looking at the card.
bool music_choice_is_folder(const std::string& choice);
// What settings.txt's music_file may say: "" (RiftWii's own music), or an
// "sd:/" or "usb:/" path to a song, a playlist or a folder ending in '/',
// with no ".." in it.
bool music_choice_valid(const std::string& choice);
// The name a choice shows in Settings: the file's, or the folder's
// ("sd:/music/" is "music", "usb:/" is "usb:").
std::string music_choice_name(const std::string& choice);

// The songs a playlist names, in its order. `playlist_path` is where the
// playlist is ("usb:/lists/car.m3u"); a line's path is read as a PC wrote
// it: '\' becomes '/', a drive ("E:") or a leading '/' means the top of
// the playlist's own device, and anything else is next to the playlist.
// Lines starting with '#' (#EXTM3U, #EXTINF) and lines that are not .ogg
// or .mp3 are skipped, as are paths that climb out with "..".
std::vector<std::string> music_playlist_songs(const std::string& text, const std::string& playlist_path,
                                              std::size_t max_songs = kMaxMusicSongs);

struct MusicFolderEntry {
    std::string name;
    bool is_directory = false;
};
// Lists one folder ("sd:/music"); false when it cannot be read.
using MusicFolderLister = std::function<bool(const std::string& folder, std::vector<MusicFolderEntry>& out)>;
// Every .ogg and .mp3 in `folder` ("sd:/music/") and its folders down to
// `max_depth`, sorted by path. Names starting with '.' are left out (a
// Mac's "._song.mp3" next to each song, its hidden folders).
std::vector<std::string> music_folder_songs(const std::string& folder, const MusicFolderLister& list,
                                            unsigned max_depth = kMaxMusicDepth,
                                            std::size_t max_songs = kMaxMusicSongs);

// Shuffles `songs` in place from `seed`. With more than one song, the
// first is never `not_first`, so a new round does not start with the
// song the last one ended on.
void music_shuffle(std::vector<std::string>& songs, std::uint32_t seed, const std::string& not_first = "");

}  // namespace riftwii
