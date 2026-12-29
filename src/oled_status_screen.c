/*
 * Copyright (c) 2026 KeebNERD Hub Contributors
 * SPDX-License-Identifier: MIT
 *
 * Custom ZMK OLED status screen (128x32 SSD1306) that always renders the true
 * active BLE profile index from zmk_ble_active_profile_index(), both when
 * disconnected/advertising and when USB is attached.
 */

#include <stdio.h>
#include <string.h>

#include <lvgl.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <zmk/ble.h>
#include <zmk/display.h>
#include <zmk/display/status_screen.h>
#include <zmk/display/widgets/battery_status.h>
#include <zmk/display/widgets/layer_status.h>
#if IS_ENABLED(CONFIG_ZMK_WIDGET_WPM_STATUS)
#include <zmk/display/widgets/wpm_status.h>
#endif
#include <zmk/endpoints.h>
#include <zmk/event_manager.h>
#include <zmk/events/ble_active_profile_changed.h>
#include <zmk/events/endpoint_changed.h>
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
#include <zmk/events/usb_conn_state_changed.h>
#endif
#include <zmk/usb.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#if IS_ENABLED(CONFIG_ZMK_WIDGET_BATTERY_STATUS)
static struct zmk_widget_battery_status battery_status_widget;
#endif

#if IS_ENABLED(CONFIG_ZMK_WIDGET_LAYER_STATUS)
static struct zmk_widget_layer_status layer_status_widget;
#endif

#if IS_ENABLED(CONFIG_ZMK_WIDGET_WPM_STATUS)
static struct zmk_widget_wpm_status wpm_status_widget;
#endif

static lv_obj_t *output_label = NULL;

struct oled_output_state {
    enum zmk_transport selected_transport;
    enum zmk_transport preferred_transport;
    int active_profile_index;
    bool active_profile_connected;
    bool active_profile_bonded;
};

static struct oled_output_state get_oled_output_state(const zmk_event_t *_eh) {
    ARG_UNUSED(_eh);
    struct oled_output_state state = {0};

#ifdef ZMK_ENDPOINT_NONE_COUNT
    state.selected_transport = zmk_endpoint_get_selected().transport;
    state.preferred_transport = zmk_endpoint_get_preferred_transport();
#else
    state.selected_transport = zmk_endpoints_selected().transport;
    state.preferred_transport = state.selected_transport;
#endif

#if IS_ENABLED(CONFIG_ZMK_BLE)
    state.active_profile_index = zmk_ble_active_profile_index();
    state.active_profile_connected = zmk_ble_active_profile_is_connected();
    state.active_profile_bonded = !zmk_ble_active_profile_is_open();
#endif

    return state;
}

static void render_oled_output_label(struct oled_output_state state) {
    if (!output_label) {
        return;
    }

    char text[24] = {0};
    int profile_num = (state.active_profile_index >= 0) ? (state.active_profile_index + 1) : 1;
    enum zmk_transport transport = state.selected_transport;

#ifdef ZMK_ENDPOINT_NONE_COUNT
    bool connected = (transport != ZMK_TRANSPORT_NONE);
    if (!connected) {
        transport = state.preferred_transport;
    }
#else
    bool connected = true;
#if IS_ENABLED(CONFIG_ZMK_USB)
    if (transport == ZMK_TRANSPORT_USB && !zmk_usb_is_hid_ready()) {
        connected = false;
    }
#endif
#endif

    switch (transport) {
    case ZMK_TRANSPORT_USB:
#if IS_ENABLED(CONFIG_ZMK_BLE)
        if (!connected) {
            snprintf(text, sizeof(text), LV_SYMBOL_USB " " LV_SYMBOL_CLOSE " BT%d", profile_num);
        } else if (state.active_profile_connected) {
            snprintf(text, sizeof(text), LV_SYMBOL_USB " BT%d*", profile_num);
        } else {
            snprintf(text, sizeof(text), LV_SYMBOL_USB " BT%d", profile_num);
        }
#else
        snprintf(text, sizeof(text), connected ? LV_SYMBOL_USB : LV_SYMBOL_USB " " LV_SYMBOL_CLOSE);
#endif
        break;

    case ZMK_TRANSPORT_BLE:
        if (state.active_profile_bonded) {
            if (state.active_profile_connected) {
                snprintf(text, sizeof(text), LV_SYMBOL_WIFI " %d " LV_SYMBOL_OK, profile_num);
            } else {
                snprintf(text, sizeof(text), LV_SYMBOL_WIFI " %d " LV_SYMBOL_CLOSE, profile_num);
            }
        } else {
            snprintf(text, sizeof(text), LV_SYMBOL_WIFI " %d " LV_SYMBOL_SETTINGS, profile_num);
        }
        break;

    default:
        snprintf(text, sizeof(text), LV_SYMBOL_CLOSE " BT%d", profile_num);
        break;
    }

    lv_label_set_text(output_label, text);
}

static void oled_output_update_cb(struct oled_output_state state) {
    render_oled_output_label(state);
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_oled_output_status, struct oled_output_state,
                            oled_output_update_cb, get_oled_output_state)
ZMK_SUBSCRIPTION(widget_oled_output_status, zmk_endpoint_changed);
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
ZMK_SUBSCRIPTION(widget_oled_output_status, zmk_usb_conn_state_changed);
#endif
#if IS_ENABLED(CONFIG_ZMK_BLE)
ZMK_SUBSCRIPTION(widget_oled_output_status, zmk_ble_active_profile_changed);
#endif

lv_obj_t *zmk_display_status_screen(void) {
    lv_obj_t *screen = lv_obj_create(NULL);

#if IS_ENABLED(CONFIG_ZMK_WIDGET_BATTERY_STATUS)
    zmk_widget_battery_status_init(&battery_status_widget, screen);
    lv_obj_align(zmk_widget_battery_status_obj(&battery_status_widget), LV_ALIGN_TOP_RIGHT, 0, 0);
#endif

    output_label = lv_label_create(screen);
    lv_obj_set_style_text_font(output_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_align(output_label, LV_ALIGN_TOP_LEFT, 0, 0);
    widget_oled_output_status_init();

#if IS_ENABLED(CONFIG_ZMK_WIDGET_LAYER_STATUS)
    zmk_widget_layer_status_init(&layer_status_widget, screen);
    lv_obj_set_style_text_font(zmk_widget_layer_status_obj(&layer_status_widget),
                               lv_theme_get_font_small(screen), LV_PART_MAIN);
    lv_obj_align(zmk_widget_layer_status_obj(&layer_status_widget), LV_ALIGN_BOTTOM_LEFT, 0, 0);
#endif

#if IS_ENABLED(CONFIG_ZMK_WIDGET_WPM_STATUS)
    zmk_widget_wpm_status_init(&wpm_status_widget, screen);
    lv_obj_align(zmk_widget_wpm_status_obj(&wpm_status_widget), LV_ALIGN_BOTTOM_RIGHT, 0, 0);
#endif

    return screen;
}
