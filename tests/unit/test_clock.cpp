#include <gtest/gtest.h>

#include "desktop/common/clock.hpp"
#include "desktop/common/ui.hpp"

TEST(ClockCapitalize, CapitalizesWordsAndKeepsDigits) {
    EXPECT_EQ(desktop::clock::capitalize_words("mar, 15 abr"),
              "Mar, 15 Abr");
    EXPECT_EQ(desktop::clock::capitalize_words("lun 3 de enero"), "Lun 3 De Enero");
    EXPECT_EQ(desktop::clock::capitalize_words(""), "");
    EXPECT_EQ(desktop::clock::capitalize_words("10:42"), "10:42");
}

TEST(ClockCapitalize, LeavesExistingCapitalsAndUtf8Untouched) {
    EXPECT_EQ(desktop::clock::capitalize_words("Miércoles"), "Miércoles");
    // Bytes >= 0x80 belong to multi-byte characters and must not be modified.
    EXPECT_EQ(desktop::clock::capitalize_words("año"), "Año");
}

TEST(ClockSchedule, NextMinuteDelayIsWithinOneMinute) {
    const guint delay = desktop::clock::milliseconds_to_next_minute();
    EXPECT_GT(delay, 0u);
    EXPECT_LE(delay, 60000u);
}

TEST(UiFormatting, HumanBytesUsesBinaryUnits) {
    EXPECT_EQ(desktop::ui::human_bytes(0), "0 B");
    EXPECT_EQ(desktop::ui::human_bytes(512), "512 B");
    EXPECT_EQ(desktop::ui::human_bytes(1024), "1.0 KiB");
    EXPECT_EQ(desktop::ui::human_bytes(1536), "1.5 KiB");
    EXPECT_EQ(desktop::ui::human_bytes(1024.0 * 1024.0 * 1024.0), "1.0 GiB");
}
