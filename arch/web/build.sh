#!/bin/sh
# Build Chiral OS as a web page: chiralos-web.html. Needs clang, lld and binaryen (npm i binaryen).
set -e
out=build/web; mkdir -p $out
opt=${WASM_OPT:-wasm-opt}
flags="--target=wasm64 -std=gnu11 -O2 -ffreestanding -nostdlib -fno-builtin-memcpy -fno-builtin-memset -Wall -Wextra -Werror -Wno-unused-command-line-argument \
 -mbulk-memory -msimd128 -fno-strict-aliasing -Wno-format -Wno-bitwise-instead-of-logical"
objs=""
for f in kernel/*.c arch/web/web.c apps/*.c desktop/*.c net/fetch.c; do     # the browser does the rest of net/ for us
    o=$out/$(basename $f .c).o; clang $flags -D__kernel_start=__global_base -D__kernel_end=__heap_base -c $f -o $o; objs="$objs $o"
done
wasm-ld -mwasm64 --no-entry --export=__stack_pointer --initial-memory=134217728 --max-memory=134217728 -z stack-size=65536 -o $out/raw.wasm $objs
# 64-bit pointers become 32-bit ones, which every browser knows; then tasks learn to pause.
$opt $out/raw.wasm --enable-memory64 --enable-bulk-memory --enable-simd --enable-mutable-globals --enable-sign-ext --enable-nontrapping-float-to-int --memory64-lowering --table64-lowering \
  -o $out/low.wasm
$opt $out/low.wasm --enable-bulk-memory --enable-simd --enable-mutable-globals --enable-sign-ext --enable-nontrapping-float-to-int --asyncify --pass-arg=asyncify-imports@env.switch_task -O2 --strip-debug -o $out/chiral.wasm
ls -l $out/chiral.wasm
python3 - <<'PY'
import base64
page = open('arch/web/page.html').read()
page = page.replace('/*COMPUTER*/', open('arch/web/computer.js').read()).replace('/*WASM*/', base64.b64encode(open('build/web/chiral.wasm', 'rb').read()).decode())
open('chiralos-web.html', 'w').write(page)
print('chiralos-web.html:', len(page) // 1024, 'KB')
PY
