#pragma once

#include <glib.h>

#include <string>

namespace desktop::clock {

/// Formats the current local time with strftime semantics in the user locale.
std::string format_now(const std::string& format);

/// Milliseconds between now and the next wall-clock minute boundary, used to
/// keep the panel clock synchronised without polling.
guint milliseconds_to_next_minute();

/// Uppercases the first letter of every word (used to render the abbreviated
/// Spanish date as "Mar, 15 Abr").
std::string capitalize_words(const std::string& text);

} // namespace desktop::clock
