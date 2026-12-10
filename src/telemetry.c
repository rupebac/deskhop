/*
 * This file is part of DeskHop (https://github.com/hrvach/deskhop).
 *
 * Live telemetry towards the config page / companion app, and cursor hints coming back from them.
 * The board that processes the mouse produces telemetry. It goes to our own host over the vendor
 * HID interface, and over UART to the other board when the page/app is connected there.
 */

#include "main.h"
#include <math.h>

#define TELEMETRY_MOTION_PERIOD_US 5000
#define TELEMETRY_EDGE_PERIOD_US   20000
#define TELEMETRY_MAX_LEASE_MS     5000

static uint16_t saturate_u16(float value) {
    if (value <= 0)
        return 0;
    return value >= UINT16_MAX ? UINT16_MAX : (uint16_t)value;
}

/* USB handlers run on core 0, mouse processing and UART on core 1. Everything in
   state->telemetry and state->host_hint is touched under this lock. */
static critical_section_t telemetry_lock;

void telemetry_init(void) {
    critical_section_init(&telemetry_lock);
}

typedef struct {
    bool local, remote, dry;
} leases_t;

static leases_t get_leases(device_t *state, uint64_t now_us) {
    telemetry_t *t = &state->telemetry;

    critical_section_enter_blocking(&telemetry_lock);
    leases_t leases = {
        .local  = now_us < t->local_until_us,
        .remote = now_us < t->remote_until_us,
        .dry    = now_us < t->dry_local_until_us || now_us < t->dry_remote_until_us,
    };
    critical_section_exit(&telemetry_lock);
    return leases;
}

bool telemetry_streaming(device_t *state, uint64_t now_us) {
    leases_t leases = get_leases(state, now_us);
    return leases.local || leases.remote;
}

bool telemetry_dry_run(device_t *state, uint64_t now_us) {
    return get_leases(state, now_us).dry;
}

static void telemetry_send(device_t *state, uart_packet_t *packet, uint64_t now_us) {
    leases_t leases = get_leases(state, now_us);
    packet->type = TELEMETRY_MSG;

    /* Config replies come first: telemetry never fills the vendor queue past half */
    if (leases.local && queue_get_level(&state->vendor_queue_out) < VENDOR_QUEUE_LENGTH / 2)
        queue_cfg_packet(packet, state);

    if (leases.remote)
        queue_packet(packet->data, TELEMETRY_MSG, PACKET_DATA_LENGTH);
}

/* Copy the latest hint if it is fresh and about the given output */
static bool fresh_hint(device_t *state, uint64_t now_us, uint8_t output, host_hint_t *copy) {
    critical_section_enter_blocking(&telemetry_lock);
    *copy = state->host_hint;
    critical_section_exit(&telemetry_lock);

    return now_us < copy->until_us && copy->output == output;
}

/* Fill a gaming_edge_host_t from the latest hint, if it is fresh and about the active output */
void host_hint_get(device_t *state, uint64_t now_us, gaming_edge_host_t *host) {
    host_hint_t hint;

    host->fresh    = fresh_hint(state, now_us, state->active_output, &hint);
    host->at_edge  = hint.flags & HOST_CURSOR_AT_EDGE;
    host->captured = hint.flags & HOST_CURSOR_CAPTURED;
}

/* The real cursor height the host reported for this output, if fresh */
bool host_hint_y(device_t *state, uint64_t now_us, uint8_t output, int16_t *y) {
    host_hint_t hint;

    if (!fresh_hint(state, now_us, output, &hint) || !(hint.flags & HOST_CURSOR_Y_VALID))
        return false;

    *y = hint.y < MIN_SCREEN_COORD ? MIN_SCREEN_COORD : hint.y > MAX_SCREEN_COORD ? MAX_SCREEN_COORD : hint.y;
    return true;
}

/* Called on the mouse core: snap the estimate to the last position the host reported */
void host_hint_apply_anchor(device_t *state, uint64_t now_us) {
    host_hint_t hint;
    bool fresh = fresh_hint(state, now_us, state->active_output, &hint);

    if (hint.applied_seq == hint.anchor_seq)
        return;

    critical_section_enter_blocking(&telemetry_lock);
    state->host_hint.applied_seq = hint.anchor_seq;
    critical_section_exit(&telemetry_lock);

    if (fresh && (hint.flags & HOST_CURSOR_X_VALID))
        gaming_edge_anchor(&state->gaming_edge, hint.x);
    if (fresh && (hint.flags & HOST_CURSOR_Y_VALID))
        gaming_edge_anchor_y(&state->gaming_edge, hint.y);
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

    /* Both coordinates, for lining up screen heights from the config page */
    uart_packet_t position = {.data = {TELEMETRY_POSITION, state->active_output}};
    position.data16[1] = state->gaming_mode ? edge->est_x : state->pointer_x;
    position.data16[2] = state->gaming_mode ? edge->est_y : state->pointer_y;
    telemetry_send(state, &position, now_us);
}

static int16_t clamp_i16(float value) {
    return value > INT16_MAX ? INT16_MAX : value < INT16_MIN ? INT16_MIN : (int16_t)lroundf(value);
}

static void send_motion(device_t *state, uint64_t now_us) {
    telemetry_t *t = &state->telemetry;

    critical_section_enter_blocking(&telemetry_lock);
    int32_t dx = t->motion_dx, dy = t->motion_dy;
    float speed[3] = {t->motion_speed[0], t->motion_speed[1], t->motion_speed[2]};
    t->motion_dx = 0;
    t->motion_dy = 0;
    t->motion_speed[0] = t->motion_speed[1] = t->motion_speed[2] = 0;
    critical_section_exit(&telemetry_lock);

    t->last_motion_us = now_us;
    if (!dx && !dy)
        return;

    /* The same movement split by speed, exactly as the estimate weighted it, so the config page
       can fit the slow/mid/fast scale curve */
    if (state->gaming_mode) {
        uart_packet_t split = {.data = {TELEMETRY_SPEED, t->motion_seq}};
        for (int k = 0; k < 3; k++)
            split.data16[1 + k] = (uint16_t)clamp_i16(speed[k]);
        telemetry_send(state, &split, now_us);
    }

    uart_packet_t packet = {.data = {TELEMETRY_MOTION, t->motion_seq++}};
    packet.data16[1] = (uint16_t)(int16_t)(dy > INT16_MAX ? INT16_MAX : dy < INT16_MIN ? INT16_MIN : dy);
    packet.data32[1] = (uint32_t)dx;
    telemetry_send(state, &packet, now_us);
}

/* Account for one processed mouse report, in the units the edge estimate integrates */
void telemetry_mouse(device_t *state, int32_t dx, int32_t dy, uint64_t now_us) {
    telemetry_t *t = &state->telemetry;

    if (!telemetry_streaming(state, now_us))
        return;

    const float *w = state->gaming_edge.speed_weights;
    critical_section_enter_blocking(&telemetry_lock);
    t->motion_dx += dx;
    t->motion_dy += dy;
    for (int k = 0; k < 3; k++)
        t->motion_speed[k] += dx * w[k];
    /* The speed split travels as int16: flush well before any part can clip */
    bool near_limit = abs(t->motion_dx) > 20000 || fabsf(t->motion_speed[0]) > 20000 ||
                      fabsf(t->motion_speed[1]) > 20000 || fabsf(t->motion_speed[2]) > 20000;
    critical_section_exit(&telemetry_lock);

    if (near_limit || now_us - t->last_motion_us >= TELEMETRY_MOTION_PERIOD_US)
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
    /* Several pages may subscribe through the same board (two tabs, an app): a renewal without dry
       run must not cancel another one's pause. Dry run only extends, and ends on its lease or an
       explicit release. */
    bool dry_on = flags & TELEMETRY_SUB_DRY_RUN, dry_off = flags & TELEMETRY_SUB_RELEASE;
    bool confirm_edge = state->local_mouse && (flags & (TELEMETRY_SUB_DRY_RUN | TELEMETRY_SUB_RELEASE));

    critical_section_enter_blocking(&telemetry_lock);
    bool was_streaming = now_us < t->local_until_us || now_us < t->remote_until_us;
    /* A new stream must not start with motion left over from an old one */
    if (!was_streaming) {
        t->motion_dx = 0;
        t->motion_dy = 0;
        t->motion_speed[0] = t->motion_speed[1] = t->motion_speed[2] = 0;
    }
    uint64_t *dry_until = source == PACKET_SOURCE_USB ? &t->dry_local_until_us : &t->dry_remote_until_us;
    if (source == PACKET_SOURCE_USB)
        t->local_until_us = stream > t->local_until_us || !(flags & TELEMETRY_SUB_STREAM) ? stream : t->local_until_us;
    else
        t->remote_until_us = stream > t->remote_until_us || !(flags & TELEMETRY_SUB_STREAM) ? stream : t->remote_until_us;

    if (dry_on && until > *dry_until)
        *dry_until = until;
    else if (dry_off)
        *dry_until = now_us;

    /* Confirm the new state (e.g. the pause) right away from core 1, which owns gaming_edge. */
    if (confirm_edge)
        t->edge_pending = true;
    critical_section_exit(&telemetry_lock);

    /* The mouse may be on the other board, ask it to stream to us */
    if (source == PACKET_SOURCE_USB) {
        packet->data[1] = PACKET_SOURCE_UART;
        queue_packet(packet->data, TELEMETRY_SUB_MSG, PACKET_DATA_LENGTH);
    }
}

/* Core 1 task: emit an immediate edge/position confirmation requested by a subscription update */
void telemetry_task(device_t *state) {
    telemetry_t *t = &state->telemetry;

    critical_section_enter_blocking(&telemetry_lock);
    bool pending = t->edge_pending;
    t->edge_pending = false;
    critical_section_exit(&telemetry_lock);

    if (pending)
        send_edge(state, time_us_64());
}

/* Telemetry produced by the other board, pass it on to our host if it asked for it */
void handle_telemetry_msg(uart_packet_t *packet, device_t *state) {
    uint64_t now_us = time_us_64();

    if (get_leases(state, now_us).local && queue_get_level(&state->vendor_queue_out) < VENDOR_QUEUE_LENGTH / 2)
        queue_cfg_packet(packet, state);
}

void handle_host_cursor_msg(uart_packet_t *packet, device_t *state) {
    host_hint_t *hint = &state->host_hint;
    uint32_t ttl_ms   = packet->data[7] ? packet->data[7] * 10 : HOST_CURSOR_DEFAULT_TTL_MS;
    uint64_t until    = time_us_64() + (uint64_t)ttl_ms * 1000;

    critical_section_enter_blocking(&telemetry_lock);
    hint->x        = packet->data16[0];
    hint->y        = packet->data16[1];
    hint->flags    = packet->data[4];
    hint->output   = packet->data[5];
    hint->until_us = until;
    if (hint->flags & HOST_CURSOR_X_VALID)
        hint->anchor_seq++;
    critical_section_exit(&telemetry_lock);

    /* The board processing the mouse needs this too */
    if (packet->data[6] == PACKET_SOURCE_USB) {
        packet->data[6] = PACKET_SOURCE_UART;
        queue_packet(packet->data, HOST_CURSOR_MSG, PACKET_DATA_LENGTH);
    }
}
