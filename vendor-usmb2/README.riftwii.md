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
calling the authentication code. `src/net/compat/endian.h`
provides newlib/Windows byte-order macros.

Two vendor files have changes. The first adds `#ifndef USMB2_SIZE` around
its default in `usmb2.h`. RiftWii sets 4096 instead of 512 before including that header:
normal Windows authentication challenges and 255-byte UTF-16 filenames
can exceed the original buffer. Bounds checks remain on both input and
output.

The second is in `ntlm.c`: with `USMB2_CLIENT_CHALLENGE` defined
(`src/net/netshare_ntlm.c`), the login answer has a random client challenge
instead of upstream's constant one, and the time the server gave in its
challenge (MsvAvTimestamp) instead of zero, as [MS-NLMP] describes NTLMv2;
with `USMB2_WIPE` defined, the key made from the password is cleared from
the stack. Without them the file builds as upstream's. Every other file is
unchanged. Both changes are recorded in `NOTICE.md`.

The unused native initializer and directory decoder are retained in the
whole source file. Applications use `riftwii::netshare::Client`, which
checks reply frames before exposing them to upstream code.
