#!/usr/bin/env python3
"""Check the signed ARM64 package. Never install it or touch a connected device."""
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import zipfile

root = Path(__file__).resolve().parents[1]
tools = Path(os.environ["ANDROID_HOME"]) / "build-tools/36.0.0"
apk = Path(sys.argv[1]).resolve()
release = "--release" in sys.argv[2:]

def require(ok, message):
    if not ok:
        raise SystemExit(message)

subprocess.run([tools / "apksigner", "verify", "--verbose", apk], check=True)
subprocess.run([tools / "zipalign", "-c", "-P", "16", "4", apk], check=True)
badging = subprocess.check_output([tools / "aapt", "dump", "badging", apk], text=True)
if release:
    # Public SHA-256 fingerprint of the original APK signing certificate.
    expected = "1f9e363e7ba45bcb2cec3abc4fa0f4a587e28177a1af866902eec20d62953f2e"
    certs = subprocess.check_output([tools / "apksigner", "verify", "--print-certs", apk], text=True)
    require(re.findall(r"^Signer #\d+ certificate SHA-256 digest: (\w+)$", certs, re.M) == [expected],
            "Unexpected Android release certificate")
    version = re.search(r"project\(KegaRefusion VERSION ([0-9.]+)", (root / "CMakeLists.txt").read_text())[1]
    major, minor, patch = map(int, version.split("."))
    code = major * 10000 + minor * 100 + patch
    require(f"package: name='io.github.citrongames.kegarefusion' versionCode='{code}' versionName='{version}'"
            in badging, "Wrong release app ID or version")
    require("application-debuggable" not in badging and "application-testOnly" not in badging,
            "Debug or test-only manifest")
for field in ("native-code: 'arm64-v8a'", "sdkVersion:'28'", "targetSdkVersion:'36'",
              "launchable-activity: name='io.github.citrongames.kegarefusion.KegaActivity'"):
    require(field in badging, f"Missing {field}")
require("MANAGE_EXTERNAL_STORAGE" not in badging, "Unexpected broad storage permission")
for permission in ("INTERNET", "ACCESS_NETWORK_STATE"):
    require(f"android.permission.{permission}'" in badging, f"Missing network permission {permission}")
def check_imports(ndk, work, libraries):
    # A DT_NEEDED check alone misses a strong reference to a symbol added
    # after minSdk, or to an entry point only present in the host process.
    sysroot = ndk / "sysroot/usr/lib/aarch64-linux-android/28"
    paths = {p.name: p for p in sysroot.glob("*.so") if p.read_bytes()[:4] == b"\x7fELF"}
    paths.update({name: Path(work) / name for name in libraries})
    definitions, imports, dependencies = {}, {}, {}
    for name, path in paths.items():
        definitions[name], imports[name] = set(), set()
        symbols = subprocess.check_output([ndk / "bin/llvm-nm", "-D", "-P", path], text=True)
        for line in symbols.splitlines():
            fields = line.split()
            if len(fields) < 2 or fields[1] in ("w", "v"):
                continue
            table = imports if fields[1] == "U" else definitions
            table[name].add(fields[0].split("@")[0])
        dynamic = subprocess.check_output([ndk / "bin/llvm-readelf", "-d", path], text=True)
        dependencies[name] = set(re.findall(r"NEEDED.*?\[(.*?)\]", dynamic))
    for lib in libraries:
        seen, pending = set(), [lib]
        while pending:
            name = pending.pop()
            if name in seen:
                continue
            require(name in paths, f"Missing dependency {name} for {lib}")
            seen.add(name)
            pending.extend(dependencies[name])
        missing = imports[lib] - set.union(*(definitions[n] for n in seen))
        require(not missing, f"Unresolved imports on API 28 in {lib}: {sorted(missing)}")


with zipfile.ZipFile(apk) as archive, tempfile.TemporaryDirectory() as work:
    names = set(archive.namelist())
    if release:
        for name in names:
            require(not name.lower().endswith((".log", ".p12", ".keystore", ".jks", ".dbg", ".pdb",
                                               ".sym", ".debug", "debugprobeskt.bin")), f"Release artifact: {name}")
    # Release builds shorten resource file names. Resolve the real launcher
    # entry from the installed manifest and check the compiled layers.
    icon = next((line.split("'")[1] for line in badging.splitlines() if line.startswith("application-icon-")), "")
    require(icon in names, "Missing launcher icon")
    layers = subprocess.check_output([tools / "aapt", "dump", "xmltree", apk, icon], text=True)
    require(all("E: " + name in layers for name in ("adaptive-icon", "background", "foreground")),
            "Missing adaptive launcher layers")
    resources = subprocess.check_output([tools / "aapt", "dump", "resources", apk], text=True)
    for cue in ("move", "confirm", "back"):
        require(f":raw/kega_{cue}:" in resources, f"Missing menu sound {cue}")
    for lang in ("en.json", "ru.json"):
        require(archive.read("assets/languages/" + lang) == (root / "languages" / lang).read_bytes(),
                f"Wrong translation file {lang}")
    require("assets/languages/qtbase_ru.qm" in names, "Missing Qt translations")
    for item in (root / "docs/signatures").iterdir():
        require(archive.read("assets/docs/signatures/" + item.name) == item.read_bytes(),
                f"Wrong identification database or license: {item.name}")
    for zone in (root / "pico-zones").glob("*.pico-zones.json"):
        require("assets/pico-zones/" + zone.name in names, f"Missing {zone.name}")
    for path in names:
        if path.startswith("assets/"):
            require(Path(path).suffix.lower() not in {".gg", ".sms", ".md", ".32x", ".cue", ".iso", ".chd", ".krm", ".krs", ".srm", ".mmi", ".atf"}, f"Unexpected content {path}")
    libs = {Path(p).name for p in names if p.startswith("lib/") and p.endswith(".so")}
    required = {"libKegaRefusion_arm64-v8a.so", "libgenesis_plus_gx_libretro.so",
                "libgenesis_plus_gx_libretro_linkpeer.so", "libcrypto_3.so", "libssl_3.so",
                "libplugins_tls_qopensslbackend_arm64-v8a.so", "libQt6Multimedia_arm64-v8a.so"}
    require(required <= libs, f"Missing libraries {required-libs}")
    ndk = Path(os.environ["ANDROID_NDK_ROOT"]) / "toolchains/llvm/prebuilt/linux-x86_64"
    for lib in sorted(libs):
        name = "lib/arm64-v8a/" + lib
        blob = archive.read(name)
        require(blob[:6] == b"\x7fELF\x02\x01" and struct.unpack_from("<H",blob,18)[0]==183, f"Wrong ABI {lib}")
        off = struct.unpack_from("<Q",blob,32)[0]
        size,count = struct.unpack_from("<HH",blob,54)
        for i in range(count):
            entry = off+i*size
            if struct.unpack_from("<I",blob,entry)[0]==1:
                require(struct.unpack_from("<Q",blob,entry+48)[0]>=16384, f"Not 16 KB aligned: {lib}")
        path=Path(work)/lib
        path.write_bytes(blob)
        if release:
            sections = subprocess.check_output([ndk / "bin/llvm-readelf", "-SW", path], text=True)
            require(not re.search(r"\s\.(?:z?debug_|symtab\s)", sections), f"Unstripped library: {lib}")
        if lib.startswith("libKegaRefusion"):
            exported = subprocess.check_output([ndk / "bin/llvm-nm", "-D", path], text=True)
            require(" T main\n" in exported, "Missing Qt entry point")
            require(" T JNI_OnLoad" not in exported, "Unexpected SDLActivity bootstrap")
        if lib.startswith("libgenesis_plus"):
            symbols = subprocess.check_output([ndk / "bin/llvm-nm", "-D", path], text=True)
            for sym in ["retro_init", "retro_load_game", "retro_run", "retro_serialize", "retro_unserialize",
                        "retro_kegarefusion_android_media_open"]:
                require(" T "+sym in symbols, f"Missing {sym} in {lib}")
    check_imports(ndk, work, libs)
    print(f"ARM64 APK passed: {len(libs)} libraries, {sum(p.endswith('.pico-zones.json') for p in names)} Pico maps, {apk.stat().st_size/1048576:.1f} MiB")
