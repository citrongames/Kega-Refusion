# Android ARM64

Kega Refusion uses the same emulation core, gamepad interface, input mappings,
audio thread, video renderer and game library as the desktop builds. The APK
requires Android 9 (API 28) or later, ARM64 and OpenGL ES 3.0. Download the signed APK from [GitHub Releases](https://github.com/citrongames/Kega-Refusion/releases/latest).
Install subsequent release APKs over the existing installation. The desktop updater does not install them.

Test builds use a different signature. Before uninstalling a test build, export any
saves you need and verify the copies. Uninstalling clears private app storage.

## Using the application

- Launch in landscape. The library opens first. Use **Actions** to open a single
  file or add a folder. Android grants the application read access to that item.
  The library opens from its local cache without scanning game folders.
  Adding or removing a folder refreshes the list. After changing files on
  disk, select **Refresh** in the library folders menu. Re-select the
  folder if permission is revoked. For multi-file games, add the
  **folder** containing the CUE and tracks, M3U and discs, MMI and data files,
  or ROM and patches. A single-document grant does not cover siblings.
- Local random-access files are read through a descriptor. A provider returning a
  non-seekable stream requires a temporary seekable file, limited to 32 MiB.
  For larger images choose a local provider that supports seeking.
- Settings, battery saves and save states are in private app storage by default.
  Android can remove these when uninstalling the app. For BIOS files, use
  **Settings → BIOS** and select a source folder. The normal BIOS checks and
  import rules apply. When shared media storage is available, the default
  folders for scripts, shaders, recordings, screenshots, patches and media
  are under `Android/media/io.github.citrongames.kegarefusion/`.
  Pico touch maps ship in the APK. Optional page images go in `pico-pages`.
  No games, BIOS images, covers or page scans are included.
- Open the in-game menu with the upper-left pause control, Android Back or
  the assigned gamepad button. The secondary default is R2 for devices where
  the OS reserves Guide. Change the touch controls, size, opacity, position
  and menu corner in the touch controls submenu under Video. Hold a direction
  and press action buttons with other fingers. Swipe vertically through lists
  or horizontally through covers. Tap to stop scrolling. Swipe right outside
  the cover shelf to go back, or tap the blurred game to resume.
  In Automatic mode, using a gamepad hides the on-screen buttons and the
  pause corner together. Connecting a gamepad alone leaves them visible.
  The first tap anywhere on the game, including the corner, restores the
  controls without opening the menu or pressing a game button.
- With mouse aiming selected, touch the game to aim and fire a light gun.
  Drag to move the MD or Pico mouse with its primary button held. Sports Pad
  and Paddle default to movement only. In **Controls → Player → Tap button**
  choose a device button to hold while touching the game or **None** for
  movement alone. The Pico mouse has its own **Pico mouse tap** setting.
- Drag across a numerical setting such as volume, or tap the desired position
  on its scale. Swipe vertically to scroll without changing the setting.
  For options with arrows, tap an end to step or the center to select.
- Netplay uses one port for both TCP (lobby) and UDP (gameplay), **33445**
  by default. Joining does not require forwarding a port. On the same LAN,
  use the host's local address in the invitation. For internet play the host
  must be reachable from outside the network on both protocols. Automatic
  address detection does not configure port forwarding.
- Leaving a local game for the background releases input, pauses and requests
  a flush of changed battery memory. Returning to the live session opens the
  pause menu. No automatic save state is made. If Android terminates the
  process, start again in the library. Manually save progress before leaving.

## Frame presentation

On supported Android displays, Kega uses
[EGL compositor timing](https://registry.khronos.org/EGL/extensions/ANDROID/EGL_ANDROID_get_frame_timestamps.txt)
to [request a presentation time](https://registry.khronos.org/EGL/extensions/ANDROID/EGL_ANDROID_presentation_time.txt)
for the next video buffer. This leaves swap synchronization enabled and keeps
emulation and audio on their existing clocks. Displays without the required
extensions use the default Qt presentation path.

To check latency on a device, match the first frame that sampled a changed
input to its actual display timestamp. Check for missed refreshes during
repeated presses with the input overlay visible. The emulation FPS counter
alone cannot show how long completed frames spend in the display queue.

## Optional packs

The APK includes seven [identification DATs](game-library-media.md#included-identification-databases).
Use **Settings → Packs → Bundled DAT databases** to turn them on or off.
Recognition and region flags work without a storage grant for a pack folder.

Extract ZIP files into a folder you can keep, for example a subfolder of Downloads.
Open **Settings → Packs** and use the Android folder picker. Grant read access
to the folder. Leave the originals in place so the app can use them after a restart.

- **Artwork and descriptions → Browse for folder…** sets the main folder.
  **Add local pack…** connects an additional folder. Either can contain
  [MiSTer packs, LaunchBox or Libretro artwork, Metadata.xml and supported DATs](game-library-media.md).
  Extract Metadata.xml first. It supplies descriptions. The included databases or a MiSTer
  index identify games by ROM content.
- **Pico pages → Browse for folder…** opens the
  [Pico page pack](https://github.com/citrongames/Kega-Refusion/releases/download/v0.50.0/KegaRefusion-0.50.0-pico-pages.zip).
  Select the extracted folder containing `data/pico-pages`, its `data` folder
  or `pico-pages` itself. Each game's folder contains a `pack.ini`.
- **Pico zones** uses touch maps bundled with the APK. For custom maps select
  the folder containing [the individual JSON files](pico-zones.md).
  The app uses a built-in map if the selected folder has none for that game.

Choose **Check** after changing files. Open a folder in the list to toggle
its packs. **Default folder** restores a main folder choice. Neither action
deletes files. If you prefer to copy files over USB, the defaults under
`Android/media/io.github.citrongames.kegarefusion/` are `library-media`,
`pico-pages` and `pico-zones`. Copy the contents of the archive's
`data/pico-pages` directly into `pico-pages`.

## Building the test APK on Linux or WSL

Install the native build prerequisites (Git, CMake, Ninja, GNU Make, Python 3,
Perl, rsync, a C/C++ toolchain), JDK 17 and the Android SDK command-line tools.
Set `ANDROID_HOME` to the SDK and `JAVA_HOME` to the JDK. Install the Android
and Linux host kits of Qt 6.10.2, including Multimedia, SVG and translations.
The Android file engine is tied to this version of Qt CorePrivate. The default
Qt root is `$HOME/.cache/kegarefusion-qt`. Set `KEGA_QT_ROOT` to the directory
containing `6.10.2/{gcc_64,android_arm64_v8a}` for a different installation.

```sh
sdkmanager "platforms;android-36" "build-tools;36.0.0" "platform-tools" "ndk;27.2.12479018"
bash tools/build-android.sh
```

The build downloads the pinned dependency sources and Gradle components on
first use. It stages the core and its isolated Game Gear Link Cable peer as
native libraries. The application uses Qt's Activity with SDL2 virtual
controllers, OpenSSL 3, libarchive, FFmpeg, Lua, rcheevos, GGPO and ARM64
libco. It builds the Release configuration and signs the test APK with the
local Android debug key. Keep the same key for in-place test upgrades.
The output is `build/android/KegaRefusion-android-arm64-v8a-test.apk`.
Do not publish this debug-signed package as a production release.

## Validation boundary

The package check verifies the signature, ABI, alignment, required assets,
entry points and strong native imports against the packaged libraries and
the API 28 NDK stubs. The Linux tests cover the shared code, including device
mappings. Offscreen desktop GL and Mesa EGL tests exercise the common
renderer. For an ES run use the following command after building Linux tests.

```sh
QT_XCB_GL_INTEGRATION=xcb_egl LIBGL_ALWAYS_SOFTWARE=1 xvfb-run -a build/linux/bin/shader_tests --gles --gpu-only
```

The package includes the console implementations for Mega Drive, Master
System, Game Gear, SG-1000, Sega CD, 32X, CD+32X, MegaLD, Pico, Copera and
Firecore. Android ARM64 builds use the SH-2 dynamic recompiler by default
for 32X and Sega CD + 32X. To build an interpreter-only reference APK for
comparison, run

§§§sh
KEGA_ANDROID_SH2_DRC=0 bash tools/build-android.sh
§§§

Run §bash tools/build-android.sh§ again to restore the default. The §--package-only§
option keeps the previously built core. If Android refuses an executable
mapping the recompiler falls back to the interpreter. No special permission
or external plug-in is needed.

The rewind budget starts at 32 MiB on low-memory devices and 64 MiB otherwise.
Memory pressure can temporarily reduce it to 16 MiB without changing the saved
setting. Older history discarded under pressure cannot be recovered.

ARM64 Linux emulation and software GLES tests do not measure performance,
audio latency or graphics compatibility on a phone. See the
[device checklist](android-port-plan.md#порядок-реализации-и-критерии-завершения).
