#include <gtest/gtest.h>

#include "wm/wm_backend.hpp"

TEST(WindowManagerFactory, DetectsXfwm4Metadata) {
    const desktop::wm::WindowManagerInfo info = desktop::wm::detect_backend("xfwm4");
    EXPECT_EQ(info.id, "xfwm4");
    EXPECT_EQ(info.name, "Xfwm4");
    EXPECT_EQ(info.binary, "xfwm4");
    if (info.installed) {
        EXPECT_EQ(info.compatibility, "compatible");
        EXPECT_FALSE(info.version.empty());
        EXPECT_NE(info.version.find('.'), std::string::npos);
    } else {
        EXPECT_EQ(info.compatibility, "unavailable");
        EXPECT_TRUE(info.detail.find("no está instalado") != std::string::npos);
    }
}

TEST(WindowManagerFactory, MuffinCompatibilityComesFromSettings) {
    const desktop::wm::WindowManagerInfo info = desktop::wm::detect_backend("muffin");
    EXPECT_EQ(info.id, "muffin");
    EXPECT_EQ(info.name, "Muffin");
    EXPECT_EQ(info.binary, "muffin");
    // The stored value is unverified, compatible or incompatible depending on
    // whether a session actually validated the backend; never invent it here.
    EXPECT_TRUE(info.compatibility == "unverified" || info.compatibility == "compatible" ||
                info.compatibility == "incompatible" || info.compatibility == "unavailable");
}

TEST(WindowManagerFactory, DetectBackendsReturnsBothInOrder) {
    const auto backends = desktop::wm::detect_backends();
    ASSERT_EQ(backends.size(), 2u);
    EXPECT_EQ(backends[0].id, "xfwm4");
    EXPECT_EQ(backends[1].id, "muffin");
}

TEST(WindowManagerFactory, InstalledVersionOfMissingBinaryIsEmpty) {
    EXPECT_TRUE(desktop::wm::installed_version("stellar-wm-does-not-exist").empty());
}

TEST(WindowManagerFactory, InstalledVersionParsesDottedNumber) {
    if (!desktop::wm::backend_installed("xfwm4")) {
        GTEST_SKIP() << "xfwm4 is not installed";
    }
    const std::string version = desktop::wm::installed_version("xfwm4");
    ASSERT_FALSE(version.empty());
    EXPECT_EQ(version.find_first_not_of("0123456789."), std::string::npos);
    EXPECT_NE(version.find('.'), std::string::npos);
}
