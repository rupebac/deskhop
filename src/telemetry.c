/*
 * This file is part of DeskHop (https://github.com/hrvach/deskhop).
 *
 * Live telemetry towards the config page / companion app, and cursor hints coming back from them.
 * The board that processes the mouse produces telemetry. It goes to our own host over the vendor
 * HID interface, and over UART to the other board when the page/app is connected there.
 */

#include "main.h"

#define TELEMETRY_MOTION_PERIOD_US 5000
#define TELEMETRY_EDGE_PERIOD_US   20000
#define TELEMETRY_MAX_LEASE_MS     5000

static uint16_t saturate_u16(float value) {
    if (value <= 0)
        return 0;
    return value >= UINT16_MAX ? UINT16_MAX : (uint16_t)value;
}

bool telemetry_streaming(device_t *state, uint64_t now_us) {
    return now_us < state->telemetry.local_until_us || now_us < state->telemetry.remote_until_us;
}

bool telemetry_dry_run(device_t *state, uint64_t now_us) {
    return now_us < state->telemetry.dry_run_until_us;
}

static void telemetry_send(device_t *state, uart_packet_t *packet, uint64_t now_us) {
    packet->type = TELEMETRY_MSG;

    if (now_us < state->telemetry.local_until_us)
        queue_cfg_packet(packet, state);

    if (now_us < state->telemetry.remote_until_us)
        queue_packet(packet->data, TELEMETRY_MSG, PACKET_DATA_LENGTH);
}

/* Fill a gaming_edge_host_t from the latest hint, if it is fresh and about the active output */
void host_hint_get(device_t *state, uint64_t now_us, gaming_edge_host_t *host) {
    host_hint_t *hint = &state->host_hint;

    host->fresh    = now_us < hint->until_us && hint->output == state->active_output;
    host->at_edge  = hint->flags & HOST_CURSOR_AT_EDGE;
    host->captured = hint->flags & HOST_CURSOR_CAPTURED;
}

/* Called on the mouse core: snap the estimate to the last position the host reported */
void host_hint_apply_anchor(device_t *state, uint64_t now_us) {
    host_hint_t *hint = &state->host_hint;

    if (hint->applied_seq == hint->anchor_seq)
        return;

    hint->applied_seq = hint->anchor_seq;

    if (now_us < hint->until_us && hint->output == state->active_output && (hint->flags & HOST_CURSOR_X_VALID))
        gaming_edge_anchor(&state->gaming_edge, hint->x);
}

static uint8_t edge_flags(device_t *state, uint64_t now_us) {
    gaming_edge_host_t host;
    host_hint_get(state, now_us, &host);

    return (state->gaming_mode ? TELEMETRY_EDGE_GAMING : 0)
         | (state->config.gaming_edge_enabled ? TELEMETRY_EDGE_ENABLED : 0)
         | (gaming_edge_calibrating(&state->gaming_edge, now_us) ? TELEMETRY_EDGE_CALIBRATING : 0)
         | (state->gaming_edge.in_zone ? TELEMETRY_EDGE_IN_ZONE : 0)
         | (now_us < state->gaming_edge.cooldown_until_us ? TELEMETRY_EDGE_COOLDOWN : 0)
         | (state->mouse_buttons ? TELEMETRY_EDGE_BUTTONS : 0)
         | (host.fresh ? TELEMETRY_EDGE_HOST_FRESH : 0)
         | (telemetry_dry_run(state, now_us) ? TELEMETRY_EDGE_DRY_RUN : 0);
}

static void send_edge(device_t *state, uint64_t now_us) {
    gaming_edge_state_t *edge = &state->gaming_edge;
    uart_packet_t packet = {.data = {TELEMETRY_EDGE, edge_flags(state, now_us)}};

    /* In absolute mode the pointer position is exact, report that instead of the estimate */
    packet.data16[1] = state->gaming_mode ? edge->est_x : state->pointer_x;
    packet.data16[2] = saturate_u16(edge->push);
    packet.data16[3] = saturate_u16(edge->pressure);

    state->telemetry.last_edge_us = now_us;
    telemetry_send(state, &packet, now_us);
}

static void send_motion(device_t *state, uint64_t now_us) {
    telemetry_t *t = &state->telemetry;
    uart_packet_t packet = {.data = {TELEMETRY_MOTION, t->motion_seq++}};

    packet.data16[1] = (uint16_t)(int16_t)(t->motion_dy > INT16_MAX   ? INT16_MAX
                                           : t->motion_dy < INT16_MIN ? INT16_MIN
                                                                      : t->motion_dy);
    packet.data32[1] = (uint32_t)t->motion_dx;

    t->motion_dx = 0;
    t->motion_dy = 0;
    t->last_motion_us = now_us;
    telemetry_send(state, &packet, now_us);
}

/* Account for one processed mouse report (scaled, accelerated offsets) */
void telemetry_mouse(device_t *state, int32_t dx, int32_t dy, uint64_t now_us) {
    telemetry_t *t = &state->telemetry;

    if (!telemetry_streaming(state, now_us))
        return;

    t->motion_dx += dx;
    t->motion_dy += dy;

    if (now_us - t->last_motion_us >= TELEMETRY_MOTION_PERIOD_US)
        send_motion(state, now_us);

    if (now_us - t->last_edge_us >= TELEMETRY_EDGE_PERIOD_US)
        send_edge(state, now_us);
}

#define TELEMETRY_WOULD_SWITCH_GAP_US 100000

void telemetry_event(device_t *state, uint8_t event, uint8_t detail, uint16_t value) {
    static uint64_t last_would_switch_us;
    uint64_t now_us = time_us_64();

    if (!telemetry_streaming(state, now_us))
        return;

    /* In absolute mode every report pushing past the edge "would switch", don't flood the host */
    if (event == TELEMETRY_EV_WOULD_SWITCH) {
        if (now_us - last_would_switch_us < TELEMETRY_WOULD_SWITCH_GAP_US)
            return;
        last_would_switch_us = now_us;
    }

    /* Flush pending motion first so the page sees movement and events in order */
    if (state->telemetry.motion_dx || state->telemetry.motion_dy)
        send_motion(state, now_us);

    uart_packet_t packet = {.data = {TELEMETRY_EVENT, event, detail, state->active_output}};
    packet.data16[2] = state->gaming_mode ? state->gaming_edge.est_x : state->pointer_x;
    packet.data16[3] = value;
    telemetry_send(state, &packet, now_us);
}

/* ==================================================== *
 * Message handlers
 * ==================================================== */

/* data[0] = flags, data[1] = source (stamped by firmware), data16[1] = lease in ms */
void handle_telemetry_sub_msg(uart_packet_t *packet, device_t *state) {
    telemetry_t *t = &state->telemetry;
    uint8_t flags  = packet->data[0];
    uint8_t source = packet->data[1];
    uint32_t lease = packet->data16[1];

    if (lease > TELEMETRY_MAX_LEASE_MS)
        lease = TELEMETRY_MAX_LEASE_MS;

    uint64_t now_us = time_us_64();
    uint64_t until  = now_us + (uint64_t)lease * 1000;
    uint64_t stream = (flags & TELEMETRY_SUB_STREAM) ? until : now_us;

    /* A new stream must not start with motion left over from an old one */
    if (!telemetry_streaming(state, now_us)) {
        t->motion_dx = 0;
        t->motion_dy = 0;
    }

    if (source == PACKET_SOURCE_USB) {
        t->local_until_us = stream;

        /* The mouse may be on the other board, ask it to stream to us */
        packet->data[1] = PACKET_SOURCE_UART;
        queue_packet(packet->data, TELEMETRY_SUB_MSG, PACKET_DATA_LENGTH);
    } else {
        t->remote_until_us = stream;
    }

    t->dry_run_until_us = (flags & TELEMETRY_SUB_DRY_RUN) ? until : now_us;
}

/* Telemetry produced by the other board, pass it on to our host if it asked for it */
void handle_telemetry_msg(uart_packet_t *packet, device_t *state) {
    if (time_us_64() < state->telemetry.local_until_us)
        queue_cfg_packet(packet, state);
}

void handle_host_cursor_msg(uart_packet_t *packet, device_t *state) {
    host_hint_t *hint = &state->host_hint;
    uint32_t ttl_ms   = packet->data[7] ? packet->data[7] * 10 : HOST_CURSOR_DEFAULT_TTL_MS;

    hint->x      = packet->data16[0];
    hint->flags  = packet->data[4];
    hint->output = packet->data[5];
    hint->until_us = time_us_64() + (uint64_t)ttl_ms * 1000;

    if (hint->flags & HOST_CURSOR_X_VALID)
        hint->anchor_seq++;

    /* The board processing the mouse needs this too */
    if (packet->data[6] == PACKET_SOURCE_USB) {
        packet->data[6] = PACKET_SOURCE_UART;
        queue_packet(packet->data, HOST_CURSOR_MSG, PACKET_DATA_LENGTH);
    }
}
