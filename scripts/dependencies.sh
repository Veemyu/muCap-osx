#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
case "${1:-}" in
    fetch)
        mkdir -p deps/downloads deps/sources
        while read -r name revision url; do
            case "$name" in ''|\#*) continue ;; esac
            case "$name" in
                x264) archive=x264.tar.gz ;;
                ffmpeg) archive=ffmpeg.tar.xz ;;
                nasm) archive=nasm-2.13.03.tar.xz ;;
                *) printf '%s\n' "Unknown dependency: $name" >&2; exit 1 ;;
            esac
            if [ ! -f "deps/downloads/$archive" ]; then
                curl -fL --silent --show-error "$url" -o "deps/downloads/$archive"
            fi
        done < dependencies.lock
        (cd deps/downloads && shasum -a 256 -c ../../dependencies.sha256)
        for name in x264 ffmpeg nasm; do
            directory=$name
            if [ "$name" = nasm ]; then directory=nasm-2.13.03; fi
            if [ ! -d "deps/sources/$directory" ]; then
                mkdir "deps/sources/$directory"
                case "$name" in
                    x264) archive=x264.tar.gz ;;
                    nasm) archive=nasm-2.13.03.tar.xz ;;
                    *) archive=$name.tar.xz ;;
                esac
                tar -xf "deps/downloads/$archive" -C "deps/sources/$directory" \
                    --strip-components=1
            fi
        done
        ;;
    build)
        ARCH=${2:-x86_64}
        case "$ARCH" in x86_64|i386) ;; *) echo "Unsupported architecture" >&2; exit 2 ;; esac
        SDK=/Developer/SDKs/MacOSX10.6.sdk
        PREFIX="$ROOT/deps/prefix/$ARCH"
        TOOLS="$ROOT/deps/tools"
        mkdir -p "deps/build/tools-nasm-2.13.03" "deps/build/$ARCH/x264" \
            "deps/build/$ARCH/ffmpeg" "$PREFIX" "$TOOLS"
        if [ ! -x "$TOOLS/bin/nasm" ]; then
            (
                cd "deps/build/tools-nasm-2.13.03"
                CC=clang CFLAGS="-O2 -arch x86_64 -isysroot $SDK -mmacosx-version-min=10.6" \
                    "$ROOT/deps/sources/nasm-2.13.03/configure" --prefix="$TOOLS" || exit 1
                make -j2 || exit 1
                make install || exit 1
            ) || exit 1
        fi
        PATH="$TOOLS/bin:$PATH"
        export PATH
        if [ ! -f "$PREFIX/lib/libx264.a" ]; then
            (
                cd "deps/build/$ARCH/x264"
                CC=clang "$ROOT/deps/sources/x264/configure" \
                    --host="$ARCH-apple-darwin10" --prefix="$PREFIX" \
                    --enable-static --disable-cli --disable-opencl \
                    --bit-depth=8 --chroma-format=420 \
                    --extra-cflags="-arch $ARCH -msse2 -mmmx -isysroot $SDK -mmacosx-version-min=10.6" \
                    --extra-ldflags="-arch $ARCH -isysroot $SDK -mmacosx-version-min=10.6" || exit 1
                make -j2 || exit 1
                make install-lib-static install-lib-dev || exit 1
            ) || exit 1
        fi
        if [ ! -f "$PREFIX/lib/libavformat.a" ]; then
            (
                cd "deps/build/$ARCH/ffmpeg"
                "$ROOT/deps/sources/ffmpeg/configure" \
                    --cc=clang --arch="$ARCH" --target-os=darwin \
                    --prefix="$PREFIX" --enable-static --disable-shared \
                    --disable-everything --disable-autodetect \
                    --disable-programs --disable-doc --disable-network \
                    --disable-avdevice --disable-avfilter --disable-postproc \
                    --disable-swresample --enable-swscale \
                    --enable-muxer=mov,mp4 --enable-protocol=file \
                    --extra-cflags="-arch $ARCH -msse2 -mmmx -isysroot $SDK -mmacosx-version-min=10.6" \
                    --extra-ldflags="-arch $ARCH -isysroot $SDK -mmacosx-version-min=10.6" || exit 1
                make -j2 || exit 1
                make install || exit 1
            ) || exit 1
        fi
        ;;
    *)
        echo "Usage: sh scripts/dependencies.sh fetch|build [x86_64|i386]" >&2
        exit 2 ;;
esac
