# BrightOS applications

Application source projects live in one directory per application. Do not put
generated packages or installed binaries directly in this directory.

Planned first-party projects:

- brightfiles: file manager
- brightedit: text and code editor
- brightarchive: archive creation and extraction
- brightsettings: system settings
- brightstore: application catalogue and package manager UI

Each project must include its own README.md, app.json, source tree, tests
where practical, and BRPKG staging manifest. The current kernel does not yet
provide the stable userspace ABI or package installation service required to
ship these applications as installable programs.

The existing hello.brs file is retained as the early BRX smoke-test application.
