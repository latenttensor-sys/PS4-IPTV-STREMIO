#!/usr/bin/env bash
# Idempotent project-local Linux PS4 toolchain bootstrapper for V7 Player.
# Linux counterpart of scripts/setup-toolchain.ps1: downloads everything into
# toolchain/downloads/ with pinned SHA-256 verification and unpacks into toolchain/.
# Does NOT install anything system-wide.
set -euo pipefail
export LC_ALL=C

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TC="$REPO/toolchain"
DL="$TC/downloads"
HOST_BIN="$TC/host-bin"
mkdir -p "$TC" "$DL" "$HOST_BIN"

sha256_file() {
    sha256sum "$1" | awk '{print tolower($1)}'
}

# download_verified <filename> <sha256> <url1> [url2 ...]
download_verified() {
    local name="$1" expected="$2"
    shift 2
    expected="${expected,,}"
    local dst="$DL/$name"
    if [[ -f "$dst" ]]; then
        if [[ "$(sha256_file "$dst")" == "$expected" ]]; then
            echo "  [cached] $name"
            return 0
        fi
        rm -f "$dst"
    fi
    local ok=0 url
    for url in "$@"; do
        echo "  downloading $name from $url"
        if curl -fsSL --retry 3 --retry-delay 2 -o "$dst.part" "$url"; then
            local got
            got="$(sha256_file "$dst.part")"
            if [[ "$got" == "$expected" ]]; then
                mv "$dst.part" "$dst"
                ok=1
                break
            fi
            echo "  SHA-256 mismatch for $name (got $got, expected $expected)" >&2
            rm -f "$dst.part"
        else
            rm -f "$dst.part"
        fi
    done
    if (( ! ok )); then
        echo "ERROR: failed to download and verify $name" >&2
        exit 1
    fi
}

# extract_single_top <archive> <dest>
extract_single_top() {
    local archive="$1" dest="$2"
    local tmp
    tmp="$(mktemp -d "$TC/_extract.XXXXXX")"
    trap 'rm -rf "$tmp"' RETURN
    case "$archive" in
        *.tar.gz|*.tgz) tar -xzf "$archive" -C "$tmp" ;;
        *.tar.xz)       tar -xJf "$archive" -C "$tmp" ;;
        *.tar.bz2)      tar -xjf "$archive" -C "$tmp" ;;
        *.zip)          unzip -q "$archive" -d "$tmp" ;;
        *)              echo "ERROR: unknown archive type: $archive" >&2; exit 1 ;;
    esac
    local top
    top="$(find "$tmp" -mindepth 1 -maxdepth 1 -type d | head -n 1)"
    [[ -n "$top" ]] || { echo "ERROR: no top-level directory in $archive" >&2; exit 1; }
    rm -rf "$dest"
    mv "$top" "$dest"
    rm -rf "$tmp"
    trap - RETURN
}

# ---------------------------------------------------------------------------------------------
echo "[1/9] CMake 3.31.12"
if [[ ! -x "$TC/cmake/bin/cmake" ]]; then
    download_verified "cmake-3.31.12-linux-x86_64.tar.gz" \
        "0dc2e9a6860f06bf10bd8fadc03e35d9eeb4df46e33763a7e480e987758f385c" \
        "https://github.com/Kitware/CMake/releases/download/v3.31.12/cmake-3.31.12-linux-x86_64.tar.gz"
    extract_single_top "$DL/cmake-3.31.12-linux-x86_64.tar.gz" "$TC/cmake"
fi

# ---------------------------------------------------------------------------------------------
echo "[2/9] Ninja 1.13.2"
if [[ ! -x "$TC/ninja/ninja" ]]; then
    download_verified "ninja-linux-1.13.2.zip" \
        "5749cbc4e668273514150a80e387a957f933c6ed3f5f11e03fb30955e2bbead6" \
        "https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-linux.zip"
    rm -rf "$TC/ninja"
    mkdir -p "$TC/ninja"
    unzip -q -o "$DL/ninja-linux-1.13.2.zip" -d "$TC/ninja"
    chmod +x "$TC/ninja/ninja"
fi

# ---------------------------------------------------------------------------------------------
echo "[3/9] LLVM 12.0.1 (Ubuntu 16.04 x86_64 tarball)"
if [[ ! -x "$TC/llvm-12.0.1/bin/clang" ]]; then
    download_verified "clang+llvm-12.0.1-x86_64-linux-gnu-ubuntu-16.04.tar.xz" \
        "6b3cc55d3ef413be79785c4dc02828ab3bd6b887872b143e3091692fc6acefe7" \
        "https://github.com/llvm/llvm-project/releases/download/llvmorg-12.0.1/clang%2Bllvm-12.0.1-x86_64-linux-gnu-ubuntu-16.04.tar.xz"
    extract_single_top "$DL/clang+llvm-12.0.1-x86_64-linux-gnu-ubuntu-16.04.tar.xz" "$TC/llvm-12.0.1"
fi

# ---------------------------------------------------------------------------------------------
echo "[4/9] OpenSSL 1.1.1w (shared libs for PkgTool.Core)"
if [[ ! -f "$TC/openssl-1.1.1/lib/libssl.so.1.1" || ! -f "$TC/openssl-1.1.1/lib/libcrypto.so.1.1" ]]; then
    download_verified "openssl-1.1.1w.tar.gz" \
        "cf3098950cb4d853ad95c0841f1f9c6d3dc102dccfcacd521d93925208b76ac8" \
        "https://www.openssl.org/source/openssl-1.1.1w.tar.gz" \
        "https://github.com/openssl/openssl/releases/download/OpenSSL_1_1_1w/openssl-1.1.1w.tar.gz"
    ossl_src="$TC/_openssl-src"
    rm -rf "$ossl_src" "$TC/openssl-1.1.1"
    extract_single_top "$DL/openssl-1.1.1w.tar.gz" "$ossl_src"
    (
        cd "$ossl_src"
        ./config --prefix="$TC/openssl-1.1.1" shared > "$TC/openssl-build.log" 2>&1
        make -j"$(nproc)" >> "$TC/openssl-build.log" 2>&1
        make install_sw >> "$TC/openssl-build.log" 2>&1
    ) || { tail -40 "$TC/openssl-build.log" >&2; exit 1; }
    rm -rf "$ossl_src" "$TC/openssl-build.log"
fi

# ---------------------------------------------------------------------------------------------
echo "[5/9] create-fself 1.2 (OpenOrbis)"
if [[ ! -x "$HOST_BIN/create-fself" ]]; then
    download_verified "create-fself-1.2-binaries.tar.gz" \
        "2c0678bdf207ee4e5ec20791352b57c2d4a243a2651746b0bd669d10d5fab92f" \
        "https://github.com/OpenOrbis/create-fself/releases/download/v1.2/binaries.tar.gz"
    tar -xzf "$DL/create-fself-1.2-binaries.tar.gz" -C "$HOST_BIN" --strip-components=2 "bin/linux/create-fself"
    chmod +x "$HOST_BIN/create-fself"
fi

# ---------------------------------------------------------------------------------------------
echo "[6/9] PkgTool.Core (OpenOrbis toolchain v0.5.3, LLVM-12 build)"
if [[ ! -x "$HOST_BIN/PkgTool.Core" ]]; then
    download_verified "openorbis-toolchain-v0.5.3-llvm-12.zip" \
        "75d1267d1ec29300e9b578d620d7a55fe678a8c0faeaeeb416a67e6d692352d2" \
        "https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/releases/download/v0.5.3/toolchain-llvm-12.zip"
    oo_tmp="$(mktemp -d "$TC/_oo.XXXXXX")"
    trap 'rm -rf "$oo_tmp"' EXIT
    unzip -q "$DL/openorbis-toolchain-v0.5.3-llvm-12.zip" -d "$oo_tmp"
    tar -xzf "$oo_tmp/toolchain-llvm-12.tar.gz" -C "$HOST_BIN" --strip-components=4 \
        "OpenOrbis/PS4Toolchain/bin/linux/PkgTool.Core" \
        "OpenOrbis/PS4Toolchain/bin/linux/LICENSE.txt"
    mv -f "$HOST_BIN/LICENSE.txt" "$HOST_BIN/LibOrbisPkg-LICENSE.txt"
    chmod +x "$HOST_BIN/PkgTool.Core"
    rm -rf "$oo_tmp"
    trap - EXIT
fi

# ---------------------------------------------------------------------------------------------
echo "[7/9] create-gp4 @bf8e66e (built with Go 1.27.1)"
if [[ ! -x "$HOST_BIN/create-gp4" ]]; then
    if [[ ! -x "$TC/go/bin/go" ]]; then
        download_verified "go1.27.1.linux-amd64.tar.gz" \
            "63d339f0da5ab53635a56f2490a7984dfe12dfcff22ad749f63edaf590168445" \
            "https://go.dev/dl/go1.27.1.linux-amd64.tar.gz"
        extract_single_top "$DL/go1.27.1.linux-amd64.tar.gz" "$TC/go"
    fi
    download_verified "create-gp4-bf8e66e.zip" \
        "bf089a7c4c301fe93bc1908fd66d35367cd6ac4548dece60096ade3483a06bee" \
        "https://github.com/OpenOrbis/create-gp4/archive/bf8e66e9e9bdd92e41e1697893bc8098a151fa24.zip"
    gp4_src="$TC/_create-gp4-src"
    rm -rf "$gp4_src" "$TC/_gopath" "$TC/_gocache"
    extract_single_top "$DL/create-gp4-bf8e66e.zip" "$gp4_src"
    (
        cd "$gp4_src/cmd/create-gp4"
        GOTOOLCHAIN=local GOPATH="$TC/_gopath" GOCACHE="$TC/_gocache" GOFLAGS=-mod=mod \
            "$TC/go/bin/go" build -trimpath -o "$HOST_BIN/create-gp4" .
    )
    chmod +x "$HOST_BIN/create-gp4"
    rm -rf "$gp4_src" "$TC/_gopath" "$TC/_gocache"
fi

# ---------------------------------------------------------------------------------------------
echo "[8/9] PacBrew PS4 sysroot (21 packages)"
PACBREW_REPO="https://pacman.mydedibox.fr/pacbrew/packages"
PACBREW_PKGS=(
    "ps4-openorbis-headers-0.5.2-4-any.pkg.tar.xz:056c7fe8b1874f144d3d67464e96a779ff82a230b3179ba4ec43cd5b392c38d7"
    "ps4-openorbis-musl-1.5-2-any.pkg.tar.xz:9efb4e1c02b2004a79438b106e36bf0d311669cfcfdaa669d46caea462087f3f"
    "ps4-openorbis-libcxx-12.0.1-1-any.pkg.tar.xz:26a230e2d53d1ed11732242e7c131d87719d187f5a6f3632c3c4786bf14d3416"
    "ps4-openorbis-orbis-lib-gen-1.3-2-any.pkg.tar.xz:5ea71a7137a1a98eac09e33c4ed36806ecdf1412a4233e1eb0745e497899ec52"
    "ps4-openorbis-vars-1.1-3-any.pkg.tar.xz:ad2353896b1a63e72e52ce52ff490f90682a0e3c24f1a98229881f685ac3fbcf"
    "ps4-openorbis-glm-0.9.9.8-2-any.pkg.tar.xz:63d797098ce710364067e7c0d1ab965fd578930fffd2a293bc545807e3a37e62"
    "ps4-openorbis-zlib-1.3.1-2-any.pkg.tar.xz:2b082d25f34d923e2fd35e0b5f29b19e142e263da4380665bb0e80f0a6378700"
    "ps4-openorbis-bzip2-1.0.6-3-any.pkg.tar.xz:de5e4b3441326b47c9e57693d7e86bc837070c6af4581d60ccdbdb6230f3ffcb"
    "ps4-openorbis-libpng-1.6.37-3-any.pkg.tar.xz:abf49d48a24397c6a2f163fd60344458b662c9411eec215830c4b3d464d0cbb2"
    "ps4-openorbis-freetype-2.10.1-3-any.pkg.tar.xz:a084e5b84f3c39d5bd59ac53dbfdc97f7d74cdad9f439ec4454f8d57c134d6e3"
    "ps4-openorbis-libfribidi-1.0.4-2-any.pkg.tar.xz:e236677e157bb47d9263be2a309495c124dd0c332b53e01e97d643ba24ab9cc1"
    "ps4-openorbis-libass-0.14.0-2-any.pkg.tar.xz:4dc0c2736be2970f961f781960ff3e80cdcfc4a88ac1d382b1a15f7d55c36ebf"
    "ps4-openorbis-ffmpeg-5.0-5-any.pkg.tar.xz:84ac95ed3f66aead48b21ec8b2213a58c06c82e0168450fae9e0e49eba7aecfb"
    "ps4-openorbis-libmpv-0.34.1-6-any.pkg.tar.xz:743d6ef7ef37d94e9aa04ce86d928f7d5fb65ead8ea901191879227f07946abd"
    "ps4-openorbis-sdl2-2.0.18-16-any.pkg.tar.xz:d447992bfe198bbe08230fbeb512e30d90aa3e03f0561e2041fe2c4d7da32bb2"
    "ps4-openorbis-libsamplerate-0.1.9-2-any.pkg.tar.xz:2000952080e06210a6a2db891d84ada45e4a52b5063cecd626c82faa11ce2f79"
    "ps4-openorbis-libopus-1.3-2-any.pkg.tar.xz:30294216af18d0ac759f3b59ccf5eb2538dab9acb02a93d0d458a36432debfce"
    "ps4-openorbis-libconfig-1.7.3-3-any.pkg.tar.xz:e5576042b5f52b8a98eae1f4a7aadde117d040fa7118b08823b49f410130c05a"
    "ps4-openorbis-libcurl-7.80.0-3-any.pkg.tar.xz:249c987a8e41e1b7d320cd3129aa1752416dc19e830714d5a38be6c977f5db98"
    "ps4-openorbis-libjson-c-0.15-2-any.pkg.tar.xz:4ea32ab597afdfded04a0bf873d55d116fa4fd1cf9c45bd6eaa1604e9fda7979"
    "ps4-openorbis-mbedtls-2.16.6-3-any.pkg.tar.xz:7fe7ad512c2ccf7b53865433753b9ddcaf6385eed36b8160d93134fa64f0dc58"
)
SYSROOT="$TC/pacbrew"
STAMP="$SYSROOT/.installed"
WANTED="$(printf '%s\n' "${PACBREW_PKGS[@]}" | cut -d: -f1)"
CURRENT=""
[[ -f "$STAMP" ]] && CURRENT="$(cat "$STAMP")"
if [[ "$CURRENT" != "$WANTED" ]]; then
    # Remove any prior host-test symlinks or partial sysroot before extracting
    rm -rf "$SYSROOT"
    mkdir -p "$SYSROOT"
    for entry in "${PACBREW_PKGS[@]}"; do
        file="${entry%%:*}"
        sha="${entry#*:}"
        download_verified "$file" "$sha" "$PACBREW_REPO/$file"
        tar -xJf "$DL/$file" -C "$SYSROOT" --exclude '.PKGINFO' --exclude '.BUILDINFO' --exclude '.MTREE'
    done
    printf '%s\n' "$WANTED" > "$STAMP"
fi

# ---------------------------------------------------------------------------------------------
echo "[9/9] Third-party source tarballs"
download_verified "ffmpeg-5.0.tar.xz" \
    "51e919f7d205062c0fd4fae6243a84850391115104ccf1efc451733bc0ac7298" \
    "https://ffmpeg.org/releases/ffmpeg-5.0.tar.xz"
download_verified "libmpv-0.34.1.tar.gz" \
    "32ded8c13b6398310fa27767378193dc1db6d78b006b70dbcbd3123a1445e746" \
    "https://github.com/mpv-player/mpv/archive/v0.34.1.tar.gz"
download_verified "freetype-2.10.1.tar.xz" \
    "16dbfa488a21fe827dc27eaf708f42f7aa3bb997d745d31a19781628c36ba26f" \
    "https://downloads.sourceforge.net/project/freetype/freetype2/2.10.1/freetype-2.10.1.tar.xz" \
    "https://download.savannah.gnu.org/releases/freetype/freetype-2.10.1.tar.xz"
download_verified "fribidi-1.0.4.tar.bz2" \
    "94bdfe553e004d8bd095b109e182682311dd511740d5083326d1582f1df237be" \
    "https://github.com/fribidi/fribidi/releases/download/v1.0.4/fribidi-1.0.4.tar.bz2"
download_verified "libass-0.14.0.tar.xz" \
    "881f2382af48aead75b7a0e02e65d88c5ebd369fe46bc77d9270a94aa8fd38a2" \
    "https://github.com/libass/libass/releases/download/0.14.0/libass-0.14.0.tar.xz"
download_verified "libtorrent-rasterbar-2.0.16.tar.gz" \
    "8463b8d786141c3923dbf54ab34e5c3312af9913b591239cb0e30f66ead34b9b" \
    "https://github.com/arvidn/libtorrent/releases/download/v2.0.16/libtorrent-rasterbar-2.0.16.tar.gz"
download_verified "boost-1.86.0-b2-nodocs.tar.xz" \
    "a4d99d032ab74c9c5e76eddcecc4489134282245fffa7e079c5804b92b45f51d" \
    "https://github.com/boostorg/boost/releases/download/boost-1.86.0/boost-1.86.0-b2-nodocs.tar.xz"
download_verified "libsmb2-6.3.tar.gz" \
    "5011003fd091513f897e1ebbb8e1a40af634386df7199716348b7f77569a2790" \
    "https://github.com/sahlberg/libsmb2/archive/refs/tags/libsmb2-6.3.tar.gz"

echo ""
echo "Toolchain ready:"
"$TC/cmake/bin/cmake" --version | head -n 1
echo "ninja $("$TC/ninja/ninja" --version)"
"$TC/llvm-12.0.1/bin/clang" --version | head -n 1
"$TC/llvm-12.0.1/bin/ld.lld" --version
echo "OPENORBIS = $SYSROOT/opt/pacbrew/ps4/openorbis"
