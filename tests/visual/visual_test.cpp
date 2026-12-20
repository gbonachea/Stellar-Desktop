// Visual regression probe executed inside a real X11 session started by CTest.
// It captures the root window and validates the geometry and rendered colours of
// the panel and the dock without depending on external screenshot utilities.

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtk/gtk.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

int g_failures = 0;

void check(bool condition, const std::string& description) {
    std::printf("%s  %s\n", condition ? "PASS" : "FAIL", description.c_str());
    if (!condition) {
        ++g_failures;
    }
}

struct Pixel {
    int r{0};
    int g{0};
    int b{0};
};

Pixel at(const GdkPixbuf* pixbuf, int x, int y) {
    const int channels = gdk_pixbuf_get_n_channels(pixbuf);
    const int rowstride = gdk_pixbuf_get_rowstride(pixbuf);
    const guchar* pixels = gdk_pixbuf_get_pixels(pixbuf);
    const guchar* p = pixels + y * rowstride + x * channels;
    return Pixel{p[0], p[1], p[2]};
}

double distance(const Pixel& a, const Pixel& b) {
    const double dr = a.r - b.r;
    const double dg = a.g - b.g;
    const double db = a.b - b.b;
    return std::sqrt(dr * dr + dg * dg + db * db);
}

double luminance(const Pixel& p) {
    return 0.2126 * p.r + 0.7152 * p.g + 0.0722 * p.b;
}

int bright_pixels(const GdkPixbuf* pixbuf, int x0, int y0, int x1, int y1, double threshold) {
    int count = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            if (luminance(at(pixbuf, x, y)) >= threshold) {
                ++count;
            }
        }
    }
    return count;
}

/// Horizontal run of pixels around `center` whose colour is far enough from the
/// centre sample to be considered part of the same surface.
void surface_extent(const GdkPixbuf* pixbuf, int y, int center, int tolerance, int* left,
                    int* right) {
    const Pixel reference = at(pixbuf, center, y);
    *left = center;
    while (*left > 0 && distance(at(pixbuf, *left - 1, y), reference) < tolerance) {
        --*left;
    }
    *right = center;
    const int width = gdk_pixbuf_get_width(pixbuf);
    while (*right + 1 < width && distance(at(pixbuf, *right + 1, y), reference) < tolerance) {
        ++*right;
    }
}

} // namespace

static bool matches_dock_icon(GdkPixbuf* screen, int cx, int cy, const std::string& file) {
    GdkPixbuf* icon = gdk_pixbuf_new_from_file(file.c_str(), nullptr);
    if (!icon || gdk_pixbuf_get_width(icon) != 32 || gdk_pixbuf_get_height(icon) != 32) {
        if (icon) g_object_unref(icon);
        return false;
    }
    bool matches = false;
    for (int dy = -3; dy <= 3 && !matches; ++dy) {
        for (int dx = -3; dx <= 3 && !matches; ++dx) {
            int solid = 0, same = 0;
            for (int y = 0; y < 32; ++y) {
                for (int x = 0; x < 32; ++x) {
                    const auto* pixel = gdk_pixbuf_read_pixels(icon) + y * gdk_pixbuf_get_rowstride(icon)
                                        + x * gdk_pixbuf_get_n_channels(icon);
                    if (gdk_pixbuf_get_has_alpha(icon) && pixel[3] < 224) continue;
                    ++solid;
                    if (distance(at(icon, x, y), at(screen, cx - 16 + x + dx, cy - 16 + y + dy)) < 38)
                        ++same;
                }
            }
            matches = solid > 50 && same > solid * 0.90;
        }
    }
    g_object_unref(icon);
    return matches;
}

int main(int argc, char** argv) {
    gtk_init(&argc, &argv);
    GdkScreen* screen = gdk_screen_get_default();
    if (screen == nullptr) {
        std::fprintf(stderr, "visual-test: no X11 screen available\n");
        return 2;
    }
    GdkDisplay* display = gdk_display_get_default();
    GdkMonitor* monitor = display != nullptr ? gdk_display_get_primary_monitor(display) : nullptr;
    if (monitor == nullptr && display != nullptr) {
        monitor = gdk_display_get_monitor(display, 0);
    }
    int width = 0;
    int height = 0;
    if (monitor != nullptr) {
        GdkRectangle monitor_geometry{};
        gdk_monitor_get_geometry(monitor, &monitor_geometry);
        width = monitor_geometry.width;
        height = monitor_geometry.height;
    } else {
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        width = gdk_screen_get_width(screen);
        height = gdk_screen_get_height(screen);
        G_GNUC_END_IGNORE_DEPRECATIONS
    }
    std::printf("INFO  screen %dx%d\n", width, height);
    const int expected_width = 1648;
    const int expected_height = 928;
    const int panel_height = 48;
    const int dock_width = 432;
    const int dock_height = 72;
    const int dock_x = (width - dock_width) / 2;
    const int dock_y = height - dock_height;

    check(width == expected_width && height == expected_height,
          "root window matches the 1648x928 reference viewport");

    GdkWindow* root = gdk_screen_get_root_window(screen);
    GdkPixbuf* pixbuf = gdk_pixbuf_get_from_window(root, 0, 0, width, height);
    if (pixbuf == nullptr) {
        std::fprintf(stderr, "visual-test: cannot capture the root window\n");
        return 2;
    }

    if (argc == 3 && std::string(argv[1]) == "--dock-folder") {
        bool matches = matches_dock_icon(pixbuf, dock_x + 123, dock_y + 33, argv[2]);
        g_object_unref(pixbuf);
        return matches ? 0 : 1;
    }
    if (argc == 4 && std::string(argv[1]) == "--icon-inset") {
        GdkPixbuf* baseline = gdk_pixbuf_new_from_file(argv[2], nullptr);
        if (!baseline || gdk_pixbuf_get_width(baseline) != width ||
            gdk_pixbuf_get_height(baseline) != height) {
            return 2;
        }
        const int inset = std::atoi(argv[3]) + 18;
        int icon_pixels = 0;
        int gutter_pixels = 0;
        // Compare the first cell against the wallpaper before icons were enabled.
        // Start below the panel so its own rendering cannot mask a misplaced row.
        for (int y = std::atoi(argv[3]); y < inset + 110; ++y) {
            for (int x = 20; x < 130; ++x) {
                if (distance(at(pixbuf, x, y), at(baseline, x, y)) > 32) {
                    if (y < inset) ++gutter_pixels;
                    else ++icon_pixels;
                }
            }
        }
        g_object_unref(baseline);
        g_object_unref(pixbuf);
        return gutter_pixels < 10 && icon_pixels > 80 ? 0 : 1;
    }
    if (argc > 1 && argv[1][0] != '\0') {
        GError* error = nullptr;
        if (gdk_pixbuf_save(pixbuf, argv[1], "png", &error, nullptr)) {
            std::printf("INFO  screenshot saved to %s\n", argv[1]);
        } else {
            std::fprintf(stderr, "visual-test: cannot save screenshot: %s\n",
                         error != nullptr ? error->message : "unknown error");
            if (error != nullptr) {
                g_error_free(error);
            }
            ++g_failures;
        }
    }

    // Panel: opaque 1px bottom border at y = 47, dark translucent body above it.
    const Pixel border = at(pixbuf, width / 2, panel_height - 1);
    bool border_uniform = true;
    for (int x = 0; x < width; ++x) {
        if (distance(at(pixbuf, x, panel_height - 1), border) > 2.0) {
            border_uniform = false;
            break;
        }
    }
    check(border_uniform && distance(border, Pixel{86, 89, 113}) < 3.0,
          "panel draws a full-width 1px border at y=47 (panel height 48)");

    const Pixel panel_body = at(pixbuf, width / 2, 10);
    check(luminance(panel_body) < 100.0 && panel_body.b > panel_body.r,
          "panel body is a dark lavender surface");

    check(bright_pixels(pixbuf, 20, 6, 56, 42, 140.0) >= 20,
          "panel logo renders at the reference left position");
    check(bright_pixels(pixbuf, 90, 6, 190, 42, 140.0) >= 10,
          "panel clock renders around x=112");
    check(bright_pixels(pixbuf, 195, 6, 300, 42, 140.0) >= 10,
          "panel date renders around x=215");
    check(bright_pixels(pixbuf, width - 260, 6, width - 150, 42, 140.0) >= 8,
          "panel right indicators render");

    // Dock: 432x72 centred at the bottom, with 28-30px rounded top corners.
    const Pixel dock_center = at(pixbuf, width / 2, dock_y + dock_height / 2);
    const Pixel above_center = at(pixbuf, width / 2, dock_y - 12);
    check(distance(dock_center, above_center) > 12.0,
          "dock surface is rendered at the bottom edge");

    // A 28-30px top radius leaves the extreme top-left pixel outside the dock
    // surface, so it must keep showing the wallpaper that is visible a few
    // pixels to the left of the dock on the very same row. Comparing with the
    // paper above the dock would be unreliable on a photographic wallpaper.
    const Pixel corner_top = at(pixbuf, dock_x + 2, dock_y + 2);
    const Pixel wall_same_row = at(pixbuf, dock_x - 18, dock_y + 2);
    const Pixel body_same_row = at(pixbuf, dock_x + 42, dock_y + 2);
    check(distance(corner_top, wall_same_row) < 12.0 &&
              distance(corner_top, body_same_row) > 20.0,
          "dock top-left corner is transparent (rounded radius)");

    const Pixel corner_bottom = at(pixbuf, dock_x + 4, height - 8);
    const Pixel corner_bottom_above = at(pixbuf, dock_x + 4, dock_y - 12);
    check(distance(corner_bottom, corner_bottom_above) > 12.0,
          "dock lower-left edge is opaque (attached to the screen bottom)");

    int left = 0;
    int right = 0;
    surface_extent(pixbuf, height - 3, width / 2, 14.0, &left, &right);
    check(std::abs((left + right) / 2 - width / 2) <= 4,
          "dock is horizontally centred");
    check(std::abs((right - left + 1) - dock_width) <= 8,
          "dock measures the configured 432px width");

    // Centres measured on the reference face, scaled from 439 to 432 pixels.
    for (int offset : {49, 123, 198, 272, 382}) {
        const int cx = dock_x + offset;
        const int cy = dock_y + 33;
        check(bright_pixels(pixbuf, cx - 17, cy - 17, cx + 18, cy + 18, 110) >= 250 &&
              bright_pixels(pixbuf, cx - 17, cy - 17, cx - 7, cy + 18, 110) >= 10 &&
              bright_pixels(pixbuf, cx + 7, cy - 17, cx + 18, cy + 18, 110) >= 10,
              "filled dock glyph at reference offset " + std::to_string(offset));
    }

    g_object_unref(pixbuf);

    if (g_failures == 0) {
        std::printf("RESULT visual checks passed\n");
        return 0;
    }
    std::printf("RESULT %d visual check(s) failed\n", g_failures);
    return 1;
}
