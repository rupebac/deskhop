/*
 * This file is part of DeskHop (https://github.com/hrvach/deskhop).
 * Copyright (c) 2025 Hrvoje Cavrak
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3.
 *
 * See the file LICENSE for the full license text.
 */
#include "main.h"

const field_map_t api_field_map[] = {
/* Index, Rdonly, Type, Len, Offset in struct */
    { 0,  true,  UINT8,  1, offsetof(device_t, active_output) },
    { 1,  true,  INT16,  2, offsetof(device_t, pointer_x) },
    { 2,  true,  INT16,  2, offsetof(device_t, pointer_y) },
    { 3,  true,  INT16,  2, offsetof(device_t, mouse_buttons) },

    /* Output A */
    { 10, false, UINT32, 4, offsetof(device_t, config.output[0].number) },
    { 11, false, UINT32, 4, offsetof(device_t, config.output[0].screen_count) },
    { 12, false, INT32,  4, offsetof(device_t, config.output[0].speed_x) },
    { 13, false, INT32,  4, offsetof(device_t, config.output[0].speed_y) },
    { 14, false, INT32,  4, offsetof(device_t, config.output[0].border.top) },
    { 15, false, INT32,  4, offsetof(device_t, config.output[0].border.bottom) },
    { 16, false, UINT8,  1, offsetof(device_t, config.output[0].os) },
    { 17, false, UINT8,  1, offsetof(device_t, config.output[0].pos) },
    { 18, false, UINT8,  1, offsetof(device_t, config.output[0].mouse_park_pos) },
    { 19, false, UINT8,  1, offsetof(device_t, config.output[0].screensaver.mode) },
    { 20, false, UINT8,  1, offsetof(device_t, config.output[0].screensaver.only_if_inactive) },

    /* A packet carries 8 data bytes and data[0] is the field index, so only 7 bytes of these
       64-bit values fit. Clamp to 7 (still ~2 years in microseconds); 8 would overflow the payload. */
    { 21, false, UINT64, 7, offsetof(device_t, config.output[0].screensaver.idle_time_us) },
    { 22, false, UINT64, 7, offsetof(device_t, config.output[0].screensaver.max_time_us) },

    /* Gaming edge settings for Output A */
    { 23, false, UINT32, 4, offsetof(device_t, config.output[0].gaming_edge_threshold) },
    { 24, false, UINT32, 4, offsetof(device_t, config.output[0].gaming_edge_window_ms) },
    { 25, false, UINT32, 4, offsetof(device_t, config.output[0].gaming_edge_max_vertical) },
    { 26, false, UINT16, 2, offsetof(device_t, config.output[0].gaming_edge_scale_q8) },
    { 27, false, UINT16, 2, offsetof(device_t, config.output[0].gaming_edge_zone) },
    { 28, false, UINT16, 2, offsetof(device_t, config.output[0].gaming_edge_push) },
    { 29, false, UINT8 , 1, offsetof(device_t, config.output[0].gaming_edge_assist) },
    { 30, false, UINT16, 2, offsetof(device_t, config.output[0].gaming_edge_scale_slow_q8) },
    { 32, false, UINT16, 2, offsetof(device_t, config.gaming_edge_aspect_q8[0]) },
    { 31, false, UINT16, 2, offsetof(device_t, config.output[0].gaming_edge_scale_fast_q8) },

    /* Output B */
    { 40, false, UINT32, 4, offsetof(device_t, config.output[1].number) },
    { 41, false, UINT32, 4, offsetof(device_t, config.output[1].screen_count) },
    { 42, false, INT32,  4, offsetof(device_t, config.output[1].speed_x) },
    { 43, false, INT32,  4, offsetof(device_t, config.output[1].speed_y) },
    { 44, false, INT32,  4, offsetof(device_t, config.output[1].border.top) },
    { 45, false, INT32,  4, offsetof(device_t, config.output[1].border.bottom) },
    { 46, false, UINT8,  1, offsetof(device_t, config.output[1].os) },
    { 47, false, UINT8,  1, offsetof(device_t, config.output[1].pos) },
    { 48, false, UINT8,  1, offsetof(device_t, config.output[1].mouse_park_pos) },
    { 49, false, UINT8,  1, offsetof(device_t, config.output[1].screensaver.mode) },
    { 50, false, UINT8,  1, offsetof(device_t, config.output[1].screensaver.only_if_inactive) },
    /* Same 7-byte clamp as output A */
    { 51, false, UINT64, 7, offsetof(device_t, config.output[1].screensaver.idle_time_us) },
    { 52, false, UINT64, 7, offsetof(device_t, config.output[1].screensaver.max_time_us) },

    /* Gaming edge settings for Output B */
    { 53, false, UINT32, 4, offsetof(device_t, config.output[1].gaming_edge_threshold) },
    { 54, false, UINT32, 4, offsetof(device_t, config.output[1].gaming_edge_window_ms) },
    { 55, false, UINT32, 4, offsetof(device_t, config.output[1].gaming_edge_max_vertical) },
    { 56, false, UINT16, 2, offsetof(device_t, config.output[1].gaming_edge_scale_q8) },
    { 57, false, UINT16, 2, offsetof(device_t, config.output[1].gaming_edge_zone) },
    { 58, false, UINT16, 2, offsetof(device_t, config.output[1].gaming_edge_push) },
    { 59, false, UINT8 , 1, offsetof(device_t, config.output[1].gaming_edge_assist) },
    { 60, false, UINT16, 2, offsetof(device_t, config.output[1].gaming_edge_scale_slow_q8) },
    { 62, false, UINT16, 2, offsetof(device_t, config.gaming_edge_aspect_q8[1]) },
    { 61, false, UINT16, 2, offsetof(device_t, config.output[1].gaming_edge_scale_fast_q8) },

    /* Common config */
    { 70, false, UINT32, 4, offsetof(device_t, config.version) },
    { 71, false, UINT8,  1, offsetof(device_t, config.force_mouse_boot_mode) },
    { 72, false, UINT8,  1, offsetof(device_t, config.force_kbd_boot_protocol) },
    { 73, false, UINT8,  1, offsetof(device_t, config.kbd_led_as_indicator) },
    { 74, false, UINT8,  1, offsetof(device_t, config.hotkey_toggle) },
    { 75, false, UINT8,  1, offsetof(device_t, config.enable_acceleration) },
    { 76, false, UINT8,  1, offsetof(device_t, config.enforce_ports) },
    { 77, false, UINT16, 2, offsetof(device_t, config.jump_threshold) },
    { 83, false, UINT8,  1, offsetof(device_t, config.gaming_mode_on_boot) },
    { 84, false, UINT8,  1, offsetof(device_t, config.gaming_edge_enabled) },
    { 85, false, UINT8,  1, offsetof(device_t, config.gaming_entry_sync) },

    /* Live state for the config page / companion app (not part of the saved config) */
    { 86, true,  UINT8,  1, offsetof(device_t, board_role) },
    { 87, true,  UINT8,  1, offsetof(device_t, active_output) },
    { 88, true,  UINT8,  1, offsetof(device_t, gaming_mode) },
    { 89, true,  UINT8,  1, offsetof(device_t, host_api_version) },

    /* Firmware */
    { 78, true,  UINT16, 2, offsetof(device_t, _running_fw.version) },
    { 79, true,  UINT32, 4, offsetof(device_t, _running_fw.checksum) },

    { 80, true,  UINT8,  1, offsetof(device_t, keyboard_connected) },
    { 81, true,  UINT8,  1, offsetof(device_t, switch_lock) },
    { 82, true,  UINT8,  1, offsetof(device_t, relative_mouse) },
};

const field_map_t* get_field_map_entry(uint32_t index) {
    for (unsigned int i = 0; i < ARRAY_SIZE(api_field_map); i++) {
        if (api_field_map[i].idx == index) {
            return &api_field_map[i];
        }
    }

    return NULL;
}


const field_map_t* get_field_map_index(uint32_t index) {
    /* Clamp potential overflows to last element. */
    if (index >= ARRAY_SIZE(api_field_map))
        index = ARRAY_SIZE(api_field_map) - 1;

    return &api_field_map[index];
}

size_t get_field_map_length(void) {
    return ARRAY_SIZE(api_field_map);
}

void _queue_packet(uint8_t *payload, device_t *state, uint8_t type, uint8_t len, uint8_t id, uint8_t inst) {
    hid_generic_pkt_t generic_packet = {
        .instance = inst,
        .report_id = id,
        .type = type,
        .len = len,
    };

    memcpy(generic_packet.data, payload, len);

    if (inst != ITF_NUM_HID_VENDOR) {
        queue_try_add(&state->hid_queue_out, &generic_packet);
        return;
    }

    /* Nobody may be reading the vendor interface; keep the newest replies and telemetry */
    if (!queue_try_add(&state->vendor_queue_out, &generic_packet)) {
        hid_generic_pkt_t oldest;
        queue_try_remove(&state->vendor_queue_out, &oldest);
        queue_try_add(&state->vendor_queue_out, &generic_packet);
    }
}

void queue_cfg_packet(uart_packet_t *packet, device_t *state) {
    uint8_t raw_packet[RAW_PACKET_LENGTH];
    write_raw_packet(raw_packet, packet);
    _queue_packet(raw_packet, state, 0, RAW_PACKET_LENGTH, REPORT_ID_VENDOR, ITF_NUM_HID_VENDOR);
}

void queue_cc_packet(uint8_t *payload, device_t *state) {
    _queue_packet(payload, state, 1, CONSUMER_CONTROL_LENGTH, REPORT_ID_CONSUMER, ITF_NUM_HID);
}

void queue_system_packet(uint8_t *payload, device_t *state) {
    _queue_packet(payload, state, 2, SYSTEM_CONTROL_LENGTH, REPORT_ID_SYSTEM, ITF_NUM_HID);
}
