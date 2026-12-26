/*
 * MoreXournal
 *
 * This file is part of the Xournal UnitTests
 *
 * @license GNU GPLv2 or later
 */

#include <string>
#include <variant>

#include <gtest/gtest.h>

#include "control/latex/LatexGenerator.h"
#include "control/settings/LatexSettings.h"
#include "util/PathUtil.h"

#include "filesystem.h"

TEST(ControlLatexGenerator, testPathWithQuotes) {
    const fs::path dir = "o'brien's folder";
    LatexSettings settings;
    // The error about the missing program tells us how the command was understood
    for (const char* cmd: {"'missing-program:{}:{}'", "missing-program:{}:{}"}) {
        settings.genCmd = cmd;
        const auto result = LatexGenerator(settings).asyncRun(dir, "");
        const auto* err = std::get_if<LatexGenerator::GenError>(&result);
        ASSERT_TRUE(err);
        const std::string tex = Util::toGFilename(dir / "tex.tex").c_str();
        EXPECT_NE(err->message.find("missing-program:" + tex + ":" + tex), std::string::npos) << err->message;
    }
}
