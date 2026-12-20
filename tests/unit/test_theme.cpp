#include <gtest/gtest.h>

#include "desktop/common/theme.hpp"

TEST(ThemeColour, RgbaFromHexEmitsCssFunction) {
    EXPECT_EQ(desktop::rgba_from_hex("#262840", 0.80), "rgba(38,40,64,0.8)");
    EXPECT_EQ(desktop::rgba_from_hex("303247", 0.85), "rgba(48,50,71,0.85)");
    EXPECT_EQ(desktop::rgba_from_hex("#ffffff", 1.0), "rgba(255,255,255,1)");
}

TEST(ThemeColour, RgbaClampsOpacityAndFallsBackOnInvalidHex) {
    EXPECT_EQ(desktop::rgba_from_hex("#262840", -1.0), "rgba(38,40,64,0)");
    EXPECT_EQ(desktop::rgba_from_hex("#262840", 2.0), "rgba(38,40,64,1)");
    EXPECT_EQ(desktop::rgba_from_hex("not-a-colour", 0.5), "rgba(0,0,0,0.5)");
}

TEST(ThemeColour, DarkenMultipliesEachChannel) {
    EXPECT_EQ(desktop::darken("#808080", 0.5), "#404040");
    EXPECT_EQ(desktop::darken("#ffffff", 1.0), "#ffffff");
    EXPECT_EQ(desktop::darken("#ffffff", 0.0), "#000000");
    EXPECT_EQ(desktop::darken("#262840", 0.5), "#131420");
}

TEST(ThemePalette, DarkProfileMatchesSpecification) {
    const desktop::Palette palette = desktop::palette_for("dark", "");
    EXPECT_EQ(palette.panel, "#262840");
    EXPECT_EQ(palette.dock, "#303247");
    EXPECT_EQ(palette.surface, "#393B53");
    EXPECT_EQ(palette.window, "#292B40");
    EXPECT_EQ(palette.text, "#E2E3EE");
    EXPECT_EQ(palette.text_secondary, "#B7BACF");
    EXPECT_EQ(palette.icon, "#AEB2D0");
    EXPECT_EQ(palette.border, "#565971");
    EXPECT_EQ(palette.accent, "#C0C4E5");
    EXPECT_EQ(palette.selection, "#484C67");
    EXPECT_EQ(palette.disabled, "#74788E");
}

TEST(ThemePalette, LightProfileAndCustomAccent) {
    const desktop::Palette light = desktop::palette_for("light", "");
    EXPECT_EQ(light.panel, "#E9E9F2");
    EXPECT_EQ(light.dock, "#DEDEEC");
    EXPECT_EQ(light.text, "#26283B");
    EXPECT_NE(light.window, desktop::palette_for("dark", "").window);

    const desktop::Palette custom = desktop::palette_for("dark", "#123456");
    EXPECT_EQ(custom.accent, "#123456");
    // An invalid accent must keep the profile default instead of failing.
    const desktop::Palette invalid = desktop::palette_for("dark", "#12");
    EXPECT_EQ(invalid.accent, "#C0C4E5");
}
