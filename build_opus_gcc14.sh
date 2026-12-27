#!/bin/sh
# Builds out/gcc14/tgopus.lib with GCC 14.2, ARMv6 and Opus's inline ARM assembly. See README.md.
#   GCC14=/path/to/gcc SYMBIAN_SDK=/path/to/symbian-sdk sh build_opus_gcc14.sh
# GCC14 is the unpacked gcc folder of https://github.com/klaxons1/gcc-symbian (it holds bin/ and lib/).
set -e
H=$(cd "$(dirname "$0")" && pwd)
: "${GCC14:?set GCC14 to the unpacked gcc folder}"
INC=${SYMBIAN_SDK:-$H/../symbian-sdk}/s60_32/epoc32/include
T=$GCC14/bin/arm-none-symbianelf-
O=$H/out/gcc14
[ -d "$H/src" ] || sh "$H/fetch_opus.sh"
mkdir -p "$O"; rm -f "$O"/*.o "$O/tgopus.lib"
# -mno-unaligned-access: ARMv6 GCC otherwise uses unaligned loads, which Symbian may not allow.
# KISS_FFT_ARMv*_H: leaves out Opus's FFT assembly, whose ldrd reads data that is only 4-byte aligned.
for f in $(sed 's|^|src/|' "$H/sources.txt") bench/tgopus_bench.c; do
  "${T}gcc" -c "$H/$f" -o "$O/$(echo "${f%.c}" | tr / _).o" -std=gnu89 -O2 -fomit-frame-pointer -w \
    -mcpu=arm1136j-s -marm -mthumb-interwork -mfloat-abi=soft -mno-unaligned-access \
    -DOPUS_ARM_INLINE_ASM -DOPUS_ARM_INLINE_EDSP -DOPUS_ARM_INLINE_MEDIA -DKISS_FFT_ARMv4_H -DKISS_FFT_ARMv5E_H \
    -DHAVE_CONFIG_H -DOPUS_BUILD -DFIXED_POINT -DDISABLE_FLOAT_API -DVAR_ARRAYS \
    -nostdinc -include "$INC/gcce/gcce.h" "-D__PRODUCT_INCLUDE__=<variant/symbian_os_v9.3.hrh>" \
    -D__SYMBIAN32__ -D__GCCE__ -D__EPOC32__ -D__MARM__ -D__EABI__ -D__MARM_ARMV5__ -DNDEBUG -D_UNICODE \
    -I"$H/config" -I"$H/src/include" -I"$H/src/celt" -I"$H/src/silk" -I"$H/src/silk/fixed" -I"$H/src" \
    -isystem "$INC/libc" -isystem "$INC" -isystem "$INC/variant" -isystem "$GCC14/lib/gcc/arm-none-symbianelf/14.2.0/include"
done
"${T}ar" rcs "$O/tgopus.lib" "$O"/*.o
ls -la "$O/tgopus.lib"
