# Releases and update notes

[← Building and packaging](building.md)

## Approval and publication

Public releases are limited to Saturdays and Sundays in Asia/Omsk. Prepare and validate drafts on any day. The weekend window still requires a separate publication command.

Agree the exact English release notes with the user. Build, validate and upload the release as a **draft**. Approval of the notes, approval to prepare a release, and completed checks do not authorize publication. Keep the finished release unpublished until the user gives a **separate explicit command to publish**. Do not change the public latest release during preparation. Record any notes changes and obtain approval again before finalizing them.

## Version and files

`project(KegaRefusion VERSION X.Y.Z ...)` in `CMakeLists.txt` is the single source of the application version. Before building a release, set its final numeric version there; use the same checkout and version for Windows, Linux and corresponding sources. Do not rename an old build to claim a new version. The Git tag is `vX.Y.Z`, and the release title is `Kega Refusion X.Y.Z`.

Attach these exact filenames, replacing `X.Y.Z` with the version:

- `KegaRefusion-X.Y.Z-windows-x86_64.zip`
- `KegaRefusion-X.Y.Z-linux-x86_64.tar.gz`
- `KegaRefusion-X.Y.Z-android-arm64-v8a.apk`
- `KegaRefusion-X.Y.Z-source.tar.gz`
- `SHA256SUMS.txt`
- `update.json` (generated after the other five uploads)

The source archive includes the corresponding integrated-core and dependency sources and their build instructions. GitHub's automatically generated checkout archives do not replace it. `SHA256SUMS.txt` lists the SHA-256 and filename of each of the three attached archives and the APK in `sha256sum` format.

Build the binary archives from Release configurations using the [build guide](building.md). For Linux, use the Debian 12 build environment and pass `--max-glibc 2.36` to the packager. Verify the actual packaged application's version against the release tag on both platforms, then calculate checksums from those final archives. Preserve the user's `data/`, games and BIOS files when testing upgrades.

The updater discovers the latest stable tag through GitHub's public `/releases/latest` redirect, then reads `update.json` from that tag's release assets. Runtime checks do not need a GitHub API token or anonymous REST quota. The snapshot contains the two binary assets' `digest` fields from the authenticated GitHub API. Each must contain `sha256:` followed by 64 hexadecimal digits and match the final archive and `SHA256SUMS.txt`; a checksum file alone does not satisfy this requirement.

Lua examples and documentation are ordinary files in `scripts/` and `docs/`
inside both binary archives, covered by `kega-package.json`. Never embed or
materialize them from the executable. The updater manages these folders from
0.40.1 onward: unchanged bundled files are updated/retired; personal files and
edited examples/docs are preserved. Custom script folders are not update targets.

**One-time upgrade:** installers through 0.40.0 reject these archive paths before
launching their helper. Upgrading from those versions requires manual extraction
of 0.40.1 or newer (keep personal data and script edits). Do not claim an automatic
upgrade from an older installer passed. Subsequent automatic upgrades accept the
folders; check both platforms and preservation of user files before publishing.

Pico zone files in `pico-zones/` are supported by the updater from 0.50.0.
The 0.40.1 installer rejects that new directory, so the first upgrade to 0.50.0
requires manual extraction as stated in its release notes.

## Android release

Use `bash tools/build-android.sh --release` in the [Android build environment](android.md).
Set `KEGA_ANDROID_KEYSTORE`, `KEGA_ANDROID_KEY_ALIAS` and `KEGA_ANDROID_PASSWORD_FILE`
outside the checkout. The password file contains the keystore password on its first line.
Keep the signing key and password out of all packages and source archives.
The release check verifies the signing certificate, version, manifest and stripped
libraries. The desktop updater still lists only Windows and Linux.

## Optional Pico page archive

Page images are separate release assets, never part of Git, the platform binaries
or automatic updates. Keep their `data/pico-pages/<ROM SHA256>/pack.ini` layout so
users can extract them beside the application. Include only referenced images and
manifests plus short English/Russian installation notes; exclude ROMs, BIOS files
and working reports. Validate manifest hashes/paths and compare every extracted
file with its source. List optional archives in `SHA256SUMS.txt` as well.

An optional asset does not replace any of the six required release assets. When
adding it to an already published release, preserve the existing binary/source
archives and their digests. Update the authored release notes and regenerate
`update.json` if the body changes; the metadata generator still lists only the two
platform archives. Link the page archive and authoring guides from the Pico docs.

## Generate update metadata

Prepare a **draft**, non-prerelease GitHub release with its final tag and authored body, then upload the two desktop packages, signed APK, corresponding-source archive and `SHA256SUMS.txt`. With `gh` authenticated, find the draft's numeric API ID:

```sh
gh api repos/citrongames/Kega-Refusion/releases \
  --jq '.[] | select(.draft) | {id,tag_name}'
```

Use that ID to generate the sixth asset (replace the example ID and version):

```sh
python3 tools/release-update-metadata.py \
  --release-id 123456789 --output build/release-X.Y.Z/update.json
gh release upload vX.Y.Z build/release-X.Y.Z/update.json \
  --repo citrongames/Kega-Refusion
```

The generator reads the authenticated draft by ID. It validates the numeric tag, stable status, exact uploaded filenames, binary sizes, download URLs and GitHub SHA-256 digests. If a digest is missing, wait for GitHub to expose it and retry; do not invent a digest or bypass the check. It copies the authored `body` exactly, includes only the two platform archives in `assets`, and records the eventual `draft:false` and `prerelease:false` state as compact UTF-8 JSON. A draft asset may have a temporary same-repository `untagged-...` download URL; the generator accepts that draft-only placeholder and always writes the canonical URL for the validated final numeric tag.

Regenerate and replace `update.json` on the draft after any body or binary change. Publish only after all six assets and the approved final body have been reviewed **and the user separately commands publication**. Keep the exact filenames and a stable, non-draft final release. After publication, check the latest-tag redirect and public `update.json`, confirm the body and package metadata match, and verify the binary downloads and archive checksums.

## Release body

Write the release body in English. Group short bullets under plain section names on their own lines. The updater displays plain text, so these labels also read cleanly in older versions. Leave a blank line before each list.

- **Added** covers new capabilities.
- **Improved** covers improvements to existing capabilities.
- **Changed** is optional. Use it when an existing default, control or workflow changes.
- **Fixed** covers corrected behavior.

Omit empty sections. Give each independently noticeable change its own bullet, even when several affect the same system. A short example or a required user action can stay with the change it explains. Keep the notes focused on what changed since the previous published tag. The version and downloads are already shown separately.

```markdown
Added

- [One new capability.]

Improved

- [One improvement.]

Changed

- [One change to an existing workflow.]

Fixed

- [One corrected problem.]
- [Another corrected problem.]
```

Keep verification evidence in the repository's [verification record](verification.md). Check the body against the outgoing tag and review the notes and assets before publishing.
