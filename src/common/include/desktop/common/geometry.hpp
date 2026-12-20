#pragma once

#include <gdkmm/rectangle.h>

#include <string>

namespace desktop::geom {

struct Rect {
    int x{0};
    int y{0};
    int width{0};
    int height{0};

    int right() const { return x + width; }
    int bottom() const { return y + height; }
    bool empty() const { return width <= 0 || height <= 0; }
    bool contains(int px, int py) const {
        return px >= x && py >= y && px < right() && py < bottom();
    }
};

Rect from_gdk(const Gdk::Rectangle& rectangle);
Gdk::Rectangle to_gdk(const Rect& rect);
bool intersects(const Rect& a, const Rect& b);
Rect intersect(const Rect& a, const Rect& b);

/// Region reserved at a screen edge, in root-window coordinates.
struct Strut {
    int left{0};
    int right{0};
    int top{0};
    int bottom{0};
    int left_start_y{0};
    int left_end_y{0};
    int right_start_y{0};
    int right_end_y{0};
    int top_start_x{0};
    int top_end_x{0};
    int bottom_start_x{0};
    int bottom_end_x{0};
};

/// Builds a strut for a dock-type window, only when the monitor edge is also a
/// root-window edge; EWMH struts cannot describe interior monitor edges.
Strut make_strut(const Rect& window, const Rect& monitor, const Rect& root, const std::string& edge);

/// Geometry that covers the target rectangle while preserving aspect ratio.
Rect cover(const Rect& target, int source_width, int source_height);
Rect contain(const Rect& target, int source_width, int source_height);

} // namespace desktop::geom
