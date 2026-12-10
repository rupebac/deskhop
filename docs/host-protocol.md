# Host protocol (config page and companion app)

DeskHop exposes a vendor HID interface in normal mode: VID `0x1209`, PID `0xC000`, interface 2,
usage page `0xFF00`, usage `0x10`, report ID `6`. Config mode uses VID/PID `0x2E8A:0x107C` with the
same interface. Any program on the host can open it without drivers (WebHID in Chromium, hidapi,
IOHIDManager on macOS, `/dev/hidraw*` on Linux with a udev `uaccess` rule).

Host protocol version: read API field 89 (currently `4`: SPEED and POSITION telemetry, dry run release flag).

## Framing

Every report, in both directions, is 12 bytes after the report ID:

| Byte | Meaning |
|------|---------|
| 0, 1 | `0xAA 0x55` |
| 2 | packet type |
| 3..10 | 8 data bytes (`data[0..7]`), little-endian fields |
| 11 | checksum: XOR of bytes 3..10 |

Hosts may only send the types DeskHop accepts over USB: `FLASH_LED (9)`, `WIPE_CONFIG (10)`,
`SAVE_CONFIG (18)`, `REBOOT (19)`, `GET_VAL (20)`, `SET_VAL (21)`, `GET_ALL_VALS (22)`, `PROXY (23)`,
`TELEMETRY_SUB (27)` and `HOST_CURSOR (29)`. Anything else, or a bad checksum, is dropped.

Each board is connected to its own PC: board A to output A's PC, board B to output B's PC. A host
talks to its own board; DeskHop relays to the other board over its internal serial link where needed.

## Settings: GET_VAL / SET_VAL / SAVE_CONFIG

`data[0]` is the field index (see `api_field_map` in `src/protocol.c`), the value follows from
`data[1]`, little-endian. `GET_VAL` answers with a `GET_VAL` report carrying the value. `SET_VAL`
changes the running config immediately; `SAVE_CONFIG` writes it to flash. To change both boards,
send the same packet wrapped in `PROXY` (`data[0]` = inner type, then the inner data) and then
unwrapped, like the config page does.

Live state for discovery (read-only):

| Index | Field |
|-------|-------|
| 86 | output this PC is (0 = A, 1 = B) |
| 87 | active output |
| 88 | gaming mode (0/1) |
| 89 | host protocol version |

## TELEMETRY_SUB (27): subscribe to the live stream

| Data | Meaning |
|------|---------|
| `data[0]` | flags: `0x01` stream telemetry, `0x02` dry run (decide switches, don't switch), `0x04` release dry run now |
| `data[1]` | ignored, stamped by the firmware |
| `data16[1]` (bytes 2..3) | lease in ms, max 5000 |

The subscription expires after the lease; renew it about every second. Flags `0` stop streaming.
Dry run only ever extends: renewals without `0x02` (another tab, another tool) don't end it. It ends
when its lease runs out or when a requester sends `0x04`, which the config page does when leaving
calibration. The
board processing the mouse produces the stream; if that's the other board, it is relayed.

## TELEMETRY (28): DeskHop to host

`data[0]` selects the kind:

**1, MOTION** (every 5 ms while the mouse moves): `data[1]` sequence, `data16[1]` summed dy (int16),
`data32[1]` summed dx (int32). In gaming mode the units are raw mouse counts x 16, the same ones
the edge estimate integrates (DeskHop's acceleration and speed don't apply, since the host gets raw
counts). In absolute mode they are DeskHop's scaled, accelerated offsets. Summing dx over a wall-to-wall sweep gives the units per screen
width, from which Position Scale = 32767 * 256 / units.

**2, EDGE** (every 20 ms while the mouse moves): `data[1]` flags, `data16[1]` cursor estimate
0..32767 (exact pointer in absolute mode), `data16[2]` push (anywhere-on-screen gesture),
`data16[3]` pressure (push inside the edge zone). Flags: `0x01` gaming mode, `0x02` edge switching
enabled, `0x04` calibrating, `0x08` in edge zone, `0x10` switch cooldown, `0x20` mouse button held,
`0x40` fresh host hint, `0x80` dry run.

**4, SPEED** (gaming mode, right before each MOTION): `data[1]` sequence, `data16[1..3]` the same dx
split over the slow / medium / fast scale points (int16 each), with the weights the estimate used
for each report. The estimate's scale is a curve through three speeds (1, 4 and 16 counts per ms,
interpolated in log speed), fields 26/30/31 (output A) and 56/60/61 (output B): medium, slow, fast;
slow/fast `0` mean "same as medium". Fitting the curve so every sweep sums to 32767 models the
host's pointer acceleration.

**5, POSITION** (with each EDGE): `data[1]` active output, `data16[1]` x, `data16[2]` y, 0..32767.
DeskHop's estimate in gaming mode (y follows the calibrated scale times the screen's width/height),
the exact pointer in absolute mode.

**3, EVENT**: `data[1]` event, `data[2]` detail, `data[3]` active output, `data16[2]` estimate,
`data16[3]` value.

| Event | Detail | Value |
|-------|--------|-------|
| 1 would switch (dry run) | rule: 0 other, 1 gesture, 2 edge assist, 3 host hint | direction (1 left, 2 right) |
| 2 switched | rule, 0 for hotkey | direction |
| 3 calibration hotkey finished | output | new scale, 0 = failed |

## HOST_CURSOR (29): host hints, for the companion app

The companion app on the active PC reports what it knows about the real cursor:

| Data | Meaning |
|------|---------|
| `data16[0]` | x, 0..32767 across the screen that holds the shared edge |
| `data16[1]` | y, 0..32767 across the same screen |
| `data[4]` | flags: `0x01` x valid, `0x02` cursor is on the edge facing the other PC, `0x04` cursor captured or hidden by a game/app, `0x08` y valid |
| `data[5]`, `data[6]` | ignored, stamped by the firmware (output, origin) |
| `data[7]` | time to live in 10 ms units, `0` = 250 ms |

Send it on every cursor move (up to ~60 Hz) and as a heartbeat (~10 Hz) while the cursor is on
this PC. Stop when the cursor leaves; the hint expires on its own.

While a hint is fresh and belongs to the active output:

- `x` re-anchors DeskHop's estimate.
- `y` (with `0x08`) sets the height used when switching away: the cursor arrives on the other PC at
  that height, and "Cursor Park Position: Previous" parks it there.
- The small edge push (`Push Required in Edge Zone`) switches only while the host says the cursor is
  at the edge. The host decides where the edge is, so multi-monitor layouts work.
- The anywhere-on-screen gesture is off: no false switches mid-screen.
- A captured cursor never switches (fullscreen games, pointer lock).

When the hint expires (app closed, cursor on the other PC), DeskHop falls back to its estimate and
the gesture.

The config page's "Act as companion" mode implements exactly this from a full-screen browser
window, which is handy for testing the protocol before writing a native app.
