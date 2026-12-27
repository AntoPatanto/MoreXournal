# Changelog

## Unreleased

### Changed

* Leftover autosaves are now offered for recovery when you reopen a note, or at startup for notes that were never saved, including autosaves left by earlier versions (#57)
* A selection dropped off the page now jumps back onto the page as soon as you release the button, instead of waiting until you deselect it (#57)
* Editing an existing text box now keeps it at its original stacking position in the layer instead of bringing it in front of other elements (#57)

### Fixed

#### Saving and recovery

* Two windows open on the same note, or two Flatpak windows with unsaved notes, overwrote each other's autosave file (#57)
* Text being typed and unfinished splines were missing from autosaves and emergency saves, and edited text was saved on top of other elements instead of in its layer position (#57)
* "Save as" and autosave failed when another program had replaced the attached PDF on disk. Notes are now saved with another copy of the original PDF, or with the updated PDF and a warning (#57)
* On Windows, saving failed when another window had the attached PDF open. Unchanged PDFs are now left in place, and modified ones are saved under a new name next to the note (#57)
* When saving the attached PDF succeeded but writing the note failed, the next save falsely warned that another program had changed the PDF (#57)
* A crash while memory was locked or during an emergency save could freeze the window or lose the stack trace. Emergency saves now run on a separate thread with a timeout (#57)
* On Windows, two windows could be offered the same recovery file, and leftover recovery PDFs stayed on disk after their recovery file was gone (#57)

#### Pages and layers

* Undoing the first rename of a layer or the background saved its default name as a custom name, so it stopped following layer order and language changes (#57)
* Undoing a page move with "Add a page when scrolling to the end" turned on could insert a page mid-undo and crash MoreXournal (#57)
* Sidebar page previews kept showing the old PDF after undoing or redoing "Replace missing PDF" (#57)
* Cached PDF pages used four times as much memory as needed on HiDPI screens (#57)
* Closing a window leaked its canvas widget, and background rendering and export progress updates had thread data races (#57)
* Undoing or redoing a background or page size change across all pages of a long annotated PDF was slow because the PDF page index and bookmarks were rebuilt once per page (#58)

#### Selecting and moving

* Pressing Ctrl+Z after dropping a selection off the page appeared to do nothing because it only undid the automatic move back onto the page (#57)
* Pressing Ctrl+Z while still dragging, resizing or rotating a selection applied the partial change without an undo step (#57)
* Redoing a copy made with Ctrl+drag placed the copied elements on top instead of keeping their original order (#57)

#### Pen, touch and shapes

* Clicking a newly drawn shape with a mouse button mapped to the eraser duplicated the shape instead of erasing it (#57)
* Dragging with a finger while using the image tool scrolled the page instead of drawing the image box (#57)
* A touch press that was rejected when touch drawing was off could still pass follow-up finger movement to the drawing tool (#57)

#### Audio and search

* The search bar kept showing an outdated match count when you typed or deleted text on a page while the bar was open (#57)
* Search highlights were shifted after characters whose lowercase form changes length in UTF-8, and Greek words did not match across uppercase and lowercase sigma (#57)
* Write errors while recording audio, such as a full disk, were ignored silently instead of stopping the recording and showing an error (#57)
* Seeking backwards after audio playback reached the end of the file stopped playback instead of resuming (#57)
* Failing to open the audio output left the audio reader running in the background, and checking playback state could throw an uncaught audio error (#57)

#### Preferences and window

* Opening Preferences in a second window showed outdated values after another window had saved changes, and confirming those values did not update the settings file (#57)
* Floating zoom buttons showed no tooltips (#57)
* The floating shape bar could not be reached with F6 keyboard navigation (#57)
* In right-to-left languages, the floating layer and zoom controls stayed on their left-to-right sides instead of mirroring (#57)

#### Installers

* Running `morexournal --version` or `--help` through the wrapper, including the Linux AppImage, printed no output (#57)
* Updating MoreXournal on Windows ignored a custom installation folder and offered the default path instead (#57)

## 0.3.0 (2026-12-26)

This release fixes the problems found in an audit of the whole program, more than two hundred, and takes over 18 fixes from Xournal++. Saving is faster, a failed save no longer damages your notes, and many crashes with selections, pages, PDF export, touch input, AI assistants and plugins are fixed.

### Added

* MoreXournal now asks before overwriting a note or an attached PDF that was changed outside the current window (#55)
* The `morexournal-mcp` bridge now answers `initialize`, `ping` and `tools/list` on its own while MoreXournal is closed, so AI assistants do not fail at startup when the app is not running (#55)

### Changed

* You can undo the last 1000 changes and no more, so memory use no longer keeps growing during long sessions (#54, #55)
* Saving notes is roughly three times faster because numbers are formatted and buffered differently and gzip uses compression level 4. The XML is unchanged and saved files are about 4% larger (#55)
* Saved notes preserve the original format of embedded images instead of re-encoding them, with only BMP images converted to PNG (#54)
* The highlighter now switches its blend mode between multiply and screen based on the page background brightness (#54)
* The `morexournal-mcp` bridge and MoreXournal must be the same version because the bridge now verifies the app with a challenge-response check before sending the access token. AI clients that run a copied bridge binary need the 0.3.0 copy (#55)
* On Windows, if a computer has 0.2.1 or older installed both for all users and for one user, uninstall both copies before installing 0.3.0 so the uninstaller removes the right registry entries (#55)

### Fixed

#### Saving and recovery

* A failed save could replace the backup of a good note with a broken file, and an autosave or recovery file could miss its attached PDF. Notes are now written to temporary files, flushed and renamed into place while keeping symlinks and permissions (#55)
* Saving disabled the canvas and cut a stroke being drawn, marked strokes drawn during the save as saved, and counted failed saves or unchanged undo states as saved. Closing the window now also waits for a running save to finish (#55)
* Each window now writes its own recovery file only when it has unsaved changes, keeps it until the restored note is saved or discarded, and preserves recovery files that fail to open (#55)
* Selected elements, active vertical-space drags and unfinished splines were left out of autosaves, saved files, exports and printouts, and saving or autosaving during a drag could store wrong positions or rotation angles for a selection (#55)
* Saving a note with a damaged image aborted the app (including during emergency saves), and a single non-UTF-8 text could make every save fail. Damaged images now write their original bytes back, invalid text bytes are replaced, and forbidden XML control characters are dropped (#55)
* Opening an image or a page template overwrote that file on Save, emergency saves could be lost if printing the crash stacktrace hung, and a crash while `stderr` was locked could leave the process hanging (#55)
* Opening a damaged file at startup and creating a new page crashed, gzip notes with zip attachment or audio tags crashed, deeply nested unknown XML tags or truncated zip attachments could hang forever, and generating a save filename on Windows could crash in some locale settings (#54, #55)
* Cloned background images failed to load, shared background images were duplicated per page on save, unreadable background PDFs lost their path on save, symlinked note folders lost background PDFs, and non-UTF-8 background paths produced unreadable notes (#55)
* Suggested save filenames dropped text after the last dot, page templates crashed on invalid numbers or lost decimals in decimal-comma locales, photos above 33.5 MP swapped width and height when downscaled, and bad zip files or oversized PNG preview headers could cause thumbnailer double-frees, infinite loops or out-of-memory crashes (#55)

#### Pages and layers

* Moving a page with an active selection, deleting or moving the page of an active compass or set square, or choosing a layer from the list of a deleted page could crash MoreXournal (#55)
* Undoing a page insertion or deleting pages could leave the current page number out of range, delete the wrong page or crash on undo (#55)
* Drawing pages and previews on background threads could crash or freeze the window, and deleting a page or preview waited for unrelated jobs. PDF backgrounds now also render without holding the document lock (#55)
* Duplicating a page while editing text or holding a selection left the text invisible and dropped the selected elements from the copy (#54)
* Undoing a page size change could deadlock if the page was gone, "Append new PDF pages" froze when no new pages existed, and tiny line spacing in page backgrounds froze rendering. Layer actions and undo also fixed wrong ordering and menu selection for "New layer below", deleting the only layer, "Merge layer down" and renaming the background (#55)
* Changing a page background color is now undoable and marks the document modified, changing a background refreshes PDF links, and copied layers, pages and links keep their properties. Very tall pages (above 32767 px) no longer stay blank, visible pages no longer clear when zoomed out, zooming uses a faster filter, scrolling works after opening large images, and element size cache races are fixed (#55)

#### Selecting and moving

* Undoing a move of a selection to another layer could crash, and holding Shift to select or tap on another page could crash or ignore the action (it now starts a new selection on that page) (#54)
* Moving a selection to another layer could use the wrong page's layers, stay disabled after scrolling to another page, use the wrong layer after pasting on the background, change the active layer on undo or restore elements to the wrong layer. Undo could move selections to another page or layer, moving a selection to the same coordinates on another page created no undo step, deselecting after arrow-key moves could jump pages, and releasing a drag outside the window caused endless scrolling (#55)
* Undoing after deleting a moved, resized or rotated selection or undoing an arrange action with multiple elements left elements in the wrong position or order. Undoing a fill opacity change made it almost transparent, undoing a pasted rotation tilted it, undoing a horizontal or vertical line resize failed, picking a pen size for a resized selection scaled it twice, and changing the pen width of a pressure stroke scaled its last point incorrectly (#55)
* Pasted elements had wrong stacking order, copied PNG and SVG images ignored selection resize and rotation, pasting large, empty or unreadable data was slow or left partial state behind, clipboard formats could be offered without being delivered, and a late clipboard reply after closing could crash (#55)
* Single-dot strokes could not be selected or erased, fast lasso loops around a page corner missed elements, rotating a selection repainted continuously, shape handles jumped when pressed, selection frames were wrong after changing a text font or for strokes outside the page, and a text dragged off the page stayed off the page after a font size change (#55)

#### Pen, touch and shapes

* Erasing while triggering undo, redo, Select All or layer and page changes could crash or lose strokes, and erasing could read a dangling range reference (#54)
* Deleting a page during an active drag, using the image tool with one finger while touch drawing is on, or letting a laser pointer trace fade out could crash MoreXournal, and zero or negative dash patterns could freeze or blank drawing (#55)
* Touch scrolling and zooming stopped working until restart after a finger or palm touched a scrollbar or another widget took a grab (#54)
* Two-finger gestures, palm rejection, cancelled touch sequences or clicking the page margin before clicking a page could leave the vertical space tool, eraser, selection, touchscreen tool or a temporary tool stuck (blocking AI assistant page changes), and a finger tap could cut a stroke being drawn with the pen (#55)
* Zooming mid-stroke shifted the stroke, repeated points at a turn could produce NaN coordinates in the deadzone stabilizer, and the arithmetic stabilizer could skip resetting its buffer. Hold-to-shape no longer triggers prematurely after leaving a page or UI stalls, shape recognition no longer creates giant triangles on sparse strokes, and redoing a recognized shape keeps its layer position (#54, #55)
* The eraser tip dragged a newly drawn shape instead of ending the selection, stylus side buttons were lost when crossing floating overlays, and the image, vertical space, text and LaTeX tools could cross page boundaries (#55)

#### PDF and export

* Exporting a PDF with an unreadable or out-of-range background page, or using the PDF text tool when the background PDF is missing, could crash MoreXournal (#55)
* Exports could overwrite the annotated background PDF (including through links or names differing only in case), replace a previously exported PDF with a broken file on failure, skip pages or crash when a page was deleted mid-export, briefly show hidden layers on screen during layer-by-layer exports, lose export error messages, write a PNG for an uppercase `.SVG` extension, or be dropped when closing the document while queued (#54, #55)
* Drawing while printing froze the window, cancelling the print dialog lost saved print settings, closing the window during a failed print hid the error message, and filled highlights were missing when printing rotated landscape pages (#55)
* QPDF exports kept the content of omitted pages, dropped link annotations, duplicated added links across copies of the same PDF page or used a dangling output filename. Annotations on PDFs with `UserUnit` or an oversized `CropBox` were shifted or scaled, exported page labels and Cairo bookmark hierarchies broke after page edits, exporting after removing a PDF background or with embedded PDFs failed, links with quotes, backslashes, parentheses or accented letters broke export and printing, and exported `ModDate` values had trailing null bytes (#54, #55)
* Highlighting linear PDF text now uses the current tool color, checkerboards and hidden PDF backgrounds no longer appear in exports, prints or saved file thumbnails, reversed PDF area selections copy properly, and missing-PDF or loading text no longer leaks paths into strokes (#54, #55)

#### Text, links and LaTeX

* Clicking text while an input method had active preedit text could misplace the cursor or crash MoreXournal, and undoing text deletion or copying text while editing left the text invisible (#55)
* Double-clicking overlapping text boxes now edits the frontmost one (#54)
* Link popovers broke or showed stale URLs on special characters, and custom links were saved with the translated `<custom>` prefix (#55)
* LaTeX now runs in a private random temporary directory per process, works when the temporary path has an apostrophe, respects the editor font in decimal-comma locales, preserves the chosen editor theme when none is selected, stops lingering TeX processes (on dialog close, after one minute, or 5 seconds after an edit), no longer deadlocks in Preferences on large output, and no longer leaks Poppler objects (#54, #55)

#### Audio and search

* Audio recording could not be started again after an error or a disconnected microphone, playback started slightly early (44 vs 44.1 samples per millisecond) and dropped seek clicks, and audio buttons could get out of sync or be updated from the audio thread (#55)
* Search froze after a page was deleted, missed newly typed text, kept marking deleted text, misplaced highlights on resized or rotated text, re-ran on every zoom frame, and missed single-letter final words in contents search (#55)

#### Preferences and window

* A blank line in a `.gpl` color palette crashed MoreXournal at startup or when opening Preferences (#54)
* Damaged values or missing attributes in `settings.xml` aborted startup, an unreadable `settings.xml` was replaced with defaults, multi-window saves overwrote each other, failed saves at exit showed no message, `settings.xml` could reset on tab width or legacy space amounts, and `0600` permissions are now kept whenever an MCP token is stored (#55)
* Opening Preferences or a panel with a switch crashed the AppImage on systems whose icon theme has no `image-missing` icon, because the icon folders of MoreXournal hid the icons that GTK brings along (#55)
* Closing a window right after changing the sidebar or opening Preferences when the palettes folder was a file or unreadable could crash, and crash reports could be empty on non-UTF-8 text or overwritten by a second crash. Moved AppImage or Xournal++ paths no longer lose the chosen palette, palette names work in non-English locales, dialogs escape special characters, and first-start migration no longer modifies symlinked Xournal++ settings or exposes private subfolders (#55)
* Hiding the menu bar after `Alt` or switching between touch and mouse layouts could bend strokes or drop taps, overflowing shape menus and floating pills now scroll sideways, long layer names no longer cover the zoom controls, `F11` and fullscreen bar visibility work reliably, and dark themes without a `-dark` suffix no longer show a light window (#55)
* Preferences controls no longer change on accidental wheel scrolling, lose unavailable audio folders, ignore pairs offset, forget unplugged touchscreens or reset Hold-to-shape controls when restoring default thresholds. Back and audio buttons no longer stay disabled after export, reopened notes appear in Recent Files, `-n` works without saved metadata, `Ctrl`+horizontal scroll no longer zooms out, and a broken open/save dialog shortcut is fixed (#55)

#### AI assistants

* Deeply nested JSON messages (over 64 levels) crashed the app without a recovery file, unreadable messages dropped their request ID, silent or half-sent connections could block the app, and evicted connections could still run edits after being dropped (#55)
* AI assistants missed selected elements, open text edits and links, could add elements to hidden layers, could interrupt active strokes or text edits when switching or adding pages, and could edit the document during the Open dialog without triggering an unsaved-changes prompt (#55)
* AI assistants stayed disconnected after closing the window that held the port, the port-conflict notice could briefly block the window, blamed another program when nothing answered and stayed stale after changing or freeing the port, the Claude Desktop setup launched the wrong app when run from another AppImage's terminal, and the assistant tabs in Preferences did not highlight the selected tab (#55)
* AI assistant tools now return an error on unknown argument names, accept whole numbers written as floats (such as `1.0`), handle oversized integers without wrapping to negative numbers or crashing `morexournal-mcp`, and use a wider-compatible point schema for `add_strokes` (#55)

#### Plugins

* Plugin element getters could deadlock on recursive document locks (#54)
* Non-string plugin errors, invalid argument types, bad image data or format-string errors in the Lua API could crash MoreXournal or corrupt the stack (#55)
* `app.addStrokes` dropped strokes after a short stroke, `app.addToSelection` broke on empty or cross-page selections, `app.getPageLabel` errored on out-of-range pages, `app.changeBackgroundPdfPageNr` left PDF outlines and links pointing to the old page, `app.setPageSize` leaked the page on invalid arguments, `app.export` ignored `pngHeight` or uppercase extensions, `app.glib_rename` ignored errors, `app.openDialog` broke on plugin names with `&` or `<`, and `BeamerClean` and `QuickScreenshot` had edge-case bugs (#55)

#### Installers

* On Windows, the uninstaller could target the wrong install mode or registry keys, Explorer icons were not refreshed after installation, and the Applications registry keys for `DefaultIcon` and `open` were written in the wrong place (#55)
* On Linux, Debian packages conflicted with `xournalpp`, missed `librsvg2-2` and `postinst` (which also failed on custom install prefixes), the desktop entry missed trailing semicolons, and the AppImage missed `share/gtksourceview-4` for LaTeX syntax highlighting (#55)
* On macOS, the default LaTeX template was not found on case-sensitive APFS volumes (#55)

## 0.2.1 (2026-12-23)

Jumping or scrolling fast through a PDF shows the page you stop on sooner without freezing the window, and MoreXournal has new app and document icons.

### Changed

* Jumping or scrolling fast through a PDF now shows the page you stop on sooner, because pages on screen are drawn first and pages already passed are skipped. Single-page drawing time is unchanged, though in one test run on one computer with a 1500-page PDF of heavy pages, jumping to a distant page went from 4.3-6.0 s to 1.5-2.2 s (#52)
* The app icon and the `.xopp` and `.xopt` document icons now use the new MoreXournal logo. Windows and macOS also show the separate `.xopp` document and `.xopt` template icons instead of reusing the app icon, while `.xoj` files keep the app icon (#49)

### Fixed

* Changing pages while a PDF page was still being drawn could freeze the window until that page finished drawing (#52)
* Deleting or moving a page while it was being drawn could crash MoreXournal, and closing the program could hang in rare cases (#52)

## 0.2.0 (2026-12-01)

AI assistants on your computer can now read and annotate the open document, and Preferences has a new layout with search.

### Added

* AI assistants: a built-in local MCP server, off by default, lets AI tools on the same computer read the open document and, when **Allow edits** is on, add text boxes, freehand strokes, editable shapes and pages. Each edit is a single undo step (#36, #41)
* A new **AI assistants** page in Preferences with the on/off and edit switches, the access token, the list of connected clients and copyable setup snippets for Claude Code, Codex and Claude Desktop (#36)
* The bundled `morexournal-mcp` bridge for clients that start local servers over stdio, such as Claude Desktop. The AppImage runs it with `--mcp-bridge`, so the Claude Desktop setup keeps working after a restart (#36, #41)
* The server listens only on `127.0.0.1` and needs the access token. The token never appears on a command line or in exported logs, the settings file that holds it is readable only by you on Linux and macOS, and the setup snippets hide it until you click Show (#36, #41)
* While MoreXournal is saving, exporting or printing, assistants get a "busy" reply instead of changing the document. A second MoreXournal window shows a notice that assistants are connected to the first one (#41)
* Search in Preferences (Ctrl+F, Cmd+F on macOS) that also finds settings by their old Xournal++ tab names (#37, #42)

### Changed

* Preferences are reorganised into 11 pages in a sidebar (General, Appearance, Pages and zoom; Pen, Mouse, Touch; Tools, Audio recording, LaTeX, AI assistants; Advanced), with on/off switches, plainer setting names and a "Restart needed" tag on settings that apply after a restart (#37, #42)
* The Preferences window has rounded corners and no title strip: the sidebar reaches the top edge, a close button sits at the top right, and Cancel and Save are at the bottom right. On macOS it keeps the system title bar (#40, #42)
* Every entry of the main menu now has an icon at its left; entries inside submenus and the classic menu bar keep their current look (#38)
* Italian, German, French and Simplified Chinese translations cover every string again, including the new Preferences, the touch mode and the AI assistants page (#39)

### Fixed

* Interface texts with non-ASCII characters, such as curly quotes, lost those characters on the way to the translators, so their translations never applied (#39)
* A recent document whose file name is not valid UTF-8 showed an empty entry in the Recent Documents menu (#42)
* Saving Preferences while audio recording was turned off reset the sample rate, gain and seek time to their defaults (#42)
* The Windows installer and uninstaller no longer crash in `windows.storage.dll` on x64 and ARM64 (#36)
* The main window could open taller than the screen when the saved size no longer fit (#45)
* On macOS, strokes drawn with the trackpad appeared only when the finger was lifted. The window now opens on the primary display and is maximised once it is shown (#46)

## 0.1.2 (2026-11-27)

Bug fixes from a review of the code added since Xournal++ 1.3.8, and a native title bar on macOS.

### Changed

* On macOS the window uses the system title bar, made transparent, with the close, minimise and zoom buttons inside MoreXournal's top bar. Dragging an empty part of the bar moves the window and a double click zooms it (#32)
* On macOS, Ctrl+Cmd+F toggles fullscreen, and View has a Fullscreen item on every platform (#32)

### Fixed

* On macOS, leaving fullscreen no longer leaves the window at the fullscreen size and partly under the Dock (#32)
* On macOS, F10, a lone Alt press and "Show Menubar" no longer show a second copy of the menu bar inside the window (#32)
* On macOS, dialogs open centred on the main window instead of in the top-left corner of the screen (#32)
* Menus no longer show light corners in dark mode on macOS (#32)
* The Preferences dialog fits on a 1024×768 screen, so Save and Cancel stay visible (#32)
* The Linux AppImage no longer quits at startup on systems with no input method configured. It no longer bundles the uim input method, which needs files from the host system (#35)
* Printing right after drawing a shape left that shape out of the printout (#31)
* An autosave that ran while the last shape was still selected left that shape out of the recovery file (#31)
* Undo after hold-to-shape now brings back the original freehand stroke instead of removing it (#31)
* A broken symbolic link in `~/.config/xournalpp` no longer stops the settings migration halfway, and a failed migration no longer leaves a half-copied `~/.config/morexournal` (#31)
* Users who had a custom Xournal++ toolbar layout no longer keep the old toolbar above the top bar after migrating (#31)
* A LaTeX template path that pointed into Xournal++, or to a bundled template that moved, is reset to MoreXournal's default template (#31)
* A selection no longer stays attached to the pointer after a quick tap with the tap filter on, or after a second finger lands during a drag (#30)
* Pressing Esc while moving, resizing or rotating a selection now keeps the change undoable (#30)
* Selection handles and the eraser cursor now agree on whether a coloured page is dark (#33)
* Shapes in hand-edited files are accepted as editable only if their points match the stored shape (#33)
* The Windows uninstaller now removes the `.xopp`, `.xopt` and `.xoj` associations and "Open with" entries it created, so those files open again with Xournal++ if it is installed, and it removes Start Menu shortcuts from a custom folder (#28)

### Removed

* The leftover toolbar customization dialogs from Xournal++, which no menu could open anymore (#33)

## 0.1.1 (2026-11-25)

First release with Windows and macOS builds. The application itself is unchanged from 0.1.0.

### Added

* Windows installers and portable zip archives for x86_64 and ARM64. The installer uses its own folder, registry keys, Start Menu entries and file types, so it installs next to Xournal++ without changing or removing it, and it can make MoreXournal the default app for `.xopp`, `.xopt` and `.xoj` files (#25)
* macOS disk image (`.dmg`) for Apple Silicon Macs running macOS 11 or later. `MoreXournal.app` registers the Xournal++ file types without taking them over from an installed Xournal++, and it runs from any folder, including straight from the disk image (#25)

### Installing the unsigned builds

The Windows and macOS builds are not code signed, so both systems warn before the first launch:

* **Windows**: when SmartScreen shows "Windows protected your PC", select "More info" and then "Run anyway".
* **macOS**: open `MoreXournal.app` once, then go to System Settings → Privacy & Security and select "Open Anyway" next to the MoreXournal message.

## 0.1.0 (2026-11-24)

First public release of MoreXournal, based on Xournal++ 1.3.8 at upstream commit `fd54c74c8`.

### Added

* Separate application identity (`io.github.antopatanto.morexournal`), executables (`morexournal`, `morexournal-wrapper`, `morexournal-thumbnailer`) and configuration folders so MoreXournal installs side by side with Xournal++ and copies an existing `~/.config/xournalpp` on first launch (#1)
* Hold-to-shape drawing for pen and highlighter: holding the tip still converts the stroke into a recognized line, triangle, rectangle or circle before lifting the pen, with 15-degree rotation snapping for lines and single-step undo (#2)
* Editable shape objects for the Line, Rectangle and Ellipse tools, stored as backwards-compatible `.xopp` stroke extensions (`mxShape`, `mxShapeParams`, `mxFillColor`), with geometry handles and a floating shape menu for stroke color, width, fill color and opacity, line style, duplicate, delete and convert-to-stroke (#3, #4)
* Automatic shapes preferences panel with sensitivity slider, per-threshold controls, hold delay, jitter tolerance, minimum size and a built-in test pad (#13)
* Floating tool options pill under the top bar with recently used color swatches (recorded when drawing or typing starts), thickness, line style, fill, selection actions and fullscreen toggle, plus floating zoom and layer controls in the bottom corners (#6, #7, #9, #10, #11)
* Built-in indigo light and dark themes (`ui/morexournal-light.css` and `ui/morexournal-dark.css`) that keep the page paper light in dark mode (#6)
* Touch mode setting with automatic runtime device switching, two-density chrome sizing, `F6` keyboard focus navigation across chrome regions, a special-tool chip, an insert/paste image pill and a narrow-window overflow menu down to 600 px width (#17)
* True-size canvas overlay for the eraser indicator and a halo pen dot cursor (#14)

### Changed

* Replaced the classic menu bar and toolbar rows with a single top bar (header bar or inline in fullscreen) with temporary `Alt` menu bar reveal and `F10` toggle (#5)
* Hold-to-shape and the shape recognizer produce plain strokes that stay transiently selected on release, while only the Line, Rectangle and Ellipse tools create editable shapes (#9, #10)
* Reorganized the main menu and menu bar into categories, removed the legacy Toolbars submenu and updated dialog styling, sidebar icons and canvas aid colors (#12, #15)
* Redesigned canvas selection and shape handles with device-aware hit areas and an accent default selection color (#16)
* Enabled the overlay vertical scrollbar only during sustained page scrolling (#19)
* Pointed crash reports, help, about links, man page and issue templates to `AntoPatanto/MoreXournal` and set version to `0.1.0`

### Fixed

* Guarded against a GTK 3 `GtkScrolledWindow` crash when a long-press gesture fires with a null event (#18)
* Fixed Italian translations, markup errors and menu mnemonics (#15)
* Fixed hold-to-shape transient grab handling and hover/focus cleanup for the eraser indicator (#14, #16)

## Upstream Xournal++ history

Changes below this point are from upstream Xournal++ prior to the fork at commit `fd54c74c8`.

## 1.3.8+dev (Unreleased)

## 1.3.8

* Fix QPDF export when background PDF has a CropBox (#7701)
* Fix crash when setting locale up fails (#7702)
* Fix memory leaks (#7756)
* Fix locale-dependent parsing of metadata files (#7756)
* Update dependencies in OSX bundles (#7724)
* Updated translations - Rename language zh to zh_CN

## 1.3.7

* Fixed Lua API changeToolColor not recognizing some tool names (#7631)
* Fixed failing assertion when right clicking (#7669)
* Updated translations

## 1.3.6

* Fixed several issues with button configuration (#7526)
* Added mutex locks for lua write functions (#7551)
* Updated Debian dependency for libxml2 (#7418,#7578)
* Added Ubuntu 26.04 (resolute) build target (#7450)
* Fixed enable/disable copy/cut actions when selecting text in TextEdition (#7575)
* Fixed data-race related segfault in RenderJob::renderToBuffer() (#7581)
* Fixed "System default" audio device resolving to null device instead of default (#7591)
* Fixed compilation warnings (#7600)
* Fixed several issues with the "Add Pdf Page" dialog (#7592,#7602)
* Updated translations

## 1.3.5

* Fixed crash when exiting after playing sound (#7352)
* Fixed some button-to-tools configuration issues (#7365)
* Fixed crash involving page background selection (#7347)
* Added multidevice support for X11 palm rejection (#7336)
* Reduced PDF cache retention for off-screen pages (#7384)
* Fixed moving display when selecting "Fit to Screen" (#7427)
* Fixed disabled "Merge layer" menu entry (#7415)
* Fixed a concurrency crash when using layers (#7415)
* Improved setting up environment on MacOS (#7358)
* Fixed typos in some displayed strings (#7498)
* Fixed "Missing background" display when missing PDF page (#7485)
* Bumped dependency versions on MacOS and Windows (#7343, #7441)
* Added Georgian translations
* Updated translations

## 1.3.4

* Fixed a crash when invoking the floating toolbox with the Laser pointer on (#7217)
* Fixed sometimes missing page numbers in sidebar (#7254)
* Improved scrolling/zooming performances (#7230)
* Windows: Fixed URI activations (#7221)
* Make default Plugins compatible with Lua 5.5 (#7306)
* Updated translations

## 1.3.3

* Fix undo/redo crash with automatic page insertion (#7071)
* Fix missing GtkSourceView dependency in Ubuntu packages (#7107)
* Fix AppImage/Snap relative paths (#7148)
* Silent errors when parsing some files are no longer silent (#7109)
* Fix more UTF-8 conversion issues (#7113)
* Report failure to open recent files (#7132)
* Fix rendering of single-dot strokes (#7173)
* Fix horizontal alignment of pages (#7139)
* Fix toolbar item "Draw line" being wrongly enabled (#7189)
* Improve zoom/scroll responsivity (#7199)
* Updated translations

## 1.3.2

* Fix Windows UTF-8 conversion issues (#6888)
* Fix sidebar layout when resizing and changing tab (#7060)
* Fix missing lines/dots in graph/dotted backgrounds (#6968)
* Fix change in new page behaviour with PDF background (#7055)
* Fix crash on Windows when background PDF is missing (#7019)
* Fix crash on Clipboard IO error (#7009)
* Make Plugin openFile API comply with forceOpen parameter (#6961)
* Fix CLI behaviour on error (#6956)
* Restore GtkSourceView support (#6969)
* Fix recoloring when light color is lighter (#6948)
* Fix image orientation on Drag-n-Drop pasting (#6943)
* Fix crashes when using touchscreen in Setting->Input panel (#6916)
* Updated translations

## 1.3.1

* Restored the rendering of graph backgrounds used before the 1.3.0 release (#6894)
* Fixed image loading on Windows (#6893)
* Fixed various issues when using automatic display DPI detection, like clipboard pasting not working (#6887)
* Fixed a bug where changing the color through the Lua API changed the alpha channel (#6889)
* Fixed a crash when triggering automatic page addition by dragging a selection (#6868)
* Fixed a crash when saving an empty text node (#6886)

## 1.3.0

This is a new minor version of Xournal++, including many new features and plethora of bug fixes from the community:

* PDF exports now preserves the background PDF's inner structure (hyperlink, comments, ...) (#6364, #6545, #6831)
* The color palette can now be selected in the preferences (#3767)
* Grid snapping now follows the displayed grid for all background types (#6790)
* New graph background with periodically thicker lines (#6751)
* New laser pointer tool, writing ephemeral strokes (#6391, #6592)
* Allow to use an external editor for LaTex entries (#6476, #6529)
* Add the possibility of recoloring the screen output (e.g. for night mode or accessibility) (#6090, #6195, #6203)
* Add the possibility of choose the PDF marker opacity (#5139)
* Configurable behaviour in fullscreen or presentation modes (#5130)
* Allow to optionally scroll beyond the page's edges (#4855)
* Changes to the toolbar interface:
  * The toolbars can now contain several instances of the same button (#5426)
  * New toolbar item for enabling/disabling touch drawing (#6479)
  * New toolbar item for showing/hiding the sidebar (#6239, #6708)
* 4 new plugins are shipped with the app (#4528, #4884, #5836, #5837)
* Major changes in the plugin interface:
  * New API to interact with in-app actions (#6588)
  * New API for font configuration (#6710)
  * New API for managing the floating toolbox (#6682, #6788)
  * New Toolbar entry for plugin text output (#6601)
  * New API to fetch config, state or data folders of plugins (#6155)
  * New API to change zoom levels (#5845)
  * Replaced the API for file opening and saving (#5723)
  * New Lua definition file to improve development environment (#5572)
  * New API to interact with content (#4832, #4884, #5029, #5061, #5836, #5837, #6023, #6034, #6501)
  * (MacOS and Windows) Our releases now ship LuaGObject for plugins to create their own interface (#6572)
* The application is now wrapped in a launcher that will show error messages in case of a crash (#6563, #6777)
* Add a device testing area in Settings->Input, for easier testing, configuration and bug reports (#6491)
* Better unicode handling on Windows (#5640, #6757)
* Faster rendering of strokes (#6385, #6685)
* Automatic detection of screen DPI value (#6556)
* Rewrite of selection logic, improving performances, and fixing many bugs and crashes related to it (#5317, #6361, #6664)
* Improve display performances (#6642)
* All parts of the interface are now open for translation (#5226)
* Add possibility of adding a layer below the current layer (#6427)
* New command line options: Open PNG files (#6402), Open PDF in attached mode (#5228)
* (MacOS, Windows) Ship GTK-demo in our releases to help with bug reporting (#6192)
* (Linux) Add caption to appdata (#6193)
* More options in file naming (#6171)
* (Unix) Metadata migration to $XDG_STATE_HOME (#5855, #6070)
* Progress towards porting to GTK4 (#4763, #4796, #5078, #5079, #5481, #5500, #5585, #5591, #5602, #5630, #5631, #5644, #5646, #6440)
* Consistently save new asset names as relative paths (#6540)
* Many smaller improvements and bug fixes. Many code-base improvements.
* Updated translations

For downstream package maintainers: changes in cmake flags and compile-time dependencies
* New flag `ENABLE_QPDF` (default=on) adds a compile-time dependency to qpdf (for better PDF exports).
* New flag `ENABLE_AUDIO` (default=on). Disabling it removes the (preexisting) dependency to portaudio and sndfile.
* New flag `MAN_COMPRESS` (default=on). Disabling it leaves the man pages uncompressed.
* New flag `ENABLE_CPPTRACE` (default=on) will fetch and include cpp-trace (to generate crash reports).

## 1.2.10

* Fixed Continuous Integration
* Updated translations

## 1.2.9

Bugfixes from various community contributors:

* Fix display bug when running release version after having run the development version (#6681)
* Fix Clipboard pasting issues (#6679)
* Fix attached attribute on document load (#6678)
* Prevent export from mistakingly overriding the background PDF (#6675)

## 1.2.8

New Windows ARM and Ubuntu ARM releases are now available (#6482)
This release also includes bugfixes from various community contributors:

* Fixed delete selection button not working in some situations (#6432)
* Made the selection algorithm more intuitive (#6433)
* Fixed various visual artifacts (#6461, #6462, #6596)
* Fixed some behavior of Mouse+Keyboard combo devices (#6473)
* Fixed filename extension stripping (#6546)
* Fixed CLI using relative paths (#6539)
* Fixed crashes due to race conditions (#6567)
* Fixed crash involving kinetic scrolling (#6485)
* Fixed crash that sometimes happened when quitting without saving (#6577, #6581)
* Made using GtkSourceView and Plugins proper CMake options (#6585)
* Fixed crash when changing keyboard layouts on Windows (#6482)
* Fixed default filename processing on Windows (#6634)
* Bumped dependency versions on MacOS (#6498)
* Updated translations

## 1.2.7

The support for Ubuntu 20 LTS is dropped.
This release also includes bugfixes from various community contributors:

* Improved error logs (#6319)
* Fixed some undefined behaviours that may have caused crashes (#6326)
* Fixed some memory leaks (#6356)
* Ensured timers are cancelled on exit (#6351)
* Fixed handling of linebreaks in latex tool (#6374)
* Linux: forward crash signals to system handler after emergency save (#6392)
* Fixed wrong glyph spacing in texts using small fonts (#6393)
* Windows: Fixed opening of UNC paths (#6409)
* Fixed rasterization of Tex elements on PDF/SVG export or printing (#6395)
* Updated translations

## 1.2.6

Bugfixes from various community contributors.

* Fixed a weird behaviour when drawing the outline of the compass multiple times (#6265, #6256)
* Exposed selected text to the windowing system for accessibility purposes (#6221, #6215)
* MacOS: Fixed loading of jpeg images from the PDF background (#6184, #6167)
* MacOS: Fixed CJK and Cyrillic font rendering (#6285, #3474)

## 1.2.5

Bugfixes from various community contributors.

* Fixed a regression causing "Out of memory" error when exporting some PDF files on Windows (#6124)
* Fixed a regression causing a crash when exporting on Linux (#6084)
* Allow undo/redo for changes of page size (#6096)
* Add Ctrl+= as a shortcut for zomming in (#6076)
* Fixed a crash when importing some SVG images (#6087)
* Make the geometry tools appear in the middle of the view (#6012)
* Fixed labels in plugin manager (#5992)
* Fixed missing translations in Windows releases (#5973)
* Fixed many issues with Windows installer (#5988)
* Updated translations

## 1.2.4

Bugfixes from various community contributors.

* Fixed various dark/light theme inconsistencies (#5583)
* Improved edge panning for large selections (#5578)
* Made the "do you want to replace" dialog to stay on top (#5550, #3253)
* Made the OK button default in the PDF Export settings dialog (#5558, #5557) 
* Allow missing terminating newlines and empty lines in .gpl files (#5728, #5724) 
* Fixed thumbnailer previews not always showing up (#5551, #5534)
* Fixed potential issues with sliders and LaTeX preview (#5864)
* Fixed an issue with the list of recent files (#5894)
* Fixed crashes related to undo/redo with page transitioning elements (#5936, #5931 #5910, #1232)
* Fixed a potential crash when entering the presentation mode (#5922,  #2943)
* Fixed a crash in the crash handler (#5622, #5618)
* Fixed a drawing related crash (#5662, #5659)
* Fixed some memory leaks (#5597)
* Windows: Fixed conversion problems with paths (#5640, #5638, #5606)
* MacOS: Fixed titlebar color (#5651)
* MacOS: Added support for opening xopp-files from Finder (#5950)
* Appimage: Added universal input method data (#5603)
* Added Ubuntu 24.04 and MacOS ARM builds (#5898, #5783)
* Fixed inconsistencies in tool names (#5961)
* Updated translations

## 1.2.3

Bugfixes from various community contributors.

* Fixed spline live segment display (#5240, #5237)
* Allowed pulling spline tangents outside of page (#5298, #5277)
* Fixed redundant negative pressure values (#5241, #5238)
* Fixed asymmetrical fill of arrow shapes (#5258)
* Fixed zoom jumping and zoom steps (#5108, #4678)
* Fixed touchpad+trackpad combo (#5288, #5287)
* Fixed long text being truncated in LaTeX tool (#5264, #3293)
* Fixed background color in the LaTeX editor (#5307)
* Fixed window maximize state saving (#5302, #5245)
* Fixed project homepage url not being written into xopp-file (#5322)
* Improved backtrace that now prints source files and line numbers (#5312)
* Made .deb packages being built using the RelWithDebInfo build type (#5344)
* Fixed a bugs with empty repaint regions during PDF text selection, text search
  and while using the vertical tool (#5348, #5343, #5393)
* Fixed stroke replacement preventing a crash while the app is hanging (#5366, #5362)
* Fixed wrongly sized loading pages (#5399, #5102)
* Improved error checks for saving operations avoiding corrupt autosave files (#5361, #4934)
* Fixed OK button sensitivity in the PDF page selecction dialog (#5441)
* Added undo handler for missing PDF replacement (#5443, #5435)
* Fixed a filesystem error on MacOS when a document is autosaved the first time (#5485)
* Fixed the PDF filter in the Export as PDF dialog (#5490)
* Fixed toolbar management segfault and out of date menu (#5510)
* Fixed a bug with corrupt PDF exports when exporting only part of a document with an 
  outline (#5512)
* Enabled font hint metrics in PDF export to improve text alignment (#5454, #5405)
* Added IME support to AppImage (#5520, #5493)

## 1.2.2

Bugfixes from various community contributors.

* Fix undefined behaviour due to signal callbacks wrong type (#5057)
* Fix reference handling of sidebar widgets, fixing crashes and warning (#5083,
  #5074, #4026)
* Default build type is now "RelWithDebInfo" (#5118)
* Fix error message when trying to open an autosave file (#5140)
* Fix empty toolbars being shown (#5160, #5051)
* Add a device id check for input sequences, so devices don't interfere with one
  another anymore (#5170, #5116, #5087)
* Fix a bunch of memory leaks (#5164, #5216)
* Properly read PDF files as binary, fixing some reading issues (#5174, #4740)
* Remove unsafe symbols from document name generation (#5144, #5123)
* Fix crash when a modification happens outside of the cached pages (#5144, 
  #5178, #5162, #5046, #5126)
* Fix audio output settings being off by 1 (#5205)
* Clarify CrashLog message: deleting the crashlog will stop the message from popping up (#5214)
* Fix a crash when pressing both mouse buttons at once (#5210, #5149)

## 1.2.1

Bugfixes from various community contributors.

* Added a default toolbar, so that the app does not start without toolbar on
  new installations (#4997, #5011, #5015).
* Added exception handling to color palettes loading to prevent a possible
  crash (#4994, #5016).
* Added an age filter on crash logs reported at startup. Now only crash logs
  no older than one week will be considered relevant (#5022).
* Fixed opening crash logs and opening the directory containing the crash logs.
  This affected the Windows build and (only for directories) the flatpak and
  snap packages on Linux (#4976).
* Changed the link address when sending a bugreport about a recent crash log
  such that the appropriate template from the xournalpp/xournalpp repository
  is used (#5032, #4910, #5084).
* Added a missing double arrow preference to the button configuration dialog,
  therewith also fixing selections below "Draw Arrow" (#4989).
* Fixed occurring negative pressure values that previously resulted in a crash
  due to a failing assertion (#5025, #5028).
* Added options to the command line and preferences to disable the audio system
  used for audio recording (#3905, #3531, #5020, #5068).
* The official release builds are now built in "RelWithDeb" mode as intended
  before. In particular they will not crash on failing asserts any more (#5042).
* Linux: The official release builds are now compiled with the gtksourceview
  styling for the LaTeX tool (#4996).
* Updated the package description with the new features from v1.2.0 (#5056).

## 1.2.0

This is a new major version of Xournal++ with many new features, improvements,
and bug fixes thanks to contributions from the community.

* **Breaking Changes**:
  * Linux: support for Ubuntu 18.04 has been dropped. Dependency versions are
    now pinned to those used in Ubuntu 20.04.
  * Linux: added an optional dependency on gtksourceview4
* Added PDF text selection tools (#1745, #3326, #4362)
  * Two new tools have been introduced, "Select Linear PDF Text" and "Select PDF
    Text In Rectangle", used for selecting text on background PDFs. The tools
    support "linear" and "area" selection modes. Double/triple clicking enables
    line and paragraph selection, respectively.
  * The toolbox has buttons that allow a user to: 1) copy the selected text,
    2) generate a highlight stroke over the selected text; 3) generate a stroke
    to strike-through the text; 4) generate a stroke to underline the text;
    and 5) toggle between linear and rectangle selection.
  * Clicking on a link with one of the text selection tools will open a popup
    that can be used to navigate to the corresponding PDF page (if it exists) or
    display a clickable URL (#1027, #4412, #4673).
  * Pressing `Ctrl+C` will copy the selected text to the clipboard (#4436,
    #4784).
* Added Setsquare Tool and Compass Tool
  * The Setsquare Tool toggles a virtual setsquare, which can be used for
    measurements and as a guide for drawing straight lines (#3082, #3882,
    #4211, #4532, #4422).
  * The Compass Tool toggles a virtual compass, which can be used for drawing
    circles, arcs, and radial line segments (#4443, #4422).
  * Mouse, stylus, and touchscreen input can be used to interact with the
    Setsquare and Compass Tools.
  * See the website for more information.
* Colors
  * Added new custom color palette support (#2379). A custom color palette can
    be created in `.gpl` format in the Xournal++ config folder. See the website
    guide for information on how to create a `.gpl` file.
  * Changed the color picker so that it opens with the currently selected color
    by default (#4569, #4575).
  * Fixed the color picker dialog appearing on a different screen in
    multi-screen setups (#4519, #4543).
* Image Tool
  * Added support for loading any image format supported by GDK Pixbuf (#3782).
    For backwards compatibility, images are still saved in PNG format.
  * Fixed some bugs with copying and pasting images (#4466).
  * Fixed image orientation data not being handled properly (#4577, #4583).
* Text Tool
  * Added functionality to automatically select the currently editing text if
    switching to a selection tool (#1169, #4315).
  * Fixed some bugs when handling IM input, improving compatibility for some
    IMEs such as `gcin` (#3841, #4937).
  * Fixed text input remaining active after changing pages (#4027).
  * Fixed bold toggle also removing italics (#4417).
  * Fixed pasted text not using the color of the text tool (#4466).
  * Fixed an issue where `Ctrl+Alt+Left` (or right) would cause the layer to
    change instead of selecting the previous (or next) word (#977, #4797).
* Hand Tool
  * Changed selections to hide the controls when the Hand Tool is selected (
    #4419).
  * Added capability to interact with links on the background PDF (#1027,
    #4412, #4673)
* Stroke and eraser tools
  * Added a system cursor option (#3540).
  * Added stroke cap styles to the file format (#3326).
  * Added a "double ended arrow" stroke style (#2362, #3946).
  * Added a Preferences setting for setting the minimum size of the shape
    recognizer (#4283).
  * Added a toolbar item for changing fill opacity (#4263).
  * Added each line style as a new, individual toolbar item that can be added
    in toolbar customization (#4565).
  * Added a Preferences setting to set the visibility of a stylus-activated
    eraser (#4665).
  * Improved minor graphical aspects of the fill opacity dialog (#3515).
  * Improved performance by rendering strokes with integer coordinates (#4080).
  * Improved the arrow stroke style by scaling the arrow head by line length
    for small arrows (#4055).
  * Rewrote the stroke rendering code to fix bugs and improve performance
    (#3480, #3580, #4304).
  * Rewrote the Eraser tool to be faster and more reliable (#3532, #997, #949,
    #3537).
  * Rewrote the ellipse stroke type to reduce the number of points while
    (roughly) maintaining the same look (#4137, #4320).
  * Fixed a bug where stroke stabilization could produce NaN pressure values,
    causing them to become invisible when exported to PDF (#4381, #4401).
  * Fixed issues involving documents that contain strokes with negative or NaN
    pressure values (#4354, #4401). When such documents are now loaded, points
    with NaN pressure values will automatically be removed.
  * Fixed a bug in the stroke stabilizer where the stroke pressure value may
    sometimes not be set on the last point (#4676).
* Toolbars
  * Added new "Export as PDF" toolbar item (#3508). It and the "Print" toolbar
    item have also been added to the default layouts.
  * Added "Spacer" and "Separator" toolbar items for creating extra space in
    toolbars (#4644, #4674).
  * Fixed a crash that occurs if the application is closed while toolbar
    customization is open (#4559).
  * Updated the default `toolbar.ini` (#4670).
* Layers
  * Added a context menu for the layer sidebar preview (#3204).
  * Added a feature for merging layers down. This can be accessed via the
    `Journal`menu or the new layer preview context menu (#2784, #3204).
  * Added `Edit > Move Layer Up/Down` menu items for moving layers up/down
    (#4352).
  * Added a CLI flag to choose which layer(s) to export (#4143).
  * Added two new tools, "Select Multi-Layer Rectangle" and "Select Multi-Layer
    Region", which are like the existing rectangle/region select tools but can
    be used to select objects on a different layer than the active one (#4413).
* Plugins
  * Added new plugin APIs, including export options, getting page info, adding
    strokes, adding images etc. (#3677, #3566, #3688, #4359, #4397, #4858).
  * Added a new plugin "Export" used to export the current document to PDF, SVG,
    or PNG format with `<Shift><Alt>p/s/n`, respectively (#3566).
  * Added a new plugin "HighlightPosition" used to toggle the cursor highlight
    (#3023).
  * Added support for additional plugin loading paths (#1155, #2422). Notably,
    plugins will also be searched for in the `plugins` folder contained in the
    user's config directory (see the "File Locations" section of the
    website/guide for where to find this folder).
  * Added an `ACTION_TOGGLE_PAIRS_PARITY` used for programmatically changing
    between single and paired page mode. This is currently only accessible
    through the plugin API (#4424).
  * Added a new feature to `app.registerUI` to register custom toolbar items
    (#2431, #2936, #4669, #4671).
  * QuickScreenshot plugin: added `maim` and `xclip` program support (#3718).
  * Improved error handling so that the plugin API returns actual Lua errors
    (#4652).
  * Fixed several issues with plugin-disabled builds (#4726, #4728, #4746).
* Audio recordings
  * All elements without audio now become faded when the Play Object tool is
    used (#2874).
  * Windows: fixed issues with saving/loading audio files with unicode
    characters in their names (#3783).
* Vertical Spacing Tool
  * Added capability to move elements above the line by holding Ctrl (#3334).
  * Improved performance (#3334, #4306).
* TeX Tool
  * Reimplemented the LaTeX editor using the gtksourceview library (#2809),
    enabling multiline input, syntax highlighting, undo/redo, word wrap, and a
    resizable code editor.
  * Added a tab for viewing the output of the TeX command (#2809).
  * Added Preferences settings for changing the syntax highlighting theme, word
    wrap settings, font, default formula, and other settings (#2809, #4264).
  * Changed the TeX background color to become dark when a light font color is
    selected (#2809).
  * Fixed a bug where editing existing TeX will cause its position to change
    (#4415, #4430).
  * Fixed a memory leak (#4088)
* PDF support
  * Added "Xournal++" as the "Creator" in exported PDF metadata (#3523).
  * Added button to propose replacement background PDF if it is missing and a
    file with a similar name is found in the same folder as the `.xopp` file
    (#4165)
  * Added a "default PDF export name" setting that is used when exporting PDFs
    to support wildcards/placeholders for name, date, and time (#2897, #4599,
    #4854).
  * Minor performance improvements (#4004, #4704).
  * Fixed a crash that occurs when exporting to PDF from the command line, but
    the background PDF does not exist (#4584, #4681).
* Floating toolbox
  * Added capability to open the floating toolbox with a secondary button
    (#3270).
* View modes (#4514)
  * The individual default, fullscreen, and presentation modes have been
    reorganized into a "View Modes" setting in Preferences.
  * The "Hide menu bar" and "Hide sidebar" settings now work correctly
    with these view modes (#2773).
  * Changed the `F5` shortcut so that it can also be used to leave presentation
    mode. Removed the `ESC` shortcut to leave presentation mode, which
    conflicts with cancelling a selection (#4480).
* Optimizations
  * Refactored the rendering system, leading to performance improvements, bug
    fixes, and code that is easier to extend with new features (#1795, #4051,
    #3480, #3503, #3969, #3985, #3990, #4304, #4137, #4417, #4158, #4159,
    #4687, #4442, #4271).
  * Improved rendering performance by eliminating unnecessary redrawing
    (#4502, #4493, #4659, #4611, #4637, #4672).
  * macOS: significantly improved performance due to GTK version upgrade to
    3.24.38.
* Packaging
  * Added build flags to force or disable X11 linking (#4146).
  * AppImage: added support for AppImageUpdate (#1915, #4265, #4781, #4793).
  * Windows: the installer will now record the installed version in the
    Windows registry (#4548).
    macOS: added a script to build a .dmg for Xournal++ (#4371).
* Miscellaneous
  * Improved file size of documents with large amounts of stroke data by up to
    15% (#4065).
  * Improved the page range validation UX in the export menu (#3390).
  * Added a `Journal > Duplicate Page` menu item (#3831, #4313).
  * Added code to detect and fix documents with pages that have the corrupt page
    type "Copy" (#4139).
  * Added built-in support for the existing Lucide Light and Lucide Dark icon
    themes (#4039, #4063).
  * Added an action for toggling the cursor highlight (#3023).
  * Added a Preferences setting for choosing whether to show the file path in
    the titlebar (#3921, #3934).
  * Added an `Edit > Select All` menu option for selecting all elements on the
    current layer (#1917, #4024).
  * Added margin width and line spacing parameters to be used for
    `pagetemplates.ini`, allowing the vertical margin lines to be moved and the
    line spacing to change (#1713, #3542, #3969).
  * Added a keyboard shortcut `Ctrl+Shift+Z` for redo (#1323, #4292).
  * Added a menu item to the bottom of the recent files list for clearing the
    recent files list (#4410, #4440).
  * Added keybindings for switching to the first 10 colors in the palette to
    keys 0-9 (#2007, #4416).
  * Added vim keybindings `Shift+j` and `Shift+k` for page scrolling (#4573).
  * Refactored key event handling such that key-press and key-release events
    are first propogated to the focus window and up the focus chain container,
    thus allowing for plugins using keyboard shortcuts that would otherwise
    conflict with the text tool (#4797, #4811).
  * Added a new setting for automatically appending a new page to the document
    when scrolling to the last page (#1343, #4311).
  * Added page numbers to the sidebar page previews, which can be configured
    in the Preferences (#4624, #4693).
  * Changed version numbers in About window to be selectable text (#4152).
  * Changed the About dialog to hide the Git commit info if it is not found
    (#4537).
  * Changed the autosave directory from the user config folder to the user cache
    folder (#3587).
  * Changed the "Apply to current page" button so that it is disabled in the
    page type dropdown menu when "Copy current page" is selected (#4142, #4255).
    This helps to ensure that the corrupt "Copy" page background type cannot
    actually be produced in a document (see #4127).
  * Fixed the cursor highlight clipping when the sum of the radius and border
    width exceed 60 pixels (#3023).
  * Fixed the cursor highlight not showing with "None" cursor type (#3023).
  * Fixed the cursor not immediately changing when activating the vertical space
    tool (#4851, #4864).
  * Fixed a scrolling bug when undoing page insertion (#2757, #4875).
  * Linux: fixed Hand Recognition not working on X11 (#4043).
  * Fixed a bug where floating point values would not be parsed correctly in
    `pagetemplates.ini` (#3655, #3676).
  * Fixed several memory leaks and other issues (#3748, #4554, #4679, #4680).
  * Fixed a bug where grid backgrounds with borders would not be rendered
    correctly (#3969).
  * Fixed the line style toolbar item not being updated correctly when selecting
    existing stroke elements (#3793, #4089).
  * Fixed a crash that occurs when using Annotate PDF to open a non-PDF file
    (#3368, #4526).
  * Fixed potential race conditions (#4533).
  * Fixed a potential crash that can occur when adding a color selection
    toolbar item to a side toolbar (#4505, #4535).
  * Fixed an issue where failing to create a backup during saving would silently
    abort saving instead of informing the user (#4675, #4715).
  * Fixed a bug where undo/redo would not deselect the current selection (#4609,
    #4725).
  * Added undo/redo for selections moved via keyboard (#4835, #4842).
  * Fixed a bug with changing linestyle via toolbar or plugins not working
    properly (#4831, #4827, #4823).
  * Fixed a "File Bug Report" dialog that has never been shown but should now be
    shown when an error log is detected on startup (#4808).
  * Improved the CrashLog by adding the Xournal++ and Gtk versions as well as
    every log message issued via g_message, g_critical, g_debug and so on (#4848).
  * Fixed a mismatch between the app id the window sets and the name of the desktop
    file, leading to the Wayland icon being shown instead of the Xournal++ icon.
    The program name and StarupWMClass were therefore changed from xournalpp to
    com.github.xournalpp.xournalpp (#4870, #4887).
  * Replaced deprecated icons, which are missing on newer versions of GNOME as
    well as Windows and macOS builds (#3945, #4544).
  * macOS: fixed clipboard image paste not working (#3455, #4489).
  * macOS: fixed audio recording by compiling libsndfile with external libraries
    (#4656, #4371).
  * Removed old MIME types from XDG desktop metadata files (#4130).
  * Fixed header includes for compiling with GCC 13 (#4912).
  * Define MAX_PATH if undefined to address Hurd build failure (#4962).
  * Other minor code cleanup and improvements.
  * Initial preparatory work to migrate to GTK4 (#4441, #4448).
  * Updated translations.

## 1.1.3

* Fixed a crash that occurs when trying to add/edit/test LaTeX if LaTeX is not found (#4334, #4345)
* Fixed a crash that could occur when quitting when using a touchscreen device (#4343, #4373)
* Fixed a bug that closed text fields immediately after creating them with a secondary mouse or stylus button (#3983, #4309)
* Added a setting in the preferences to disable Gtk inertial scrolling, avoiding weird scrolling on some devices (#4013, #4420)
* Linux: added an Ubuntu 22.04 release build (#4411)

## 1.1.2

Bugfixes from various community contributors.

* Fixed application window being dragged unintentionally when dragging from
  toolbox or menu bars (#3901, #3907).
* Fixed CLI export failures caused by not using the C locale (#3939, #3944).
* Fixed a bug where the Default Tool does not update the tool icon (#3918,
  #3947).
* Fixed a bug where currently editing text boxes would not unfocus when moving
  to a different page (#3765, #4027).
* Fixed stylus/mouse inputs being detected twice for some tools (#4162).
* Fixed a crash that occurs when a plugin calls `app.getDocumentStructure()`
  (#4192, #4196).
* Fixed a memory leak that occurs when using the Stroke Recognizer (#4258).
* Fixed a crash that occurs on some Linux distros when opening a save dialog
  after using the text tool (#4279, #4280).
* Fixed a potential crash in toolbar customization (#4293).
* Fixed a crash that can occur when "Apply Background to All Pages" is undoed
  and then another action is performed (#4139, #4297).
* Fixed PDF Attach Mode settings not loading correctly (#3189, #4228).
* Improved performance of Text Tool rendering by eliminating unnecessary redraws
  (#3810, #4000, #4074, #4135, #4136).
* Improved LaTeX Tool error message when running inside Flatpak by providing
  steps on how to install the TeXLive extension (#3996, #4259).
* Windows: fixed a crash in the installer (#4041, #4062).
* macOS: changed the way the Xournal++ is launched to avoid some potential
  issues (#4087, #4090, #4287).
* Linux: fixed linker errors associated with backtrace library (#3817, #3819).

## 1.1.1

Bugfixes from various community contributors.

* Added `Minimal Top` and `Minimal Side` default toolbar layouts.
* Added code to use GTK dark theme variant on startup if "Use Dark Theme" is
  enabled in Preferences (#2771).
* Improved Ctrl+Scroll zooming (#3358).
* Improved behavior of stroke recognizer when a stroke is recognized as a line
  (#3279, #3285).
* Changed "Content" tab in sidebar to be hidden instead of disabled if no PDF
  outline is available (#3359).
* Changed panning behavior when an object is selected (#2893, #3776)
  * The panning speed scales linearly up to some maximum multiplier,
    configurable in Preferences under `View > Selection Edge Panning`.
  * This fixes the absurdly fast edge pan speed bug (#2889).
* Changed the application `.svg` icon with minified versions (#3345), fixing a
  bug in the icon transparency in KDE Plasma (#3280).
* Fixed pinch-to-zoom calculation error when using `Drawing Area > Scrolling
  outside the page` vertical/horizontal space options (#3298, #3372).
* Fixed a crash that occurs when using the `gcin` IME with the text tool
  (#3315, #3500, #3511).
* Fixed freezing when annotating PDF files (#3585, #3593, #3761).
* Fixed a crash that occurs when "autoload most recent" is enabled but no recent
  files are available (#3734, #3738).
* Fixed inconsistent rendering of filled highligher strokes (#2904, #3355).
* Fixed a bug where single dot strokes would not use pressure sensitivity
  (#1534, #3344).
* Fixed a bug where the first point in a highlight stroke would incorrectly have
  a pressure value when it should not (#3651, #3652).
* Fixed a bug where snapping would prevent text being created close to each
  other (#3352, #3353).
* Fixed a bug where "PDF background missing" would appear behind a transparent
  image background (#3185, #3350).
* Fixed a bug where toolbar button locations would be off-by-one after
  restarting the program (#2970, #2980).
* Fixed undo/redo of layer renaming also affecting the currently selected layer
  (#3257, #3297).
* Fixed a bug where PDF outlines would be exported incorrectly with some locales
  (#3388, #3551).
* Fixed a bug where the PDF background selection dialog that appears when adding
  a new page would not show the last row of PDF page thumbnails (#3744).
* Fixed a bug where a non-lowercase PDF file extension like `.PDF` would cause
  PDF loading to fail (#3548, #3590).
* Fixed a bug where `.xopp` files with dots before the `.xopp` file extension
  would be saved with the wrong file name (#3330, #3333).
* Fixed an issue where backups created during save (e.g., `~*.xopp` files) are
  not deleted (#1498, #3399, #3445).
* Fixed various memory leaks and related bugs (#3392, #3420).
* Fixed the MigrateFontSizes plugin not loading correctly when both GTK 3 and
  GTK 4 are installed (#3428).
* Fixed issues with version number information on some platforms (#2820, #3492).
* Linux: Fixed a bug where tools would be activated on hover when
  TabletPCButtonEnabled is set (#3724, #3658, #3701).
* MacOS: updated the application so that it runs on MacOS Monterey (#3759).
* Windows: Fixed a bug that caused some input methods for non-English text
  (e.g., Chinese, Korean, etc.) to not work (#1997, #3402).
* Windows: Fixed several bugs causing fonts to load incorrectly, including when
  the application is opened outside of the installation `bin` folder or when
  other languages are used (#3207, #3371, #3474, #3534, #3477, #3426).
* Windows: Fixed an issue where a console window would briefly flash when
  starting the application (#2704).
* Updated translations.
* Other non-user-visible internal refactoring, minor bug fixes, and potential
  performance improvements.

## 1.1.0

This is a new major version of Xournal++ with many new features, improvements,
and bug fixes thanks to over one year's worth of contributions from the
community.

* **Breaking changes**:
  * Xournal++ now follows the [XDG Base Directory
      Specification](https://specifications.freedesktop.org/basedir-spec/basedir-spec-latest.html)
      (#1101, #1384). The configuration files will now be stored in an
      appropriate platform-specific user data folder. Old configuration files
      will be copied automatically if the new user data folder does not exist.
  * For users that have non-default DPI settings, text elements in old
      documents may be displayed with incorrect sizes/positions. A new plugin is
      included to fix the positioning of these text elements. See the relevant
      bug in the "Text tool" section below.
  * The old input system has been removed, which may affect some users.
  * Windows: The installer has been updated, fixing many issues such as:
      incorrectly set up registry keys, missing uninstaller entry, missing
      entries in Open With context menu in Explorer, missing icons, etc. (#2606,
      #2585, #2387, #2141, #2036, #1903, #2666, #3215). When upgrading from
      1.0.18, you **must not run the uninstaller**; instead, run the updated
      installer, which will clean up files from the old install and fix the
      registry key entries. **If you are downgrading from 1.1.0 to 1.0.18 or
      older, you must run the uninstaller first.**
  * Linux: Support for Ubuntu 16.04 (and older distros) has been dropped.
      Please use a distro from 2018 or later, such as Ubuntu 18.04 or Debian
      Buster. The dependency versions have been updated accordingly.
  * Linux: The thumbnailer program has been renamed from `xournal-thumbnailer`
      to `xournalpp-thumbnailer` in order to fix tab completion (#1752).
  * Linux: Xournal++ now has a hard dependency on `librsvg`. This should not affect
      end-users, only maintainers and packagers.
  * The code has been updated to use C++17 (#1485) and must now be compiled
      using a supported compiler version, such as GCC 7 or Clang 5 (or newer).
  * MacOS: Dropped support for macOS High Sierra; minimal version is now
      Catalina (#2989)
* Document viewing
  * Changed page selection system to now select the current page during
      scrolling (#1613, #1184).
  * Improved page load performance and memory consumption with new page
      preload mechanism (#2603).
  * Fixed a bug where scrolling would not work with zoom fit enabled until the
    zoom level changes (#2541).
  * Fixed some bugs that prevented documents from being displayed on ARM and
      32-bit devices (#2576).
  * Fixed vim-style `hjlk` keybindings being inconsistent with the arrow keys
      (#2712).
  * Added a shortcut for the default tool (#2872) and changed shortcuts for
      page deletion and layer navigation (#2766)
  * Fixed various issues related to zooming and scrolling (#2435, #2743,
      #2023, #1830, #2821)
  * Fixed zoom slider tick marks being set to the wrong values when DPI
      calibration setting is different from the default (#2923)
  * Fixed a freeze caused by scrolling between pages of different size (#2770,
      #3099).
* Document export
  * Added a "progressive mode" option to PDF file export dialog. This will
      render layers from bottom to top, exporting a new page every time a layer
      is rendered (#2589, #2609).
  * Simplified background rendering to improve compatibility of exported SVGs
      (#2598).
  * Made line spacing equal in export and on view when pango version >= 1.48.5 is
      available (#2182)
  * Updated the Cairo version on Windows to fix a bug that created corrupt PDF
      files on export (#2871)
  * Fixed a crash that occurs when closing the application before export
      finishes (#3159).
* Sidebar preview panel
  * Added new "Layerstack Preview" tab that shows all layers up to the current
      layer (#2795).
  * Changed sidebar colors to be dark when using a dark theme (#2726).
  * Changed layer previews to only show background in background layer (#2674)
  * Moved close button from the bottom to the top to improve usability
      (#2727).
  * Fixed button tooltips not reflecting the page/layer tabs (#2776).
  * Fixed a bug where the buttons would be enabled/disabled inconsistently
      (#2776).
* Audio playback
  * Added seeking functionality during playback (#1520)
  * Fixed crashes caused by race conditions in the audio system
  * Fixed bug where gaps in the audio stream could appear while recording
  * Added an error message popup which displays when a recording fails to load
      or play (#1573)
* Input System
  * Removed the old input system and touch workaround, both of which have been
      deprecated (#2308).
  * Added a `Mouse+Keyboard` device class for handling e.g. wireless USB
      mouse/keyboard receivers (#1769, #1785).
  * Added Preference settings for minimum pressure level and pressure
      multiplier (#2622).
  * Added an experimental stroke smoothing / input stabilization feature
      (#2512, #2856, #2863).
  * Added a touchpad pinch gesture for zooming (#2651).
  * Added a Preferences setting to ignore the first few pen input events when
      starting a new stroke (#1854).
  * Reimplemented zoom gestures for better compatibility (#1528)
  * Improved tool handling (#2339)
  * Fixed a bug where the touchscreen could not be used to pan and zoom when
      touch drawing is enabled (#2435).
  * Fixed a bug where two-finger zoom would be triggered even when zoom
      gestures are disabled (#2510).
  * Fixed touch drawing not working with the pen tool (#2123).
* LaTeX tool
  * Reworked LaTeX tool implementation (#1952).
  * Added a new tab in the Preferences window for LaTeX configuration.
  * Added a `global template file` setting for custom LaTeX template files
      to be used when rendering LaTeX formulas (#1188).
  * Added a button in the Preferences window for testing LaTeX setup.
  * Fixed a bug where closing the dialog before the initial render would crash
      the application (#2728, #2798).
  * Fixed a bug where line breaks would not be saved correctly (#2849).
  * Windows: Fixed a bug where long user names would break the LaTeX tool
      (#3046).
* Spline tool
  * Added cubic splines as a drawing tool (#1688, #1798, #1861).
  * Click to add anchor points (knots) and drag to create non-trivial
      tangents. Backspace key, arrow keys, s and Shift+s allow to delete/modifiy
      the last set knot/its tangent. Escape key and double click exit the spline
      drawing mode.
* Snapping
  * Added snapping for vertical space (#2011)
  * Added snapping for moving and resizing selections (#1972, #2011)
  * Added snapping for recognized shapes (optional setting; #2011)
  * Added a Preferences settings to preserve line width while resizing a
      selection (#2011)
  * Added a Preferences setting to change the snap grid size (#1920).
  * Fixed a bug in the grid snapping tolerance (#2779).
* Selections
  * Added ability to mirror selected elements when scaling in a negative
      direction (#2723).
  * Added `Edit > Arrange` menu items and the corresponding actions for
      rearranging selected elements (#2794).
  * Changed element selection to not automatically rearrange items (#1680).
      Instead, rearranging must be performed with the newly added menu entries.
  * Fixed some bugs where selections would not be copied correctly (#2277,
      #2090, #2733) and would cause strokes to become invalid/missing when
      saving (#2857, #2464).
  * Fixed a bug in the Select Object algorithm (#2478)
* Pen and eraser tools
  * Added Preferences settings to configure the radius, color, and border of
      the cursor highlight when `Highlight cursor position` is enabled (#1891,
      #1898).
  * Added a new "no cursor" cursor type and changed "Big pen" checkbox in
      Preferences into a combo box (#2111).
  * Renamed "fill transparency" to "fill opacity" to avoid confusion (#2590).
  * Added thick/thin settings to default tool preferences (#2611).
  * Added ability to change line styles of existing strokes (#2641).
  * Changed name of "Draw Circle" to "Draw Ellipse" (#2708).
  * Changed name of "Ruler" to "Draw Line" (#2959).
  * Improved circle drawing controls (#2707).
  * Improved the accuracy of the eraser tool (#1818).
  * Changed pen/highlighter cursor to be in the shape of a circle with the
      approximate stroke size (#1945, #1513).
  * Fixed a cursor update bug (#1954).
  * Fixed strange behavior of color switches when temporarily using the eraser
      (#2004, #1546, #1712).
* Text tool
  * Added support for text edit blinking to be enabled/disabled through
      standard GTK configuration settings (#2170).
  * Fixed several serious bugs and user experience issues with IME pre-edit
      strings (#2789, #2788, #2826, #2851).
  * Fixed a bug where the font button would not be updated when editing a text
      field (#2620).
  * Fixed a bug where text elements would not be displayed at the correct
      positions when an image is used as the page background (#2725).
  * Fixed a bug where text would be displayed with an incorrect size when DPI
      is set to a non-default value. A plugin for migrating documents with wrong
      font sizes has been added (#2724).
  * Fixed a bug where selected text would be highlighted incorrectly (#3131).
* Toolbars
  * Added a print button to the default toolbar (#1921).
  * Added a menu toggle item for showing/hiding the toolbar, bound to F9
      (#2112).
  * Added a vertical mode for the pagespinner tool (#2624).
  * Added color indicators to toolbars when customizing the toolbars (#2726).
  * Improved appearance of the floating toolbar (#2726).
  * Fixed a crash that occurs when the application is closed with the toolbar
      customization dialog open (#1189).
  * Fixed multiple bugs involving the toolbar customizer (#2860).
* Plugins
  * Extended plugin API with many new features and functions, including page
      and layer operations (#2406, #2950).
  * Added a Lua plugin for taking a screenshot and saving it to a file
      (#2086, #2787).
  * Added a Lua plugin for cycling though a color list (#1835, #2251).
  * Added Lua plugin support for MacOS (#2986)
  * Allow using the system Lua package path (#2968)
* Paper backgrounds
  * Added an isometric paper background type (#1994).
  * Changed background types to use lighter line colors when a dark background
      is set. The colors can be set in `pagetemplates.ini` (#2055, #2352).
  * Fixed the confusing behavior of the `Apply to current/all pages` buttons
      used to change the page backgrounds (#2730).
  * Fixed cloned background images not loading correctly (#3170).
* Packaging changes
  * AppImage: Fixed AppImages not running on more recent Linux distros
      (#2600).
  * Linux: Fixed an issue with dock icons not appearing correctly in some
      desktop environments (#2881, #1791).
  * Debian packages: added man pages (#2701)
  * The `lua-lgi` package has been added to the list of `Recommended`
      dependencies. It is useful for creating GUI in Lua plugins.
  * Streamlined and updated package metadata (#3094).
* Misc
  * Updated author information and About dialog appearance (#3209)
  * New action icons (#3154) and new application icon (#2557).
  * Changed the error dialog for missing PDF backgrounds to display the full
      path of the missing PDF (#3140).
  * Changed default key binding of middle mouse button from nothing to hand
      tool (#3121).
  * Changed the `Help > Help` menu item to point to the new website
      [www.xournalpp.github.io](www.xournalpp.github.io), which replaces the
      User Manual wiki.
  * Added a setting in the Preferences window for selecting the language
      (#2188). Simplified language translation file names (#3166, #3201).
  * Added a feature to allow the user to modify the locale directory via the
      TEXTDOMAINDIR environment variable (#2600, #2845).
  * Added support for more export options in command line and GUI (#2449)
  * Added a command line option to create a xopp file (#1919).
  * Added the `Journal > Rename Layer` menu entry to rename layers (#2321).
  * Added the `Journal > Append New PDF Pages` menu entry to append PDF pages
      that are not in the current annotation file (#2146)
  * Improved look of the Preferences window (#2592).
  * Improved Print Dialog verbosity and error handling (#3002)
  * Fixed a bug where the `Autoloading Journals` option would only autoload
      annotation files with `.pdf.xopp` or `.pdf.xoj` extensions. (#2911,
      #3217).
  * Fixed bugs in element cloning, which previously could have caused elements
      to become invalid (#2733, #2720, #2464).
  * Fixed a bug where the thumbnailer would not correctly render previews in
      file managers that sandbox their thumbnailers (#2738).
  * Fixed a bug where some error message dialogs would not display the message
      correctly (#3214).
  * Fixed keyboard shortcuts not working when the menubar is hidden (#2324)
  * Fixed the undo operation for moving objects across page borders (#3068)
  * Updated the translation files.
  * Non-visible refactoring and code cleanup (#1279, #2150, #1944, #2199,
      #2213, #2252, etc.)
  * MacOS: Fixed the startup crash on BigSur and removed the integration
      of Xournal++ into the Mac Menu Bar (#2836, #2976)
  * Windows: Fixed a crash that occurs when closing the application (#2218).

## 1.0.20

More bugfixes.

* Fixed a regression with pdf files that could not be overwritten (#2355)
* Fixed page layout update after inserting or deleting a page, changing the page
  layout or zooming (#1777, #2346, #2411)
* Fixed incorrect rendering of pages after changing the page format (#2457)
* Fixed blocked scrolling after saving a file (#2062)
* Fixed presentation mode after startup

## 1.0.19

More bugfixes and improvements due to help from the various community
contributors!

* Changed select object algorithm to be more intuitive (#1881).
* Added ability for taps with Select Rectangle and Select Region to act like
  Select Object (#1980)
* Improved document loading speed (#2002)
* Added a `--version` command to print the Xournal++ version
* Added a `libgtk` version display to the About dialog
* Added a 16kHz sample rate to audio settings and fixed the 91kHz sample rate
  (#2092)
* Added file version check for future compatibility (#1991)
* Changed wording of new page template dialog to be less confusing (#1524)
* Fixed behavior of "Attach file to the journal" option when choosing "Annotate
  PDF" (#1725, #2106). This now allows the background PDF and the annotation files to
  be renamed and moved as long as they 1) share the same file prefix; and 2)
  share the same relative path.
* Fixed an issue where clicking the X on the replace file dialog would overwrite
  the file (#1983)
* (libcairo >= 1.16 only): Fixed PDF export crashing when the table of contents
  is empty (#2236).
* Fixed a bug where the PDF background would not update when loading a new
  document (#1964)
* Fixed plugin window causing a crash on Ubuntu 16.04
* Fixed a bug where the icon would not appear correctly on some desktop
  environments (#1892)
* Fixed inconsistent ordering of button keybindings (#1961)
* Fixed the Enter key not confirming PDF export settings (#1977)
* Fixed exported PDF title (#2039)
* Fixed a bug where different page backgrounds can cause PDFs to be exported
  with the wrong backgrounds (#2119)
* Fixed a bug where the page number count would not be updated after deleting a
  page (#2134)
* Fixed selection object tool not working correctly (#2081) / crashing (#2133)
  when there are multiple layers

## 1.0.18

* Fixed a crash occurring when recent file entries are invalid (#1730, thanks to
  @iczero)
* Fixed translations not being built correctly, causing packaging issues (#1596)
* Fixed background PDF outlines not being saved in exported PDF (only available
  when compiled with Cairo 1.16 or newer)
* Fixed a deadlock occurring when a second PDF with an outline is opened (#1582).
* Fixed the settings file being written to when it is parsed (#1074, thanks to
  @Guldoman)
* Fixed dark mode icons not loading properly (#1767, thanks to @badshah400)
* Added missing dark mode icons (#1765, thanks to @badshah400)
* Fixed crash in `Export As ...` on some page range options (#1790)
* Fixed crash caused by custom colors in toolbar being "too close" (#1659)
* Windows: Fixed the LaTeX tool always failing to find kpsewhich (#1738). Note
  that to make this work properly, a console window will now flash briefly
  before Xournal++ starts.

## 1.0.17

* Fixed arrow tip scaling: now scales with thickness instead of length (#967,
  thanks to @redweasel)
* Changed coordinate draw direction (thanks to @redweasel)
* Fixed audio playback failures not showing error messages to the user (#1573)
* Fixed text tool bold shortcut not working when capslock is enabled (#1583,
  thanks to @matepak)
* Fixed sidebar preview context menu "Move Page Up" and "Move Page Down" buttons
  not being disabled on the first and last page, respectively (#1637)
* Fixed Enter keypress on the "Goto Page" (Ctrl-G) dialog not changing the page
  (#975, thanks to @MrMallIronmaker)
* Fixed missing Xournal++ icon errors on most of the dialog windows (#1667)
* (Windows) Fixed missing libssl/libcrypto errors in the official installation
  (#1660).

## 1.0.16

* Fixed currently editing textboxes not exporting to PDF.
* Fixed line tool breaking when snap-to-grid is disabled.

## 1.0.15

**Attention**: Please see the 1.0.14 patch notes before installing this version.

* Fixed an issue where copying and pasting strokes would crash the program.

## 1.0.14

**Attention:** users who installed with `make install` will need to follow
special instructions to update. See the "Breaking change" below.

We now officially support packaging Xournal++ using CMake. This allows users to
generate DEB and tar packages. See `readme/linux.md` for more details.

* **Breaking change**: the desktop and icon files were renamed from `xournalpp`
  to `com.github.xournalpp.xournalpp` to be more in line with the AppStream
  specification. This change should only affect users that install with `make
  install`; these users must run `make uninstall` with a cloned version of
  _Xournal++ 1.0.12_ first. We recommend migrating to another installation
  format, such as Flatpak, AppImage, or tarball. Refer to [this
  issue](https://github.com/xournalpp/xournalpp/issues/1442#issuecomment-524566511)
  for more details on how to uninstall if `make uninstall` is unavailable. Refer
  to `readme/LinuxBuild.md` for build instructions.
* Text field
  * (New input system) double/triple text selection in text fields
  * Fixed issue with cursor not showing on mouse movement after typing into
      text field
  * Fixed text not rendering correctly when used with highlighter and
      non-white backgrounds
* Latex tool
  * Now warns users if latex dependencies are missing
  * Newly created objects are now placed in the center of the screen or page
* Image tool
  * Images are now selected by default on insertion
  * Fixed memory leak
  * Fixed an issue where pasted images were zoomed in and ignoring DPI settings
* Quality-of-life changes
  * Improved copy-paste behavior
  * Improved audio recording quality and stability
  * Enable Enter/Shift+Enter to advance search bar
  * Enabled left and right arrow keys to change pages in presentation mode
  * Xournal++ icon is now rendered in thumbnails of Xournal++ files
  * Renamed "Thin" thickness to "Fine"; Added "Very Fine" and "Very Thick"
      thicknesses
  * Added a right-click context menu to the page preview sidebar
* (Experimental) Floating toolbox
  * Can be enabled in preferences by mapping mouse/stylus buttons to Floating Toolbox
  * To use it, create a new custom toolbar in `View > Toolbars > Manage`.
      Switch to the new toolbar, then choose `View > Toolbars > Customize`. Drag
      the desired tools into the floating toolbox (currently, tools may only
      be placed on exactly one of toolbar or the floating toolbox, but not both)
  * This feature is still a work-in-progress and may contain bugs
* Input
  * Improved input detection
  * Added option to (forcefully) assign input classes to devices
  * Fixed Select Object sometimes failing to select overlapping objects
  * (New input system) Fixed pressure sensitivity only changing after program restart
* Preferences window
  * Redesigned layout of the preferences windows
  * Renamed and enhanced tap select/quick select options
* Major bug fixes
  * Fixed some performance issues causing pages to flash
  * Fixed an issue where discarding changes to current file and then selecting
      "Cancel" in the file open dialog caused subsequent saves to fail
  * Fixed an issue where pressing "Cancel" in the export dialog could cause
      the application to crash
  * Fixed a bug introduced in 1.0.12 where "Open File" could crash the
      application on some systems
* Refactoring and other non-user visible changes
* Other misc features and bugfixes
  * Added appdata file
  * Added ability to customize UI styles using CSS
  * Added option to disable scrollbar fade
  * Allow `*.pdf.xopp` filenames. Any file whose name follows the format
      `$filename.pdf.xopp` will be exported as `$filename.pdf`.
  * Added ability for installation to be relocatable
  * Updated translations
  * Updated dependency information for DEB packages
  * Improved file size by reducing stroke coordinate precision
  * Fixed an issue where last eraser thickness settings were not being remembered
  * Fixed pen strokes not appearing after searching
  * Fixed user-defined toolbar shrinking in size after customizing
  * Fixed scrollbar issues caused by window resizes
  * (Windows) Fixed the User Guide webpage not opening (the `Help > Help` menu
      option)
