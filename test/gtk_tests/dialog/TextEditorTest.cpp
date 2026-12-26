#include <memory>

#include <gdk/gdkkeysyms.h>

#include "control/Control.h"
#include "control/tools/TextEditor.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/InputEvents.h"
#include "model/Layer.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "util/Matrix.h"
#include "util/PathUtil.h"

#include "GtkTest.h"
#include "config-test.h"

class OverlappingTextEditorTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        GladeSearchpath gladeSearchPath;
        gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);
        gladeSearchPath.addSearchDirectory(Util::getExePath().parent_path() / "resources-templates");
        Control control(G_APPLICATION(app), &gladeSearchPath);
        MainWindow window(&gladeSearchPath, &control, app);
        control.initWindow(&window, true);
        window.populate(&gladeSearchPath);

        auto page = std::make_shared<XojPage>(612, 792);
        auto* layer = page->getSelectedLayer();
        const auto addText = [layer](double x, const char* contents) {
            auto text = std::make_unique<Text>();
            text->setText(contents);
            text->setTransformation(xoj::util::Matrix::TRANSLATION(x, 20));
            layer->addElement(std::move(text));
        };
        addText(20, "Back");
        addText(20, "Front");
        addText(200, "Unrelated");

        TextEditor editor(&control, page, window.getXournal()->getWidget(), 22, 22);
        EXPECT_EQ(editor.getTextElement()->getText(), "Front");

        // Drain async clipboard replies from Control before Control/ClipboardHandler are destroyed
        gdk_display_sync(gdk_display_get_default());
        while (gtk_events_pending()) {
            gtk_main_iteration();
        }
    }
};

TEST_F(OverlappingTextEditorTest, editsFrontmostOverlappingText) {}

class PreeditClickTextEditorTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        GladeSearchpath gladeSearchPath;
        gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);
        gladeSearchPath.addSearchDirectory(Util::getExePath().parent_path() / "resources-templates");
        Control control(G_APPLICATION(app), &gladeSearchPath);
        MainWindow window(&gladeSearchPath, &control, app);
        control.initWindow(&window, true);
        window.populate(&gladeSearchPath);
        gtk_widget_realize(window.getWindow());
        gtk_widget_realize(window.getXournal()->getWidget());
        GdkWindow* gdkWin = gtk_widget_get_window(window.getXournal()->getWidget());
        ASSERT_NE(gdkWin, nullptr);

        auto page = std::make_shared<XojPage>(612, 792);
        auto* layer = page->getSelectedLayer();
        auto text = std::make_unique<Text>();
        text->setText("perch\xc3\xa8");  // "perchè" (multi-byte UTF-8 accented character)
        text->setTransformation(xoj::util::Matrix::TRANSLATION(20, 20));
        layer->addElement(std::move(text));

        auto sendKey = [gdkWin](TextEditor& editor, guint keyval, GdkModifierType state) {
            GdkEvent* gdkEv = gdk_event_new(GDK_KEY_PRESS);
            gdkEv->key.window = GDK_WINDOW(g_object_ref(gdkWin));
            gdkEv->key.keyval = keyval;
            gdkEv->key.state = state;
            KeyEvent ev{keyval, state, gdkEv};
            const bool handled = editor.onKeyPressEvent(ev);
            gdk_event_free(gdkEv);
            return handled;
        };

        {
            TextEditor editor(&control, page, window.getXournal()->getWidget(), 22, 22);
            // Move cursor to the start of the word and begin a Ctrl+Shift+U Unicode preedit composition
            sendKey(editor, GDK_KEY_Home, static_cast<GdkModifierType>(0));
            sendKey(editor, GDK_KEY_U, static_cast<GdkModifierType>(GDK_CONTROL_MASK | GDK_SHIFT_MASK));
            // Confirm IM preedit is actually active in the Pango layout before clicking
            EXPECT_EQ(std::string(pango_layout_get_text(editor.getUpToDateLayout())), "uperch\xc3\xa8");

            // Click across the accented character while preedit is active and insert a letter.
            // Without resetting IM context, Pango's byte offset lands inside the multi-byte UTF-8 char and aborts GTK.
            const auto bounds = editor.getContentBoundingBox();
            for (double x = bounds.minX + 1.0; x <= bounds.maxX; x += 2.0) {
                sendKey(editor, GDK_KEY_Home, static_cast<GdkModifierType>(0));
                sendKey(editor, GDK_KEY_U, static_cast<GdkModifierType>(GDK_CONTROL_MASK | GDK_SHIFT_MASK));
                editor.mousePressed(x, (bounds.minY + bounds.maxY) / 2.0);
                editor.mouseReleased();
                sendKey(editor, GDK_KEY_a, static_cast<GdkModifierType>(0));
            }
        }

        // Verify the finalized text is valid UTF-8 and preserved
        ASSERT_EQ(layer->getElements().size(), 1U);
        const auto* finalText = dynamic_cast<const Text*>(layer->getElements()[0].get());
        ASSERT_NE(finalText, nullptr);
        EXPECT_TRUE(g_utf8_validate(finalText->getText().c_str(), -1, nullptr));

        gtk_widget_unrealize(window.getXournal()->getWidget());
        gtk_widget_unrealize(window.getWindow());
        gdk_display_sync(gdk_display_get_default());
        while (gtk_events_pending()) {
            gtk_main_iteration();
        }
    }
};

TEST_F(PreeditClickTextEditorTest, clickingAccentedTextDuringPreeditDoesNotAbort) {}
