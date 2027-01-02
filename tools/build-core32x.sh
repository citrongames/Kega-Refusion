#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)
platform=${1:-}
pin=f27655b592ef43f317272d79883bcaa10d3ac8ad
use_drc=0
case "$platform" in
  linux)
    extension=so
    make_args=(platform=unix)
    if [[ $(uname -m) == x86_64 ]]; then use_drc=1; fi
    ;;
  android)
    use_drc=${KEGA_ANDROID_SH2_DRC:-1}
    [[ "$use_drc" =~ ^[01]$ ]] || { echo "KEGA_ANDROID_SH2_DRC must be 0 or 1." >&2; exit 2; }
    extension=so
    bin="${ANDROID_NDK_ROOT:?Set ANDROID_NDK_ROOT}/toolchains/llvm/prebuilt/linux-x86_64/bin"
    cc="$bin/aarch64-linux-android28-clang"
    [[ -x "$cc" ]] || { echo "Missing NDK compiler: $cc" >&2; exit 1; }
    make_args=(platform=unix HAVE_CDROM=0 KEGA_ARM64=1 "CC=$cc" "CXX=$cc++" "LD=$cc"
      "AR=$bin/llvm-ar" "LDFLAGS=-landroid -Wl,-z,max-page-size=16384 -Wl,--undefined-version -Wl,--no-undefined")
    ;;
  windows)
    extension=dll
    use_drc=1 # This target always uses the x86_64 MinGW compiler.
    make_args=(platform=win
      CC=x86_64-w64-mingw32-gcc-posix
      CXX=x86_64-w64-mingw32-g++-posix
      LD=x86_64-w64-mingw32-gcc-posix)
    for compiler in x86_64-w64-mingw32-gcc-posix x86_64-w64-mingw32-g++-posix; do
      command -v "$compiler" >/dev/null || {
        echo 'Install gcc-mingw-w64-x86-64-posix and g++-mingw-w64-x86-64-posix.' >&2
        exit 1
      }
    done
    ;;
  *) echo "Usage: $0 linux|windows|android" >&2; exit 2 ;;
esac

battery_patch="$root/tools/patches/genesis-plus-gx-battery.patch"
x32_patch="$root/tools/patches/genesis-plus-gx-32x.patch"
normal_patches=(
  "$root/tools/patches/genesis-plus-gx-32x-render-hooks.patch"
  "$root/tools/patches/genesis-plus-gx-32x-libretro.patch"
  "$root/tools/patches/genesis-plus-gx-paprium.patch"
  "$root/tools/patches/genesis-plus-gx-expansions-metrics.patch"
  "$root/tools/patches/genesis-plus-gx-network-state.patch"
  "$root/tools/patches/genesis-plus-gx-checksum-guard.patch"
  "$root/tools/patches/genesis-plus-gx-vmv-audio.patch"
  "$root/tools/patches/genesis-plus-gx-pirate-identification.patch"
  "$root/tools/patches/genesis-plus-gx-aq-microwire.patch"
  "$root/tools/patches/genesis-plus-gx-sonic6.patch"
  "$root/tools/patches/genesis-plus-gx-svp-bus-guard.patch"
  "$root/tools/patches/genesis-plus-gx-sdk99-hardware.patch"
  "$root/tools/patches/genesis-plus-gx-barver-hardware.patch"
  "$root/tools/patches/genesis-plus-gx-poker-family.patch"
  "$root/tools/patches/genesis-plus-gx-sms-region.patch"
  "$root/tools/patches/genesis-plus-gx-sms-codemasters.patch"
  "$root/tools/patches/genesis-plus-gx-link-cable.patch"
  "$root/tools/patches/genesis-plus-gx-link-audio-state.patch"
  "$root/tools/patches/genesis-plus-gx-debug-video.patch"
  "$root/tools/patches/genesis-plus-gx-debug-audio.patch"
  "$root/tools/patches/genesis-plus-gx-multitap.patch"
  "$root/tools/patches/genesis-plus-gx-controller-devices.patch"
  "$root/tools/patches/genesis-plus-gx-recording-video.patch"
  "$root/tools/patches/genesis-plus-gx-large-ssf.patch"
  "$root/tools/patches/genesis-plus-gx-umkt-tracks.patch"
  "$root/tools/patches/genesis-plus-gx-kaiserwave.patch"
  "$root/tools/patches/genesis-plus-gx-yx5200-stream.patch"
  "$root/tools/patches/genesis-plus-gx-sprite-hint.patch"
  "$root/tools/patches/genesis-plus-gx-32x-bootstrap.patch"
  "$root/tools/patches/genesis-plus-gx-32x-acclaim-eeprom.patch"
  "$root/tools/patches/genesis-plus-gx-bram-paths.patch"
  "$root/tools/patches/genesis-plus-gx-sms-pause-state.patch"
  "$root/tools/patches/genesis-plus-gx-music-rewind.patch"
  "$root/tools/patches/genesis-plus-gx-cd-state-rewind.patch"
  "$root/tools/patches/genesis-plus-gx-rewind-audio.patch"
  "$root/tools/patches/genesis-plus-gx-rewind-raster.patch"
  "$root/tools/patches/genesis-plus-gx-rewind-video.patch"
  "$root/tools/patches/genesis-plus-gx-md-region.patch"
  "$root/tools/patches/genesis-plus-gx-ym2612-state-backend.patch"
  "$root/tools/patches/genesis-plus-gx-gg-link.patch"
  "$root/tools/patches/genesis-plus-gx-real-bout-lite.patch"
  "$root/tools/patches/genesis-plus-gx-sms-irata.patch"
  "$root/tools/patches/genesis-plus-gx-sms-korean-windows.patch"
  "$root/tools/patches/genesis-plus-gx-sms-korean-alias.patch"
  "$root/tools/patches/genesis-plus-gx-optional-addons.patch"
  "$root/tools/patches/genesis-plus-gx-megasd-bounds.patch"
  "$root/tools/patches/genesis-plus-gx-vdp-z80-ogg.patch"
  "$root/tools/patches/genesis-plus-gx-word-ram-mirror-bytes.patch"
  "$root/tools/patches/genesis-plus-gx-scd-timer-period.patch"
  "$root/tools/patches/genesis-plus-gx-cdc-drive-latency.patch"
  "$root/tools/patches/genesis-plus-gx-mode4-68k-vram-read.patch"
  "$root/tools/patches/genesis-plus-gx-megald.patch"
  "$root/tools/patches/genesis-plus-gx-nuked-output.patch"
  "$root/tools/patches/genesis-plus-gx-nuked-operators.patch"
  "$root/tools/patches/genesis-plus-gx-scd-gfx-state.patch"
  "$root/tools/patches/genesis-plus-gx-firecore-profile.patch"
  "$root/tools/patches/genesis-plus-gx-firecore-vdp.patch"
  "$root/tools/patches/genesis-plus-gx-firecore-render.patch"
  "$root/tools/patches/genesis-plus-gx-firecore-banks.patch"
  "$root/tools/patches/genesis-plus-gx-firecore-z80-clock.patch"
  "$root/tools/patches/genesis-plus-gx-redkid-timing.patch"
  "$root/tools/patches/genesis-plus-gx-firecore-dmc-pcm.patch"
  "$root/tools/patches/genesis-plus-gx-firecore-fm-keys.patch"
  "$root/tools/patches/genesis-plus-gx-gg-m2.patch"
  "$root/tools/patches/genesis-plus-gx-sms-linear-rom.patch"
  "$root/tools/patches/genesis-plus-gx-gg-state-video.patch"
  "$root/tools/patches/genesis-plus-gx-md-vdp-fifo.patch"
  "$root/tools/patches/genesis-plus-gx-vramx2-dma.patch"
  "$root/tools/patches/genesis-plus-gx-vblank-port-edge.patch"
  "$root/tools/patches/genesis-plus-gx-raster-backdrop.patch"
  "$root/tools/patches/genesis-plus-gx-mode5-vram-bus.patch"
  "$root/tools/patches/genesis-plus-gx-mode5-test-layers.patch"
  "$root/tools/patches/genesis-plus-gx-display-fifo-slots.patch"
  "$root/tools/patches/genesis-plus-gx-sprite-fetch-phases.patch"
  "$root/tools/patches/genesis-plus-gx-pal-vertical-border.patch"
  "$root/tools/patches/genesis-plus-gx-sprite-slot-deadlines.patch"
  "$root/tools/patches/genesis-plus-gx-mode5-single-row-plane.patch"
  "$root/tools/patches/genesis-plus-gx-input-viewport.patch"
  "$root/tools/patches/genesis-plus-gx-open-border-rendering.patch"
  "$root/tools/patches/genesis-plus-gx-sms-vdp-status.patch"
  "$root/tools/patches/genesis-plus-gx-gg-hcounter-phase.patch"
  "$root/tools/patches/genesis-plus-gx-scd-irq-sync.patch"
  "$root/tools/patches/genesis-plus-gx-32x-irq-accuracy.patch"
  "$root/tools/patches/genesis-plus-gx-sg-state-backdrop.patch"
  "$root/tools/patches/genesis-plus-gx-32x-hint-latch.patch"
  "$root/tools/patches/genesis-plus-gx-inspection.patch"
  "$root/tools/patches/genesis-plus-gx-debug-execution.patch"
  "$root/tools/patches/genesis-plus-gx-debug-cd.patch"
  "$root/tools/patches/genesis-plus-gx-debug-svp.patch"
  "$root/tools/patches/genesis-plus-gx-debug-trace.patch"
  "$root/tools/patches/genesis-plus-gx-debug-coverage.patch"
  "$root/tools/patches/genesis-plus-gx-debug-svp-data.patch"
  "$root/tools/patches/genesis-plus-gx-cd32x-ram-cart.patch"
  "$root/tools/patches/genesis-plus-gx-cd-time-write.patch"
  "$root/tools/patches/genesis-plus-gx-sgdk-ssf-sram.patch"
  "$root/tools/patches/genesis-plus-gx-pinball-bup-compat.patch"
  "$root/tools/patches/genesis-plus-gx-debug-exceptions.patch"
  "$root/tools/patches/genesis-plus-gx-pico.patch"
  "$root/tools/patches/genesis-plus-gx-copera.patch"
  "$root/tools/patches/genesis-plus-gx-sportspad.patch"
  "$root/tools/patches/genesis-plus-gx-reset-phase-state.patch"
  "$root/tools/patches/genesis-plus-gx-chd-flac-short-read.patch"
  "$root/tools/patches/genesis-plus-gx-tremor-first-order.patch"
  "$root/tools/patches/genesis-plus-gx-minimp3-index-allocation.patch"
  "$root/tools/patches/genesis-plus-gx-scd-poll-halt.patch"
  "$root/tools/patches/genesis-plus-gx-cd32x-loader-detect.patch"
  "$root/tools/patches/genesis-plus-gx-32x-cache-state.patch"
  "$root/tools/patches/genesis-plus-gx-32x-vdp-framebuffer-dma.patch"
  "$root/tools/patches/genesis-plus-gx-m68k-refresh-phase.patch"
  "$root/tools/patches/genesis-plus-gx-sms-noza.patch"
  "$root/tools/patches/genesis-plus-gx-md-tmss.patch"
  "$root/tools/patches/genesis-plus-gx-svp-cd-state.patch"
  "$root/tools/patches/genesis-plus-gx-sc3000.patch"
  "$root/tools/patches/genesis-plus-gx-stadium-registers.patch"
  "$root/tools/patches/genesis-plus-gx-zbus-timing.patch"
  "$root/tools/patches/genesis-plus-gx-md-mini2.patch"
  "$root/tools/patches/genesis-plus-gx-mdp.patch"
  "$root/tools/patches/genesis-plus-gx-heartbeat.patch"
  "$root/tools/patches/genesis-plus-gx-paprium-device.patch"
  "$root/tools/patches/genesis-plus-gx-32x-rv.patch"
)
normal_receipts=(.kegarefusion-32x-render-hooks-applied.patch .kegarefusion-32x-libretro-applied.patch .kegarefusion-paprium-applied.patch .kegarefusion-expansions-metrics-applied.patch .kegarefusion-network-state-applied.patch .kegarefusion-checksum-guard-applied.patch .kegarefusion-vmv-audio-applied.patch .kegarefusion-poker-overdump-applied.patch .kegarefusion-aq-microwire-applied.patch .kegarefusion-sonic6-applied.patch .kegarefusion-svp-bus-guard-applied.patch .kegarefusion-sdk99-hardware-applied.patch .kegarefusion-barver-hardware-applied.patch .kegarefusion-poker-family-applied.patch .kegarefusion-sms-region-applied.patch .kegarefusion-sms-codemasters-applied.patch .kegarefusion-link-cable-applied.patch .kegarefusion-link-audio-state-applied.patch .kegarefusion-debug-video-applied.patch .kegarefusion-debug-audio-applied.patch .kegarefusion-multitap-applied.patch .kegarefusion-controller-devices-applied.patch .kegarefusion-recording-video-applied.patch .kegarefusion-large-ssf-applied.patch .kegarefusion-umkt-tracks-applied.patch .kegarefusion-kaiserwave-applied.patch .kegarefusion-yx5200-stream-applied.patch .kegarefusion-sprite-hint-applied.patch .kegarefusion-32x-bootstrap-applied.patch .kegarefusion-32x-acclaim-eeprom-applied.patch .kegarefusion-bram-paths-applied.patch .kegarefusion-sms-pause-state-applied.patch .kegarefusion-music-rewind-applied.patch .kegarefusion-cd-state-rewind-applied.patch .kegarefusion-rewind-audio-applied.patch .kegarefusion-rewind-raster-applied.patch .kegarefusion-rewind-video-applied.patch .kegarefusion-md-region-applied.patch .kegarefusion-ym2612-state-backend-applied.patch .kegarefusion-gg-link-applied.patch .kegarefusion-real-bout-lite-applied.patch .kegarefusion-sms-irata-applied.patch .kegarefusion-sms-korean-windows-applied.patch .kegarefusion-sms-korean-alias-applied.patch .kegarefusion-optional-addons-applied.patch .kegarefusion-megasd-bounds-applied.patch .kegarefusion-vdp-z80-ogg-applied.patch .kegarefusion-word-ram-mirror-bytes-applied.patch .kegarefusion-scd-timer-period-applied.patch .kegarefusion-cdc-drive-latency-applied.patch .kegarefusion-mode4-68k-vram-read-applied.patch .kegarefusion-megald-applied.patch .kegarefusion-nuked-output-applied.patch .kegarefusion-nuked-operators-applied.patch .kegarefusion-scd-gfx-state-applied.patch .kegarefusion-firecore-profile-applied.patch .kegarefusion-firecore-vdp-applied.patch .kegarefusion-firecore-render-applied.patch .kegarefusion-firecore-banks-applied.patch .kegarefusion-firecore-z80-clock-applied.patch .kegarefusion-redkid-timing-applied.patch .kegarefusion-firecore-dmc-pcm-applied.patch .kegarefusion-firecore-fm-keys-applied.patch .kegarefusion-gg-m2-applied.patch .kegarefusion-sms-linear-rom-applied.patch .kegarefusion-gg-state-video-applied.patch .kegarefusion-md-vdp-fifo-applied.patch .kegarefusion-vramx2-dma-applied.patch .kegarefusion-vblank-port-edge-applied.patch .kegarefusion-raster-backdrop-applied.patch .kegarefusion-mode5-vram-bus-applied.patch .kegarefusion-mode5-test-layers-applied.patch .kegarefusion-display-fifo-slots-applied.patch .kegarefusion-sprite-fetch-phases-applied.patch .kegarefusion-pal-vertical-border-applied.patch .kegarefusion-sprite-slot-deadlines-applied.patch .kegarefusion-mode5-single-row-plane-applied.patch .kegarefusion-input-viewport-applied.patch .kegarefusion-open-border-rendering-applied.patch .kegarefusion-sms-vdp-status-applied.patch .kegarefusion-gg-hcounter-phase-applied.patch .kegarefusion-scd-irq-sync-applied.patch .kegarefusion-32x-irq-accuracy-applied.patch .kegarefusion-sg-state-backdrop-applied.patch .kegarefusion-32x-hint-latch-applied.patch .kegarefusion-inspection-applied.patch .kegarefusion-debug-execution-applied.patch .kegarefusion-debug-cd-applied.patch .kegarefusion-debug-svp-applied.patch .kegarefusion-debug-trace-applied.patch .kegarefusion-debug-coverage-applied.patch .kegarefusion-debug-svp-data-applied.patch .kegarefusion-cd32x-ram-cart-applied.patch .kegarefusion-cd-time-write-applied.patch .kegarefusion-sgdk-ssf-sram-applied.patch .kegarefusion-pinball-bup-compat-applied.patch .kegarefusion-debug-exceptions-applied.patch .kegarefusion-pico-applied.patch .kegarefusion-copera-applied.patch .kegarefusion-sportspad-applied.patch .kegarefusion-reset-phase-state-applied.patch .kegarefusion-chd-flac-short-read-applied.patch .kegarefusion-tremor-first-order-applied.patch .kegarefusion-minimp3-index-allocation-applied.patch .kegarefusion-scd-poll-halt-applied.patch .kegarefusion-cd32x-loader-detect-applied.patch .kegarefusion-32x-cache-state-applied.patch .kegarefusion-32x-vdp-framebuffer-dma-applied.patch .kegarefusion-m68k-refresh-phase-applied.patch .kegarefusion-sms-noza-applied.patch .kegarefusion-md-tmss-applied.patch .kegarefusion-svp-cd-state-applied.patch .kegarefusion-sc3000-applied.patch .kegarefusion-stadium-registers-applied.patch .kegarefusion-zbus-timing-applied.patch .kegarefusion-md-mini2-applied.patch .kegarefusion-mdp-applied.patch .kegarefusion-heartbeat-applied.patch .kegarefusion-paprium-device-applied.patch .kegarefusion-32x-rv-applied.patch)
normal_patches+=("$root/tools/patches/genesis-plus-gx-cd-shared-tracks.patch"
                 "$root/tools/patches/genesis-plus-gx-sms-team-player.patch")
normal_receipts+=(.kegarefusion-cd-shared-tracks-applied.patch
                  .kegarefusion-sms-team-player-applied.patch)
required_patches=("$battery_patch" "$x32_patch")
if [[ "${KEGA32X_FOUNDATION_ONLY:-0}" != 1 ]]; then
  required_patches+=("${normal_patches[@]}")
fi
for patch in "${required_patches[@]}"; do
  [[ -s "$patch" ]] || { echo "Required core patch is missing or empty: $patch" >&2; exit 1; }
done
required_sources=(src/core32x third_party/picodrive32x third_party/blargg)
if [[ "${KEGA32X_FOUNDATION_ONLY:-0}" != 1 ]]; then
  required_sources+=(src/paprium src/yx5200 src/megald src/coreinspect src/coredebug src/coretrace src/corecoverage src/pico src/sc3000 src/mini2 src/heartbeat)
fi
for source in "${required_sources[@]}"; do
  [[ -d "$root/$source" ]] || { echo "Required source directory is missing: $source" >&2; exit 1; }
done
for tool in git make python3 rsync nproc; do command -v "$tool" >/dev/null; done

# Never reuse or modify the released core's checkout or output directories.
checkout="$root/build/deps/genesis-plus-gx-32x-$platform"
if [[ ! -d "$checkout/.git" ]]; then
  [[ ! -e "$checkout" && ! -L "$checkout" ]] || {
    echo "Checkout path already exists without a Git repository: $checkout" >&2; exit 1;
  }
  mkdir -p "$(dirname "$checkout")"
  seed=""
  for candidate in "$root/build/deps/genesis-plus-gx" "$root/build/deps/genesis-plus-gx-linux" "$root/build/deps/genesis-plus-gx-windows"; do
    if [[ -d "$candidate/.git" ]] && git -C "$candidate" cat-file -e "$pin^{commit}" 2>/dev/null; then
      seed="$candidate"; break
    fi
  done
  if [[ -n "$seed" ]]; then
    git clone --quiet "$seed" "$checkout"
  else
    git clone --quiet https://github.com/libretro/Genesis-Plus-GX.git "$checkout"
  fi
  git -C "$checkout" checkout --quiet --detach "$pin"
fi
actual=$(git -C "$checkout" rev-parse HEAD)
if [[ "$actual" != "$pin" ]]; then
  echo "Experimental checkout is $actual; expected $pin. Leaving it untouched." >&2
  exit 1
fi
if [[ "${KEGA32X_FOUNDATION_ONLY:-0}" == 1 ]]; then
  for i in "${!normal_patches[@]}"; do
    receipt="$checkout/${normal_receipts[$i]}"
    if [[ -e "$receipt" || -L "$receipt" ]] ||
       { [[ -s "${normal_patches[$i]}" ]] && git -C "$checkout" apply --reverse --check "${normal_patches[$i]}" >/dev/null 2>&1; }; then
      echo 'Foundation-only build refuses a checkout with applied render/loader hooks; no patches removed.' >&2
      exit 1
    fi
  done
fi

# BEGIN managed 32X patch update
# Later patches may change lines introduced by earlier patches. Treat receipts
# as an ordered stack: unchanged layers need no work, and an update unwinds only
# the changed layer and those above it before replaying them in order.
managed_patches=("$battery_patch" "$x32_patch")
managed_receipts=("$checkout/.kegarefusion-battery-applied.patch" "$checkout/.kegarefusion-32x-applied.patch")
if [[ "${KEGA32X_FOUNDATION_ONLY:-0}" != 1 ]]; then
  for i in "${!normal_patches[@]}"; do
    managed_patches+=("${normal_patches[$i]}")
    managed_receipts+=("$checkout/${normal_receipts[$i]}")
  done
fi
apply_managed_stack() {
  local count=${#managed_patches[@]} first=-1 i j layer temporary
  local -a reversed=() applied=() staged=()

  rollback_managed_stack() {
    local j layer failed=0
    for ((j=${#applied[@]}-1; j>=0; --j)); do
      layer=${applied[$j]}
      if ! git -C "$checkout" apply --reverse "${managed_patches[$layer]}"; then failed=1; fi
    done
    for ((j=${#reversed[@]}-1; j>=0; --j)); do
      layer=${reversed[$j]}
      if ! git -C "$checkout" apply "${managed_receipts[$layer]}"; then failed=1; fi
    done
    for temporary in "${staged[@]}"; do rm -f -- "$temporary"; done
    if (( failed )); then
      echo 'Could not restore previous managed patches; receipts retained for manual recovery.' >&2
      return 1
    fi
  }

  for ((i=0; i<count; ++i)); do
    if [[ -e "${managed_receipts[$i]}" || -L "${managed_receipts[$i]}" ]]; then
      [[ -f "${managed_receipts[$i]}" && ! -L "${managed_receipts[$i]}" &&
         -s "${managed_receipts[$i]}" ]] || {
        echo "Invalid applied-patch receipt: ${managed_receipts[$i]}. Leaving checkout untouched." >&2
        return 1
      }
    fi
    if (( first < 0 )) &&
       { [[ ! -f "${managed_receipts[$i]}" ]] ||
         ! cmp -s "${managed_receipts[$i]}" "${managed_patches[$i]}"; }; then
      first=$i
    fi
  done
  if (( first < 0 )); then return 0; fi

  for ((i=count-1; i>=first; --i)); do
    if [[ ! -f "${managed_receipts[$i]}" ]]; then continue; fi
    if ! git -C "$checkout" apply --reverse --check "${managed_receipts[$i]}" ||
       ! git -C "$checkout" apply --reverse "${managed_receipts[$i]}"; then
      echo "Experimental checkout conflicts with recorded layer ${managed_receipts[$i]}." >&2
      rollback_managed_stack
      return 1
    fi
    reversed+=("$i")
  done
  for ((i=first; i<count; ++i)); do
    # Older prepared trees applied battery before the managed stack existed.
    # Only recognize it after all later recorded layers have been unwound, and
    # only when Git proves that exact patch is already present. It is preexisting
    # state, so rollback must neither remove it nor try to reapply it.
    if (( i == 0 )) && [[ ! -f "${managed_receipts[$i]}" ]] &&
       git -C "$checkout" apply --reverse --check "${managed_patches[$i]}" >/dev/null 2>&1; then
      continue
    fi
    if ! git -C "$checkout" apply --check "${managed_patches[$i]}" ||
       ! git -C "$checkout" apply "${managed_patches[$i]}"; then
      echo "New managed layer ${managed_patches[$i]} does not apply; restoring previous revisions." >&2
      rollback_managed_stack
      return 1
    fi
    applied+=("$i")
  done

  # Stage every new receipt before replacing any old one. Unchanged invocations
  # never touch source files or receipt timestamps.
  for ((i=first; i<count; ++i)); do
    temporary="${managed_receipts[$i]}.tmp.$$"
    if ! cp "${managed_patches[$i]}" "$temporary"; then
      echo "Could not stage receipt $temporary; restoring previous revisions." >&2
      rollback_managed_stack
      return 1
    fi
    staged+=("$temporary")
  done
  for ((i=first; i<count; ++i)); do
    mv -f -- "${staged[$((i-first))]}" "${managed_receipts[$i]}"
  done
}
apply_managed_stack
# END managed 32X patch update

sources_changed=0
copy_excludes=(--exclude=CMakeLists.txt --exclude='*.o' --exclude='*.d')
# Bootstrap check while the GPX bridge is being authored. Normal builds include
# every bridge source; this opt-in mode never copies a half-written .c file.
if [[ "${KEGA32X_FOUNDATION_ONLY:-0}" == 1 ]]; then
  copy_excludes+=(--exclude='gpx/*.c')
  echo 'Building 32X foundation only: GPX bridge C sources are excluded.'
fi
copy_tree() {
  local source=$1 destination=$2 resolved changes
  resolved=$(realpath -m "$destination")
  case "$resolved" in "$checkout"/*) ;; *) echo "Copy target escapes experimental checkout: $destination" >&2; exit 1 ;; esac
  mkdir -p "$destination"
  # Compare bytes, not source timestamps. Leave unchanged files and useful
  # object/dependency files untouched; prune only obsolete copied source files.
  changes=$(rsync -rc --delete "${copy_excludes[@]}" \
    --out-format='%i %n' "$source/" "$destination/")
  if [[ -n "$changes" ]]; then sources_changed=1; fi
}
copy_tree "$root/src/core32x" "$checkout/core/kega32x"
copy_tree "$root/third_party/picodrive32x" "$checkout/third_party/picodrive32x"
copy_tree "$root/third_party/blargg" "$checkout/third_party/blargg"
if [[ "${KEGA32X_FOUNDATION_ONLY:-0}" != 1 ]]; then
  copy_tree "$root/src/paprium" "$checkout/core/kegapaprium"
  copy_tree "$root/third_party/wavpack" "$checkout/third_party/wavpack"
  copy_tree "$root/src/yx5200" "$checkout/core/kegayx5200"
  copy_tree "$root/src/megald" "$checkout/core/megald"
  copy_tree "$root/src/coreinspect" "$checkout/core/kegainspect"
  copy_tree "$root/src/coredebug" "$checkout/core/kegadebug"
  copy_tree "$root/src/coretrace" "$checkout/core/kegatrace"
  copy_tree "$root/src/corecoverage" "$checkout/core/kegacoverage"
  copy_tree "$root/src/heartbeat" "$checkout/core/heartbeat"
  copy_tree "$root/src/mini2" "$checkout/core/kegamini2"
  copy_tree "$root/src/sc3000" "$checkout/core/kegasc"
  copy_tree "$root/src/pico" "$checkout/core/kegapico"
  debug_header_changes=$(rsync -c --out-format='%i %n' \
    "$root/src/core/DebugInspectionAbi.h" "$root/src/core/DebugExecutionAbi.h" \
    "$root/src/core/DebugTraceAbi.h" "$root/src/core/DebugCoverageAbi.h" "$checkout/core/")
  if [[ -n "$debug_header_changes" ]]; then sources_changed=1; fi
fi

python3 - "$checkout" "$use_drc" <<'PY'
from pathlib import Path
import sys
checkout = Path(sys.argv[1])
use_drc = sys.argv[2] == '1'
common = checkout / 'libretro/Makefile.common'
data = common.read_bytes()
marker = b'# Kega Refusion experimental 32X sources'
anchor = b'SOURCES_C += $(foreach dir,$(GENPLUS_SRC_DIR),$(wildcard $(dir)/*.c))'
block = b"""# Kega Refusion experimental 32X sources
GENPLUS_SRC_DIR += $(CORE_DIR)/core/kega32x
GENPLUS_SRC_DIR += $(CORE_DIR)/core/kega32x/sh2
GENPLUS_SRC_DIR += $(CORE_DIR)/core/kega32x/audio
GENPLUS_SRC_DIR += $(CORE_DIR)/core/kega32x/video
GENPLUS_SRC_DIR += $(CORE_DIR)/core/kega32x/gpx
GENPLUS_SRC_DIR += $(CORE_DIR)/core/kegapaprium
GENPLUS_SRC_DIR += $(CORE_DIR)/third_party/wavpack
GENPLUS_SRC_DIR += $(CORE_DIR)/core/kegadebug
GENPLUS_SRC_DIR += $(CORE_DIR)/core/kegapico $(CORE_DIR)/core/kegapico/copera $(CORE_DIR)/core/kegapico/copera/vendor
GENPLUS_SRC_DIR += $(CORE_DIR)/core/megald $(CORE_DIR)/core/megald/player $(CORE_DIR)/core/megald/media
LDFLAGS += -pthread
INCFLAGS += -I$(CORE_DIR)/third_party -I$(CORE_DIR)/third_party/picodrive32x
INCFLAGS += -I$(CORE_DIR)/core/kega32x/sh2
INCFLAGS += -I$(LIBRETRO_COMM_DIR)/include/streams
FLAGS += -DKEGAREFUSION_32X -MMD -MP
KEGA32X_DRC_ENABLED := @DRC@
ifeq ($(KEGA32X_DRC_ENABLED),1)
FLAGS += -DKEGA_SH2_DRC=1 -DDRC_SH2=1
KEGA32X_DRC_OBJECTS := $(addprefix $(CORE_DIR)/core/kega32x/sh2/,drc_backend.o drc_memory.o sh2_interpreter.o)
ifeq ($(KEGA_ARM64),1)
$(CORE_DIR)/core/kega32x/sh2/drc_memory.o: CFLAGS += -ffixed-x28
endif
$(KEGA32X_DRC_OBJECTS): CFLAGS += -fno-lto -fno-strict-aliasing -fwrapv
# Inline across the 32X machine, bus and SH-2 host boundary. The emitter
# and fixed-register callbacks remain separate native objects (-fno-lto).
$(CORE_DIR)/core/kega32x/%.o: CFLAGS += -O3 -flto
$(CORE_DIR)/core/kega32x/sh2/sh2_interpreter.o: CFLAGS += -flto
endif

""".replace(b'@DRC@', b'1' if use_drc else b'0')
if data.count(anchor) != 1:
    raise SystemExit('Cannot locate unique GPX source-list expansion; Makefile left unchanged.')
if marker in data:
    start = data.index(marker)
    end = data.index(anchor)
    if start >= end:
        raise SystemExit('Experimental Makefile block is misplaced; Makefile left unchanged.')
    updated = data[:start] + block + data[end:]
else:
    updated = data.replace(anchor, block + anchor, 1)
if updated != data:
    common.write_bytes(updated)
# Both headers and compile settings participate in incremental rebuilds. The
# first DRC enable rebuilds old interpreter objects; unchanged runs touch none.
makefile = checkout / 'Makefile.libretro'
data = makefile.read_bytes()
marker = b'# Kega Refusion generated header dependencies'
end_marker = b'# END Kega Refusion generated header dependencies'
old_block = marker + b'\n-include $(OBJECTS:.o=.d)\n'
block = marker + b"""
$(OBJECTS): $(CORE_DIR)/libretro/Makefile.common $(CORE_DIR)/Makefile.libretro
-include $(OBJECTS:.o=.d)
# END Kega Refusion generated header dependencies
"""
if marker not in data:
    updated = data + b'\n' + block
elif data.count(marker) != 1:
    raise SystemExit('Duplicate managed dependency block; Makefile left unchanged.')
elif end_marker in data:
    start = data.index(marker)
    end = data.index(end_marker, start) + len(end_marker)
    if data[end:end+1] == b'\n':
        end += 1
    updated = data[:start] + block + data[end:]
elif old_block in data:
    updated = data.replace(old_block, block, 1)
else:
    raise SystemExit('Unknown managed dependency block; Makefile left unchanged.')
if updated != data:
    makefile.write_bytes(updated)

PY

# A removed source also requires relinking, even if every remaining .o is old.
if (( sources_changed )); then rm -f "$checkout/genesis_plus_gx_libretro.$extension"; fi
jobs=${KEGA_CORE_JOBS:-$(nproc)}
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo 'KEGA_CORE_JOBS must be a positive integer.' >&2; exit 2; }
if (( jobs > 8 )); then jobs=8; fi
make -s -C "$checkout" -f Makefile.libretro "${make_args[@]}" MAX_ROM_SIZE=134217728 -j "$jobs" all
out="$root/build/core32x-$platform/core"
mkdir -p "$out"
if ! cmp -s "$checkout/genesis_plus_gx_libretro.$extension" "$out/genesis_plus_gx_libretro.$extension"; then
  staged="$out/.genesis_plus_gx_libretro.$extension.tmp.$$"
  cp "$checkout/genesis_plus_gx_libretro.$extension" "$staged"
  mv -f "$staged" "$out/genesis_plus_gx_libretro.$extension"
fi
echo "Experimental 32X core ready: $out/genesis_plus_gx_libretro.$extension"
