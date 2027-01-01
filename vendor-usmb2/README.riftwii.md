# usmb2 in RiftWii

Upstream: https://github.com/sahlberg/usmb2

Pinned commit: `38fcf557cde3942a37b9fb5484cab1d38b667e17`.

Files taken whole: `LICENSE`, `usmb2.c`, `usmb2.h`,
`unicode.c`, `unicode.h`, `ntlm.c`, `ntlm.h`, `hmac-md5.c`, `hmac-md5.h`,
`md5.c`, `md5.h`, `md4c.c`.

The library is MIT licensed. Retain the notices in every file, including
the RSA Data Security, Inc. MD4 Message-Digest Algorithm notice in
`md4c.c`; `md5.c` is derived from the RSA Data Security, Inc. MD5
Message-Digest Algorithm.

RiftWii enables OPENDIR, STAT, CLOSE, UNICODE and NTLM, without WRITE.
`src/net/netshare_smb.c` compiles the original main file with socket calls
redirected to a bounded transport. It supplies an initializer for an
already connected transport, corrects the tree ID's byte order on Wii,
and obtains directory pages for a separate bounded UTF-16 decoder.
`src/net/netshare_ntlm.c` checks the challenge and output sizes before
calling usmb2's authentication code, then adds what SMB signing
needs to the message it built: the session key (with key exchange when
the server asks), the negotiated flags in their own field. Requests and
replies are signed and checked outside upstream, in
`src/net/netshare_client.cpp`'s exchange (`src/net/smbsign.cpp`). `src/net/compat/endian.h`
provides newlib/Windows byte-order macros.

There are two vendor changes. The first is in `ntlm.c`, for logins to
macOS. The negotiate flags go in their own field (offset 60) and hold what
both sides agreed to; upstream writes fixed flags into the session key's
offset (56), and macOS then can't read the message. The login also carries
the time from the server's challenge (MsvAvTimestamp) instead of zero,
because macOS refuses a login whose time is more than two hours off.

The second adds `#ifndef USMB2_SIZE` around its default in `usmb2.h`.
RiftWii sets 4096 instead of 512 before including that header:
normal Windows authentication challenges and 255-byte UTF-16 filenames
can exceed the original buffer. Every other file is unchanged. This is
recorded in `NOTICE.md`; bounds checks remain on both input and output.

The unused native initializer and directory decoder are retained in the
whole source file. Applications use `riftwii::netshare::Client`, which
checks reply frames before exposing them to upstream code.
