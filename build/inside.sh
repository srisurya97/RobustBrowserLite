#!/usr/bin/env bash
# Runs in the build container. Finished parts stay in /work; our own code is compiled every time.
set -euo pipefail
[ -z "${RBL_DEBUG:-}" ] || { RBL_DEBUG=--keep-names; STRIP=; }   # names and lines in the errors of the page part
S=/src; W=/work; OUT=/out; J=$(nproc); mkdir -p $W/dl $W/src
VERSION=$(cat $S/VERSION)
get() {   # name -> $V and the checked file $F
    read -r _ V U H < <(grep "^$1 " $S/versions.lock); F=$W/dl/$1-$V-${U##*/}
    [ -s "$F" ] || curl -fsSL -o "$F" "$U"
    echo "$H  $F" | sha256sum -c - >/dev/null || { rm -f "$F"; echo "$1: wrong checksum"; exit 1; }
}
unpack() { get "$1"; D=$W/src/$1-$V; [ -d "$D" ] || { mkdir "$D.new"; tar -xf "$F" -C "$D.new" --strip-components=1; mv "$D.new" "$D"; }; }
SAFE="-fstack-protector-strong -D_FORTIFY_SOURCE=2 -fPIE"
CF="-ffunction-sections -fdata-sections $SAFE"; LD="-static-pie -Wl,--gc-sections,-z,relro,-z,now"
WARN="-Wall -Wextra -Werror ${RBL_TELL:+-DLOCK_TELL}"

# ---- the page part: QuickJS and our script as bytecode ----
unpack quickjs; Q=$D
if [ ! -f $Q/b/ok ]; then
    cmake -S $Q -B $Q/b -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS="$CF" >/dev/null
    cmake --build $Q/b -j$J --target qjs qjsc >$Q/log 2>&1 || { tail $Q/log; exit 1; }; touch $Q/b/ok
fi
# ---- WebAssembly: wasm3, which only interprets. Without what needs the system (files, signals for its memories, WASI) and what no
# page may use here. It must ask now and then whether a script has had its time (wasm.c): its loops do not by themselves ----
unpack wasm3; M=$D/source; O=$W/wasm3-$V-2
MF="-I$M -Dd_m3HasPosixHost=0 -Dd_m3GuardedMemory=0 -Dd_m3HasGasMetering=0 -Dd_m3HasTypedRefs=0 -Dd_m3HasAtomics=0 -Dd_m3HasWideArithmetic=0 -Dd_m3VerboseErrorMessages=0 -Dd_m3MaxNativeStack=3145728"
if [ ! -f $O/ok ]; then
    grep -q rbl_ $M/m3_exec.h || sed -i 's/^    } while (r == _pc);$/        extern uint32_t rbl_turns; extern M3Result rbl_stop (void);\n        if (r == _pc \&\& !(++rbl_turns \& 4095)) { m3ret_t stop = rbl_stop(); if (stop) return stop; }\n&/' $M/m3_exec.h
    [ "$(grep -c rbl_ $M/m3_exec.h)" = 2 ]
    mkdir -p $O; for f in $M/m3_*.c; do case $f in *wasi*|*tracer*|*libc*|*snapshot*) ;; *m3_core.c) echo "-Dm3_Yield=m3_Yield_own $f";; *) echo "$f";; esac; done |
        (cd $O && xargs -P$J -I{} sh -c "gcc $CF $MF -O2 -w -c {}"); touch $O/ok
fi
P=$W/page; mkdir -p $P; cp $S/src/page/*.js $S/src/page/package*.json $P/
(cd $P && npm ci --silent --no-audit --no-fund
 # every node would get a list for its listeners, a third of a page's memory; events.js keeps its own, only where there are some
 sed -i 's/^    wm.set(this, new Map);$//' node_modules/linkedom/esm/interface/event-target.js && ! grep -q 'wm.set(this' node_modules/linkedom/esm/interface/event-target.js &&
 npx esbuild start.js --bundle ${RBL_DEBUG:---minify} --format=iife --target=es2022 --alias:canvas=./canvas.js --log-level=error --outfile=page.js)
$Q/b/qjsc -C ${STRIP--ss} -N qjsc_page -o $P/page_js.c $P/page.js
gcc $CF -Os $WARN -I$Q -D_GNU_SOURCE -c $S/src/page/main.c -o $P/main.o
gcc $CF -Os $WARN -isystem $M ${MF#* } -I$Q -D_GNU_SOURCE -c $S/src/page/wasm.c -o $P/wasm.o
gcc $CF -O2 $WARN -Wno-clobbered -D_GNU_SOURCE -c $S/src/page/picture.c -o $P/picture.o
gcc $CF -Os -c $P/page_js.c -I$Q -o $P/page_js.o
gcc $LD -o $OUT/rbl-page $P/main.o $P/wasm.o $P/page_js.o $P/picture.o $O/*.o $Q/b/libqjs.a -ljpeg -lpng -lwebpdecoder -lz -lm -lpthread

# ---- the network part ----
unpack curl; C=$D
if [ ! -f $C/ok ]; then
    (cd $C && ./configure -q --with-mbedtls --disable-shared --enable-static --disable-{ldap,ftp,file,dict,telnet,tftp,pop3,imap,smtp,gopher,rtsp,mqtt,smb,ntlm,manual,docs,unix-sockets,netrc,ipfs} \
        --without-{libpsl,brotli,zstd,nghttp2,libidn2,ca-bundle,ca-path} CFLAGS="-Os $CF" && make -C lib -j$J) >$C/log 2>&1 || { tail $C/log; exit 1; }
    touch $C/ok
fi
gcc $CF -Os $WARN -D_GNU_SOURCE -DCURL_STATICLIB -DRBL_VERSION="\"$VERSION\"" -I$C/include $S/src/net/main.c -o $OUT/rbl-net $LD $C/lib/.libs/libcurl.a -lmbedtls -lmbedx509 -lmbedcrypto -lz
get cacert; cp "$F" $OUT/cert.pem

# ---- the view part ----
unpack lvgl; L=$D; O=$W/lv-$V-$(sha256sum < $S/src/view/lv_conf.h | cut -c1-12)
LF="$CF -DLV_CONF_INCLUDE_SIMPLE -I$S/src/view -I$L"
if [ ! -f $O/ok ]; then
    mkdir -p $O; find $L/src \( -name '*.c' -o -name '*.S' \) | xargs -P$J -I{} sh -c 'gcc '"$LF"' -O3 -w -c "{}" -o '$O'/$(echo "{}" | md5sum | cut -c1-16).o'
    touch $O/ok
fi
V=$W/view; rm -rf $V; mkdir -p $V; (cd $V && gcc $LF -D_GNU_SOURCE -Os $WARN -Wno-unused-function -c $S/src/view/*.c)
gcc $LD -o $OUT/rbl-view $V/*.o $O/*.o -lm -lpthread
gcc -static -O1 $WARN -D_GNU_SOURCE $S/tests/escape.c -o $OUT/escape     # for the tests only
strip $OUT/rbl-{view,page,net}
for f in rbl-view rbl-page rbl-net cert.pem; do printf '%-9s %8d bytes, %8d packed\n' $f $(stat -c %s $OUT/$f) $(gzip -9c $OUT/$f | wc -c); done
