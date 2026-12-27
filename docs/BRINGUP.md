# Bring-up: fetch, build, test, repair, continue

You need an arm64 computer with Docker (a Mac with Apple's chip) and Python 3. The finished change: [WORKFLOW.md](WORKFLOW.md).

## Fetch and build
```sh
git clone https://github.com/srisurya97/RobustBrowserLite && cd RobustBrowserLite
build/build.sh        # fetches every source by its checksum; out/rbl-page, rbl-net, rbl-view, cert.pem
tests/run.sh          # every line must be ok
```
| Switch for the build | For |
|---|---|
| `RBL_DEBUG=1` | errors of a page's script come with names and lines |
| `RBL_TELL=1` | a part that the lock ended says which system call it was |

Finished parts are kept in the Docker volume `robustbrowserlite-work`; our own code is compiled every time.

## See it without a phone
```sh
tools/window.sh                                    # then http://localhost:8790: the phone's screen, with the mouse
tools/shot.sh page.png https://en.wikipedia.org    # a picture of a page
```

## Put it on a phone
```sh
git clone https://github.com/srisurya97/RobustBoot ../RobustBoot            # for its packing tool
build/addon.sh ../RobustBoot [key folder]                                   # out/RobustBrowserLite-<version>.zip
adb -s <serial> push out/RobustBrowserLite-<version>.zip /sdcard1/
```
In RobustBoot: **install**, the zip, **add**; then **plugins** on Home. Without the key it is "not signed" and still installs. The key is not in this repository: it lies on
the owner's computer and in the private repository RobustBoot-keys.

## Repair
| What you see | Where to look |
|---|---|
| a page stays empty | build with `RBL_DEBUG=1`: a script's error, or something the page expects and `window.js` does not have |
| a part ends at once | `RBL_TELL=1`: a system call that is not on the list in `src/lock.h`. Ask why it is needed before adding it: that list is the sandbox |
| it works on the computer, not on the phone | the phone is 8 to 12 times slower and has less memory: time and memory limits in [ARCHITECTURE.md](ARCHITECTURE.md), "Limits" |
| an old kernel | without Landlock the port lock is missing; everything else is the same |
| a checksum at the build | the source at that address changed: never just enter the new sum; look what changed |
| a site asks for a robot check | it stays closed: the browser says what it is and does not pretend |

After a change of the lock always try real sites too: once the clock, once the JPEG library had wanted a file that the tests did not show.

## How it was made so far
26 December 2026: a full browser (WPE WebKit) was tried first, on the computer; a small one of our own was chosen for the phone. It came in five steps: pages as text, their JavaScript, the sandbox, downloads and
pictures, the plugin for RobustBoot. 27 December: 0.1.1, WebAssembly, 0.1.2. Claude did the work: each step with tests first on the computer, then on a Redmi 4X, then with
real download sites.
