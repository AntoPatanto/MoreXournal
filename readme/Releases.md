# Releasing MoreXournal

MoreXournal releases are tagged directly on `master` as `vMAJOR.MINOR.PATCH` (for example `v0.3.0`). Pushing a matching tag to `AntoPatanto/MoreXournal` runs the GitHub Actions workflow `.github/workflows/create-release.yml`, which builds all release packages and creates a draft GitHub release for you to review and publish.

## Versioning

Versions use three numbers separated by dots (`MAJOR.MINOR.PATCH`), with no development suffix on `master` (`VERSION_SUFFIX` in `CMakeLists.txt` is empty).

- Bump `MAJOR` for high-impact changes such as a default file format change or a major UI redesign.
- Bump `MINOR` when adding new features.
- Bump `PATCH` for bug fixes and small improvements to existing features.

Reset lower components to `0` whenever a higher component increases. Git tags always have a leading `v` (for example `v0.3.0`), while version fields inside repository files omit the `v` (`0.3.0`).

## Before you start

- You need push access to `AntoPatanto/MoreXournal` to merge the preparation PR and push the version tag.
- Make sure all changes intended for the release are merged into `master` and that CI (`.github/workflows/continuous-integration.yml`, `.github/workflows/clang-format-applied.yml`, `.github/workflows/gen-lua-def-run.yml`) is green.
- If `mac-setup/` dependencies changed or the cached macOS GTK blob is stale, run the **Create and cache MacOS dependency blobs** workflow (`.github/workflows/cache-macos-deps.yml`) manually from the Actions tab before tagging.

## Prepare the release commit

Create a branch from `master` for the release preparation PR. Update the files below for the new version `X.Y.Z` (using today's date `YYYY-MM-DD`).

| File | What to update |
| --- | --- |
| `CMakeLists.txt` | Set `VERSION X.Y.Z` inside `project(morexournal ...)`. |
| `rpm/fedora/morexournal.spec` | Set `Version: X.Y.Z` and add a `%changelog` entry at the top. |
| `CHANGELOG.md` | Add a `## X.Y.Z (YYYY-MM-DD)` section at the top with user-facing notes. |
| `debian/changelog` | Prepend a `morexournal (X.Y.Z-1) unstable; urgency=medium` entry. |
| `mac-setup/Info.plist` | Update `CFBundleShortVersionString` and `CFBundleVersion` to `X.Y.Z` (`mac-setup/build-app.sh` also overwrites these from `build/VERSION` at bundle time). |
| `resources-templates/io.github.antopatanto.morexournal.appdata.xml.in` | Add `<release date="YYYY-MM-DD" version="X.Y.Z" />` at the top of `<releases>`. |
| `po/morexournal.pot` | Update `Project-Id-Version: morexournal X.Y.Z\n` if the translation template is refreshed. |
| `README.md` | Update the versioned filenames in the download table and install commands. |
| `.github/ISSUE_TEMPLATE/bug_report.yml` | Update the version `placeholder` example to `X.Y.Z`. |
| `.github/ISSUE_TEMPLATE/crash_report.yml` | Update the version `placeholder` example to `X.Y.Z`. |
| `scripts/compare_license.py` | Run the license check (see below) and update `last_checked_git_commit_hash` if needed. |

> [!IMPORTANT]
> `create-release.yml` parses `CMakeLists.txt` and `rpm/fedora/morexournal.spec` in its `prepare` job and fails immediately if their versions do not match each other or the pushed tag.

### Check licenses and changelog formatting

1. Review commits since the previous tag to draft the `CHANGELOG.md` entry:

   ```bash
   git log --oneline v<previous>..HEAD
   ```

   Keep the heading format `## X.Y.Z (YYYY-MM-DD)` or `## X.Y.Z` because `create-release.yml` extracts everything from the line starting with `## X.Y.Z` up to the next `##` heading to populate the GitHub release body. If no matching section exists, the workflow falls back to `MoreXournal X.Y.Z release.`.

2. Run the copyright check (requires `python3` and `ripgrep`):

   ```bash
   python3 scripts/compare_license.py
   ```

   If it exits with status 1, update `copyright.txt` or the script's allowlist, then set `last_checked_git_commit_hash` in `scripts/compare_license.py` to the last verified commit and re-run until it exits with status 0.

3. Commit the changes as `Prepare X.Y.Z release`, open a PR against `master`, wait for all checks to pass, and merge it.

## Optional dry-run build

Before pushing a tag, you can run `.github/workflows/create-release.yml` manually via `workflow_dispatch` (from the GitHub Actions tab or with `gh workflow run create-release.yml`). A manual run reads `VERSION` from `CMakeLists.txt`, appends `-snapshot-YYYYMMDD` to artifact filenames, and uploads every package as a workflow artifact without creating or editing a GitHub release.

## Tag and build the release

1. Pull the merged preparation commit on `master`:

   ```bash
   git checkout master
   git pull origin master
   ```

2. Create and push the version tag:

   ```bash
   git tag vX.Y.Z
   git push origin vX.Y.Z
   ```

3. Monitor the **Create Release** workflow in the GitHub Actions tab. It runs the following jobs using targets from `.github/available-build-targets.json` with build type `RelWithDebInfo`:

   - `prepare` checks that `CMakeLists.txt`, `rpm/fedora/morexournal.spec`, and the tag version match.
   - `source-tarball` creates `morexournal-X.Y.Z.tar.gz` using `git archive`.
   - `run-ci` calls `.github/workflows/create-installers.yml`, which fans out to:
     - `.github/workflows/make-installer-linux.yml` for the `x86_64` AppImage (built on `ubuntu-22.04` via `linux-setup/build_appimage.sh`) and the Fedora `x86_64` RPM (built in `fedora:latest` from `rpm/fedora/morexournal.spec` and tested side by side with `xournalpp`).
     - `.github/workflows/make-installer-windows.yml` for Windows `AMD64` (`ucrt64` on `windows-2022`) and `ARM64` (`clangarm64` on `windows-11-arm`) via `windows-setup/package.sh`, producing both NSIS installers and portable zips.
     - `.github/workflows/make-installer-macos.yml` for macOS `arm64` (`macos-15`) via `mac-setup/build-app.sh` and `mac-setup/build-dmg.sh`.
   - `publish-result` downloads all job artifacts, zips directory artifacts, extracts the `CHANGELOG.md` section, and creates a **draft** GitHub release titled `MoreXournal X.Y.Z`.

Prebuilt `.deb` packages, Linux ARM64 AppImages, and Intel macOS builds are not produced by `create-release.yml`. Release artifacts are not code signed and no separate checksum file is generated.

## Review and publish the draft release

1. Open the draft release on the [GitHub Releases page](https://github.com/AntoPatanto/MoreXournal/releases).
2. Confirm that the release notes match `CHANGELOG.md` and that all expected assets are attached:
   - `morexournal-X.Y.Z-windows-setup-AMD64.exe`
   - `morexournal-X.Y.Z-windows-setup-ARM64.exe`
   - `morexournal-X.Y.Z-windows-portable-AMD64.zip`
   - `morexournal-X.Y.Z-windows-portable-ARM64.zip`
   - `morexournal-X.Y.Z-macOS-arm64.dmg`
   - `morexournal-X.Y.Z-x86_64.AppImage`
   - `morexournal-X.Y.Z-x86_64.AppImage.zsync`
   - `morexournal-X.Y.Z-1.fc*.x86_64.rpm`
   - `morexournal-X.Y.Z.tar.gz`
3. Smoke-test the draft artifacts on the platforms you have access to.
4. Click **Publish release**.

## Troubleshooting

- **A single platform job failed:** Fix the transient issue and re-run failed jobs in GitHub Actions. While the release is still a draft, `publish-result` updates the draft in place (`allowUpdates: true`, `replacesArtifacts: true`, `updateOnlyUnreleased: true`).
- **A code or metadata fix is needed before publishing:** Delete the draft release, merge the fix to `master`, delete the remote and local `vX.Y.Z` tag, re-tag `master`, and push `vX.Y.Z` again.
- **macOS build fails on missing dependencies:** Run `.github/workflows/cache-macos-deps.yml` manually to rebuild the cached GTK dependency blob, then re-run the failed macOS job.
