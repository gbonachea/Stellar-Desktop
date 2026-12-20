#include <gtest/gtest.h>

#include <giomm/init.h>
#include <glib.h>

int main(int argc, char** argv) {
    // Unit tests must never read or write the real user configuration.
    g_setenv("GSETTINGS_SCHEMA_DIR", DESKTOP_BUILD_SCHEMA_DIR, TRUE);
    g_setenv("GSETTINGS_BACKEND", "memory", TRUE);
    Gio::init();
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
