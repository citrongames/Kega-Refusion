#!/usr/bin/env python3
"""Stage Android-only ARM64 dependencies, reusing the pinned desktop sources."""
import hashlib
import os
from pathlib import Path
import runpy
import shutil
import subprocess
import tarfile
import urllib.request
from safe_tar import extract_verified_tar

root = Path(__file__).resolve().parents[1]
tools = root / 'tools'
deps = root / 'build/deps'
work = deps / 'android'
prefix = work / 'prefix'
ndk = Path(os.environ['ANDROID_NDK_ROOT'])
llvm = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin'
os.environ['PATH'] = str(llvm) + os.pathsep + os.environ['PATH']
jobs = str(min(6, os.cpu_count() or 2))
work.mkdir(exist_ok=True, parents=True)

def run(cwd, *args):
    subprocess.run(args, cwd=cwd, check=True)

def unpack(archive, name):
    if not (work / name).is_dir():
        with tarfile.open(archive) as tar:
            extract_verified_tar(tar, work, (m for m in tar if m.isfile() or m.isdir()))
    return work / name

def build_tls():
    ssl = runpy.run_path(str(tools / 'prepare-openssl-windows.py'))
    ssl['verified_archive']()
    target = work / 'qt-tls'
    src = target / ('openssl-' + ssl['VERSION'])
    if not src.is_dir():
        with tarfile.open(ssl['ARCHIVE']) as tar:
            extract_verified_tar(tar, target)
    # Qt looks for LibName_3.so, including the dependency of libssl itself.
    config = src / 'Configurations/15-android.conf'
    config.write_text(config.read_text().replace('shared_extension => ".so"',
                                                 'shared_extension => "_3.so"'))
    run(src, './Configure', 'android-arm64', '-D__ANDROID_API__=28', 'shared',
        '-Wl,-z,max-page-size=16384', 'no-tests', 'no-apps', 'no-module', 'no-docs',
        '--libdir=lib', '--prefix=' + str(prefix))
    # The upstream libssl rule links with -lcrypto. Resolve it to the same
    # shared object as Qt and the host, never to a private second static copy.
    alias = src / 'libcrypto.so'
    if not alias.is_symlink():
        alias.symlink_to('libcrypto_3.so')
    run(src, 'make', '-j4', 'build_libs')
    run(src, 'make', 'install_dev')
    for lib in ('libssl_3.so', 'libcrypto_3.so'):
        shutil.copy2(src / lib, prefix / 'lib' / lib)

def build_sdl():
    name = 'SDL2-2.32.10'
    archive = deps / 'downloads' / (name + '.tar.gz')
    archive.parent.mkdir(parents=True, exist_ok=True)
    if not archive.exists():
        urllib.request.urlretrieve('https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/' + archive.name, archive)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != '5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165':
        raise SystemExit('SDL2 source checksum mismatch')
    src = unpack(archive, name)
    # Qt owns the Activity. Feed its gamepad events into SDL's virtual
    # joystick driver without starting a second SDLActivity / HID service.
    options = src / 'CMakeLists.txt'
    options.write_text(options.read_text().replace('virtual-joystick driver" ON SDL_HIDAPI OFF)',
                                                    'virtual-joystick driver" ON SDL_JOYSTICK OFF)'))
    drivers = src / 'src/joystick/SDL_joystick.c'
    drivers.write_text(drivers.read_text().replace('&SDL_ANDROID_JoystickDriver,', ''))
    # No SDLActivity exists in a Qt process. The default Android mapping
    # file and manifest environment lookups would nevertheless call into
    # SDL's uninitialized Java bindings at SDL_InitSubSystem time.
    for file, old, new in [
        ('joystick/SDL_gamecontroller.c',
         'return SDL_snprintf(path, size, "%s/controller_map.txt", SDL_AndroidGetInternalStoragePath()) < size;',
         'return SDL_FALSE; /* Qt owns controller settings. */'),
        ('stdlib/SDL_getenv.c', 'Android_JNI_GetManifestEnvironmentVariables();',
         '/* Qt owns process environment. */'),
    ]:
        path = src / 'src' / file
        text = path.read_text()
        if old not in text and new not in text:
            raise RuntimeError(f'Unexpected SDL source: {file}')
        path.write_text(text.replace(old, new))
    run(work, 'cmake', '-G', 'Ninja', '-S', src, '-B', 'sdl',
        '-DCMAKE_TOOLCHAIN_FILE=' + str(ndk / 'build/cmake/android.toolchain.cmake'),
        '-DANDROID_PLATFORM=android-28', '-DANDROID_ABI=arm64-v8a', '-DCMAKE_BUILD_TYPE=Release',
        '-DSDL_HIDAPI=OFF', '-DSDL_HAPTIC=ON', '-DSDL_VIRTUAL_JOYSTICK=ON',
        '-DSDL_STATIC=ON', '-DSDL_SHARED=OFF', '-DSDL_TEST=OFF', '-DSDL_TESTS=OFF',
        '-DCMAKE_POSITION_INDEPENDENT_CODE=ON', '-DCMAKE_INSTALL_PREFIX=' + str(prefix))
    run(work, 'cmake', '--build', 'sdl', '-j', jobs)
    run(work, 'cmake', '--install', 'sdl')

def build_video():
    video = runpy.run_path(str(tools / 'prepare-video.py'))
    out = work / 'ffmpeg'
    out.mkdir(exist_ok=True)
    if not (out / 'src').exists():
        (out / 'src').symlink_to(video['source'](), target_is_directory=True)
    run(out, './src/configure', '--arch=aarch64', '--target-os=android', '--enable-cross-compile',
        '--cc=aarch64-linux-android28-clang', '--ar=llvm-ar', '--ranlib=llvm-ranlib', '--nm=llvm-nm',
        '--strip=llvm-strip', '--prefix=../prefix', '--disable-everything', '--disable-autodetect',
        '--disable-programs', '--disable-doc', '--disable-debug', '--enable-static', '--disable-shared',
        '--enable-pic', '--disable-network', '--disable-avdevice', '--disable-avfilter', '--disable-swscale',
        '--disable-swresample', '--disable-postproc', '--disable-iconv', '--enable-zlib',
        '--enable-encoder=png,aac', '--enable-muxer=mov')
    run(out, 'make', '-j' + jobs, 'install')

if __name__ == '__main__':
    for name, build, output in [('sdl', build_sdl, 'libSDL2.a'),
                                ('tls', build_tls, 'libssl_3.so'),
                                ('video', build_video, 'libavformat.a')]:
        stamp = work / (name + '.ready')
        if not (prefix / 'lib' / output).exists() or (name == 'sdl' and not stamp.exists()):
            print('Building', name, flush=True)
            build()
            stamp.touch()
