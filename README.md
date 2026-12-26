# RobustBrowserLite

A small web browser for [RobustBoot](https://github.com/srisurya97/RobustBoot): read a page, find a file, download it, without
a computer. It is not a full browser and does not want to be one: pages are shown as text with their headings, lists,
tables and links, in RobustBoot's own look.

| | |
|---|---|
| Size | 2.2 MB packed: three programs and the list of certificates |
| Memory | 10 to 25 MB while a page opens, 5 MB while it is read (measured on a computer, pages without their JavaScript) |
| Runs on | arm64 Linux, no libraries needed, no graphics driver needed |

<img src="docs/img/page.png" width="300" alt="A Wikipedia article in RobustBrowserLite">

## State
| Step | |
|---|---|
| 1. Pages with text, links, lists, tables, code; back, reload, folded menus | done |
| 2. The pages' own JavaScript, taps on buttons, forms | next |
| 3. The sandbox: each part locked in by the kernel | |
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
Video, web apps, sites that check for robots, the exact design of a page. Its letters are Latin ones: other scripts show as boxes.

## License
[GNU General Public License, version 2](LICENSE), as RobustBoot. Parts made by others keep their own: [CREDITS.md](CREDITS.md).
