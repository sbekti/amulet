"""Build credential-free S3-216 apps. Signing runs separately with ESP-IDF's espsecure."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
ESP = ROOT / "esp32"
ASSET = "amulet-s3-216.bin"
VERSION = r"(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)"


def check(condition, message):
    if not condition:
        raise SystemExit(message)


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT, text=True).strip()


def version(profile):
    base = (ESP / "version.txt").read_text().strip()
    check(re.fullmatch(VERSION, base) and base != "999.0.0", "Invalid version.txt")
    check(max(map(int, base.split("."))) < 2**32, "Version component too large")
    if profile == "bench":
        dirty = ".dirty" if git("status", "--porcelain", "--untracked-files=no") else ""
        base += "+g" + git("rev-parse", "HEAD")[:8] + dirty
    check(len(base) <= 31, "Firmware version too long")
    return base


def check_tag(tag, expected, releases):
    check(tag == "v" + expected, "Tag must match esp32/version.txt")
    for old in releases:
        old = old.strip()
        if re.fullmatch("v" + VERSION, old):
            check(tuple(map(int, old[1:].split("."))) < tuple(map(int, expected.split("."))),
                  f"Already released {old} or newer")


def validate(image, expected):
    check(len(image) <= 4 * 1024**2, "Image exceeds OTA slot")
    check(len(image) >= 352 and image[0] == 0xe9 and image[12:14] == b"\x09\0", "Not an S3 app")
    check(image[48:80].split(b"\0")[0] == expected.encode(), "Unexpected embedded version")
    desc = image[288:352]
    check(desc[:5] == b"MGBD\1" and desc[5] == (31 if "+" in expected else 15) and desc[8:24] == bytes(16)
          and desc[24:56].rstrip(b"\0") == b"waveshare_s3_216"
          and desc[56:] == hashlib.sha256(b"muse-gadget-waveshare-s3-216").digest()[:8],
          "Wrong board or missing recovery support")
    check(not re.search(rb"mgst_[A-Za-z0-9_-]{43}", image), "Embedded SDK token")


def sizes(profile, tailnet=False):
    target = ESP / ("build-amulet-" + profile + ("-tailnet" if tailnet else ""))
    elf = target / "muse-gadget.elf"
    image = (target / ("muse-gadget.bin" if tailnet else ASSET)).read_bytes()
    check(image[176:208] == hashlib.sha256(elf.read_bytes()).digest(), "Image and ELF differ")
    sections = subprocess.check_output(["size", "-A", elf], text=True)
    sizes = {name: int(n) for name, n in re.findall(r"^(\.\S+)\s+(\d+)", sections, re.M)}
    # The S3 XIP linker reserves whole 64 KiB pages before external BSS.
    page = 64 * 1024
    mapped = (sizes[".ext_ram.dummy"] + page - 1) // page * page
    report = dict(profile=profile, xip_reserved_bytes=mapped, sections_bytes={name: sizes[name] for name in (
        ".flash.text", ".flash.rodata", ".iram0.text", ".iram0.vectors",
        ".dram0.data", ".dram0.bss", ".ext_ram.bss")})
    if tailnet:
        report.update(tailnet=True, unsigned_bytes=len(image), projected_slot_free_bytes=0x3ff000 - len(image))
    else:
        report.update(signed_bytes=len(image), slot_free_bytes=4 * 1024**2 - len(image))
    return report


def microlink(target):
    revision = "ebfd26ac770422f84492756efc298a11363d0f30"
    source = target / ("microlink-" + revision)
    if not source.exists():
        target.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=target) as tmp:
            archive = Path(tmp) / "source.tar.gz"
            urllib.request.urlretrieve("https://codeload.github.com/CamM2325/microlink/tar.gz/" + revision, archive)
            check(hashlib.sha256(archive.read_bytes()).hexdigest() ==
                  "287d6b4a713b86465915e6b4855ee8dc5cbc421f603d697a507466e286034ae6", "Unexpected MicroLink archive")
            with tarfile.open(archive) as tar:
                tar.extractall(tmp, filter="data")
            (Path(tmp) / source.name).rename(source)
    # Keep the verified source intact. Only the experimental component uses
    # Amulet's reusable PSRAM task slots and application-wide cJSON hooks.
    patch = Path(__file__).with_name("microlink.patch").resolve()
    digest = hashlib.sha256(patch.read_bytes()).hexdigest()[:16]
    component = target / f"{source.name}-{digest}" / "microlink"
    if not component.exists():
        component.parent.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=target) as tmp:
            work = Path(tmp) / "microlink"
            shutil.copytree(source / "components" / "microlink", work)
            # The upstream archive uses CRLF.
            for name in re.findall(r"^--- a/(.+)$", patch.read_text(), re.M):
                path = work / name
                path.write_text(path.read_text())
            subprocess.run(["patch", "-p1", "--batch", "--fuzz=0", "-i", patch], cwd=work, check=True)
            work.rename(component)
    return component


def check_tailnet(flags):
    for flag in ("ML_PACKET_FILTER_ENFORCE", "ML_DERP_VERIFY_CERT", "ML_CTRL_TLS", "ML_CTRL_TLS_VERIFY_CERT"):
        check(f"CONFIG_{flag}=y" in flags, f"Missing {flag}")
    for flag in ("ML_SUBNET_ROUTER", "ML_ENABLE_CONFIG_HTTPD", "ML_OTA_ROLLBACK", "ML_ENABLE_CELLULAR"):
        check(f"CONFIG_{flag}=y" not in flags, f"Unexpected {flag}")
    check('CONFIG_ML_CTRL_HOST="controlplane.tailscale.com"' in flags, "Unexpected control server")
    # MicroLink's coordinator prints the sign-in URL at debug level.
    check(any(f"CONFIG_LOG_MAXIMUM_LEVEL={level}" in flags for level in range(4)),
          "Debug logging can expose the Tailscale sign-in URL")


def build(profile, tailnet=False):
    bench = profile == "bench"
    target = ESP / ("build-amulet-" + profile + ("-tailnet" if tailnet else ""))
    overlays = ["sdkconfig.defaults", "devices/sdkconfig.muse", "devices/sdkconfig.muse-waveshare-s3-216",
                "devices/sdkconfig.muse-apps"]
    if bench:
        overlays.append("devices/sdkconfig.muse-bench")
    overlays.extend(["devices/sdkconfig.amulet", "devices/sdkconfig.amulet-ota"])
    extra = []
    if tailnet:
        overlays.append("devices/sdkconfig.amulet-tailnet")
        extra.append(f"-DEXTRA_COMPONENT_DIRS={microlink(target)}")
    expected = version(profile)
    config = target / "sdkconfig"
    # A cached sdkconfig overrides every overlay, so regenerate it when an overlay or a Kconfig file changed; keeping
    # it otherwise keeps builds incremental.
    inputs = [ESP / o for o in overlays] + [*ESP.glob("components/*/Kconfig*"), *ESP.glob("main/Kconfig*")]
    if config.exists() and any(p.stat().st_mtime > config.stat().st_mtime for p in inputs):
        config.unlink()
    subprocess.run(["idf.py", "-B", target, *extra, "-DIDF_TARGET=esp32s3", f"-DSDKCONFIG={config}",
                    "-DSDKCONFIG_DEFAULTS=" + ";".join(overlays), f"-DPROJECT_VER={expected}", "build"],
                   cwd=ESP, check=True)
    flags = set(config.read_text().splitlines())
    check(("CONFIG_MUSE_CHARM_TAILNET=y" in flags) == tailnet, "Unexpected Tailscale profile")
    if tailnet:
        check_tailnet(flags)
    for name in ("MUSE_CHARM_OTA", "MBEDTLS_HAVE_TIME_DATE", "SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT"):
        check(f"CONFIG_{name}=y" in flags, f"Missing {name}")
    for name in ("MUSE_BENCH_IMAGE", "MUSE_GADGET_AUTOMATION", "MUSE_GADGET_TEST_BUILD", "MUSE_PAIR_CONFIRM_CONSOLE",
                 "MUSE_CHARM_WIRELESS_BENCH"):
        check((f"CONFIG_{name}=y" in flags) == bench, f"Unexpected {name}")
    check('CONFIG_GADGET_SDK_TOKEN=""' in flags and "CONFIG_HOMEHUB_DEV_BUILD=y" not in flags
          and "CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES=y" not in flags, "Unsafe build profile")
    data = (target / "muse-gadget.bin").read_bytes()
    validate(data, expected)
    check(len(data) <= 0x3ff000, "No room for signature")
    print(f"Checked {profile} {expected}: {len(data)} bytes before signing")


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", choices=("bench", "release", "check-tag"))
    parser.add_argument("--size", action="store_true")
    parser.add_argument("--tailnet", action="store_true", help="isolated unsigned Tailscale experiment")
    args = parser.parse_args()
    profile = args.profile
    if args.size:
        print(json.dumps(sizes(profile, args.tailnet)))
    elif profile == "check-tag":
        check_tag(os.environ["GITHUB_REF_NAME"], version("release"), sys.stdin)
    else:
        build(profile, args.tailnet)
