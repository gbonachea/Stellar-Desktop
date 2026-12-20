#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace desktop::input {

struct LayoutEntry {
    std::string code;
    std::string description;
};

/// Keyboard layouts advertised by the installed XKB rules (no invented list).
std::vector<LayoutEntry> keyboard_layouts();

bool apply_keyboard_layout(const std::string& layout, const std::string& variant,
                           std::function<void(bool, std::string)> done = {});
bool apply_repeat(int delay_ms, int interval_ms, std::string& error);
bool apply_pointer_acceleration(double acceleration, std::string& error);
void apply_double_click_time(int milliseconds);

} // namespace desktop::input
