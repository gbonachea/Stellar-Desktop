#include "desktop/common/geometry.hpp"

#include <algorithm>
#include <cmath>

namespace desktop::geom {

Rect from_gdk(const Gdk::Rectangle& rectangle) {
    return Rect{rectangle.get_x(), rectangle.get_y(), rectangle.get_width(), rectangle.get_height()};
}

Gdk::Rectangle to_gdk(const Rect& rect) {
    return Gdk::Rectangle(rect.x, rect.y, rect.width, rect.height);
}

bool intersects(const Rect& a, const Rect& b) {
    return a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}

Rect intersect(const Rect& a, const Rect& b) {
    const int x = std::max(a.x, b.x);
    const int y = std::max(a.y, b.y);
    const int right = std::min(a.right(), b.right());
    const int bottom = std::min(a.bottom(), b.bottom());
    if (right <= x || bottom <= y) {
        return Rect{};
    }
    return Rect{x, y, right - x, bottom - y};
}

Strut make_strut(const Rect& window, const Rect& monitor, const Rect& root, const std::string& edge) {
    Strut strut;
    if (!intersects(window, root)) {
        return strut;
    }
    if (edge == "top") {
        if (monitor.y != root.y) {
            return strut;
        }
        strut.top = window.bottom();
        strut.top_start_x = std::max(window.x, root.x);
        strut.top_end_x = std::min(window.right() - 1, root.right() - 1);
    } else if (edge == "bottom") {
        if (monitor.bottom() != root.bottom()) {
            return strut;
        }
        strut.bottom = root.bottom() - window.y;
        strut.bottom_start_x = std::max(window.x, root.x);
        strut.bottom_end_x = std::min(window.right() - 1, root.right() - 1);
    } else if (edge == "left") {
        if (monitor.x != root.x) {
            return strut;
        }
        strut.left = window.right();
        strut.left_start_y = std::max(window.y, root.y);
        strut.left_end_y = std::min(window.bottom() - 1, root.bottom() - 1);
    } else if (edge == "right") {
        if (monitor.right() != root.right()) {
            return strut;
        }
        strut.right = root.right() - window.x;
        strut.right_start_y = std::max(window.y, root.y);
        strut.right_end_y = std::min(window.bottom() - 1, root.bottom() - 1);
    }
    return strut;
}

Rect cover(const Rect& target, int source_width, int source_height) {
    if (source_width <= 0 || source_height <= 0 || target.empty()) {
        return Rect{};
    }
    const double scale = std::max(static_cast<double>(target.width) / source_width,
                                  static_cast<double>(target.height) / source_height);
    const int width = static_cast<int>(std::llround(source_width * scale));
    const int height = static_cast<int>(std::llround(source_height * scale));
    return Rect{target.x + (target.width - width) / 2, target.y + (target.height - height) / 2,
                width, height};
}

Rect contain(const Rect& target, int source_width, int source_height) {
    if (source_width <= 0 || source_height <= 0 || target.empty()) {
        return Rect{};
    }
    const double scale = std::min(static_cast<double>(target.width) / source_width,
                                  static_cast<double>(target.height) / source_height);
    const int width = static_cast<int>(std::llround(source_width * scale));
    const int height = static_cast<int>(std::llround(source_height * scale));
    return Rect{target.x + (target.width - width) / 2, target.y + (target.height - height) / 2,
                width, height};
}

} // namespace desktop::geom
