# How RobustBrowserLite is made

## Three parts
| Program | Does | Must never |
|---|---|---|
| `rbl-page` | turns one page's HTML into records; runs the page's JavaScript | reach the network, a file, a device, another program |
| `rbl-net` | fetches the page and what its scripts ask for | read a page, reach this device's own ports, any address but http and https |
| `rbl-view` | draws, reads touches, starts the other two | see a page's HTML or code |

They talk through pipes, in records (`src/format.h`); what a page wants from the network goes through `rbl-view`. Each page gets a new
`rbl-page` and a new `rbl-net`; both end when it closes, so their memory comes back at once and nothing of one site is left when the
next one opens.

**Nothing is written to storage but downloads.** There is no cache: "back" fetches a page again. Cookies are not accepted, and what a script puts
into `localStorage` or `sessionStorage` is in the page's own memory. A test looks at the whole file system afterwards.

## A page's scripts
QuickJS runs them, LinkeDOM holds the elements; `src/page/window.js`, `events.js` and `scripts.js` are the rest of what scripts expect of a
browser: events, timers, fetch, forms, modules. A page that changes sends a new document, and nothing when it looks the same.
Taps and typed words come in as the number of the element. If a page does not answer a tapped link within 2.5 s, the link opens anyway.

wasm3 runs WebAssembly: `wasm.c` ties it to QuickJS, `wasm.js` makes the names scripts know. It interprets and makes no machine code, so
the kernel's lock on `rbl-page` is the same with it. Every function of a module is checked before any of it runs. A script cannot
transfer a module's memory away, and when a module moves its memory, the ArrayBuffers of the old place are emptied before a script runs
again. An instance stays until the page is left. Not there: SIMD, threads and shared memories, 64-bit memories, exception tags given by a script.

A page from outside cannot ask for addresses in the network at home, and none can ask for the device's own ports. The address line
only changes to addresses of the same site. One site's scripts can read other sites' public pages: without cookies they
see only what everybody sees.

## The lock
`rbl-page` and `rbl-net` lock themselves in before they read a byte from outside (`src/lock.h`), for the case that a page
finds a fault in one of them and takes it over. If a step fails, the part does not start.

| | `rbl-page` | `rbl-net` |
|---|---|---|
| Files | an empty, read-only root | the same, with copies of `resolv.conf` and `hosts` |
| Network | none: a network of its own with nothing in it | the device's |
| User | 28101, no capabilities, no way to new ones | 28102, the same |
| System calls | 19: memory, its pipes, the clock | about 60: also internet sockets, threads, reading files |
| Programs, new machine code | never | never |

A call that is not on the list ends the part at once. `tests/escape.c` locks itself in the same way and then tries to get out:
files, devices, sockets, other programs, mounts, becoming root, restarting the phone.

**What this does not cover.** `rbl-net` checks every address itself and refuses the device's own ports. A `rbl-net` that was taken over could
skip that check. Against it stands Landlock (Linux 6.7 and later, if built in): only the web's usual ports can be reached, not adb's. On
kernels without it this second wall is missing. A page on an unusual port does not open where Landlock is on. `rbl-view` runs with the host's rights; it
gets only records, checks each one, and is tested with rubbish.

It needs root to begin with, seccomp, and mount and network namespaces.

## Downloads
A link that leads to a file opens a sheet over the page: name, size, site, free room. The page stays. A page cannot start a download by
itself, cannot exchange the file while the sheet is open, and a tap in the sheet's first half second does not count.

| Step | Who |
|---|---|
| gives the file a name in the downloads folder and opens it | `rbl-view`: one plain name, whatever the site calls it; never over another file |
| fetches it | a `rbl-net --save` of its own. That one open file is all it can write |
| reads it again for its SHA-256 | a `rbl-net --sum`, locked without a network, which saw nothing of the site |

It is compared with the checksum beside the link; without one, with the others on that page; without those, with `<address>.sha256` or
`<address>?sha256`. A checksum beside the link that does not fit is "wrong", whatever else the page says. It proves that the
file is the one the site means, not that the site is honest.

While it is not whole, the file is `<name>.part`, and `<name>.part.txt` holds its address, version (ETag), size and checksum. After a lost
connection it tries again by itself, up to 8 times without progress; after a restart it is in the list, paused. If the site has another file
by then, it starts from the beginning. Three at once, the others wait.

## Pictures
JPEG, PNG and WebP. The page's `rbl-net` fetches those near what is on the screen; `rbl-page --pictures`, a second locked program that
never sees the page, turns them into pixels of the size there is room for. A picture that breaks or stalls it (12 s) shows its words, and the
next one gets a new program. Pixels are only in memory, 40 MB at most: the farthest go first.

## In the background
`home` leaves the browser's screen, not the browser. The host says `hide`: pages and downloads go on, nothing is drawn, and
`loads <n> <percent> <name>` tells the host how far they are, for a line on its own screens. `show` brings the page back as it is by then.
Before the host unmounts or formats a storage or restarts, it says `release`: downloads pause, every file and folder is closed, `released` is
the answer. The parts run with a lower priority than the host, and if memory runs out they end first.

## The document
What `rbl-page` hands over (`src/format.h`): records of a 16 byte head and text. Blocks (paragraph, heading, list item, code, quote,
table row, line) hold texts and links; folds hold what only moves around the site. `rbl-view` checks every length,
skips what it does not know, and stops at 200,000 records or 8 MiB.

What is left out on purpose: a site's colours, columns, sizes, pictures in tables and everything marked hidden. If the page
names its main part, what stands before and after it is folded into "menu" and "end of the page".

## Limits
| | |
|---|---|
| a page | 8 MiB of HTML |
| its program | 60 % of the free memory, between 256 MiB and 1 GiB; 20 s of processor time for one script |
| WebAssembly | its memories: half of what the program may use; the same 20 s |
| a picture | 8 MiB, 20,000 points a side; smaller than 40 points: its words |
| its timers | rest when nobody touched the page for a minute |
| an address | 10 redirects, 15 s to connect, ends after 20 s without data |
| back | 64 pages; each is fetched again |

## The host
`rbl-view` draws into a file in memory and speaks words on stdin and stdout; the list is at the top of `src/view/main.c`.
`tools/host.py` is the host on a computer. RobustBoot is the host on the phone.

## Look
RobustBoot's: `src/view/theme.h` and the fonts are copies of its `core/rb-ui/src`, and its rules hold here
([DESIGN.md](https://github.com/srisurya97/RobustBoot/blob/main/docs/design/DESIGN.md)). Links use the accent.

## The build
`versions.lock` and `src/page/package-lock.json` name every source with its checksum. Mbed TLS, zlib, libjpeg-turbo, libpng, libwebp and musl come from Alpine 3.22.

`build/addon.sh <RobustBoot's folder> [key folder]` packs `out/` as an add-on.

## Long pages
A page is read by one core, step after step: that is how JavaScript works. A long one (over 250,000 letters) therefore shows its
beginning first, 80,000 letters from where its main part starts, without scripts. All of it follows in the same place. On a Redmi 4X
a long Wikipedia article shows its first words after 2 seconds instead of 11.

## Searching
Words in the address line go to Brave Search: it answers a browser that says what it is. Google, DuckDuckGo and others ask for a test
that needs a full browser (frames, drawing surfaces, cookies). This one does not pretend to be another, so on Google's test page it says so
and offers the address line.

## The folder for downloads
The browser sees one folder and is told what it is called ("SD card, Download"). "another folder" in the question before a download, or "change"
in the list of downloads, asks the host (`where`); the user chooses there, outside of the browser. The tick "remember this folder" says
whether later files go there too (`keep`).

## Inside RobustBoot
`--framed`: RobustBoot draws the title, the border and the bar with back and home. `--paced`: two pictures in the file, so that one
is drawn while the other is shown; 56 pictures a second when scrolling on a Redmi 4X. The words of both sides:
[RobustBoot's add-on standard](https://github.com/srisurya97/RobustBoot/blob/robustboot-mainline-7.4/docs/design/ADDONS.md).
