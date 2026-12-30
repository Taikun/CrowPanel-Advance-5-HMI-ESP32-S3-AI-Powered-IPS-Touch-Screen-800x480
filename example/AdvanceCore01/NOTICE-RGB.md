# RGB driver attribution

StableRgbDriver.c derives from components/esp_lcd/rgb/esp_lcd_panel_rgb.c
in Espressif ESP-IDF commit 87912cd291 (the SDK bundled with Arduino ESP32 3.3.7).
esp_lcd_common.h and rgb_lcd_rotation_sw.h come from the same commit.

Upstream: https://github.com/espressif/esp-idf/tree/87912cd291/components/esp_lcd

Copyright notices and SPDX identifiers remain in the source files. These files
are distributed under Apache License 2.0; see LICENSE-ESP-IDF.txt.

Local modifications: disable CONFIG_LCD_RGB_RESTART_IN_VSYNC in this translation
unit and prefix exported RGB functions with advance_ to isolate the driver from
the installed SDK. Board.h supplies indexed 4-bit frames through the bounce-buffer
callback and expands them using a lookup table in internal RAM.
