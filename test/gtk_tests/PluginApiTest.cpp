#include <chrono>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "dialog/GtkTest.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/XournalView.h"
#include "model/Document.h"
#include "plugin/Plugin.h"
#include "undo/UndoRedoHandler.h"
#include "util/PathUtil.h"
#include "util/XojMsgBox.h"
#include "util/raii/GObjectSPtr.h"

#include "config-features.h"
#include "config-test.h"
#include "filesystem.h"

#ifdef ENABLE_PLUGINS

namespace {

struct ScopedTempDir {
    fs::path path;

    explicit ScopedTempDir(const std::string& prefix) {
        auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() / (prefix + "_" + std::to_string(stamp));
        fs::create_directories(path);
    }

    ~ScopedTempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

struct LogCapture {
    struct Entry {
        std::string domain;
        std::string message;
    };

    std::vector<Entry> entries;
    std::vector<std::pair<std::string, guint>> handlers;

    void watch(const char* domain, GLogLevelFlags levels) {
        guint id = g_log_set_handler(
                domain, levels,
                +[](const gchar* logDomain, GLogLevelFlags, const gchar* message, gpointer userData) {
                    auto* self = static_cast<LogCapture*>(userData);
                    self->entries.push_back({logDomain ? logDomain : "", message ? message : ""});
                },
                this);
        handlers.emplace_back(domain ? domain : "", id);
    }

    ~LogCapture() {
        for (const auto& [domain, id]: handlers) {
            g_log_remove_handler(domain.empty() ? nullptr : domain.c_str(), id);
        }
    }
};

void writeTextFile(const fs::path& filePath, const std::string& content) {
    std::ofstream out(filePath, std::ios::binary);
    ASSERT_TRUE(out.is_open()) << "Failed to open " << filePath;
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.flush();
    ASSERT_TRUE(out.good());
}

void writePluginFiles(const fs::path& dir, const std::string& luaScript) {
    fs::create_directories(dir);
    writeTextFile(dir / "plugin.ini", "[about]\nauthor=test\ndescription=test\nversion=1.0\n\n"
                                      "[default]\nenabled=true\n\n"
                                      "[plugin]\nmainfile=main.lua\n");
    writeTextFile(dir / "main.lua", luaScript);
}

void closeExtraToplevels(GtkWidget* mainWindow) {
    GList* toplevels = gtk_window_list_toplevels();
    g_list_foreach(toplevels, reinterpret_cast<GFunc>(g_object_ref), nullptr);  // One may destroy another
    for (GList* it = toplevels; it != nullptr; it = it->next) {
        GtkWidget* w = GTK_WIDGET(it->data);
        if (w != mainWindow) {
            gtk_widget_destroy(w);
        }
    }
    g_list_free_full(toplevels, g_object_unref);
    while (g_main_context_pending(nullptr)) {
        g_main_context_iteration(nullptr, FALSE);
    }
}

std::string luaEscapePath(const fs::path& p) {
    std::string raw = p.string();
    std::string escaped;
    escaped.reserve(raw.size() + 8);
    for (char c: raw) {
        if (c == '\\' || c == '"') {
            escaped.push_back('\\');
        }
        escaped.push_back(c);
    }
    return escaped;
}

struct ScopedWindowCleanup {
    GtkWidget* mainWindow;

    ~ScopedWindowCleanup() {
        closeExtraToplevels(mainWindow);
        XojMsgBox::setDefaultWindow(nullptr);
    }
};

class PluginApiNonStringAndMarkupTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        GladeSearchpath gladeSearchPath;
        gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);
        gladeSearchPath.addSearchDirectory(Util::getExePath().parent_path() / "resources-templates");
        Control control(G_APPLICATION(app), &gladeSearchPath);
        MainWindow window(&gladeSearchPath, &control, app);
        ScopedWindowCleanup cleanup{window.getWindow()};
        control.initWindow(&window, true);
        window.populate(&gladeSearchPath);
        control.newFile();

        ScopedTempDir tmp("morexournal_lua_test_err");
        writePluginFiles(tmp.path, R"lua(
function initUi()
end

function errTable()
    error({})
end

function errNil()
    error(nil)
end

function errBool()
    error(false)
end

function errThrowingToString()
    error(setmetatable({}, {
        __tostring = function()
            error("tostring failed")
        end
    }))
end

function openMarkupDialog()
    app.openDialog("Hello", {"OK"}, "")
end
)lua");

        LogCapture gtkWarnings;
        gtkWarnings.watch("Gtk", G_LOG_LEVEL_WARNING);

        Plugin plugin(&control, "A&B<test>", tmp.path);
        plugin.loadScript();
        ASSERT_TRUE(plugin.isValid());
        plugin.registerToolbar();

        // LUA-1: non-string Lua errors must not crash the app.
        EXPECT_FALSE(plugin.callFunction("errTable"));
        EXPECT_FALSE(plugin.callFunction("errNil"));
        EXPECT_FALSE(plugin.callFunction("errBool"));
        EXPECT_FALSE(plugin.callFunction("errThrowingToString"));

        // LUA-12: plugin names with '&' and '<' must be escaped in app.openDialog markup.
        EXPECT_TRUE(plugin.callFunction("openMarkupDialog"));
        for (const auto& entry: gtkWarnings.entries) {
            EXPECT_EQ(entry.message.find("Failed to set text"), std::string::npos) << entry.message;
        }
    }
};

class PluginApiArgValidationTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        GladeSearchpath gladeSearchPath;
        gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);
        gladeSearchPath.addSearchDirectory(Util::getExePath().parent_path() / "resources-templates");
        Control control(G_APPLICATION(app), &gladeSearchPath);
        MainWindow window(&gladeSearchPath, &control, app);
        ScopedWindowCleanup cleanup{window.getWindow()};
        control.initWindow(&window, true);
        window.populate(&gladeSearchPath);
        control.newFile();

        ScopedTempDir tmp("morexournal_lua_test_val");
        fs::path srcFile = tmp.path / "move_src.txt";
        fs::path dstFile = tmp.path / "move_dst.txt";
        fs::path missingFile = tmp.path / "does_not_exist.txt";
        writeTextFile(srcFile, "hello");

        std::string script = R"lua(
local function expectError(fn, ...)
    local ok, err = pcall(fn, ...)
    assert(not ok, "expected Lua error, got success")
    return err
end

function runChecks()
    -- LUA-2: non-table and non-string arguments must raise Lua errors instead of crashing.
    expectError(app.addToSelection, 12345)
    expectError(app.addToSelection)
    expectError(app.fileDialogOpen, "cb", 12345)
    expectError(app.fileDialogOpen, "cb", {{}})
    expectError(app.getFilePath, 12345)
    expectError(app.getFilePath, {{}})

    -- LUA-4: format specifiers in invalid arguments must not crash luaL_error.
    local fmt = "%s%s%s%s%s%s%s%s"
    local err = expectError(app.getStrokes, fmt)
    assert(err:find(fmt, 1, true), "format string was not preserved: " .. tostring(err))
    expectError(app.getTexts, fmt)
    expectError(app.getLinks, fmt)
    expectError(app.getImages, fmt)
    expectError(app.addTexts, {texts = {{text = "t", color = 0x1000000, x = 10, y = 10}}})
    expectError(app.addLinks, {links = {{text = "t", url = "https://a", color = 0x1000000, x = 10, y = 10}}})
    expectError(app.changeToolColor, {color = 0x1000000})

    -- LUA-11: glib_rename requires strings and reports failures as (nil, message).
    expectError(app.glib_rename, nil, nil)
    expectError(app.glib_rename, "only_one_arg")
    local resMissing, errMissing = app.glib_rename(")lua" +
                             luaEscapePath(missingFile) + R"lua(", ")lua" + luaEscapePath(dstFile) + R"lua(")
    assert(resMissing == nil and type(errMissing) == "string")
    local resOk, errOk = app.glib_rename(")lua" +
                             luaEscapePath(srcFile) + R"lua(", ")lua" + luaEscapePath(dstFile) + R"lua(")
    assert(resOk == 1 and errOk == nil)
end
)lua";

        writePluginFiles(tmp.path, script);

        LogCapture criticals;
        criticals.watch("GLib", G_LOG_LEVEL_CRITICAL);
        criticals.watch("GLib-GIO", G_LOG_LEVEL_CRITICAL);

        Plugin plugin(&control, "ArgValidationPlugin", tmp.path);
        plugin.loadScript();
        ASSERT_TRUE(plugin.isValid());
        EXPECT_TRUE(plugin.callFunction("runChecks"));

        EXPECT_TRUE(fs::exists(dstFile));
        EXPECT_FALSE(fs::exists(srcFile));
        EXPECT_TRUE(criticals.entries.empty()) << criticals.entries.front().message;
    }
};

class PluginApiEnumAndActionStateTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        GladeSearchpath gladeSearchPath;
        gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);
        gladeSearchPath.addSearchDirectory(Util::getExePath().parent_path() / "resources-templates");
        Control control(G_APPLICATION(app), &gladeSearchPath);
        MainWindow window(&gladeSearchPath, &control, app);
        ScopedWindowCleanup cleanup{window.getWindow()};
        control.initWindow(&window, true);
        window.populate(&gladeSearchPath);
        control.newFile();

        ScopedTempDir tmp("morexournal_lua_test_enum");

        std::string script = R"lua(
local function expectError(fn, ...)
    local ok, err = pcall(fn, ...)
    assert(not ok, "expected Lua error, got success")
    return err
end

function runChecks()
    -- LUA-5: out-of-range enum/numeric action states and link alignments must fail cleanly.
    expectError(app.changeActionState, "tool-pen-size", 99999999)
    expectError(app.changeActionState, "tool-pen-size", app.C.ToolSize_none)
    expectError(app.changeActionState, "tool-pen-size", -1)
    expectError(app.changeActionState, "tool-eraser-size", 99999999)
    expectError(app.changeActionState, "tool-highlighter-size", 99999999)
    expectError(app.changeActionState, "tool-size", 99999999)
    expectError(app.changeActionState, "text-alignment", 99999999)
    expectError(app.changeActionState, "select-tool", 99999999)
    expectError(app.changeActionState, "tool-eraser-type", 99999999)
    expectError(app.changeActionState, "set-columns-or-rows", 0)
    expectError(app.changeActionState, "zoom", 0 / 0)
    expectError(app.changeActionState, "zoom", math.huge)
    expectError(app.activateAction, "arrange-selection-order", 99999999)
    expectError(app.activateAction, "tool-pen-size", 99999999)
    expectError(app.addLinks, {links = {{text = "hi", url = "https://a", alignment = 99999999, x = 10, y = 10}}})
    expectError(app.addLinks, {links = {{text = "hi", url = "https://a", alignment = -1, x = 10, y = 10}}})

    -- Out-of-range finite zoom values clamp instead of raising an error; negative paired-pages-offset works.
    app.changeActionState("zoom", 10)
    assert(app.getActionState("zoom") <= 7.0)
    app.changeActionState("zoom", -1.0)
    assert(app.getActionState("zoom") >= 0.3)
    local curZoom = app.getActionState("zoom")
    app.changeActionState("zoom", curZoom)
    app.changeActionState("paired-pages-offset", -1)

    -- Exact integer floats like 1.0 are accepted for link alignment.
    local floatAlignRefs = app.addLinks({
        links = {{text = "float", url = "https://a", alignment = 1.0, x = 10, y = 10}},
    })
    assert(#floatAlignRefs == 1)
    app.activateAction("undo")

    -- Valid enum values must still work.
    app.changeActionState("tool-pen-size", app.C.ToolSize_medium)
    app.changeActionState("text-alignment", app.C.Alignment_center)
    local activeInfo = app.getToolInfo("active")
    assert(activeInfo ~= nil and activeInfo.type ~= nil)

    -- LUA-9: stateless actions return nil from getActionState and error in changeActionState.
    assert(app.getActionState("undo") == nil)
    expectError(app.changeActionState, "undo", true)
    assert(type(app.getActionState("select-tool")) == "number")

    -- JOBS-6: getLinks with active selection must not deadlock, and erroring must unlock the document.
    local refs = app.addLinks({links = {{text = "link", url = "https://example.org", alignment = app.C.Alignment_left, x = 20, y = 20}}})
    assert(#refs == 1)
    app.addToSelection(refs)
    local pageLinks = app.getLinks("page")
    assert(#pageLinks == 1 and pageLinks[1].text == "link")
    app.clearSelection()
    expectError(app.getLinks, "selection")
end
)lua";

        writePluginFiles(tmp.path, script);

        LogCapture criticals;
        criticals.watch("GLib", G_LOG_LEVEL_CRITICAL);
        criticals.watch("GLib-GIO", G_LOG_LEVEL_CRITICAL);

        Plugin plugin(&control, "EnumActionPlugin", tmp.path);
        plugin.loadScript();
        ASSERT_TRUE(plugin.isValid());
        EXPECT_TRUE(plugin.callFunction("runChecks"));

        // Verify the document lock was released after getLinks("selection") raised a Lua error.
        EXPECT_TRUE(control.getDocument()->try_lock());
        control.getDocument()->unlock();
        EXPECT_TRUE(criticals.entries.empty()) << criticals.entries.front().message;
    }
};

class PluginApiImageDataTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        GladeSearchpath gladeSearchPath;
        gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);
        gladeSearchPath.addSearchDirectory(Util::getExePath().parent_path() / "resources-templates");
        Control control(G_APPLICATION(app), &gladeSearchPath);
        MainWindow window(&gladeSearchPath, &control, app);
        ScopedWindowCleanup cleanup{window.getWindow()};
        control.initWindow(&window, true);
        window.populate(&gladeSearchPath);
        control.newFile();

        ScopedTempDir tmp("morexournal_lua_test_img");

        std::string script = R"lua(
local VALID_PNG =
    "\137\080\078\071\013\010\026\010\000\000\000\013\073\072\068\082" ..
    "\000\000\000\001\000\000\000\001\008\006\000\000\000\031\021\196" ..
    "\137\000\000\000\013\073\068\065\084\120\156\099\248\207\192\240" ..
    "\031\000\005\000\001\255\137\153\061\029\000\000\000\000\073\069" ..
    "\078\068\174\066\096\130"

function testAddImagesAndGetImages()
    -- LUA-3: invalid or empty image data must return soft errors and insert nothing.
    local badRes = app.addImages({
        images = {
            {data = "not-an-image", maxWidth = 100, maxHeight = 100},
            {data = "", maxWidth = 100, maxHeight = 100},
        },
        allowUndoRedoAction = "grouped",
    })
    assert(type(badRes[1]) == "string" and type(badRes[2]) == "string")
    assert(#app.getImages("all") == 0)

    -- Valid PNG data must succeed and be readable via getImages without GdkPixbuf criticals.
    local okRes = app.addImages({
        images = {{data = VALID_PNG, x = 10, y = 10, maxWidth = 50, maxHeight = 50}},
        allowUndoRedoAction = "grouped",
    })
    assert(type(okRes[1]) == "userdata", "expected userdata for valid PNG, got " .. tostring(okRes[1]))
    local imgs = app.getImages("all")
    assert(#imgs == 1 and imgs[1].format == "png" and imgs[1].imageWidth == 1 and imgs[1].imageHeight == 1)
    app.clearSelection()
end
)lua";

        writePluginFiles(tmp.path, script);

        LogCapture pixbufCriticals;
        pixbufCriticals.watch("GdkPixbuf", G_LOG_LEVEL_CRITICAL);

        Plugin plugin(&control, "ImagePlugin", tmp.path);
        plugin.loadScript();
        ASSERT_TRUE(plugin.isValid());
        EXPECT_TRUE(plugin.callFunction("testAddImagesAndGetImages"));
        EXPECT_TRUE(pixbufCriticals.entries.empty()) << pixbufCriticals.entries.front().message;
    }
};

class PluginApiOperationsAndBundledPluginsTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        GladeSearchpath gladeSearchPath;
        gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);
        gladeSearchPath.addSearchDirectory(Util::getExePath().parent_path() / "resources-templates");
        Control control(G_APPLICATION(app), &gladeSearchPath);
        MainWindow window(&gladeSearchPath, &control, app);
        ScopedWindowCleanup cleanup{window.getWindow()};
        control.initWindow(&window, true);
        window.populate(&gladeSearchPath);
        control.newFile();

        ScopedTempDir tmp("morexournal_lua_test_ops");
        fs::path pngOut = tmp.path / "exported.png";
        fs::path badOut = tmp.path / "exported.unsupported";

        std::string script = R"lua(
function testAddStrokes()
    -- Empty batch should not push an undo action.
    local emptyRefs = app.addStrokes({strokes = {}})
    assert(#emptyRefs == 0)

    -- LUA-7: short stroke in the middle must be skipped without dropping later strokes or undo.
    local refs = app.addStrokes({
        strokes = {
            {x = {10, 50}, y = {10, 50}},
            {x = {20}, y = {20}},
            {x = {60, 100}, y = {60, 100}},
        },
        allowUndoRedoAction = "grouped",
    })
    assert(#refs == 2, "expected 2 created strokes, got " .. tostring(#refs))
    assert(type(refs[1]) == "userdata" and type(refs[2]) == "userdata")
    assert(#app.getStrokes("layer") == 2)

    app.activateAction("undo")
    assert(#app.getStrokes("layer") == 0, "undo did not remove strokes added in batch")
end

function testAddToSelection()
    -- LUA-8: empty refs must not create an empty selection with infinite bounds.
    app.addToSelection({})
    local okEmpty = pcall(app.getToolInfo, "selection")
    assert(not okEmpty, "empty addToSelection must not create a selection")

    local r1 = app.addStrokes({strokes = {{x = {10, 40}, y = {10, 40}}}})
    app.addToSelection(r1)
    assert(pcall(app.getToolInfo, "selection"))

    -- Switch to a new page 2 and select a stroke there while page 1 had a selection.
    app.activateAction("new-page-after")
    app.setCurrentPage(2)
    local r2 = app.addStrokes({strokes = {{x = {20, 60}, y = {20, 60}}}})
    app.addToSelection(r2)
    local selStrokes = app.getStrokes("selection")
    assert(#selStrokes == 1, "expected 1 selected stroke on page 2")
    assert(selStrokes[1].ref == r2[1], "expected page 2 stroke to be selected")
    app.clearSelection()
end

function testBatchValidationAndSidebarPageNo()
    local function expectError(fn, ...)
        local ok, err = pcall(fn, ...)
        assert(not ok, "expected Lua error, got success")
        return err
    end

    -- Invalid second element or invalid allowUndoRedoAction must leave nothing on the layer.
    local beforeStrokes = #app.getStrokes("layer")
    expectError(app.addStrokes, {
        strokes = {
            {x = {10, 20}, y = {10, 20}},
            {x = {10, 20}, y = {10}},
        },
    })
    assert(#app.getStrokes("layer") == beforeStrokes)

    expectError(app.addSplines, {
        splines = {
            {coordinates = {0, 0, 10, 0, 20, 10, 30, 10}},
            {coordinates = {0, 0, 10}},
        },
    })
    assert(#app.getStrokes("layer") == beforeStrokes)

    local beforeTexts = #app.getTexts("layer")
    expectError(app.addTexts, {
        texts = {
            {text = "ok", x = 10, y = 10},
            {text = "bad", x = 10},
        },
    })
    assert(#app.getTexts("layer") == beforeTexts)

    local beforeLinks = #app.getLinks("layer")
    expectError(app.addLinks, {
        links = {
            {text = "ok", url = "https://a", x = 10, y = 10},
            {text = "bad", url = "https://b", alignment = 999, x = 10, y = 10},
        },
    })
    assert(#app.getLinks("layer") == beforeLinks)

    expectError(app.addStrokes, {
        strokes = {{x = {10, 20}, y = {10, 20}}},
        allowUndoRedoAction = "invalid-mode",
    })
    assert(#app.getStrokes("layer") == beforeStrokes)

    -- Out-of-range sidebar page returns (nil, message) with the tab count.
    local sbRes, sbMsg = app.setSidebarPageNo(999)
    assert(sbRes == nil and type(sbMsg) == "string" and sbMsg:find("999", 1, true))
end

function testPageRefErrors()
    assert(not pcall(app.setCurrentLayer, 999))
    assert(not pcall(app.changeBackgroundPdfPageNr, 1, true))
    assert(not pcall(app.changeBackgroundPdfPageNr, 999, false))
    assert(not pcall(app.setPageSize))
end

function testPageLabelAndExport()
    -- LUA-6: out-of-range page numbers return (nil, message) instead of throwing on %zu.
    local lbl0, msg0 = app.getPageLabel(0)
    assert(lbl0 == nil and type(msg0) == "string" and msg0:find("0", 1, true))
    local lbl99, msg99 = app.getPageLabel(999)
    assert(lbl99 == nil and type(msg99) == "string" and msg99:find("999", 1, true))

    -- LUA-10: pngHeight must be respected and unsupported extensions must raise an error.
    app.export({outputFile = ")lua" +
                             luaEscapePath(pngOut) + R"lua(", range = "1", pngHeight = 200})
    local okBad = pcall(app.export, {outputFile = ")lua" +
                             luaEscapePath(badOut) + R"lua("})
    assert(not okBad, "expected error for unsupported export extension")
end
)lua";

        writePluginFiles(tmp.path, script);

        Plugin plugin(&control, "OpsPlugin", tmp.path);
        plugin.loadScript();
        ASSERT_TRUE(plugin.isValid());

        EXPECT_TRUE(plugin.callFunction("testAddStrokes"));
        EXPECT_FALSE(control.getUndoRedoHandler()->canUndo());

        EXPECT_TRUE(plugin.callFunction("testAddToSelection"));
        EXPECT_TRUE(plugin.callFunction("testBatchValidationAndSidebarPageNo"));

        // Errors in these functions must not leak PageRef references.
        const long refCountBefore = control.getCurrentPage().use_count();
        EXPECT_TRUE(plugin.callFunction("testPageRefErrors"));
        EXPECT_EQ(control.getCurrentPage().use_count(), refCountBefore);

        EXPECT_TRUE(plugin.callFunction("testPageLabelAndExport"));

        // Submenu GMenus created by populateMenuSection must be freed with the plugin.
        gpointer sub1Weak = nullptr;
        gpointer sub2Weak = nullptr;
        {
            Plugin menuPlugin(&control, "MenuLeakPlugin", tmp.path);
            menuPlugin.setEnabled(true);
            menuPlugin.registerMenu("Item", "testAddStrokes", 0, "", "Sub/Nested");
            menuPlugin.populateMenuSection(GTK_APPLICATION_WINDOW(window.getWindow()), 10000);
            GMenuModel* root = menuPlugin.getMenuSection();
            ASSERT_NE(root, nullptr);
            xoj::util::GObjectSPtr<GMenuModel> sub1(g_menu_model_get_item_link(root, 0, G_MENU_LINK_SUBMENU),
                                                    xoj::util::adopt);
            ASSERT_NE(sub1.get(), nullptr);
            sub1Weak = sub1.get();
            g_object_add_weak_pointer(G_OBJECT(sub1.get()), &sub1Weak);

            xoj::util::GObjectSPtr<GMenuModel> sub2(g_menu_model_get_item_link(sub1.get(), 0, G_MENU_LINK_SUBMENU),
                                                    xoj::util::adopt);
            ASSERT_NE(sub2.get(), nullptr);
            sub2Weak = sub2.get();
            g_object_add_weak_pointer(G_OBJECT(sub2.get()), &sub2Weak);
        }
        EXPECT_EQ(sub1Weak, nullptr);
        EXPECT_EQ(sub2Weak, nullptr);

        ASSERT_TRUE(fs::exists(pngOut));
        GError* err = nullptr;
        xoj::util::GObjectSPtr<GdkPixbuf> exported(gdk_pixbuf_new_from_file(pngOut.string().c_str(), &err),
                                                   xoj::util::adopt);
        ASSERT_EQ(err, nullptr);
        ASSERT_NE(exported.get(), nullptr);
        EXPECT_EQ(gdk_pixbuf_get_height(exported.get()), 200);

        // LUA-6: BeamerClean must not delete non-PDF pages when getPageLabel returns nil.
        ASSERT_EQ(control.getDocument()->getPageCount(), 2U);
        fs::path beamerDir = fs::path(PROJECT_SOURCE_DIR) / "plugins" / "BeamerPresentation";
        Plugin beamer(&control, "BeamerPresentation", beamerDir);
        beamer.setEnabled(true);
        beamer.loadScript();
        ASSERT_TRUE(beamer.isValid());
        EXPECT_TRUE(beamer.callFunction("BeamerClean"));
        EXPECT_EQ(control.getDocument()->getPageCount(), 2U);

        // LUA-11: QuickScreenshot's Save("") on dialog cancel must remove TmpFilename.
        fs::path fakeShot = tmp.path / "quickshot_tmp.png";
        writeTextFile(fakeShot, "tmp");
        fs::path qsDir = tmp.path / "QuickScreenshotCopy";
        fs::create_directories(qsDir);
        fs::copy_file(fs::path(PROJECT_SOURCE_DIR) / "plugins" / "QuickScreenshot" / "plugin.ini",
                      qsDir / "plugin.ini");
        std::ifstream qsIn(fs::path(PROJECT_SOURCE_DIR) / "plugins" / "QuickScreenshot" / "main.lua", std::ios::binary);
        std::string qsLua((std::istreambuf_iterator<char>(qsIn)), std::istreambuf_iterator<char>());
        qsLua += "\nfunction testCancel()\n  TmpFilename = \"" + luaEscapePath(fakeShot) + "\"\n  Save(\"\")\nend\n";
        writeTextFile(qsDir / "main.lua", qsLua);

        Plugin qs(&control, "QuickScreenshot", qsDir);
        qs.setEnabled(true);
        qs.loadScript();
        ASSERT_TRUE(qs.isValid());
        EXPECT_TRUE(qs.callFunction("testCancel"));
        EXPECT_FALSE(fs::exists(fakeShot));
    }
};

TEST_F(PluginApiNonStringAndMarkupTest, handlesNonStringErrorsAndEscapesDialogMarkup) {}
TEST_F(PluginApiArgValidationTest, validatesArgumentsFormatStringsAndGlibRename) {}
TEST_F(PluginApiEnumAndActionStateTest, validatesEnumStatesStatelessActionsAndDocumentLocks) {}
TEST_F(PluginApiImageDataTest, rejectsInvalidImageDataAndAcceptsValidPng) {}
TEST_F(PluginApiOperationsAndBundledPluginsTest, handlesStrokesSelectionExportAndBundledPlugins) {}

}  // namespace

#endif  // ENABLE_PLUGINS
