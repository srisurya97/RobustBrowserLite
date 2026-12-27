# RobustBrowserLite

A small web browser for [RobustBoot](https://github.com/srisurya97/RobustBoot): read a page, find a file, download it, without
a computer. It is not a full browser and does not want to be one: pages are shown as text with their headings, lists,
tables and links, in RobustBoot's own look.

| | |
|---|---|
| Size | 2.7 MB packed: three programs and the list of certificates |
| Memory | 15 to 55 MB with a usual page open, 85 to 120 MB with GitHub's long lists of releases (measured on a computer) |
| Storage | only what you download. No cache, no cookies, no history; what a page saves is gone when it closes |
| Downloads | go on after a lost connection or a restart; compared with the SHA-256 the site gives; run on while another screen is used; into the folder you choose, for this file or for all |
| Address line | at the bottom; words that are no address are searched with Brave Search |
| Runs on | arm64 Linux, no libraries needed, no graphics driver needed |

<img src="docs/img/page.png" width="300" alt="A Wikipedia article in RobustBrowserLite">
<img src="docs/img/lineageos.png" width="300" alt="The LineageOS download page in RobustBrowserLite">
<img src="docs/img/download.png" width="300" alt="The question before a download: name, size, site, room, checksum">

## Version
| | |
|---|---|
| RobustBrowserLite | **0.1.2**, 2026-12-27 ([download](https://github.com/srisurya97/RobustBrowserLite/releases/tag/v0.1.2)); every version: [changelog.txt](changelog.txt) |
| Needs | RobustBoot 0.7.1 or newer |
| Tried on | a Redmi 4X, with Linux 7.4 and 4.19; the download pages of LineageOS, GitHub, SourceForge and crDroid show their files |

## Install
RobustBoot 0.7.1 or newer. Copy the zip from [Releases](https://github.com/srisurya97/RobustBrowserLite/releases) to the SD card, then
in RobustBoot: **install**, the zip, **add**. It is then in **plugins** on Home (**add-ons** in RobustBoot 0.7.1). Nothing on the phone's partitions is changed.

## Try it
On an arm64 computer with Docker (a Mac with Apple's chip):
```
build/build.sh        builds it into out/
tools/window.sh       then open http://localhost:8790: the phone's screen, used with the mouse
tests/run.sh          the tests
```

## Folders
| Path | What |
|---|---|
| `src/page/` | `rbl-page`: turns a page into records, runs its JavaScript and WebAssembly, pictures |
| `src/net/` | `rbl-net`: fetches pages and files |
| `src/view/` | `rbl-view`: draws, reads touches, starts the other two; the fonts |
| `src/format.h`, `src/lock.h` | what the three say to each other; the sandbox |
| `build/` | the build container, the build, packing as a plugin |
| `tests/` | the tests: pages, pictures, breaking out of the sandbox |
| `tools/` | on a computer: the browser in a window, pictures of a page |
| `licenses/` | the licenses' texts; they go into the plugin |
| `docs/` | the documents; `docs/brand/`: logo and watermark |
| `addon.prop`, `VERSION`, `versions.lock`, `changelog.txt` | what RobustBoot reads, this version, the sources with checksums, all versions |

## Documents
| I want to | Read |
|---|---|
| fetch, build, test, put it on a phone, repair | [docs/BRINGUP.md](docs/BRINGUP.md) |
| commit, tag, release | [docs/WORKFLOW.md](docs/WORKFLOW.md) |
| understand the three programs, the lock, downloads | [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) |
| add a source, a function for scripts, a word to RobustBoot | [docs/HOW-TO.md](docs/HOW-TO.md) |
| know what is pending | [docs/TODO.md](docs/TODO.md) |
| make a release's files and texts | [docs/templates/](docs/templates/RELEASE-FILES.md) |

## Parts made by others
Everything from other projects that is in the browser, and the version used:

| | Version | License | For |
|---|---|---|---|
| [QuickJS-ng](https://github.com/quickjs-ng/quickjs) | 0.19.0 | MIT | JavaScript |
| [wasm3](https://github.com/wasm3/wasm3) | 0.9.2, commit [28ecb9a](https://github.com/wasm3/wasm3/commit/28ecb9af6d2040e474a70f7cb7f43666740141fb) | MIT | WebAssembly; one change, made by `build/inside.sh`: its loops ask whether a script has had its time |
| [LinkeDOM](https://github.com/WebReflection/linkedom) | 0.18.15 | ISC | reading HTML into elements; one change, made by `build/inside.sh`: no list of listeners for every element |
| [core-js](https://github.com/zloirock/core-js) | 3.52.0 | MIT | web addresses |
| [LVGL](https://github.com/lvgl/lvgl) | 9.6.0 | MIT | drawing |
| [curl](https://curl.se) | 8.24.0 | curl | the network |
| [Mozilla's certificates](https://curl.se/docs/caextract.html) | 2026-12-03 | MPL-2.0 | whom to trust |
| [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) | 3.6.8 | Apache-2.0 or GPL-2.0-or-later | secure connections |
| [zlib](https://zlib.net) | 1.4 | zlib | packed pages |
| [libjpeg-turbo](https://libjpeg-turbo.org) | 3.1.0 | IJG and BSD-3-Clause | JPEG pictures |
| [libpng](http://www.libpng.org) | 1.6.59 | libpng | PNG pictures |
| [libwebp](https://chromium.googlesource.com/webm/libwebp) | 1.5.0 | BSD-3-Clause | WebP pictures |
| [musl](https://musl.libc.org) | 1.2.5 | MIT | the C library |
| [Roboto, Roboto Mono](https://fontsource.org) | as in [RobustBoot](https://github.com/srisurya97/RobustBoot) | Apache-2.0 | letters |

LinkeDOM brings its own helpers: boolbase, css-select, css-what, cssomnom, dom-serializer, domelementtype, domhandler, domutils, entities,
htmlparser2, nth-check and uhyphen, in the versions of [package-lock.json](src/page/package-lock.json). [esbuild](https://esbuild.github.io) (MIT) is used for the build only.

[versions.lock](versions.lock) and package-lock.json hold the address and checksum of every download. Mbed TLS, zlib, the picture
libraries and musl are Alpine Linux 3.22's packages; the versions above are those of the present build. The licenses' texts are in [licenses](licenses).

## What it will not do
Signing in (it keeps no cookies), video, moving or drawn pictures (GIF, SVG: their words are shown instead), large web apps, sites that check for robots, the exact design of a page. Its letters are Latin ones: other scripts show as boxes.

## License
[GNU General Public License, version 2](LICENSE), as RobustBoot. Parts made by others keep their own: [CREDITS.md](CREDITS.md).
