# unfs4 in RiftWii

Upstream: https://github.com/sahlberg/unfs4

Pinned commit: `ca73468b1862eae05f84a04fa665d9def2092ab3`.

Files taken whole and unchanged: `LICENSE`, `unfs4.c`, `unfs4.h`.
License: BSD-2-Clause.

RiftWii enables OPENDIR and STAT, without WRITE or file creation.
`src/net/netshare_nfs.c` compiles the original source with socket calls
redirected to a bounded transport and supplies an initializer for an
already connected transport. Authentication uses AUTH_SYS, user and group
65534. `riftwii::netshare::Client` checks record lengths, operation results,
file handles, attribute layouts and directory names before upstream code
sees a reply. No upstream file was edited.
