#!/usr/bin/env python3
"""NG25: verify a V7 Player release package (scripts/build-v7-release.sh) against its staged files and compiler output.

Checks: the PS4 package's integrity and signature (PkgTool), every packaged file byte for byte against the staging
directory, the title identity of the edition (TITLE, TITLE_ID, CONTENT_ID, APP_VER), its icon, the licence, notices
and source note in every package, no engineering content (Validation suite, test clips), the executable's edition
tag and release identity, and the engine's parts (V7's FFmpeg filters and PS4 hardware decoder) present.
1.1.0: the native video path as a release - category "gd" with its memory attribute, the editions' titles and V7
Player's own data folder (never the native test title VNPL00001 or its folder, no first-start copy), no Smart Audio
Matching (private), the account's catalog order read (never written).
Usage: verify_release.py <lite|premium|seerr> <release id> <version> <build dir> <pkg> <new output dir> [--title T] [--title-id ID] [--data-dir D]
"""

import argparse
import importlib.util
from pathlib import Path
import re
import shutil
import sys

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
_spec = importlib.util.spec_from_file_location("verify_package", REPO / "tests/v7-ng3-recovery/verify_package.py")
vp = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(vp)
require, digest, run = vp.require, vp.digest, vp.run

EDITIONS = {
    "lite": ("V7 Player Lite", "IPTV00002", "assets/icon0.png", "assets/pic1.png", "lite", "/data/PS4IPTV/"),
    "premium": ("V7 Player Premium", "IPTV00003", "assets/icon0-premium.png", "assets/pic1-premium.png", "premium", "/data/PS4IPTV/"),
    "seerr": ("V7 Player Seerr", "SRPL00001", "assets/icon0-premium.png", "assets/pic1-premium.png", "premium", "/data/V7SEERR/"),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("edition", choices=tuple(EDITIONS))
    parser.add_argument("release_id")
    parser.add_argument("version")
    parser.add_argument("build")
    parser.add_argument("pkg")
    parser.add_argument("out")
    parser.add_argument("--title")
    parser.add_argument("--title-id")
    parser.add_argument("--data-dir")
    args = parser.parse_args()
    edition, release_id, version = args.edition, args.release_id, args.version
    build, pkg, out = (Path(p).resolve() for p in (args.build, args.pkg, args.out))
    title, title_id, icon, pic1, edition_tag, data_dir = EDITIONS[edition]
    if args.title is not None:
        title = args.title
    if args.title_id is not None:
        title_id = args.title_id
    if args.data_dir is not None:
        data_dir = args.data_dir
    major, minor, patch = (int(x) for x in version.split("."))
    app_ver = "%02d.%d%d" % (major, minor, patch)
    content_id = f"IV0001-{title_id}_00-{title_id}0002000"

    out.mkdir(parents=True)
    work_pkg = out / pkg.name
    shutil.copyfile(pkg, work_pkg)
    require(digest(work_pkg) == digest(pkg), "package copy failed")
    env = dict(vp.os.environ, DOTNET_SYSTEM_GLOBALIZATION_INVARIANT="1", DOTNET_ROLL_FORWARD="Major",
               LD_LIBRARY_PATH=str(vp.TOOLS / "openssl-1.1.1/lib"))
    pkg_tool = vp.TOOLS / "host-bin/PkgTool.Core"

    def pkg_run(command, *params):
        return run([pkg_tool, command, *params], out / (command + "-" + str(params[-1]).split("/")[-1] + ".txt"), env)

    checked = pkg_run("pkg_validate", work_pkg)
    require(re.findall(r"^\[(?!OK\])[^\]]+\]", checked, re.M) == [] and checked.count("[OK]") >= 28,
            "package integrity or signature check failed")
    listed = pkg_run("pkg_listentries", work_pkg)
    indices = {col[-1]: col[3] for line in listed.splitlines() if (col := line.split()) and col[0].startswith("0x")}
    extracted = out / "extracted"
    pkg_run("pkg_extract", "--passcode", "0" * 32, work_pkg, extracted)
    payload = extracted / "uroot"
    stage = build / "pkg_romfs"
    expected = {p.relative_to(stage).as_posix(): p for p in stage.rglob("*") if p.is_file()}
    expected["eboot.bin"] = build / "eboot.bin"
    expected["sce_sys/param.sfo"] = build / "package-metadata/param.sfo"
    for name, entry in {"sce_sys/param.sfo": "PARAM_SFO", "sce_sys/icon0.png": "ICON0_PNG",
                        "sce_sys/pic1.png": "PIC1_PNG"}.items():
        pkg_run("pkg_extractentry", work_pkg, indices[entry], payload / name)
    actual = {p.relative_to(payload).as_posix(): p for p in payload.rglob("*") if p.is_file()}
    require(set(actual) - set(expected) <= {"sce_sys/keystone"}, f"unexpected entries: {set(actual) - set(expected)}")
    require(set(expected) <= set(actual), f"missing entries: {set(expected) - set(actual)}")
    for name in set(expected) - {"sce_sys/param.sfo"}:
        require(digest(actual[name]) == digest(expected[name]), f"package payload differs at {name}")

    fields = vp.sfo_fields(actual["sce_sys/param.sfo"].read_bytes())
    require(fields.get("TITLE") == title, f"title {fields.get('TITLE')!r}, expected {title!r}")
    require(fields.get("TITLE_ID") == title_id and fields.get("CONTENT_ID") == content_id, "wrong title identity")
    require(fields.get("APP_VER") == fields.get("VERSION") == app_ver, f"APP_VER {fields.get('APP_VER')}, expected {app_ver}")
    # 1.1.0: the native path's package, as the NATIVE checkpoints the console ran (4608 MiB of direct memory)
    require(fields.get("CATEGORY") == "gd", f"category {fields.get('CATEGORY')!r}, expected 'gd'")
    require(fields.get("ATTRIBUTE") == 536870912, f"attribute {fields.get('ATTRIBUTE')!r}, expected 536870912")

    require(digest(actual["sce_sys/icon0.png"]) == digest(REPO / icon), f"the icon is not {icon}")
    require(digest(actual["sce_sys/pic1.png"]) == digest(REPO / pic1), f"the start image is not {pic1}")
    for name, source in (("LICENSE.txt", "LICENSE"), ("NOTICE.txt", "NOTICE"), ("SOURCE.txt", "docs/SOURCE.txt")):
        require(name in actual and digest(actual[name]) == digest(REPO / source), f"{name} missing or not {source}")
    engineering = [n for n in actual if n.startswith("assets/hw-validation/")]
    require(not engineering, f"test clips in a release package: {engineering[:3]}")

    project = "ps4iptv"
    exe, oelf = build / project, build / f"{project}.oelf"
    self_bytes = actual["eboot.bin"].read_bytes()
    segments = vp.self_segments(self_bytes, oelf.read_bytes())
    missing = vp.find_missing_data(exe.read_bytes(), segments)
    require(not missing, f"initialized data lost in SELF conversion: {missing}")
    other = "lite" if edition_tag == "premium" else "premium"
    require(f"V7-EDITION:{edition_tag}".encode() + b"\0" in self_bytes, "edition tag missing")
    require(f"V7-EDITION:{other}".encode() + b"\0" not in self_bytes, "the other edition's tag is present")
    require(release_id.encode() + b"\0" in self_bytes, "release identity missing from the executable")
    build_info_h = (build / "generated/build_info.h").read_text(encoding="utf-8", errors="replace")
    m_hash = re.search(r'#define\s+BUILD_GIT_HASH\s+"([^"]+)"', build_info_h)
    require(m_hash is not None and m_hash.group(1) != "unknown",
            f"BUILD_GIT_HASH missing or unknown in build_info.h: {m_hash.group(1) if m_hash else None!r}")
    git_hash = m_hash.group(1)
    require(git_hash.encode() + b"\0" in self_bytes, f"BUILD_GIT_HASH {git_hash!r} missing from the executable")
    # NG27: no folder of the build machine in the executable (source paths recorded by __FILE__ are repository-relative)
    require(str(REPO).encode() not in self_bytes and (str(Path.home()) + "/").encode() not in self_bytes,
            "the build machine's folder names are in the executable")
    symbols = run(["nm", "-P", "--defined-only", exe], out / "symbols.txt")
    defined = {parts[0] for line in symbols.splitlines() if len(parts := line.split()) >= 2}
    # 1.1.0: the native path, in the package's own data folder; nothing of the native test title, no Smart Audio Matching
    require("v7_heap_state" in defined and any(d.startswith("_ZN6native6screen") for d in defined),
            "the native video path is not in the executable")
    require(data_dir.encode() + b"\0" in self_bytes
            and (data_dir + "playlists/").encode() + b"\0" in self_bytes
            and (data_dir + "hwdec").encode() + b"\0" in self_bytes,
            f"expected data folder {data_dir!r} (and playlists/, hwdec) not found in the executable")
    require(b"V7NATIVE" not in self_bytes and b"VNPL00001" not in self_bytes,
            "the native test title or its folder is in a release package")
    if edition == "seerr":
        for forbidden in (b"/data/PS4IPTV/", b"/data/PS4IPTV/\0", b"/data/PS4IPTV/playlists/\0",
                          b"/data/PS4IPTV/hwdec\0", b"IPTV00002", b"IPTV00003"):
            require(forbidden not in self_bytes, f"isolation breach: {forbidden!r} found in Seerr executable")
        for prefix, what in (("_ZN12SeerrService", "SeerrService"), ("_ZN5seerr", "seerr API")):
            require(any(d.startswith(prefix) for d in defined), f"{what} symbols ({prefix}*) missing from Seerr executable")
    for name, what in (("_ZN6native10firststart", "the test title's first-start copy"),
                       ("_ZN10audiomatch", "Smart Audio Matching"), ("_ZN10smartaudio", "Smart Audio Matching")):
        found = sorted(d for d in defined if d.startswith(name))
        require(not found, f"{what} is in a release package: {found[:2]}")
    require(any(d.startswith("_ZN13stremio_order8fromUser") for d in defined)
            and b"premiumPrefs\0" in self_bytes and b"saveCatalogWeights" not in self_bytes,
            "the account's catalog order is not read, or something would write it")
    for needed in ("ff_vf_v7video", "ff_vf_v7colour", "ff_h264_ps4_decoder", "ff_hls_demuxer",
                   "_ZN8Playback11onPreloadedEm", "v7_edition_tag"):
        require(needed in defined, f"{needed} missing from the executable")
    require("_ZN7screens15makeConsoleTestER3App" not in defined, "the Validation suite is in a release package")
    # NG26: no engineering or diagnostic screen and no developer overlay in a consumer package (CMakeLists.txt,
    # PS4IPTV_ENGINEERING): the Validation suite, the benches, the download engine's counters, the text and hardware
    # decoder test screens, the technical info's engineering column. The viewer's panel and the subtitle preview's
    # renderer are there
    for name, what in (("HwdecTestScreen", "the hardware decoder test screen"), ("TextTestScreen", "the text test screen"),
                       ("DownloadDiagnostics", "the download diagnostics screen"), ("N5bench", "a bench"),
                       ("ConsoleTest", "the Validation suite"), ("9InfoPanel9setDetail", "the engineering info column")):
        found = sorted(d for d in defined if name in d)
        require(not found, f"{what} is in a release package: {found[:2]}")
    for name in ("_ZN7screens9InfoPanel3setE", "_ZN7screens15playbackSummaryE", "_ZN9subrender8Renderer6renderE"):
        require(any(d.startswith(name) for d in defined), f"{name}... missing from the executable")
    # NG27: Stremio torrents are core (both editions): V7's BitTorrent engine (libtorrent), its libmpv reader and the
    # torrent download job are linked, with the peer-to-peer notice and the torrent settings
    for name in ("_ZN7torrent6Engine4openE", "_ZN7torrent6bridge7installEP10mpv_handle", "_ZN9torrentdl3runE",
                 "_ZN10libtorrent7session"):
        require(any(d.startswith(name) for d in defined), f"{name}... (the torrent engine) missing from the executable")
    require(all(m in self_bytes for m in (b"torrent.notice.title\0", b"settings.torrents\0")),
            "the torrent notice or settings are missing")
    # NG27-FIX1: the Stremio account is core (both editions): sign-in by phone (QR drawn on the console) or e-mail,
    # the official account API and link service, the synced Stremio source and its manager
    for name in ("_ZN14StremioAccount4syncE", "_ZN14StremioAccount10linkCreateE", "_ZN2qr6encodeE"):
        require(any(d.startswith(name) for d in defined), f"{name}... (the Stremio account) missing from the executable")
    require(all(m in self_bytes for m in (b"https://api.strem.io\0", b"https://link.stremio.com\0", b"stremio-link\0",
                                          b"stremio-manager\0", b"stremio.sign_in_email\0")),
            "the Stremio account's services or sign-in screens are missing")
    # NG28 (both editions): WebP posters (libwebp's decoder), Stremio catalogs page by page, 4K pictures halved on the
    # graphics processor (the v7colour filter's modes and the fit kernel)
    for name in ("WebPDecodeRGBAInto", "WebPGetFeaturesInternal", "v7colour_modes", "v7colour_open2"):
        require(name in defined, f"{name} (NG28: WebP posters or the 4K halving) missing from the executable")
    require(all(m in self_bytes for m in (b"browse.loading_more\0", b"enhance.idle.large\0", b"larger than 3840x2176\0",
                                          b"halve a picture larger than 1920x1088")),
            "NG28 catalog pages or the 4K halving are missing")
    # NG28-FIX1 (both editions): Home's source selector, films' pictures due on time (pull clock) and its diagnostics
    for name in ("_ZN12sourceswitch7entriesE", "_ZN7screens18makeSourceSwitcherE"):
        require(any(d.startswith(name) for d in defined), f"{name}... (NG28-FIX1: the source selector) missing from the executable")
    require(all(m in self_bytes for m in (b"source-switcher\0", b"switch.title\0", b"connect.back_to\0",
                                          b"session pacing (NG28-FIX1)", b"info.dropped_value_waits\0")),
            "NG28-FIX1 source selector or pacing diagnostics are missing")
    size = pkg.stat().st_size
    print(f"{pkg.name}: {checked.count('[OK]')} integrity checks, {len(actual)} files, {title} {app_ver} "
          f"({content_id}), release {release_id}, {size / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
