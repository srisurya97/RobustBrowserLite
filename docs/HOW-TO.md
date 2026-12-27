# How to add something

| I want to | Do |
|---|---|
| give scripts a function they miss | `src/page/window.js` (window, timers, fetch, storage), `events.js` (events), `scripts.js` (loading scripts, modules); a test page in `tests/pages/` |
| show something of a page better | `src/page/flatten.js` makes the records, `src/view/doc.c` draws them. A new kind of record: `src/format.h`, both sides, and a test with rubbish in it |
| let RobustBoot say or hear something new | the list at the top of `src/view/main.c`; RobustBoot's plugin standard first. Unknown lines are ignored on both sides |
| use another library | a line in `versions.lock` with address and checksum, its part in `build/inside.sh`; README, `CREDITS.md`, `licenses/`. Does the lock allow what it calls? |
| update a library | version, address and checksum in `versions.lock`; run all tests; look whether the change we make to wasm3 or LinkeDOM still fits (the build stops if not) |
| renew the certificates | the newest `cacert-<date>.pem` of curl.se in `versions.lock` |
| change colours or letters | in RobustBoot; then copy `theme.h` and the fonts here |

Ask before anything new: which of the three programs may do it? The page never meets the network, the network part never reads a page, the screen never sees a site's code.
