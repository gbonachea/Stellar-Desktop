#include <gtest/gtest.h>

#include "desktop/common/settings.hpp"

#include <algorithm>

TEST(SettingsDefaults, MatchTheDocumentedInitialValues) {
    desktop::Settings settings;
    EXPECT_EQ(settings.str("theme"), "dark");
    EXPECT_EQ(settings.str("font-family"), "Noto Sans");
    EXPECT_EQ(settings.integer("font-size"), 11);
    EXPECT_TRUE(settings.boolean("transparency"));
    EXPECT_DOUBLE_EQ(settings.number("panel-opacity"), 0.80);
    EXPECT_DOUBLE_EQ(settings.number("dock-opacity"), 0.85);
    EXPECT_EQ(settings.integer("panel-height"), 32);
    EXPECT_EQ(settings.integer("dock-width"), 432);
    EXPECT_EQ(settings.integer("dock-height"), 72);
    EXPECT_EQ(settings.integer("dock-icon-size"), 32);
    EXPECT_FALSE(settings.boolean("desktop-show-icons"));
    EXPECT_EQ(settings.str("wm-active"), "");
    EXPECT_EQ(settings.str("wm-selected"), "xfwm4");
}

TEST(SettingsRoundTrip, TypedSettersAndReset) {
    desktop::Settings settings;
    settings.set_int("dock-width", 500);
    EXPECT_EQ(settings.integer("dock-width"), 500);
    settings.set_double("dock-opacity", 0.60);
    EXPECT_DOUBLE_EQ(settings.number("dock-opacity"), 0.60);
    settings.set_bool("dock-autohide", true);
    EXPECT_TRUE(settings.boolean("dock-autohide"));
    settings.set_str("wm-selected", "muffin");
    EXPECT_EQ(settings.str("wm-selected"), "muffin");
    settings.reset("dock-width");
    settings.reset("dock-opacity");
    settings.reset("dock-autohide");
    settings.reset("wm-selected");
    EXPECT_EQ(settings.integer("dock-width"), 432);
    EXPECT_DOUBLE_EQ(settings.number("dock-opacity"), 0.85);
    EXPECT_FALSE(settings.boolean("dock-autohide"));
    EXPECT_EQ(settings.str("wm-selected"), "xfwm4");
}

TEST(SettingsRoundTrip, StringVectorsPreserveOrder) {
    desktop::Settings settings;
    const std::vector<std::string> pinned = {"launcher", "files", "settings", "appearance"};
    EXPECT_EQ(settings.strv("dock-pinned"), pinned);
    settings.set_strv("dock-pinned", {"launcher", "files"});
    EXPECT_EQ(settings.strv("dock-pinned"), (std::vector<std::string>{"launcher", "files"}));
    settings.reset("dock-pinned");
    EXPECT_EQ(settings.strv("dock-pinned"), pinned);
}

TEST(SettingsKeys, ExposesTheSchemaKeys) {
    desktop::Settings settings;
    const auto keys = settings.keys();
    for (const char* key : {"theme", "wallpaper-path", "dock-width", "wm-active",
                            "notifications-enabled", "session-autostart"}) {
        EXPECT_NE(std::find(keys.begin(), keys.end(), key), keys.end()) << key;
    }
}
