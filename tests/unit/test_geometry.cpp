#include <gtest/gtest.h>

#include "desktop/common/geometry.hpp"

namespace {

using desktop::geom::Rect;

Rect rect(int x, int y, int width, int height) {
    return Rect{x, y, width, height};
}

TEST(GeometryRect, EmptyAndBasicEdges) {
    const Rect a = rect(10, 20, 30, 40);
    EXPECT_EQ(a.right(), 40);
    EXPECT_EQ(a.bottom(), 60);
    EXPECT_FALSE(a.empty());
    EXPECT_TRUE(a.contains(10, 20));
    EXPECT_TRUE(a.contains(39, 59));
    EXPECT_FALSE(a.contains(40, 60));
    EXPECT_FALSE(a.contains(9, 20));
    EXPECT_TRUE(rect(0, 0, 0, 10).empty());
    EXPECT_TRUE(rect(0, 0, 10, -1).empty());
}

TEST(GeometryRect, Intersection) {
    const Rect a = rect(0, 0, 100, 100);
    EXPECT_TRUE(desktop::geom::intersects(a, rect(50, 50, 10, 10)));
    EXPECT_FALSE(desktop::geom::intersects(a, rect(100, 0, 10, 10)));
    const Rect overlap = desktop::geom::intersect(a, rect(50, 60, 100, 100));
    EXPECT_EQ(overlap.x, 50);
    EXPECT_EQ(overlap.y, 60);
    EXPECT_EQ(overlap.width, 50);
    EXPECT_EQ(overlap.height, 40);
    EXPECT_TRUE(desktop::geom::intersect(a, rect(200, 200, 10, 10)).empty());
}

TEST(GeometryStrut, PanelAtRootTop) {
    const Rect root = rect(0, 0, 1648, 928);
    const Rect monitor = root;
    const Rect panel = rect(0, 0, 1648, 48);
    const auto strut = desktop::geom::make_strut(panel, monitor, root, "top");
    EXPECT_EQ(strut.top, 48);
    EXPECT_EQ(strut.top_start_x, 0);
    EXPECT_EQ(strut.top_end_x, 1647);
    EXPECT_EQ(strut.bottom, 0);
}

TEST(GeometryStrut, DockAtRootBottom) {
    const Rect root = rect(0, 0, 1648, 928);
    const Rect monitor = root;
    const Rect dock = rect(608, 856, 442, 72);
    const auto strut = desktop::geom::make_strut(dock, monitor, root, "bottom");
    EXPECT_EQ(strut.bottom, 72);
    EXPECT_EQ(strut.bottom_start_x, 608);
    EXPECT_EQ(strut.bottom_end_x, 1049);
    EXPECT_EQ(strut.top, 0);
}

TEST(GeometryStrut, InteriorMonitorEdgeProducesNoStrut) {
    const Rect root = rect(0, 0, 3200, 1080);
    const Rect left_monitor = rect(0, 0, 1600, 1080);
    const Rect right_monitor = rect(1600, 0, 1600, 1080);

    // The top edge of the right monitor still coincides with the root top edge,
    // so an EWMH strut limited to that x range is valid.
    const auto right_top =
        desktop::geom::make_strut(rect(1600, 0, 1600, 48), right_monitor, root, "top");
    EXPECT_EQ(right_top.top, 48);
    EXPECT_EQ(right_top.top_start_x, 1600);
    EXPECT_EQ(right_top.top_end_x, 3199);

    // The left edge of the same monitor is an interior edge: no strut.
    const auto right_left =
        desktop::geom::make_strut(rect(1600, 100, 64, 400), right_monitor, root, "left");
    EXPECT_EQ(right_left.left, 0);

    // A bottom panel on a monitor stacked above another one is interior too.
    const Rect top_monitor = rect(0, 0, 1600, 900);
    const Rect bottom_monitor = rect(0, 900, 1600, 180);
    const auto top_bottom =
        desktop::geom::make_strut(rect(0, 852, 1600, 48), top_monitor, root, "bottom");
    EXPECT_EQ(top_bottom.bottom, 0);

    // Same monitor geometry but aligned with the root edge is honoured.
    const auto left_top =
        desktop::geom::make_strut(rect(0, 0, 1600, 48), left_monitor, root, "top");
    EXPECT_EQ(left_top.top, 48);
}

TEST(GeometryStrut, OffscreenWindowProducesNoStrut) {
    const Rect root = rect(0, 0, 1648, 928);
    const Rect monitor = root;
    const auto strut =
        desktop::geom::make_strut(rect(0, 2000, 100, 48), monitor, root, "top");
    EXPECT_EQ(strut.top, 0);
    EXPECT_EQ(strut.top_start_x, 0);
}

TEST(GeometryStrut, LeftAndRightEdges) {
    const Rect root = rect(0, 0, 1648, 928);
    const Rect monitor = root;
    const auto left = desktop::geom::make_strut(rect(0, 100, 64, 400), monitor, root, "left");
    EXPECT_EQ(left.left, 64);
    EXPECT_EQ(left.left_start_y, 100);
    EXPECT_EQ(left.left_end_y, 499);
    const auto right =
        desktop::geom::make_strut(rect(1584, 100, 64, 400), monitor, root, "right");
    EXPECT_EQ(right.right, 64);
    EXPECT_EQ(right.right_start_y, 100);
}

TEST(GeometryScaling, CoverFillsAndCenters) {
    const Rect target = rect(0, 0, 1648, 928);
    const Rect covered = desktop::geom::cover(target, 1920, 1080);
    EXPECT_GE(covered.width, target.width);
    EXPECT_GE(covered.height, target.height);
    EXPECT_LE(covered.x, 0);
    EXPECT_LE(covered.y, 0);
    EXPECT_GE(covered.right(), target.right());
    EXPECT_GE(covered.bottom(), target.bottom());
}

TEST(GeometryScaling, ContainPreservesAspectAndFits) {
    const Rect target = rect(0, 0, 1648, 928);
    const Rect contained = desktop::geom::contain(target, 4000, 2000);
    EXPECT_LE(contained.width, target.width);
    EXPECT_LE(contained.height, target.height);
    const double source_ratio = 4000.0 / 2000.0;
    const double result_ratio =
        static_cast<double>(contained.width) / static_cast<double>(contained.height);
    EXPECT_NEAR(source_ratio, result_ratio, 0.01);
    EXPECT_EQ(contained.x + contained.width / 2, target.width / 2);
}

TEST(GeometryScaling, InvalidSourceProducesEmpty) {
    EXPECT_TRUE(desktop::geom::cover(rect(0, 0, 100, 100), 0, 100).empty());
    EXPECT_TRUE(desktop::geom::contain(rect(0, 0, 100, 100), 100, -1).empty());
    EXPECT_TRUE(desktop::geom::cover(rect(0, 0, 0, 0), 100, 100).empty());
}

} // namespace
