#include <glib.h>
#include <gtest/gtest.h>

#include "gui/dialog/FileChooserFiltersHelper.h"
#include "gui/dialog/XojSaveDlg.h"
#include "util/PathUtil.h"
#include "util/raii/CStringWrapper.h"

#include "GtkTest.h"

class SaveExportDialogFilenameTest: public GtkTest {
    void runTest(GtkApplication*) override {
        const fs::path dir = Util::getTmpDirSubfolder();

        // Dots in the base name must not be treated as an extension to replace (FILES-20).
        {
            xoj::SaveExportDialog dlg(nullptr, dir / "Chapter 1.5 intro", "Save File", "Save", xoj::FileTypes::XOPP,
                                      [](std::optional<fs::path>) {});
            auto name =
                    xoj::util::OwnedCString::assumeOwnership(gtk_file_chooser_get_current_name(dlg.getFileChooser()));
            ASSERT_NE(name.get(), nullptr);
            EXPECT_STREQ(name.get(), "Chapter 1.5 intro.xopp");
        }

        // A path that already ends with the target extension must not get a second copy.
        {
            xoj::SaveExportDialog dlg(nullptr, dir / "2026-12-25-Template-20-56.xopt", "Save File", "Save",
                                      xoj::FileTypes::XOPT, [](std::optional<fs::path>) {});
            auto name =
                    xoj::util::OwnedCString::assumeOwnership(gtk_file_chooser_get_current_name(dlg.getFileChooser()));
            ASSERT_NE(name.get(), nullptr);
            EXPECT_STREQ(name.get(), "2026-12-25-Template-20-56.xopt");
        }

        // An empty suggested path stays empty.
        {
            xoj::SaveExportDialog dlg(nullptr, fs::path{}, "Export Logs", "Export", xoj::FileTypes::ZIP,
                                      [](std::optional<fs::path>) {});
            auto name =
                    xoj::util::OwnedCString::assumeOwnership(gtk_file_chooser_get_current_name(dlg.getFileChooser()));
            EXPECT_TRUE(name.get() == nullptr || name.get()[0] == '\0');
        }
    }
};

TEST_F(SaveExportDialogFilenameTest, keepsDotsInSuggestedFilename) {}
