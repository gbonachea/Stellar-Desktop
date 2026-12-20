#include "desktop/common/clock.hpp"

#include <glibmm/datetime.h>

#include <algorithm>
#include <cctype>

namespace desktop::clock {

std::string format_now(const std::string& format) {
    const auto now = Glib::DateTime::create_now_local();
    Glib::ustring formatted = now.format(format);
    return capitalize_words(formatted);
}

guint milliseconds_to_next_minute() {
    const auto now = Glib::DateTime::create_now_local();
    const int seconds = now.get_second();
    const int micros = now.get_microsecond();
    int remaining_ms = (60 - seconds) * 1000 - micros / 1000;
    if (remaining_ms <= 0) {
        remaining_ms = 1000;
    }
    return static_cast<guint>(remaining_ms);
}

std::string capitalize_words(const std::string& text) {
    std::string out = text;
    bool at_word_start = true;
    for (char& c : out) {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (uc < 0x80) {
            if (std::isalpha(uc)) {
                if (at_word_start) {
                    c = static_cast<char>(std::toupper(uc));
                }
                at_word_start = false;
            } else if (uc == ' ' || uc == ',' || uc == '.' || uc == '-') {
                at_word_start = true;
            }
        }
    }
    return out;
}

} // namespace desktop::clock
