# Contributing to MoreXournal

MoreXournal is a public GPL-2.0 fork of [Xournal++](https://github.com/xournalpp/xournalpp) 1.3.8 maintained by one person. Bug reports, code fixes, features, documentation updates and translations are all welcome through [AntoPatanto/MoreXournal](https://github.com/AntoPatanto/MoreXournal).

## Reporting bugs and requesting features

Before opening an issue, search the [issue tracker](https://github.com/AntoPatanto/MoreXournal/issues) to see whether someone has already reported the same problem or suggested the same feature. You can also use the issue tracker for questions about contributing or to discuss a larger change before writing code.

When you open a new issue, pick the matching template from `.github/ISSUE_TEMPLATE/`:

- **Bug report**: include your operating system, installation method, MoreXournal version, `libgtk` version (from `morexournal --version` or the About window), steps to reproduce, and terminal output or debug logs if the bug involves input.
- **Crash report**: include the same environment details together with the crash log.
- **Feature request**: describe the problem you want to solve, the change you propose and any alternatives you considered.

Because MoreXournal is based on Xournal++ 1.3.8, bugs that also happen in upstream Xournal++ may belong in the [Xournal++ issue tracker](https://github.com/xournalpp/xournalpp/issues) as well. If you can reproduce a bug in both applications, mention that in your report.

## Setting up a development build

Development is smoothest on Linux, where the tooling and dependency packages are best documented. Windows builds use MSYS2 and macOS builds are supported in CI, though local development on those platforms has less documentation.

Fork the repository on GitHub, clone your fork, configure with CMake and Ninja, build and install to a local prefix:

```bash
git clone https://github.com/AntoPatanto/MoreXournal.git
cd MoreXournal
cmake -S . -B build -G Ninja -DCMAKE_INSTALL_PREFIX=build/install
cmake --build build
cmake --build build --target install
./build/install/bin/morexournal
```

Running the `install` target is required because MoreXournal loads its UI files, icons and themes from `share/morexournal` in the install prefix. For dependency lists and platform-specific build notes, see the build guides in `readme/`:

- [Compilation and testing](readme/Compile.md)
- [Linux build guide](readme/LinuxBuild.md)
- [macOS build guide](readme/MacBuild.md)
- [Windows build guide](readme/WindowsBuild.md)
- [Windows ARM build guide](readme/WindowsBuildArm.md)

These build guides come from upstream Xournal++, so their repository URLs and binary names still refer to `xournalpp`.

## Running tests

Enable the GoogleTest targets with `-DENABLE_GTEST=ON` (add `-DDOWNLOAD_GTEST=ON` if GoogleTest is not installed on your system), build both test binaries and run them with `ctest`:

```bash
cmake -S . -B build -G Ninja -DENABLE_GTEST=ON
cmake --build build --target test-units test-gtk-integration
ctest --test-dir build --output-on-failure
```

Unit tests live under `test/unit_tests/` and GTK integration tests live under `test/gtk_tests/`. On a headless Linux machine, run the GTK integration binary under `xvfb-run -a ./build/test/test-gtk-integration`. Because [test/CMakeLists.txt](test/CMakeLists.txt) discovers test sources with `GLOB_RECURSE`, run `touch test/CMakeLists.txt` or re-run CMake after adding a new `.cpp` test file so the build picks it up. More testing notes are in [test/README.md](test/README.md).

## Coding conventions and formatting

MoreXournal combines C++20 and C because it calls C libraries such as GTK and GLib. Prefer C++ where you can, and keep the following conventions in mind when writing code:

- **Formatting**: code style is defined in [.clang-format](.clang-format) and checked automatically on pull requests for modified files under `src/` and `test/`. Format your changes before pushing with `git clang-format master` (CI tests against `clang-format` versions 19 through 22).
- **Modern C++**: follow the [C++ Core Guidelines](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines). Mark variables `const` by default, use smart pointers instead of `new` and `delete`, and prefer `std::optional` over null pointers. Running `clang-tidy` locally helps catch issues early.
- **Clarity**: use descriptive variable names such as `centerX = (posRect.x2 - posRect.x1) / 2`, keep names short like `cx = (pos.x2 - pos.x1) / 2` when the context is already clear, and use `auto` when the type is obvious from the right-hand side, as in `auto foo = createFoo();`.
- **GTK and GLib memory management**: be careful with reference counting when interfacing with C APIs. If you repeat a reference-counting pattern, wrap it in a small RAII helper so ownership stays clear.
- **Lua API definitions**: if your change touches `src/core/control/ToolEnums.h`, `src/core/control/tools/EditSelection.h`, `src/core/model/TextAlignment.h`, `src/core/enums/generated/Action.NameMap.generated.h` or `src/core/plugin/luapi_application.h`, regenerate `plugins/luapi_application.def.lua` by running `python3 scripts/lua_def_file.py`.

## Updating translations

Translations live in `po/`, with `po/morexournal.pot` as the message template and one `po/<lang>.po` file per language. MoreXournal does not use Crowdin for its own strings, although it inherits upstream Xournal++ translations.

To extract updated strings into `po/morexournal.pot`, build the `pot` CMake target from a configured build directory:

```bash
cmake --build build --target pot
```

Merge the updated template into a language file with `msgmerge`, edit the translations in `po/<lang>.po`, and verify the file with `msgfmt` before opening a pull request:

```bash
msgmerge --update po/<lang>.po po/morexournal.pot
msgfmt -c -o /dev/null po/<lang>.po
```

Pull requests that only touch `po/morexournal.pot` and `po/*.po` skip the full build matrix in CI.

## Opening a pull request

1. Create a feature branch from `master` in your fork.
2. Keep each pull request focused on a single concern and split your work into self-contained commits that compile on their own (for example, keep a refactor separate from a bug fix in the same pull request).
3. Include comments, commit messages and a pull request description that explain what changed, why you took that approach and how you tested it, along with any related issue numbers.
4. For user-facing changes, you may add an entry to [CHANGELOG.md](CHANGELOG.md) under the appropriate `Added`, `Changed`, `Fixed` or `Removed` section.
5. Push your branch and open a pull request against `master` on the [pull requests page](https://github.com/AntoPatanto/MoreXournal/pulls). Draft pull requests are welcome when you want early feedback.

If a commit only edits documentation and does not need a full build, include `[skip ci]` in the commit message to skip GitHub Actions runs.

### Continuous integration checks

Pull requests targeting `master` or `release-*` run three GitHub Actions workflows:

- **Build**, defined in [.github/workflows/continuous-integration.yml](.github/workflows/continuous-integration.yml): builds MoreXournal and runs `test-units` on Ubuntu 22.04 x86_64 and ARM64 across several locales, runs `test-gtk-integration` under `xvfb-run` on Linux, and builds and runs `test-units` on Windows x86_64, Windows ARM64 and macOS ARM64.
- **Check for Clang Format**, defined in [.github/workflows/clang-format-applied.yml](.github/workflows/clang-format-applied.yml): runs `git clang-format` on changed `.cpp` and `.h` files under `src/` and `test/`.
- **Check Lua definition file up to date**, defined in [.github/workflows/gen-lua-def-run.yml](.github/workflows/gen-lua-def-run.yml): runs `python3 scripts/lua_def_file.py` and checks that `plugins/luapi_application.def.lua` matches.

Make sure the relevant checks pass before asking for a final review. Because the project has one maintainer, reviews happen as time allows, and pull requests are merged once feedback is addressed and checks are green.
