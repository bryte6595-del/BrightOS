# BrightOS package repository

This directory is the source-controlled location for the initial BrightOS
package catalogue. Release package binaries are intentionally not committed
here yet. Place verified .brpkg files in packages/, then generate index.json:

    python3 tools/brrepo.py build repo/packages repo/index.json

Verify the catalogue and every referenced package before publishing:

    python3 tools/brrepo.py verify repo/index.json repo/packages

The current repository index is a host-side format and tool. BrightOS does not
yet have a network stack, package installation service, repository signature
verification or graphical BrightStore client.
