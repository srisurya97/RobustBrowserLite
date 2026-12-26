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

**Nothing is written to storage.** There is no cache: "back" fetches a page again. Cookies are not accepted, and what a script puts
into `localStorage` or `sessionStorage` is in the page's own memory. A test looks at the whole file system afterwards.

## A page's scripts
QuickJS runs them, LinkeDOM holds the elements; `src/page/window.js`, `events.js` and `scripts.js` are the rest of what scripts expect of a
browser: events, timers, fetch, forms, modules. A page that changes sends a new document, and nothing when it looks the same.
Taps and typed words come in as the number of the element. If a page does not answer a tapped link within 2.5 s, the link opens anyway.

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

## The document
What `rbl-page` hands over (`src/format.h`): records of a 16 byte head and text. Blocks (paragraph, heading, list item, code, quote,
table row, line) hold texts and links; folds hold what only moves around the site. `rbl-view` checks every length,
skips what it does not know, and stops at 200,000 records or 8 MiB.

What is left out on purpose: a site's colours, columns, sizes, pictures (until step 4) and everything marked hidden. If the page
names its main part, what stands before and after it is folded into "menu" and "end of the page".

## Limits
| | |
|---|---|
| a page | 8 MiB of HTML |
| its program | 60 % of the free memory, between 256 MiB and 1 GiB; 20 s of processor time for one script |
| its timers | rest when nobody touched the page for a minute |
| an address | 10 redirects, 15 s to connect, ends after 20 s without data |
| back | 64 pages; each is fetched again |

## The host
`rbl-view` draws into a file in memory and speaks words on stdin and stdout; the list is at the top of `src/view/main.c`.
`tools/host.py` is the host on a computer. In RobustBoot it is the add-on standard's socket (not built yet).

## Look
RobustBoot's: `src/view/theme.h` and the fonts are copies of its `core/rb-ui/src`, and its rules hold here
([DESIGN.md](https://github.com/srisurya97/RobustBoot/blob/main/docs/design/DESIGN.md)). Links use the accent.

## The build
`versions.lock` and `src/page/package-lock.json` name every source with its checksum. Mbed TLS, zlib and musl come from Alpine 3.22.
