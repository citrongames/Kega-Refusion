#!/usr/bin/env bash
# Linux/WSL. Always produce a locally signed test package, never a release.
set -euo pipefail
cd "$(dirname "$0")/.."
export ANDROID_HOME="${ANDROID_HOME:-$HOME/Android/Sdk}"
export ANDROID_SDK_ROOT="$ANDROID_HOME"
export ANDROID_NDK_ROOT="$ANDROID_HOME/ndk/27.2.12479018"
export ANDROID_NDK_HOME="$ANDROID_NDK_ROOT"
export JAVA_HOME="${JAVA_HOME:-$HOME/Android/toolchains/jdk17}"
export PATH="$JAVA_HOME/bin:$ANDROID_HOME/platform-tools:$PATH"
qt="${KEGA_QT_ROOT:-$HOME/.cache/kegarefusion-qt}/6.10.2"
out=build/android
tools="$ANDROID_HOME/build-tools/36.0.0"
if [[ "${1:-}" != --package-only ]]; then
    python3 tools/prepare-android.py
    python3 tools/prepare-archive.py --platform android
    bash tools/build-core.sh android
    "$qt/android_arm64_v8a/bin/qt-cmake" -S . -B "$out" -GNinja \
        -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
        -DANDROID_PLATFORM=android-28 -DANDROID_ABI=arm64-v8a \
        -DANDROID_NDK="$ANDROID_NDK_ROOT" -DQT_HOST_PATH="$qt/gcc_64" \
        -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON
fi
cmake --build "$out" --target apk -j "${KEGA_ANDROID_JOBS:-3}"
apk="$out/KegaRefusion-android-arm64-v8a-test.apk"
key="$HOME/.android/debug.keystore"
if [[ ! -e "$key" ]]; then
    mkdir -p "$HOME/.android"
    keytool -genkeypair -keystore "$key" -storepass android -keypass android \
        -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 \
        -dname "CN=Android Debug,O=Android,C=US"
fi
"$tools/apksigner" sign --ks "$key" --ks-key-alias androiddebugkey --ks-pass pass:android \
    --key-pass pass:android --out "$apk" \
    "$out/android-build/build/outputs/apk/release/android-build-release-unsigned.apk"
python3 tools/check-android.py "$apk"
echo "$apk"
