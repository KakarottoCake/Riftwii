# Games on a PC's network share

RiftWii can discover Wii ISO and WBFS files on SMB shares and NFSv4.0
exports. This pass provides the read-only clients and background scan;
the normal menu screens and in-game streaming are not connected yet.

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
share or path: `%20` is a space, `%40` is `@`, `%3A` is `:`, and `%25` is
`%`. A literal `@` separates credentials from the host, and a literal `:`
separates the user from the password. `smb://user:@host/share` gives an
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
  family. Servers that require SMB signing or encryption are unsupported;
  a server advertising only SMB 2.0/2.1 is also unsupported. User names
  and passwords are limited to 31 ASCII bytes each. Domain authentication
  and non-ASCII credentials are not supported in this pass.
- **Linux knfsd:** export through NFSv4.0 with `insecure`, because the Wii
  connects from an unprivileged port. The export must grant read and
  directory-search access to user/group 65534. The client uses AUTH_SYS
  and anonymous read state; no Kerberos, lease or locking service is used.
  Use the path visible from the server's NFSv4 root, which can differ from
  the Linux filesystem path when `fsid=0` is configured.
- **Windows NFS server:** its NFSv4 support is 4.1, which this NFSv4.0
  client does not speak. Use SMB instead.

## What the scan reads

The configured folder and its immediate subfolders are scanned. For
example, point at `wbfs` to find `wbfs/<Title> [ID6]/game.wbfs`, or point
directly at a folder of loose images. The scanner does not automatically
look for another `wbfs` folder below an arbitrary share root.

The common Wii disc-header parser supplies the ID6 and title, rather than
guessing them from the filename. WBFS uses the first disc-info record and
the existing USB WBFS layout parser. Non-Wii images and unreadable files
are skipped with a log explanation. Split WBFS sets (`.wbfs` plus `.wbf1`,
etc.) are skipped, including the primary file. RVZ and GameCube images are
outside this pass. NFS special files and SMB directory entries marked as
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
- NFS file handles are at most 64 bytes. RPC replies use one record
  fragment and the requested TYPE, SIZE and TIME_MODIFY attributes.

## Test command and reusable code

Build with `make -f Makefile.wii TEST=1`. Put `netshares` on a line in
`sd:/riftwii/autorun.txt`, and provide `riftwii/titles-en.txt` on the same
test card. The command starts a background scan, waits, and writes the
safe share label, relative path, byte size, format, ID6 and title of each
game to `autorun.log`. Dolphin forwards these sockets to the host PC;
use the PC's LAN address rather than assuming a Wii loopback address.

`include/riftwii/netshare.hpp` owns address parsing, the small `Share`
interface and discovery. `netshare_client.hpp` owns the real client and
transport interface. Host callers can use `socket_transport()`; Wii
callers can use `NetShareTransport()`. Connect before discovery, and
disconnect before an IOS reload. All paths passed to `Share` operations
are relative to the configured folder. A returned `Game` retains the
private connection settings for the launch side; print only
`game.share.label()`.

`StartNetShareScan()` starts work only on the existing network worker.
Wait until `NetSharesBusy()` is false before reading `NetShareGames()` and
`NetShareError()`; the accessors join the worker before returning.

The libraries and exact upstream commits are recorded in
[NOTICE.md](../NOTICE.md) and each vendor folder's `README.riftwii.md`.
