# What a release consists of

| File | From | On GitHub |
|---|---|---|
| `RobustBrowserLite-<version>.zip` | `build/addon.sh`, signed, tested | attached |
| notes | [release-notes.md](release-notes.md), with the sha256 | as the release's text |
| Telegram text | [telegram.txt](telegram.txt) | no: only when it is announced on its own; else it is a line in RobustBoot's text |

Tag `v<version>`; title `RobustBrowserLite <version>`. In the zip: `addon.prop` and its signature, `addon.img`, `LICENSES/` (LICENSE, CREDITS.md, every text of `licenses/`).

Changed at the same time: `VERSION`, `addon.prop` (`version`, `versionCode`), `changelog.txt`, README's version table.
