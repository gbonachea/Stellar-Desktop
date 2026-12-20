#pragma once

#include <string>

namespace desktop::log {

/// Assigns the program name used by GLib and the log domain used by this
/// process. Safe to call once from main() before logging anything else.
void init(const std::string& app_name);

void info(const std::string& message);
void warning(const std::string& message);
void error(const std::string& message);
void debug(const std::string& message);

} // namespace desktop::log
