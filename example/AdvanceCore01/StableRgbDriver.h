#pragma once
#include <esp_lcd_panel_rgb.h>

#ifdef __cplusplus
extern "C" {
#endif
esp_err_t advance_esp_lcd_new_rgb_panel(const esp_lcd_rgb_panel_config_t *, esp_lcd_panel_handle_t *);
esp_err_t advance_esp_lcd_rgb_panel_register_event_callbacks(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_callbacks_t *, void *);
esp_err_t advance_esp_lcd_rgb_panel_get_frame_buffer(esp_lcd_panel_handle_t, uint32_t, void **, ...);
esp_err_t advance_esp_lcd_rgb_panel_set_pclk(esp_lcd_panel_handle_t, uint32_t);
esp_err_t advance_esp_lcd_rgb_panel_restart(esp_lcd_panel_handle_t);
#ifdef __cplusplus
}
#endif
