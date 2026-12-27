# Workflow: from a change to a release

One branch: **`main`**. Every change is committed there and pushed when it works; releases are tags on it.

## Rules
1. `build/build.sh` and `tests/run.sh` before every commit; after a change of the lock or the network also real sites.
2. A commit says what changed, why, and where it was tried.
3. `changelog.txt` gets a line with each change a user notices, under "Next version (not released)".
4. A new or changed source: `versions.lock`, README's list, `CREDITS.md` and its text in `licenses/`, together.
5. Never in a commit: the signing key, addresses that were visited, files from `out/`.
6. Tags never move, released files never change.
7. The words between browser and RobustBoot, and the plugin's format, are RobustBoot's
   [standard](https://github.com/srisurya97/RobustBoot/blob/main/docs/design/ADDONS.md): change it there first.

## Release
Only when the owner says so. Names and texts: [templates/RELEASE-FILES.md](templates/RELEASE-FILES.md).

| # | Step | Done when |
|---|---|---|
| 1 | The same new number in `VERSION` and `addon.prop` (`version=`), and **`versionCode` one higher**; the number and date in `changelog.txt`; committed | `git status` is empty |
| 2 | `build/build.sh`, `tests/run.sh` | all ok |
| 3 | `build/addon.sh <RobustBoot> <key folder>`. **From here on it is not built again** | `out/RobustBrowserLite-<version>.zip` |
| 4 | `SIM_ADDON=<zip> tools/sim/run.sh <image> xiaomi/santoni addons` in RobustBoot | 0 failed |
| 5 | On a phone: add it over the old one, open a page, download a file, leave and come back | "signed by RobustBoot plugins" or the older name of the same key |
| 6 | Notes from the template, with the sha256 | |
| 7 | `git tag -a v<version> -m "... sha256 ..."`, `git push origin v<version>` | |
| 8 | `gh release create v<version> --title "RobustBrowserLite <version>" --notes-file <notes> <zip>` | downloaded again, same sha256 |
| 9 | RobustBoot's web page, the main page and RobustBoot's README name the new version; README here; [TODO.md](TODO.md) | links work |
