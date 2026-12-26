# RobustBrowserLite

A small web browser for [RobustBoot](https://github.com/srisurya97/RobustBoot): read a page, find a file, download it, without
a computer. It is not a full browser and does not want to be one: pages are shown as text with their headings, lists,
tables and links, in RobustBoot's own look.

| | |
|---|---|
| Size | 2.3 MB packed: three programs and the list of certificates |
| Memory | 15 to 55 MB with a usual page open, 85 to 120 MB with GitHub's long lists of releases (measured on a computer) |
| Storage | nothing is kept: no cache, no cookies, no history. What a page saves is gone when it closes |
| Runs on | arm64 Linux, no libraries needed, no graphics driver needed |

<img src="docs/img/page.png" width="300" alt="A Wikipedia article in RobustBrowserLite">
<img src="docs/img/lineageos.png" width="300" alt="The LineageOS download page in RobustBrowserLite">

## State
| Step | |
|---|---|
| 1. Pages with text, links, lists, tables, code; back, reload, folded menus | done |
| 2. The pages' own JavaScript, buttons, tick boxes, choices, forms | done: the download pages of LineageOS, GitHub, SourceForge and crDroid show their files |
| 3. The sandbox: each part locked in by the kernel | next |
| 4. Downloads with resume and checksum, pictures | |
| 5. On the phone, as RobustBoot's first add-on | |

It runs on a computer so far, not in RobustBoot. **Until step 3 the parts are separate programs, but nothing locks them in yet.**

## Try it
On an arm64 computer with Docker (a Mac with Apple's chip):
```
build/build.sh        builds it into out/
tools/window.sh       then open http://localhost:8790: the phone's screen, used with the mouse
tests/run.sh          the tests
```

## How it works
Three programs, so that a site's code never meets the network, the files or the screen: [docs/DESIGN.md](docs/DESIGN.md).

## What it will not do
Signing in (it keeps no cookies), video, large web apps, sites that check for robots, the exact design of a page. Its letters are Latin ones: other scripts show as boxes.

## License
[GNU General Public License, version 2](LICENSE), as RobustBoot. Parts made by others keep their own: [CREDITS.md](CREDITS.md).
