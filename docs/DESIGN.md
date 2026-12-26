# How RobustBrowserLite is made

## Three parts
| Program | Does | Must never |
|---|---|---|
| `rbl-page` | turns one page's HTML into records; runs the page's JavaScript (step 2) | reach the network, a file, a device, another program |
| `rbl-net` | fetches one address | read a page, reach this device's own ports, any address but http and https |
| `rbl-view` | draws, reads touches, starts the other two | see a page's HTML or code |

They talk through pipes. Each page gets a new `rbl-page` and each address a new `rbl-net`; both end with their work, so their
memory comes back at once and nothing of one site is left when the next one opens.

**Today** `rbl-page` contains no code that opens files or connections, and `rbl-net` refuses the device's own addresses after the name is
looked up. **Step 3** makes the kernel hold them to it, for the case that a page breaks into its program: own user, no
network and an empty root for `rbl-page`, a system call filter for both.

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
| its program | 160 MiB of memory for scripts, 20 s of processor time |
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
