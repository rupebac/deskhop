/*
 * This file is part of DeskHop (https://github.com/hrvach/deskhop).
 *
 * Live telemetry and host cursor hints. Used by the web config page to show and
 * calibrate screen transitions, and by a future host companion app.
 * The wire format is documented in docs/host-protocol.md.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define HOST_API_VERSION 4

/* TELEMETRY_SUB_MSG data[0] flags */
#define TELEMETRY_SUB_STREAM  0x01 // Stream telemetry to the requesting host
#define TELEMETRY_SUB_DRY_RUN 0x02 // Decide switches but don't perform them (extends, never shortens)
#define TELEMETRY_SUB_RELEASE 0x04 // Explicitly end dry run now (a page leaving calibration)

/* TELEMETRY_MSG data[0] kinds */
enum telemetry_kind_e {
    TELEMETRY_MOTION = 1, // data[1] seq, data16[1] dy, data32[1] dx (scaled units, summed)
    TELEMETRY_EDGE   = 2, // data[1] flags, data16[1] est_x, data16[2] push, data16[3] pressure
    TELEMETRY_EVENT  = 3, // data[1] event, data[2] detail, data[3] active output, data16[2] est_x, data16[3] value
    TELEMETRY_SPEED  = 4, // data[1] seq, data16[1..3] dx split over slow/mid/fast speed (int16), gaming mode only
    TELEMETRY_POSITION = 5, // data[1] active output, data16[1] x, data16[2] y (estimate in gaming mode, else pointer)
};

/* TELEMETRY_EDGE flags */
#define TELEMETRY_EDGE_GAMING       0x01
#define TELEMETRY_EDGE_ENABLED      0x02
#define TELEMETRY_EDGE_CALIBRATING  0x04
#define TELEMETRY_EDGE_IN_ZONE      0x08
#define TELEMETRY_EDGE_COOLDOWN     0x10
#define TELEMETRY_EDGE_BUTTONS      0x20
#define TELEMETRY_EDGE_HOST_FRESH   0x40
#define TELEMETRY_EDGE_DRY_RUN      0x80

/* TELEMETRY_EVENT events */
enum telemetry_event_e {
    TELEMETRY_EV_WOULD_SWITCH = 1, // Dry run: detail = gaming_edge_fire_e, value = direction
    TELEMETRY_EV_SWITCHED     = 2, // detail = gaming_edge_fire_e (0 = hotkey/other), value = direction
    TELEMETRY_EV_CAL_DONE     = 3, // value = new scale_q8 (0 = failed), detail = output
};

/* HOST_CURSOR_MSG: data16[0] x, data16[1] y, data[4] flags, data[5] output (set by firmware),
   data[6] source (set by firmware), data[7] time to live in 10 ms units (0 = default) */
#define HOST_CURSOR_X_VALID  0x01 // x is the real cursor position, 0..32767 across the screen
#define HOST_CURSOR_AT_EDGE  0x02 // Cursor sits on the edge facing the other PC
#define HOST_CURSOR_CAPTURED 0x04 // A game/app captured or hid the cursor
#define HOST_CURSOR_Y_VALID  0x08 // y is the real cursor height, 0..32767 (used for the arrival height)
#define HOST_CURSOR_DEFAULT_TTL_MS 250

#define PACKET_SOURCE_USB  0
#define PACKET_SOURCE_UART 1

/* Lease times and hint fields are written by USB handlers on core 0 and read on core 1 (mouse,
   UART), and 64-bit values tear on the M0+. Access them only through telemetry.c, which locks. */
typedef struct {
    uint64_t local_until_us;      // Stream to our own host until
    uint64_t remote_until_us;     // Stream to the other board until
    uint64_t dry_local_until_us;  // Our host asked for dry run until (each requester has its own,
    uint64_t dry_remote_until_us; // so two pages on two PCs don't cancel each other)
    uint64_t last_motion_us;
    uint64_t last_edge_us;
    int32_t motion_dx;
    int32_t motion_dy;
    float motion_speed[3]; // motion_dx split by gaming_edge_speed_weights()
    uint8_t motion_seq;
    bool edge_pending;     // Core 0 asks core 1 to emit an immediate EDGE/POSITION confirmation
} telemetry_t;

typedef struct {
    uint64_t until_us;    // Hint is fresh until
    uint32_t anchor_seq;  // Bumped when a new x arrives, applied on the mouse core
    uint32_t applied_seq;
    int16_t x;
    int16_t y;
    uint8_t flags;
    uint8_t output;
} host_hint_t;
