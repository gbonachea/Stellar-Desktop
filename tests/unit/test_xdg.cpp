#include <gtest/gtest.h>

#include "desktop/common/xdg.hpp"

#include <algorithm>

namespace {

desktop::xdg::AppEntry app(std::string id, std::string name,
                           std::vector<std::string> categories = {},
                           std::vector<std::string> keywords = {}) {
    desktop::xdg::AppEntry entry;
    entry.id = std::move(id);
    entry.name = std::move(name);
    entry.categories = std::move(categories);
    entry.keywords = std::move(keywords);
    return entry;
}

bool contains_id(const std::vector<desktop::xdg::AppEntry>& apps, const std::string& id) {
    return std::any_of(apps.begin(), apps.end(),
                       [&id](const desktop::xdg::AppEntry& entry) { return entry.id == id; });
}

} // namespace

TEST(XdgCategories, OrderAndLabelsMatchTheMenu) {
    const auto& categories = desktop::xdg::categories();
    ASSERT_EQ(categories.size(), 13u);
    EXPECT_EQ(categories[0].id, "all");
    EXPECT_EQ(categories[1].id, "favorites");
    EXPECT_EQ(categories[2].id, "utility");
    EXPECT_EQ(categories.back().id, "settings");
    EXPECT_EQ(desktop::xdg::category_label("utility"), "Accesorios");
    EXPECT_EQ(desktop::xdg::category_label("education"), "Educación");
    EXPECT_EQ(desktop::xdg::category_label("does-not-exist"), "Todas");
}

TEST(XdgFilter, AllAndUnknownCategoriesReturnEverything) {
    const std::vector<desktop::xdg::AppEntry> apps = {
        app("editor", "Editor", {"Utility"}), app("browser", "Navegador", {"Network"})};
    EXPECT_EQ(desktop::xdg::filter(apps, "all", {}).size(), 2u);
    EXPECT_EQ(desktop::xdg::filter(apps, "unknown", {}).size(), 2u);
}

TEST(XdgFilter, FavoritesUsesIdentifiers) {
    const std::vector<desktop::xdg::AppEntry> apps = {
        app("editor", "Editor"), app("browser", "Navegador")};
    const auto filtered = desktop::xdg::filter(apps, "favorites", {"browser"});
    ASSERT_EQ(filtered.size(), 1u);
    EXPECT_EQ(filtered.front().id, "browser");
}

TEST(XdgFilter, DesktopCategoryMatchesAnyCategory) {
    const std::vector<desktop::xdg::AppEntry> apps = {
        app("editor", "Editor", {"Utility", "Development"}),
        app("player", "Reproductor", {"AudioVideo"}),
        app("browser", "Navegador", {"Network"})};
    const auto utility = desktop::xdg::filter(apps, "utility", {});
    ASSERT_EQ(utility.size(), 1u);
    EXPECT_TRUE(contains_id(utility, "editor"));
    const auto media = desktop::xdg::filter(apps, "audio-video", {});
    ASSERT_EQ(media.size(), 1u);
    EXPECT_TRUE(contains_id(media, "player"));
}

TEST(XdgSearch, EmptyQueryKeepsEverything) {
    const std::vector<desktop::xdg::AppEntry> apps = {app("editor", "Editor")};
    EXPECT_EQ(desktop::xdg::search(apps, "").size(), 1u);
}

TEST(XdgSearch, MatchesNameIdKeywordAndCategoryCaseInsensitively) {
    const std::vector<desktop::xdg::AppEntry> apps = {
        app("org.example.Editor", "Editor de texto", {"Utility"}, {"escribir"}),
        app("org.example.Player", "Reproductor", {"AudioVideo"})};
    EXPECT_TRUE(contains_id(desktop::xdg::search(apps, "EDITOR"), "org.example.Editor"));
    EXPECT_TRUE(contains_id(desktop::xdg::search(apps, "example"), "org.example.Editor"));
    EXPECT_TRUE(contains_id(desktop::xdg::search(apps, "escribir"), "org.example.Editor"));
    EXPECT_TRUE(contains_id(desktop::xdg::search(apps, "audiovideo"), "org.example.Player"));
    EXPECT_TRUE(desktop::xdg::search(apps, "no-such-app").empty());
}
