# Games on a PC's network share

RiftWii lists Wii ISO, WBFS and RVZ files on SMB shares and NFSv4.0
exports alongside the SD and USB games on Home. Network games use the
same game-ID cover cache and carry a network marker (NET in English).
The shelf names their source as Network share.

When `sd:/riftwii/shares.txt` exists, Home starts the share scan on the
network's background worker after the drive scan. Home keeps answering
buttons while it runs; results join the list when it finishes. Without
that file no share scan and no connection to a share is started (Home's
other downloads, such as the update check, still use the network when
they are on). Looking for
games again also scans shares again. Removing the file clears the
network tiles on the next scan. Choose All games to see games without
mods; the Wii and GameCube views include their respective network games.
The existing Games from setting still restricts Home to its chosen source.

Picking a network game opens its game page with its cover. A Wii ISO,
WBFS or RVZ plays from the share: Play reads its headers over the
network, makes it the selected game and leaves the menu, and the game
starts as any other (see "Playing a game from a share" below). A game
that cannot play shows its reason and no Play button: GameCube RVZ games
are listed but cannot start from shares yet, and GameCube ISO and WBFS
files are not listed at all. If the file now holds another game (its
game ID changed) or its RVZ checks give a different answer than when
Home listed it, Play stops and asks for a restart, so Home reads it
again; a file replaced by another copy of the same game passes. A failure
to open the game stays
on the game page. A
network game starts without mod packs for now.

## Set up a share in RiftWii

Open **Settings > Drives > Network shares**. Choose **Add share**, or choose
an existing share and then **Edit** or **Remove**. Each share is shown by its
safe label, without its password.

On Add share or Edit share:

- **Kind** switches between SMB (Windows, Samba or a NAS) and NFSv4.0.
- **Server** takes the server's IP address or name, without a protocol or port.
- **Share and folder** takes a path such as `Games/wbfs`. For NFS, enter the
  path visible from the server's NFSv4 root.
- **User name** and **Password** apply to SMB. Leave both empty for guest
  access. Each takes at most 31 ASCII characters. Passwords stay masked,
  including while editing. NFS uses no login; switching to NFS and back
  to SMB keeps the user name and password you entered.
- The keyboard's **Shift** switches letter case; **Symbols** switches to
  punctuation. Both stay set until pressed again. A USB keyboard works too.
- **Test connection** checks the entered details without saving, opens the
  folder and counts the games it can read. It runs on the network worker;
  the menu continues drawing and **Stop** cancels the test. A busy worker
  asks you to retry shortly. A refusal explains whether to check the login,
  share name, folder permissions or server connection; `session.log` has
  further details, without the password.
- **Save** writes `sd:/riftwii/shares.txt` and queues another share scan when
  you return to Home. Removing a share also queues a scan. **B** leaves an
  editor without saving.

Type normal characters in these fields: RiftWii adds the percent escapes
for you. Invalid fields are refused before saving or testing. The limits
below still apply. Saving replaces only that share's address; removing it
removes only its line. Other lines, comments, spacing and line endings are
kept. Saves use a temporary file and a backup so a failed write leaves the
old settings readable. The menu refuses to overwrite a file changed since
it opened. Passwords are stored as plain text on the SD card; keep it private.

## Edit the file on a computer

You can also edit the same settings on a computer.

Put one address per line in `sd:/riftwii/shares.txt`:

```text
# A Windows or Samba share, optionally starting in a folder
smb://player:password@192.168.1.20/Games/wbfs
smb://player@desktop/Games
smb://desktop/Public

# The path from the NFSv4 server's root, including the export and folder
nfs://192.168.1.20/export/games/wbfs
```

Blank lines and lines starting with `#` are ignored. Leading and trailing
space around a line is ignored. A bad line is skipped and its line number
and a short reason are logged; the line itself is never logged.

Use percent escapes for special characters in a user name, password,
share or path: `%20` is a space, `%40` is `@`, and `%25` is `%`. In a
user name or password `%3A` is `:`; a share or folder name can't contain
a colon at all, escaped or not. A literal `@` separates credentials from
the host, and a literal `:` separates the user from the password. `smb://user:@host/share` gives an
empty password. A host is a dotted IPv4 address or DNS name. Ports are
fixed at 445 for SMB and 2049 for NFS; IPv6 and port suffixes are not read.

Keep `shares.txt` private: it holds the password as plain text. RiftWii
logs an SMB share as `smb://user@host/share`, with escaped names and no
password or configured folder. An NFS log label contains only its host.
The settings file is not added to problem reports.

## Servers

- **Windows and Samba:** use an account with read access to the share.
  Modern Windows normally disables guest access. The pinned usmb2 client
  uses NTLMv2 and negotiates the SMB 3.0 dialect of the SMB2 protocol
  family. Servers that require encryption are unsupported, and so is a
  server advertising only SMB 2.0/2.1. User names
  and passwords are limited to 31 ASCII bytes each. Domain authentication
  and non-ASCII credentials are not supported in this pass.
- **macOS:** turn on SMB in the File Sharing options and tick the account
  under Windows File Sharing there; without the tick a right password is
  refused too. macOS is stricter about the login message than Samba:
  `vendor-usmb2/ntlm.c` was changed to send its flags in the right place
  and the time the Mac gave.
  A refused login's error code from the server is in `session.log`.
- **SMB signing** (Windows 11 Pro, Enterprise and Education since 24H2
  require it, issue #715): the menu signs every request and checks every
  reply's signature whenever the server requires signing, with SMB 3.0's
  AES-CMAC ([MS-SMB2] 3.1.4.1). The key comes from the NTLMv2 login's
  session key, with key exchange when the server asks for it ([MS-NLMP]
  3.1.5.1.2), through SMB 3.0's key derivation (3.1.4.2:
  SP 800-108 with HMAC-SHA256, label `SMB2AESCMAC`, context `SmbSign`).
  A server that doesn't require signing gets the same unsigned exchange
  as before. A reply with a wrong or missing signature closes the
  connection and says so in the log; an unsigned *error* reply on a
  signed session is reported as that, with its status. A guest or
  anonymous login has no key: Samba lets it on unsigned, while Windows
  refuses it. Only LOGON_FAILURE after a guest login gets the signing
  diagnostic (the server requires signing and needs a user name and
  password). ACCESS_DENIED at TREE_CONNECT after such a login may be the
  share's permissions as well as the missing signature, so it stays the
  "access denied" result and its error names both causes; any other
  status (a wrong share name, say) gets its ordinary error. A session that asks for encryption
  (`ENCRYPT_DATA` in the SESSION_SETUP reply) is refused with a clear
  message. The limits, so that nothing here is read as more than it is:
  - Whether signing is required comes from the SecurityMode of the
    NEGOTIATE reply, which is itself unsigned, so a party that can alter
    that one reply can make the menu not sign (and accept unsigned
    replies). usmb2 offers only the 3.0 dialect, so there is no 3.1.1
    pre-authentication integrity hash to protect the negotiation; the
    client negotiates SMB 3.0 only (so a server that speaks only 3.0.2
    cannot be used), and refuses signing with any reply dialect other than
    3.0 (0x0300); 3.0.2 (0x0302) shares the key derivation and is
    accepted only defensively.
  - Replies are matched to their request by the command and the
    MessageId the client checks in its frame reader, and by the
    signature once the session is signed; there is no separate table of
    outstanding requests, and an interim STATUS_PENDING reply (never
    signed, [MS-SMB2] 3.3.4.2) is skipped without a check.
  - The signature is checked on the final SESSION_SETUP reply and on
    every reply after it; the earlier NEGOTIATE and SESSION_SETUP
    replies of the login are not covered by it.
  - The random key of the key exchange comes from the TLS entropy pool on
    the Wii (started by the
    first take when the menu hasn't started it, as in a test build's
    autorun). The Wii has no random source of its own: the pool is
    seeded from the card's seed file (`sd:/riftwii/seed.bin`, renewed at
    every take, or tried again a minute after a renewal that had to keep
    the files as they were; 32 bytes of seed, plus a 4-byte `RWQ1` mark only when
    the pool that wrote it had a source nobody outside the Wii could
    guess, so an unmarked file, an old one or one made from the clock
    and the console's ID alone, is stirred in but doesn't count as a
    source; a refresh is written to `seed.new`, re-read and renamed
    over; the start takes the best whole seed of `seed.bin`, `seed.tmp`,
    `seed.new` and `seed.alt` (the second staging name, used while `seed.new` is unreadable and no whole marked seed exists, so that file is never written into or removed before then), a marked one before an unmarked one, and a marked or
    unreadable file is never overwritten or deleted before a whole marked
    one has been written and re-read; an unreadable `seed.tmp`, `seed.new` or `seed.alt` is removed once `seed.bin` is a whole marked seed, and until then keeps unmarked refreshes from replacing anything), the console's
    network connections and paired Wii Remotes (the two settings that
    count as sources), its nickname (stirred in, but guessable, so not a
    source), its ID and the clock, and stirred with the Wii Remotes'
    input while the menu runs. When neither a marked seed file nor a
    saved network connection or paired remote could be read, so that only
    the clock, the ID and perhaps the nickname went in (the answer holds
    until RiftWii restarts), the login fails with "there were no random
    numbers for the SMB login's key exchange" rather than send a key that
    could be guessed.
  - The limit of those sources, accepted for now: they keep the key from
    a stranger elsewhere, not from someone close by. The paired Wii
    Remotes are known by their Bluetooth addresses, which go out over the
    air, and anyone on the same Wi-Fi knows the key in its network
    connection. Someone already on the share's network who also learns
    these, and the clock to within seconds, could work out the key
    exchange's random key, then the session key and the signing key.
    The seed file only helps once a pool seeded this way has written it.
    The `RWQ1` mark is new with this change, so no earlier RiftWii
    release wrote a marked seed file. Going back to an older release
    rewrites the seed file as 32 bytes, which drops the mark: the next start
    of this one still mixes the seed in, but counts it as a source only once
    a boot with a Wii Remote or console source has written a marked one
    again.
  The code is `src/net/smbsign.cpp` (AES-CMAC, HMAC-SHA256,
  the key derivation) and `src/net/netshare_ntlm.c` (the session key),
  used by `netshare_client.cpp`'s exchange. Signing stays outside usmb2.
  **Playing** a game from such a server works too: the menu hands the
  signing key over with the connection, and the loader puts two things in
  the runtime's data area in MEM2, only for a signing share: the CMAC's
  table, round keys and subkeys, built once (1,280 bytes), and the code
  that signs and checks (`runtime/rtsign.c` with the CMAC of
  `runtime/rtaes.c`, its own position-independent blob
  `riftwii_sign.bin`, 1,440 bytes). The RVZ runtime in MEM1
  (`runtime/rtnet.c`) only calls it: once for each READ it builds, which
  it signs, and once for each piece of a reply that lands, before it is
  counted. A game built with a 2009 or later SDK maps MEM2 for data
  only (New Super Mario Bros. Wii stopped at its first read), so before
  each signed READ the runtime reads the IBATs back (BATs 4 to 7 only
  when HID4's SBE bit, which they need, is set). When a valid one maps
  the code, nothing changes: Resident Evil 4's older SDK maps MEM2's top,
  where the code is in that launch, with IBAT7. When none does, IBAT4 or
  IBAT7 gets DBAT4's or DBAT7's mapping, whichever maps the code, if that
  IBAT is off, as the older SDKs set it. When nothing can map it, the
  READ is not sent and fails as on a broken connection, so the game gets
  a read error instead of crashing, and the runtime's state keeps the
  reason (`net.status` = `RTNET_ERR_SIGN_CODE`). The header goes into the
  reply's CMAC with its signature field zeroed, then the bytes before the
  data, the data and the tail, and the signature is checked as the last
  byte comes in. **The data reaches the game's buffer before that
  check**: it is received straight into place as it arrives, and only the
  reply's last byte completes the signature. A reply that fails the check
  fails its READ and breaks the game's connection (every later read fails
  too), so the game never gets a success for those bytes, but the buffer
  may hold them. Every final reply must be signed, an error reply
  included (MS-SMB2 3.2.5.1.3): a signed error is checked like any other
  reply (an async-header final reply too), all of it, and its status is
  given out only once the signature has checked; an unsigned one breaks
  the connection as a bad signature rather than being trusted for its
  status. Only interim replies (STATUS_PENDING with the async flag) are
  skipped unchecked; a synchronous STATUS_PENDING is a final reply and
  must be signed. A read-ahead is never
  dropped part-way through its reply (it completes, or the connection
  breaks), a READ is never sent while an earlier reply is still coming in
  (the read and the read-ahead share the one connection in turn; the host
  build of `rtnet_begin_read` refuses such a READ, so the tests would
  catch a change that broke it), and every request, a re-sent one too, is
  signed afresh, so no byte goes around the CMAC. A server that doesn't require signing gets
  the same READs as before, and the RVZ runtime in MEM1 is about 540
  bytes larger for the two calls, the IBAT check and the signed error
  replies taken whole.
  What counts is whether the session signs, not what the server
  announced: a server that announces required signing but lets a guest
  read unsigned (Samba can) also lets that guest play, as the guest has
  no key to sign with and the server chose to allow it. Once a session
  of a Play has signed, an unsigned one is refused for the rest of that
  Play, before anything of the image is read over it, whichever cIOS
  slot is tried next.
  The same goes for one that a signing check stopped (a wrong or missing
  signature, say), but not for a refusal over encryption alone or for a
  guest login the server refused.
- **Linux knfsd:** export through NFSv4.0 with `insecure`, because the Wii
  connects from an unprivileged port. The export must grant read and
  directory-search access to user/group 65534. The client uses AUTH_SYS
  and anonymous read state; no Kerberos, lease or locking service is used.
  Use the path visible from the server's NFSv4 root, which can differ from
  the Linux filesystem path when `fsid=0` is configured.
- **Windows NFS server:** its NFSv4 support is 4.1, which this NFSv4.0
  client does not speak. Use SMB instead.

## Playing a game from a share

The runtime in the game serves an RVZ's reads itself, already decrypted,
so it only needs the file's bytes. An ISO or WBFS is played the same way:
the loader treats it as an RVZ with one group per 32 KiB cluster of the
game partition, stored as on the disc (`RvzImage::open_disc` in
`src/fs/rvz.cpp`). Each cluster is fetched whole and its 31 KiB of data
decrypted by the runtime with the partition's title key
(`runtime/rtaes.c`, an AES-128 decryptor whose tables are built in the
space an RVZ's decoder would use). At Play the title key is unwrapped,
trying three ways in turn: IOS (its ES_Decrypt call, so the common key
never leaves it), then the common key in this Wii's OTP memory, then the
one in BootMii's `sd:/keys.bin`. Each way's key must decrypt the game
partition to its own game ID before it is used. `session.log` names the
way that worked and why each other one failed, and when none worked, the
reason it gives for the failed Play is the most telling one (a key that
unwrapped but did not decrypt the game, rather than a way that had no
key); the game page itself shows its general "could not be read from the
network share" message, which points to `session.log`. ISO and WBFS games
whose ticket names the Korean common key (or the vWii's) cannot play from
a share: none of the three ways unwraps them. RVZ files are not affected,
as they are stored already decrypted.

A WBFS's clusters are found through its block table; a block a WBFS
dropped reads as zeros, in the loader as in the game, as a game never
reads one. An ISO holds every cluster, so one that ends before its game
partition's data does (an unfinished download or copy) is refused at Play
rather than played with zeros where its data should be.

A network game goes the way of an RVZ on the SD card, with its file read
over the network instead of from a drive:

1. Play opens the file (`open_share_game` in `wii/storage/usbcatalog.cpp`)
   and reads its headers and what `check_rvz` says about it.
2. The launch writes the RVZ's stub and group table to `sd:/riftwii/rvz/`,
   reloads into d2x and reconnects after the reload. The loader reads the
   disc's partition headers and the apploader reads the game's program
   over this connection.
3. The network is stopped for every launch (`NetStopForLaunch`), which
   takes that connection with it. `rvz_resident_options` then starts the
   network again, reconnects the loader's connection for the apploader,
   and opens a second connection for the game. `netshare::Client::hand_off`
   opens the file on it and gives up its socket without closing it,
   together with the IDs the next request must carry (SMB2's message,
   session and tree IDs and the file ID; NFS's next XID, the AUTH_SYS user
   and the file handle).
4. The runtime gets that socket and its own handle to IOS's
   `/dev/net/ip/top`. Just before the game starts, the loader closes its own
   connection (`close_share_reads`).
5. In the game, each group of the RVZ the game needs is read in READ
   requests of at most 64 KiB each, or less when an SMB server's
   MaxReadSize (from its NEGOTIATE reply, carried in the hand-off) is
   smaller. A bigger group takes several. A server that sends less than
   asked, but at least one 512-byte sector, gets another READ for the
   rest; a reply shorter than a sector fails the read and the connection,
   as no progress was made. They are sent and received asynchronously
   from the IPC
   interrupt as the card's reads are (`runtime/rtnet.c`,
   `rt_rvz_net_fetch` in `runtime/resident/rt_hook.c`). The group table
   still comes from the SD card.

The last decoded group stays in memory: reading 2 KiB and then the next
2 KiB inside that group costs one fetch and one decode in total. Network
images also retain six independently replaceable ranges of stored bytes,
using the least recently used range first when the cache fills. ISO/WBFS
uses six 64 KiB slots (384 KiB total); the decoded buffer stays 31 KiB.
Returning to any retained encrypted cluster costs another decryption but
no network transfer. RVZ slots are sized from the image's compressed and
raw groups, up to 64 KiB each; images needing a larger slot keep one.
Local images keep their existing buffer sizes.

Adjacent compressed or encrypted groups covered by a demanded read can
share a network READ. Batching stops at the slot size, server limit,
group-table sector boundary, missing WBFS block or break in file offsets.
No group already cached is fetched again, including inside a batch.

Up to four streams keep separate read histories, so alternating videos
do not look like repeated seeks. After two successful forward
continuations, the runtime predicts the next read. Contiguous reads can
change size; reads separated by gaps must repeat their stride before
speculation starts. Learning a stride is bounded to eight decoded groups.
A seek starts cold without erasing other streams. Reads with gaps fetch only the clusters covering the next predicted
read. Fetching never crosses
a file end, missing WBFS block, break in file offsets or the held table
sector. No table sector is loaded speculatively.

There is still only one network READ in flight. During speculation, reads
served by the decoded group or retained stored bytes finish at once. Reads
needing the socket or another table sector wait for that exchange. Reads
fully replaced by the pack do not train network streams. Predictions skip
fully replaced groups when at most eight table pieces cover the group; more
fragmented groups keep the ordinary prediction path. The same ten-second
limit and short-reply handling apply. A failed speculative fetch leaves the
decoded group usable; a broken connection stays broken, and later reads
needing it fail as with a pulled card. Partial bytes never become reusable
cached data.
Slots are invalidated before IOS writes into them. When another slot is
available, the next READ is sent before AES or decoding starts, with the
source slot protected until the CPU finishes.

Test builds keep READ, received-byte, read-ahead, cache-hit, discarded-group
and network-wait counters in `rt_rvz_state` (`net_test_*` in
`runtime/resident/rt_hook.h`). `boot.log` reports that state's address in
the line ending `state at 0x...`. Counters wrap at 32 bits; wait time uses
60,750,000 ticks per second and excludes background time before a game
read waits. Release builds omit these counters and their updates.

For a measurement window, pause execution with no READ in flight and
record the counter baselines. Resume, then sample after the desired
interval and subtract the baselines. A baseline taken during a READ is
inconsistent: that READ's count is already in the baseline, while its
remaining received bytes and waiting time land in the delta.

The refetch counter and its bitmap/reset fields were removed because the
counter could not be verified against Wii results. Use received bytes
alongside the game's requested bytes to measure network traffic. Repeated
playback can legitimately download the same bytes again.

For this TEST layout, add these offsets to the logged state address and
read big-endian 32-bit words. Rebuild the loader and runtime together when
changing their layout.

| Counter | Offset |
| --- | ---: |
| `net_test_reads` | `0x218` |
| `net_test_bytes` | `0x21C` |
| `net_test_ahead_reads` | `0x220` |
| `net_test_ahead_hits` | `0x224` |
| `net_test_ahead_misses` | `0x228` |
| `net_test_wait_ticks` | `0x22C` |
| `net_test_wait_start` | `0x230` |
| `net_test_waiting` | `0x234` |

The remaining counters keep their offsets. The former fields at `0x238`
through `0x240` are no longer measurement controls; do not write to them.

Things to know:

- The game's connection is opened once. If the server closes it, the
  game's next read fails, as a pulled-out card would. Each network READ
  has a ten-second limit, including sending the request and receiving its
  whole reply. If the share stops answering (a PC going to sleep, Wi-Fi
  dropping out), the read ends with the game's normal disc-read error.
  Later reads that need the connection also fail; it is not reconnected
  during play.
- A game that starts or resets the Wii's network itself (online play,
  WiiConnect24) may close the connection.
- The share must be reachable at the speed the game reads: wired or
  strong Wi-Fi to a nearby PC.
- Each network game takes the console's sockets for itself: two while it
  loads, one while it runs.

## What the scan reads

The configured folder and its immediate subfolders are scanned. For
example, point at `wbfs` to find `wbfs/<Title> [ID6]/game.wbfs`, or point
directly at a folder of loose images. The scanner does not automatically
look for another `wbfs` folder below an arbitrary share root.

The common Wii disc-header parser supplies the ID6 and title, rather than
guessing them from the filename. WBFS uses the first disc-info record and
the existing USB WBFS layout parser. RVZ uses ranged reads of the
uncompressed headers and partition table, checks their SHA-1 hashes and
uses the embedded disc header. Discovery does not download or decompress
the whole image. The same RVZ support checks as local games retain
supported, at-your-own-risk and refused verdicts with their reasons.
Unsupported compression and large chunks still appear in Home so the
game page can explain the refusal. At-your-own-risk reasons are shown
before Play and must be accepted. Damaged or unreadable headers
are skipped with a log explanation. Split WBFS sets (`.wbfs` plus `.wbf1`,
etc.) are skipped, including the primary file. Non-Wii ISO/WBFS images
are skipped. NFS special files and SMB directory entries marked as
links are skipped.

Limits:

- 64 KiB of settings, 32 shares, 2048 bytes per encoded address.
- A decoded path has at most 768 bytes, 32 components, and 255 bytes per
  name. Empty components, `.`, `..`, control characters, backslashes and
  colons in a name are refused.
- The full SMB path inside a share (configured folder plus relative
  path) has the same 768-byte limit. Its request/authentication buffer is
  configured to 4096 bytes. NFS also checks that the encoded request fits
  its 1024-byte buffer, so very deep paths can fail below the byte limit.
- 4096 entries per folder, 16384 entries examined per share scan,
  2048 games per share and across the Wii's saved results. Duplicate names
  or malformed listings fail that folder. Only one subfolder level is read.
- File sizes and read offsets are 64-bit. Reads use at most 32 KiB per
  request. Connections and protocol exchanges have a ten-second deadline;
  repeated interim replies and empty directory pages are bounded too.
- Four clients can be connected at once. Each client belongs to one
  thread. Share operations are read-only; no server files are changed.
- Don't change a game's image on the server while it is being played. The
  file is checked again when the game's own connection opens it, not after
  that, and the open lets others write to it. A signature shows that the
  server sent the data, not that the image is still the same one.
- NFS file handles are at most 64 bytes. RPC replies use one record
  fragment and the requested TYPE, SIZE and TIME_MODIFY attributes.

## Test commands and reusable code

Build with `make -f Makefile.wii TEST=1`. Put `netshares` on a line in
`sd:/riftwii/autorun.txt`, and provide `riftwii/titles-en.txt` on the same
test card. The command starts a background scan, waits, and writes the
safe share label, relative path, byte size, format, ID6 and title of each
game to `autorun.log`. Dolphin forwards these sockets to the host PC;
use the PC's LAN address rather than assuming a Wii loopback address.

`netshare <address> <path> [cios]` picks one game from a share as the game,
as `sd` does for one on the card (the path's ending, `.iso`, `.wbfs` or
`.rvz`, names its format); follow it with `launch`. The address is
written as in `shares.txt`, and the path is relative to its folder (no
spaces). The line is logged without its address.

A local test server: Samba and the kernel NFS server in WSL (Ubuntu), one
read-only folder shared by both, a Samba user (`server signing =
mandatory` checks the signing, the menu's and the game's; `disabled`
checks the unsigned exchange), and an export with `ro,insecure,all_squash`. Dolphin reaches
WSL at its own address (`ip -4 addr show eth0` inside WSL), not
`localhost`, where Windows' own SMB server answers on port 445. Newer
Super Mario Bros. Wii reached its title demo this way in Dolphin's d2x
build over both SMB and NFS, started from Home and from autorun.

`include/riftwii/netshare.hpp` owns address parsing, the small `Share`
interface and discovery. `netshare_client.hpp` owns the real client and
transport interface. Wii callers can use `NetShareTransport()`. Connect
before discovery, and disconnect before an IOS reload. All paths passed
to `Share` operations are relative to the configured folder. A returned
`Game` retains the private connection settings for the launch side;
print only `game.share.label()`.

Home keeps the discovered games in memory rather than adding them to
`homelist.txt`. Its saved tile order uses a hash of the share label,
configured folder and relative path, so two copies remain distinct and
the order file contains no connection settings. Password changes do not
move a tile.

`StartNetShareScan()` starts work only on the existing network worker.
Wait until `NetSharesBusy()` is false, then call `TakeNetShareGames()` once.
It joins the worker and returns the game list and any error.

The libraries and exact upstream commits are recorded in
[NOTICE.md](../NOTICE.md) and each vendor folder's `README.riftwii.md`.
