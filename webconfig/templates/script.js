const mgmtReportId = 6;
var device;

const packetType = {
  keyboardReportMsg: 1, mouseReportMsg: 2, outputSelectMsg: 3, firmwareUpgradeMsg: 4, switchLockMsg: 7,
  syncBordersMsg: 8, flashLedMsg: 9, wipeConfigMsg: 10, readConfigMsg: 16, writeConfigMsg: 17, saveConfigMsg: 18,
  rebootMsg: 19, getValMsg: 20, setValMsg: 21, getValAllMsg: 22, proxyPacketMsg: 23,
  telemetrySubMsg: 27, telemetryMsg: 28, hostCursorMsg: 29
};

function calcChecksum(report) {
  let checksum = 0;
  for (let i = 3; i < 11; i++)
    checksum ^= report[i];

  return checksum;
}

/* Live view sends hints and lease renewals while the user edits fields, keep reports in order */
var sendChain = Promise.resolve();

/* Resolves to true only if every report was sent */
function sendReport(type, payload = [], sendBoth = false) {
  const result = sendChain.then(async () => {
    if (!device || !device.opened)
      return false;

    /* First send this one, if the first one gets e.g. rebooted */
    if (sendBoth) {
      var reportProxy = makeReport(type, payload, true);
      await device.sendReport(mgmtReportId, reportProxy);
    }

    var report = makeReport(type, payload, false);
    await device.sendReport(mgmtReportId, report);
    return true;
  }).catch(error => {
    console.warn('sendReport failed', error);
    return false;
  });

  sendChain = result;
  return result;
}

function makeReport(type, payload, proxy=false) {
  var dataOffset = proxy ? 4 : 3;
  report = new Uint8Array([0xaa, 0x55, type, ...new Array(9).fill(0)]);

  if (proxy)
    report = new Uint8Array([0xaa, 0x55, packetType.proxyPacketMsg, type, ...new Array(7).fill(0), type]);

  if (payload) {
    report.set([...payload], dataOffset);
    report[report.length - 1] = calcChecksum(report);
  }
  return report;
}

function packValue(element, key, dataType, buffer) {
  const dataOffset = 1;
  var buffer = new ArrayBuffer(8);
  var view = new DataView(buffer);

  const methods = {
    "uint32": view.setUint32,
    "uint64": view.setUint32, /* Yes, I know. :-| */
    "int32": view.setInt32,
    "uint16": view.setUint16,
    "uint8": view.setUint8,
    "int16": view.setInt16,
    "int8": view.setInt8
  };

  if (dataType in methods) {
    const method = methods[dataType];
    if (element.type === 'checkbox')
      view.setUint8(dataOffset, element.checked ? 1 : 0, true);
    else
      method.call(view, dataOffset, element.value, true);
  }

  view.setUint8(0, key);
  return new Uint8Array(buffer);
}

window.addEventListener('load', function () {
  if (!("hid" in navigator)) {
    document.getElementById('warning').style.display = 'block';
  }

  this.document.getElementById('menu-buttons').addEventListener('click', function (event) {
    window[event.target.dataset.handler]();
  })
});

document.getElementById('submitButton').addEventListener('click', async () => { await saveHandler(); });

async function connectHandler() {
  if (device && device.opened)
    return;

  var devices = await navigator.hid.requestDevice({
    filters: [
      /* Normal mode: the config interface is always available, no reboot needed */
      { vendorId: 0x1209, productId: 0xc000, usagePage: 0xff00, usage: 0x10 },
      /* Config mode (the one serving this page from its disk) */
      { vendorId: 0x2e8a, productId: 0x107c, usagePage: 0xff00, usage: 0x10 },
    ]
  });

  if (!devices.length)
    return;

  device = devices[0];
  await device.open();
  device.addEventListener('inputreport', handleInputReport);
  document.querySelectorAll('.online').forEach(element => { element.style.opacity = 1.0; });
  await sendReport(packetType.getValAllMsg);
}

async function blinkHandler() {
  await sendReport(packetType.flashLedMsg, []);
}

async function blinkBothHandler() {
  await sendReport(packetType.flashLedMsg, [], true);
}

function getValue(element) {
  if (element.type === 'checkbox')
    return element.checked ? 1 : 0;
  else
    return element.value;
}

function setValue(element, value) {
  element.setAttribute('fetched-value', value);

  if (element.type === 'checkbox')
    element.checked = value;
  else
    element.value = value;
    element.dispatchEvent(new Event('input', { bubbles: true }));
}


function updateElement(key, event) {
  var dataOffset = 4;
  /* Range fields have a readonly number box and the .api slider with the same key, update the slider */
  var element = document.querySelector(`.api[data-key="${key}"]`) || document.querySelector(`[data-key="${key}"]`);

  if (!element)
    return;

  const methods = {
    "uint32": event.data.getUint32,
    "uint64": event.data.getUint32, /* Yes, I know. :-| */
    "int32": event.data.getInt32,
    "uint16": event.data.getUint16,
    "uint8": event.data.getUint8,
    "int16": event.data.getInt16,
    "int8": event.data.getInt8
  };

  dataType = element.getAttribute('data-type');

  if (dataType in methods) {
    var value = methods[dataType].call(event.data, dataOffset, true);
    setValue(element, value);

    if (element.hasAttribute('data-hex'))
      setValue(element, parseInt(value).toString(16));

    if (element.hasAttribute('data-fw-ver')) {
      /* u16 version = major * 1000 + minor + 100; */
      const major = Math.floor((value - 100) / 1000);
      const minor = (value - 100) % 1000;
      setValue(element, `v${major}.${minor}`);
    }
  }
}

async function readHandler() {
  /* Connecting reads everything already */
  if (!device || !device.opened) {
    await connectHandler();
    return;
  }

  await sendReport(packetType.getValAllMsg);
}

async function handleInputReport(event) {
  var data = new Uint8Array(event.data.buffer);

  if (data[2] === packetType.telemetryMsg) {
    trHandleTelemetry(event.data);
    return;
  }

  var key = data[3];
  updateElement(key, event);
}

const configModeProductId = 0x107c;

async function rebootHandler() {
  if (!device || !device.opened)
    return;

  /* Config mode has to reboot to get back to normal; in normal mode we just let go */
  if (device.productId === configModeProductId) {
    await sendReport(packetType.rebootMsg);
    return;
  }

  /* Stop live view first, so no lease or dry run outlives the page and nothing polls a closed device */
  await trStopLive();

  device.removeEventListener('inputreport', handleInputReport);
  await device.close();
  document.querySelectorAll('.online').forEach(element => { element.style.opacity = ''; });
}


/* Marks a field whose value on the boards is unknown after a failed write */
const unknownValue = '\u0000unknown';

async function valueChangedHandler(element) {
  var key = element.getAttribute('data-key');
  var dataType = element.getAttribute('data-type');

  var origValue = element.getAttribute('fetched-value');
  var newValue = getValue(element);

  /* Nothing to send for a field that is still empty (not read from DeskHop yet) */
  if (newValue === '')
    return true;

  if (origValue != newValue) {
    uintBuffer = packValue(element, key, dataType);

    /* Send to both devices */
    const sent = await sendReport(packetType.setValMsg, uintBuffer, true);

    /* Only a value that reached DeskHop counts as current. After a failure we don't know which
       board got it (the proxy goes first), so any later value, even the old one, is resent. */
    if (!sent) {
      element.setAttribute('fetched-value', unknownValue);
      element.classList.add('unsaved');
      alert('Could not send this change to DeskHop. Check the connection, then change the field or click Save to retry.');
      return false;
    }

    element.setAttribute('fetched-value', newValue);
    element.classList.remove('unsaved');
  }
  return true;
}

async function saveHandler() {
  const elements = document.querySelectorAll('.api');

  if (!device || !device.opened)
    return;

  for (const element of elements) {
    var origValue = element.getAttribute('fetched-value')

    if (element.hasAttribute('readonly'))
      continue;

    /* Never write fields that weren't read from DeskHop yet, they'd overwrite real settings */
    if (!element.hasAttribute('fetched-value'))
      continue;

    if (origValue != getValue(element) && !(await valueChangedHandler(element)))
      return;
  }
  if (!(await sendReport(packetType.saveConfigMsg, [], true)))
    alert('Could not save to DeskHop. Check the connection and click Save again.');
}

async function wipeConfigHandler() {
  await sendReport(packetType.wipeConfigMsg, [], true);
}


/* ==================================================== *
 * Screen transitions: live view, calibration, companion
 * Wire format: docs/host-protocol.md
 * ==================================================== */

const MAX_COORD = 32767;
const TR = {
  live: false,
  timer: null,
  edge: null,            // Last TELEMETRY_EDGE
  real: null,            // Real cursor x in DeskHop units (full screen only)
  realY: null,           // Real cursor y in DeskHop units
  wall: null,            // 'L', 'R' or null, where the real cursor sits
  stroke: null,          // Sweep in progress {from, dx, t0}
  sweeps: [],            // Completed sweeps {units, ms}
  drift: [],             // |estimate - facing edge| when the real cursor hits the facing wall
  ahead: [],             // How far the real cursor still was from the facing wall when the estimate entered the zone
  lastMove: 0,
  lastHint: 0,
};
const SUB_STREAM = 0x01, SUB_DRY_RUN = 0x02, SUB_RELEASE = 0x04;
const HINT_X_VALID = 0x01, HINT_AT_EDGE = 0x02, HINT_Y_VALID = 0x08;
const FIRE_NAMES = ['other', 'gesture', 'edge assist', 'host hint'];

/* NaN until the value was read from DeskHop (Number('') would be 0, i.e. output A) */
function apiValue(key) {
  const element = document.querySelector(`.api[data-key="${key}"]`) || document.querySelector(`[data-key="${key}"]`);
  if (!element || element.value === '' || !element.hasAttribute('fetched-value'))
    return NaN;
  return Number(element.value);
}

/* Our own output (the PC this page runs on) and its settings */
function trRole() { return apiValue(86); }
function trKey(offset) { return (trRole() === 1 ? 40 : 10) + offset; }
function trParams() {
  return {
    pos: apiValue(trKey(7)),           /* 1 = left, 2 = right */
    threshold: apiValue(trKey(13)),
    scale: apiValue(trKey(16)),
    slow: apiValue(trKey(20)),
    fast: apiValue(trKey(21)),
    zone: apiValue(trKey(17)),
    push: apiValue(trKey(18)),
  };
}
/* The wall facing the other PC: a left output faces right */
function trFacingWall() { return trParams().pos === 1 ? 'R' : 'L'; }

/* The full screen calibration pauses switching on its own (sweeps hit the facing wall), unless the
   page acts as companion, whose whole point is testing real switches */
function trCalibrating() {
  return document.fullscreenElement === document.getElementById('tr-overlay') &&
         !document.getElementById('tr-companion').checked;
}

async function trSubscribe() {
  const dry = TR.live && (document.getElementById('tr-dry').checked || trCalibrating());
  let flags = (TR.live ? SUB_STREAM : 0) | (dry ? SUB_DRY_RUN : 0);

  /* Dry run only extends on DeskHop (other tabs can't cancel it), so end ours explicitly */
  if (!dry && TR.dryRequested)
    flags |= SUB_RELEASE;
  TR.dryRequested = dry;
  const lease = 2500;
  await sendReport(packetType.telemetrySubMsg, [flags, 0, lease & 0xff, lease >> 8]);
}

async function trStopLive() {
  if (!TR.live)
    return;

  TR.live = false;
  clearInterval(TR.timer);
  document.getElementById('tr-live').checked = false;
  document.getElementById('tr-dry').checked = false;
  await trSubscribe();
}

async function trToggleLive() {
  TR.live = document.getElementById('tr-live').checked;
  clearInterval(TR.timer);

  if (TR.live) {
    if (!device || !device.opened)
      await connectHandler();
    TR.timer = setInterval(trTick, 1000);
  }
  await trSubscribe();
}

/* Renew the lease, and keep companion hints alive while the cursor is on this PC */
async function trTick() {
  await trSubscribe();
  await sendReport(packetType.getValMsg, [87]);  /* active output */
  await sendReport(packetType.getValMsg, [88]);  /* gaming mode */
}

function trHandleTelemetry(view) {
  const kind = view.getUint8(3);

  if (kind === 1) {  /* MOTION */
    const dx = view.getInt32(7, true);
    if (TR.stroke)
      TR.stroke.dx += dx;
  } else if (kind === 5) {  /* POSITION */
    TR.pos = {active: view.getUint8(4), x: view.getUint16(5, true), y: view.getUint16(7, true)};
    trAlignUpdate();
  } else if (kind === 4) {  /* SPEED: the same dx split over slow / mid / fast */
    if (TR.stroke)
      for (let k = 0; k < 3; k++)
        TR.stroke.split[k] += view.getInt16(5 + 2 * k, true);
  } else if (kind === 2) {  /* EDGE */
    const wasInZone = TR.edge && (TR.edge.flags & 0x08);
    TR.edge = {
      flags: view.getUint8(4),
      est: view.getUint16(5, true),
      push: view.getUint16(7, true),
      pressure: view.getUint16(9, true),
    };
    trTrackAhead(wasInZone);
    trRender();
    trWizPressure();
    trPauseConfirm();
  } else if (kind === 3) {  /* EVENT */
    trEvent(view.getUint8(4), view.getUint8(5), view.getUint8(6), view.getUint16(7, true), view.getUint16(9, true));
  }
}

function trEvent(event, detail, active, est, value) {
  /* After a switch the cursor isn't where the page last saw it */
  if (event === 2) {
    TR.wall = null;
    TR.stroke = null;
  }

  /* The calibration hotkey saved a new scale on both boards, show it */
  if (event === 3 && value) {
    const element = document.querySelector(`.api[data-key="${(detail === 1 ? 40 : 10) + 16}"]`);
    if (element)
      setValue(element, value);
  }

  if (event === 1)
    trWizSwitchDetected();

  const dir = value === 1 ? 'left' : value === 2 ? 'right' : '';
  const text = {
    1: `would switch ${dir} (${FIRE_NAMES[detail] || detail})`,
    2: `switched ${dir} (${FIRE_NAMES[detail] || detail}), now on ${active ? 'B' : 'A'}`,
    3: value ? `calibration hotkey: scale ${value} for output ${detail ? 'B' : 'A'}` : 'calibration hotkey failed',
  }[event] || `event ${event}`;

  const list = document.getElementById('tr-events');
  const item = document.createElement('li');
  item.textContent = `${new Date().toLocaleTimeString()}  ${text}  (estimate ${est})`;
  list.prepend(item);
  while (list.children.length > 12)
    list.lastChild.remove();
}

function pct(x) { return `${Math.max(0, Math.min(100, x / MAX_COORD * 100))}%`; }

function trMeter(id, value, limit) {
  const bar = document.getElementById(id);
  const ratio = limit > 0 ? value / limit : 0;
  bar.style.width = `${Math.min(100, ratio * 100)}%`;
  bar.classList.toggle('full', ratio >= 1);
  document.getElementById(`${id}-num`).textContent = `${value} / ${limit}`;
}

function trRender() {
  const p = trParams();
  const e = TR.edge;
  const facingRight = trFacingWall() === 'R';

  const zone = document.getElementById('tr-zone');
  const zoneWidth = isNaN(p.zone) ? 0 : p.zone;
  zone.style.width = pct(zoneWidth);
  zone.style.left = facingRight ? pct(MAX_COORD - zoneWidth) : '0%';

  const real = document.getElementById('tr-real');
  real.style.display = TR.real === null ? 'none' : 'block';
  if (TR.real !== null)
    real.style.left = pct(TR.real);

  if (!e)
    return;

  document.getElementById('tr-est').style.left = pct(e.est);
  trMeter('tr-push', e.push, p.threshold);
  trMeter('tr-pressure', e.pressure, p.push);

  const f = e.flags;
  const on = (bit, name) => (f & bit ? name : null);
  const flags = [on(0x01, 'gaming'), on(0x02, 'edge switching'), on(0x04, 'calibrating'), on(0x08, 'IN ZONE'),
                 on(0x10, 'cooldown'), on(0x20, 'button held'), on(0x40, 'host hint'), on(0x80, 'dry run')]
                .filter(Boolean).join(', ');
  const role = trRole();
  document.getElementById('tr-status').textContent =
    `This PC: ${isNaN(role) ? '?' : role ? 'B' : 'A'} · active: ${apiValue(87) ? 'B' : 'A'} · ` +
    `estimate ${e.est} · ${flags || 'no flags'}` +
    ((f & 0x02) ? '' : ' · edge switching is OFF in Common Config');
}

/* ---------- Full screen: real cursor, sweeps, companion hints ---------- */

/* On Linux the calibration needs the display layout. Chrome asks for that permission once, and a
   prompt shown in full screen would close the calibration, so ask before going full screen. */
async function trDisplayPermission() {
  if (!/Linux/i.test(navigator.userAgent) || !('getScreenDetails' in window))
    return true;
  try {
    const status = await navigator.permissions.query({name: 'window-management'});
    if (status.state === 'granted')
      return true;
  } catch (error) { /* older Chrome: just ask */ }

  try {
    await window.getScreenDetails();
  } catch (error) {
    console.warn('Display layout permission denied, calibrating against this screen only', error);
  }
  return false;  /* a prompt used up the click, Chrome may refuse full screen now */
}

async function trFullscreen(mode = 'calibrate') {
  const grantedBefore = await trDisplayPermission();

  if (!TR.live) {
    document.getElementById('tr-live').checked = true;
    await trToggleLive();
  }
  TR.mode = mode;
  const overlay = document.getElementById('tr-overlay');
  overlay.style.display = 'flex';
  await overlay.requestFullscreen().catch(() => {
    overlay.style.display = '';
    if (!grantedBefore)
      alert('Display access is set up. Click the button again to start.');
  });
}

/* Show what DeskHop itself reports, so a pause that didn't reach the board is visible at once */
function trPauseConfirm() {
  const banner = document.getElementById('tr-overlay-paused');
  if (!document.fullscreenElement || !TR.edge)
    return;

  const paused = (TR.edge.flags & 0x80) !== 0;
  if (trCalibrating()) {
    banner.textContent = paused ? 'DeskHop confirms: switching to the other PC is paused while this screen is open.'
                                : 'Switching is NOT paused on DeskHop yet. Avoid pushing into the edge facing the other PC.';
    banner.className = paused ? 'tr-wiz-paused ok' : 'tr-wiz-paused bad';
  }
}

/* Entering or leaving the calibration screen changes whether switching is paused */
async function trCalibrationModeChanged() {
  TR.desk = document.fullscreenElement ? await trDesktop() : null;
  const paused = trCalibrating();
  if (paused && !TR.wiz && !TR.align)
    TR.mode === 'align' ? trAlignStart() : trWizStart();
  if (!paused)
    trWizStop();
  const banner = document.getElementById('tr-overlay-paused');
  banner.textContent = paused
    ? 'Pausing switching to the other PC...'
    : 'Act as companion is on: switching is live, push into the facing wall to test it.';
  banner.className = paused ? 'tr-wiz-paused' : 'tr-wiz-paused bad';
  if (TR.live)
    await trSubscribe();
}

/* Fractional display scaling can stop the cursor a pixel short of the last column */
const WALL_MARGIN_PX = 2;

/* On multi-monitor Linux DeskHop's coordinates span the whole desktop. A monitor edge is only a
   wall where it is also the desktop's edge; elsewhere the cursor moves on to the next monitor. */
function trDesk() {
  return TR.desk || {width: window.innerWidth, height: window.innerHeight, screenWidth: window.innerWidth,
                     screenHeight: window.innerHeight, offsetX: 0, offsetY: 0};
}

function trWallAt(clientX) {
  const d = trDesk();
  if (clientX <= WALL_MARGIN_PX - 1 && d.offsetX === 0)
    return 'L';
  if (clientX >= window.innerWidth - WALL_MARGIN_PX && d.offsetX + d.screenWidth >= d.width)
    return 'R';
  return null;
}

function trOnMove(event) {
  if (document.fullscreenElement !== document.getElementById('tr-overlay'))
    return;

  /* In the same 0..32767 space as DeskHop's estimate: the whole desktop on multi-monitor Linux */
  const d = trDesk();
  const width = Math.max(1, d.width - 1), height = Math.max(1, d.height - 1);
  TR.real = Math.round(Math.max(0, Math.min(1, (d.offsetX + event.clientX) / width)) * MAX_COORD);
  TR.realY = Math.round(Math.max(0, Math.min(1, (d.offsetY + event.clientY) / height)) * MAX_COORD);
  TR.lastMove = performance.now();

  const wall = trWallAt(event.clientX);
  if (wall !== TR.wall)
    trWallChange(TR.wall, wall);
  TR.wall = wall;

  trSendHint(false);
  trRender();
  trWizUpdate();
}

function trWallChange(from, to) {
  /* Sweeps only mean something in gaming mode, where the estimate is used */
  if (!TR.edge || !(TR.edge.flags & 0x01)) {
    TR.stroke = null;
    return;
  }

  /* Leaving a wall starts a sweep */
  if (from && !to)
    TR.stroke = {from, dx: 0, split: [0, 0, 0], t0: performance.now()};

  if (!to)
    return;

  /* Arriving at the opposite wall completes it */
  if (TR.stroke && to !== TR.stroke.from) {
    const sign = to === 'R' ? 1 : -1;
    const units = TR.stroke.dx * sign;
    if (units > 0)
      TR.sweeps.push({units, ms: Math.round(performance.now() - TR.stroke.t0),
                      split: TR.stroke.split.map(v => v * sign)});
  }
  TR.stroke = null;

  /* How far off was the estimate when the real cursor hit the facing wall? */
  if (to === trFacingWall() && TR.edge && !document.getElementById('tr-companion').checked) {
    const edgeValue = to === 'R' ? MAX_COORD : 0;
    TR.drift.push(Math.abs(edgeValue - TR.edge.est));
  }
  trShowCalibration();
}

/* The estimate running ahead of the real cursor is what causes early switches mid-screen:
   record how far from the facing wall the real cursor was when the estimate entered the zone. */
function trTrackAhead(wasInZone) {
  const inZone = TR.edge.flags & 0x08;
  if (!inZone || wasInZone || TR.real === null || (TR.edge.flags & 0x40))
    return;

  const distance = trFacingWall() === 'R' ? MAX_COORD - TR.real : TR.real;
  const zone = trParams().zone;
  if (distance > zone) {
    TR.ahead.push(distance - zone);
    trShowCalibration();
  }
}

function median(values) {
  const sorted = [...values].sort((a, b) => a - b);
  return sorted[Math.floor(sorted.length / 2)];
}

function percentile(values, p) {
  const sorted = [...values].sort((a, b) => a - b);
  return sorted[Math.min(sorted.length - 1, Math.floor(sorted.length * p))];
}

function clampScale(v) { return Math.max(32, Math.min(4096, Math.round(v))); }
function spreadOf(widths) { return Math.round((Math.max(...widths) / Math.min(...widths) - 1) * 100); }

/* Solve a 3x3 linear system (Gaussian elimination with pivoting) */
function solve3(M, r) {
  const A = M.map((row, i) => [...row, r[i]]);
  for (let c = 0; c < 3; c++) {
    const p = [c, c + 1, c + 2].filter(i => i < 3).reduce((a, b) => Math.abs(A[b][c]) > Math.abs(A[a][c]) ? b : a);
    [A[c], A[p]] = [A[p], A[c]];
    if (Math.abs(A[c][c]) < 1e-12)
      return null;
    for (let i = 0; i < 3; i++) {
      if (i === c) continue;
      const f = A[i][c] / A[c][c];
      for (let j = c; j < 4; j++)
        A[i][j] -= f * A[c][j];
    }
  }
  return A.map((row, i) => row[3] / row[i]);
}

/* Fit the slow / mid / fast scale so every sweep, at whatever speed, adds up to one screen width.
   Each sweep's movement comes already split by speed, exactly as DeskHop weights it. A mild
   smoothness term keeps the curve sane where a speed wasn't used much. */
function trFitCurve() {
  const rows = TR.sweeps.filter(s => s.split && s.split.some(v => v)).map(s => s.split.map(v => v / 256));
  if (rows.length < 4)
    return null;

  const M = [[0, 0, 0], [0, 0, 0], [0, 0, 0]], r = [0, 0, 0];
  for (const a of rows)
    for (let i = 0; i < 3; i++) {
      r[i] += a[i] * MAX_COORD;
      for (let j = 0; j < 3; j++)
        M[i][j] += a[i] * a[j];
    }

  const lambda = 0.02 * (M[0][0] + M[1][1] + M[2][2]) / 3;
  const L = [[1, -1, 0], [-1, 2, -1], [0, -1, 1]];
  for (let i = 0; i < 3; i++)
    for (let j = 0; j < 3; j++)
      M[i][j] += lambda * L[i][j];

  const g = solve3(M, r);
  if (!g || g.some(v => !isFinite(v) || v <= 0))
    return null;

  const [slow, mid, fast] = g.map(clampScale);
  const widths = rows.map(a => a[0] * slow + a[1] * mid + a[2] * fast);
  /* Real pointer acceleration never decreases with speed: keep slow <= mid <= fast */
  const monoSlow = Math.min(slow, mid), monoFast = Math.max(fast, mid);
  const monoWidths = rows.map(a => a[0] * monoSlow + a[1] * mid + a[2] * monoFast);
  return {slow: monoSlow, mid, fast: monoFast, spread: spreadOf(monoWidths)};
}

function trSuggestion() {
  const result = {};
  if (TR.sweeps.length >= 2) {
    const units = median(TR.sweeps.map(s => s.units));
    result.scale = clampScale(MAX_COORD * 256 / units);
    result.flatSpread = spreadOf(TR.sweeps.map(s => s.units));
    result.curve = trFitCurve();

    /* A flat OS (no acceleration) or a curve that barely helps: keep one clean scale, so noise
       in the sweeps doesn't turn into a wobbly curve */
    if (result.curve && (result.flatSpread <= 6 || result.flatSpread - result.curve.spread < 3))
      result.curve = null;
  }
  /* The push at the edge counts movement past DeskHop's estimated edge. When the estimate runs
     ahead, that starts before the real cursor arrives, so the push must cover how far ahead it
     typically was, converted to movement units at medium speed. */
  const mid = (result.curve && result.curve.mid) || result.scale || trParams().scale;
  if (TR.ahead.length >= 2 && mid > 0) {
    const aheadUnits = TR.ahead.map(a => a * 256 / mid);
    result.push = Math.max(2000, Math.min(16000, Math.ceil(percentile(aheadUnits, 0.75) * 1.2 / 100) * 100));
  } else if (TR.sweeps.length >= 2) {
    result.push = 2000;
  }
  return result;
}

function trShowCalibration() {
  const lines = [];
  TR.sweeps.slice(-8).forEach((s, i) => lines.push(`sweep ${i + 1}: ${s.units} units in ${s.ms} ms`));

  const s = trSuggestion();
  const p = trParams();
  if (TR.sweeps.length) {
    const units = TR.sweeps.map(x => x.units);
    const spread = Math.round((Math.max(...units) / Math.min(...units) - 1) * 100);
    lines.push(`median ${median(units)} units per screen width, spread ${spread}% between fast and slow sweeps`);
  }
  if (s.curve) {
    lines.push(`speed-aware scale: slow ${s.curve.slow}, medium ${s.curve.mid}, fast ${s.curve.fast} ` +
               `(now ${p.slow || p.scale} / ${p.scale} / ${p.fast || p.scale})`);
    lines.push(`error between sweeps: ${s.flatSpread}% with one scale, ${s.curve.spread}% with the speed-aware one`);
  } else if (s.scale) {
    lines.push(`suggested Position Scale: ${s.scale} (now ${p.scale})`);
  }
  if (TR.drift.length)
    lines.push(`estimate error at the facing wall: median ${median(TR.drift)}, worst ${Math.max(...TR.drift)} (${TR.drift.length} hits)`);
  if (TR.ahead.length)
    lines.push(`estimate reached the edge early ${TR.ahead.length}x (worst ${Math.max(...TR.ahead)} before the cursor)`);
  if (s.push)
    lines.push(`suggested Push Required at the edge: ${s.push} (now ${p.push}), so it never switches before the cursor arrives`);
  if (s.push && p.zone > 0)
    lines.push(`Edge Zone Width goes back to 0 (now ${p.zone}): a zone counts travel before the edge`);
  if (!lines.length)
    lines.push('No sweeps yet.');

  const text = lines.join('\n');
  document.getElementById('tr-cal').textContent = text;
  document.getElementById('tr-overlay-cal').textContent = text;
}

function trResetCalibration() {
  TR.sweeps = [];
  TR.drift = [];
  TR.ahead = [];
  trShowCalibration();
}

/* The area DeskHop's 0..32767 coordinates cover, in CSS pixels, and this screen's width */
async function trDesktop() {
  const screenWidth = window.innerWidth, screenHeight = window.innerHeight;
  const single = {width: screenWidth, height: screenHeight, screenWidth, screenHeight, offsetX: 0, offsetY: 0};

  if (!/Linux/i.test(navigator.userAgent) || /Android/i.test(navigator.userAgent) || !('getScreenDetails' in window))
    return single;

  try {
    /* Window Management API, Chrome asks once for permission */
    const details = await window.getScreenDetails();
    const screens = details.screens;
    const left = Math.min(...screens.map(s => s.left)), top = Math.min(...screens.map(s => s.top));
    const right = Math.max(...screens.map(s => s.left + s.width)), bottom = Math.max(...screens.map(s => s.top + s.height));
    const current = details.currentScreen;
    return {width: right - left, height: bottom - top, screenWidth: current.width, screenHeight: current.height,
            offsetX: current.left - left, offsetY: current.top - top};
  } catch (error) {
    console.warn('Screen layout not available, using this screen only', error);
    return single;
  }
}

async function trApplyCalibration() {
  if (isNaN(trRole()) || isNaN(trParams().zone)) {
    alert('Read the settings from DeskHop first, so the page knows which output this PC is.');
    return false;
  }

  const s = trSuggestion();
  /* Speed-aware curve when there's enough data, otherwise one scale (and a flat curve) */
  const scales = s.curve ? [[trKey(16), s.curve.mid], [trKey(20), s.curve.slow], [trKey(21), s.curve.fast]]
               : s.scale ? [[trKey(16), s.scale], [trKey(20), 0], [trKey(21), 0]] : [];
  /* DeskHop's coordinates span what an absolute mouse covers on this OS: on Linux (X11) the whole
     desktop with all monitors, on macOS and Windows one screen. The sweeps measured one screen. */
  const desk = TR.desk || await trDesktop();
  const widthFactor = desk.screenWidth / desk.width;  /* < 1 when monitors sit side by side */
  if (widthFactor !== 1)
    for (const entry of scales)
      if (entry[1])
        entry[1] = clampScale(entry[1] * widthFactor);

  /* The desktop's shape turns the horizontal scale into the vertical one (arrival height) */
  const aspect = Math.round(desk.width / desk.height * 256);
  const updates = [...scales, ...(s.push ? [[trKey(18), s.push], [trKey(17), 0]] : []),
                   ...(scales.length && aspect > 0 ? [[trKey(22), aspect]] : [])];

  if (!updates.length) {
    alert('Do at least two full sweeps first (and three hits on the facing wall for the zone).');
    return false;
  }

  for (const [key, value] of updates) {
    const element = document.querySelector(`[data-key="${key}"]`);
    element.value = value;
    if (!(await valueChangedHandler(element)))
      return false;
  }
  if (!(await sendReport(packetType.saveConfigMsg, [], true))) {
    alert('Could not save to DeskHop. Check the connection and try again.');
    return false;
  }

  /* New scale changes the estimate error, measure again */
  TR.drift = [];
  TR.ahead = [];
  trShowCalibration();
  return {scales: scales.map(([, v]) => v), push: s.push};
}

/* Act as a companion app: report the real cursor so DeskHop knows exactly where the edge is */
async function trSendHint(heartbeat) {
  if (!document.getElementById('tr-companion').checked || TR.real === null)
    return;
  if (document.fullscreenElement !== document.getElementById('tr-overlay'))
    return;

  const now = performance.now();
  if (!heartbeat && now - TR.lastHint < 15)
    return;
  /* Only while the cursor is on this PC: recently moved, or parked at the facing wall (pushing into
     a wall fires no mousemove, and that's exactly when DeskHop needs the "at edge" hint) */
  if (now - TR.lastMove > 1000 && TR.wall !== trFacingWall())
    return;
  TR.lastHint = now;

  const flags = HINT_X_VALID | HINT_Y_VALID | (TR.wall === trFacingWall() ? HINT_AT_EDGE : 0);
  const x = TR.real, y = TR.realY;
  const ttl = 25;  /* x 10 ms */
  await sendReport(packetType.hostCursorMsg, [x & 0xff, x >> 8, y & 0xff, y >> 8, flags, 0, 0, ttl]);
}

document.addEventListener('mousemove', trOnMove);
setInterval(() => trSendHint(true), 100);
document.addEventListener('fullscreenchange', () => {
  trCalibrationModeChanged();
  if (!document.fullscreenElement) {
    document.getElementById('tr-overlay').style.display = '';
    TR.real = null;
    TR.realY = null;
    TR.wall = null;
    TR.stroke = null;
    trRender();
  }
});
window.addEventListener('beforeunload', () => {
  if (TR.live) {
    TR.live = false;
    trSubscribe();
  }
});


/* ---------- Guided calibration in full screen ----------
   1 go to the far wall, 2 six sweeps (slow, then normal), 3 touch the facing wall three times,
   4 push like a real switch (dry run reports it), 5 results */

const WIZ_SWEEPS = 8, WIZ_SLOW_SWEEPS = 3, WIZ_NORMAL_SWEEPS = 3, WIZ_FACING_HITS = 3;
const WIZ_TITLES = ['', 'Get ready', 'Sweep across', 'Touch the edge', 'Push to switch', 'Done'];

function trFarWall() { return trFacingWall() === 'R' ? 'L' : 'R'; }
function wallName(wall) { return wall === 'L' ? 'left' : 'right'; }
function el(id) { return document.getElementById(id); }

function trWizStart() {
  TR.align = null;
  TR.mode = 'calibrate';
  el('tr-wiz-align').style.display = 'none';
  trResetCalibration();
  TR.wiz = {step: 1, sweepBase: 0, driftBase: 0, switched: false};
  trWizRender();
}

function trWizHideButtons() {
  for (const id of ['tr-wiz-apply', 'tr-wiz-again', 'tr-wiz-skip', 'tr-wiz-align'])
    el(id).style.display = 'none';
}

function trWizStop() {
  TR.wiz = null;
  TR.align = null;
  trWizHideButtons();
  for (const id of ['tr-wiz-wall', 'tr-ghost'])
    el(id).style.display = 'none';
}

function trWizGo(step) {
  const w = TR.wiz;
  w.step = step;
  w.sweepBase = TR.sweeps.length;
  w.driftBase = TR.drift.length;
  trWizRender();
}

function trWizSkip() {
  if (TR.wiz && TR.wiz.step === 4)
    trWizGo(5);
}

function trWizSwitchDetected() {
  if (TR.wiz && TR.wiz.step === 4) {
    TR.wiz.switched = true;
    trWizGo(5);
  }
}

/* Called on every move and wall change: advance when the user did what the step asks */
function trWizUpdate() {
  const w = TR.wiz;
  if (!w)
    return;

  if (w.step === 1 && TR.wall === trFarWall())
    return trWizGo(2);
  if (w.step === 2 && TR.sweeps.length - w.sweepBase >= WIZ_SWEEPS)
    return trWizGo(3);
  if (w.step === 3 && TR.drift.length - w.driftBase >= WIZ_FACING_HITS)
    return trWizGo(4);
  trWizRender();
}

function trWizPressure() {
  if (!TR.wiz || TR.wiz.step !== 4 || !TR.edge)
    return;
  const push = trParams().push;
  const ratio = push > 0 ? Math.min(1, TR.edge.pressure / push) : 0;
  el('tr-wiz-pressure').style.width = `${ratio * 100}%`;
}

/* Animate a ghost cursor from one wall to the other, and light up the wall to aim for */
function trWizAnimate(from, to, seconds, wall, alternate = false) {
  const ghost = el('tr-ghost');
  ghost.style.display = 'block';
  ghost.style.setProperty('--from', `${from}%`);
  ghost.style.setProperty('--to', `${to}%`);
  ghost.style.animationDuration = `${seconds}s`;
  ghost.style.animationDirection = alternate ? 'alternate' : 'normal';

  const target = el('tr-wiz-wall');
  target.style.display = wall ? 'block' : 'none';
  target.style.left = wall === 'L' ? '0' : '';
  target.style.right = wall === 'R' ? '0' : '';
}

function trWizTicks(done, total) {
  return Array.from({length: total}, (_, i) => i < done ? '<span class="tick">&#10003;</span>' : '&#9675;').join(' ');
}

function trWizRender() {
  const w = TR.wiz;
  if (!w)
    return;

  const facing = trFacingWall(), far = trFarWall();
  const edgeX = wall => (wall === 'L' ? 3 : 97);
  let text = '', progress = '', warning = '';

  el('tr-wiz-steps').innerHTML = [1, 2, 3, 4].map(n =>
    `<span class="${n < w.step ? 'done' : n === w.step ? 'now' : ''}">${n < w.step ? '&#10003;' : n}</span>`).join('');
  el('tr-wiz-title').textContent = WIZ_TITLES[w.step];
  el('tr-wiz-meter').style.display = w.step === 4 ? 'block' : 'none';

  if (w.step === 1) {
    text = `Move the cursor to the <b>${wallName(far)}</b> edge, away from the other PC, and stop there.`;
    trWizAnimate(50, edgeX(far), 1.6, far);
  } else if (w.step === 2) {
    const done = TR.sweeps.length - w.sweepBase;
    const slow = done < WIZ_SLOW_SWEEPS;
    const fast = done >= WIZ_SLOW_SWEEPS + WIZ_NORMAL_SWEEPS;
    const target = TR.wall === 'L' ? 'R' : TR.wall === 'R' ? 'L' : (TR.stroke ? (TR.stroke.from === 'L' ? 'R' : 'L') : facing);
    text = `Move across to the <b>${wallName(target)}</b> edge and stop at the wall, ` +
           (slow ? '<b>slowly</b>.' : fast ? '<b>quickly</b>, a fast flick.' : 'at your <b>normal speed</b>.') +
           ' Then come back the same way. Different speeds let DeskHop learn your pointer acceleration.';
    progress = trWizTicks(done, WIZ_SWEEPS);
    trWizAnimate(edgeX(target === 'L' ? 'R' : 'L'), edgeX(target), slow ? 3 : fast ? 0.6 : 1.2, target);
  } else if (w.step === 3) {
    const done = TR.drift.length - w.driftBase;
    text = `Move a little away from the <b>${wallName(facing)}</b> edge (towards the other PC) and back to it until it stops. ` +
           'Each touch shows how far off DeskHop\'s guess is.';
    progress = trWizTicks(done, WIZ_FACING_HITS);
    trWizAnimate(facing === 'R' ? 80 : 20, edgeX(facing), 0.9, facing, true);
  } else if (w.step === 4) {
    text = `Now push into the <b>${wallName(facing)}</b> edge the way you would to switch PCs. ` +
           'Switching is paused, the bar shows how close the push gets.';
    trWizAnimate(facing === 'R' ? 90 : 10, edgeX(facing), 0.5, facing, true);
    if (TR.edge && !(TR.edge.flags & 0x02))
      warning = 'Edge switching is off in Common Config, so no push will switch. Skip, or turn it on.';
  } else if (w.saved) {
    text = w.saved;
    el('tr-ghost').style.display = 'none';
  } else {
    text = w.switched ? 'A push at the edge was detected as a switch.' : 'Calibration measured.';
    trWizAnimate(0, 0, 1, null);
    el('tr-ghost').style.display = 'none';
  }

  const d = trDesk();
  if (isNaN(trParams().pos))
    warning = 'Waiting for the settings from DeskHop (click Connect / Read if this stays).';
  else if (w.step <= 2 && (d.offsetX > 0 || d.offsetX + d.screenWidth < d.width))
    warning = 'This monitor has another one beside it, so its side edges are not walls. Calibrate on a monitor ' +
              'that touches both the left and right edge of the desktop (stacked monitors are fine).';
  else if (w.step < 5 && TR.edge && !(TR.edge.flags & 0x01))
    warning = 'DeskHop is not in gaming mode, calibration only applies to gaming mode (Left Ctrl + Right Shift + G).';

  el('tr-wiz-text').innerHTML = text;
  el('tr-wiz-progress').innerHTML = progress;
  el('tr-wiz-warning').textContent = warning;
  el('tr-overlay-cal').style.display = w.step === 5 ? 'inline-block' : 'none';
  el('tr-wiz-apply').style.display = w.step === 5 && !w.saved ? 'inline-block' : 'none';
  el('tr-wiz-again').style.display = w.step === 5 && !w.saved ? 'inline-block' : 'none';
  el('tr-wiz-align').style.display = w.step === 5 && w.saved ? 'inline-block' : 'none';
  el('tr-wiz-skip').style.display = w.step === 4 ? 'inline-block' : 'none';
  if (w.step === 5)
    trShowCalibration();
}

async function trWizApply() {
  const saved_ = await trApplyCalibration();
  if (!saved_)
    return;

  /* Show what was actually saved (scaled to the whole desktop on multi-monitor Linux) */
  const [mid, slow, fast] = saved_.scales;
  const scale = mid && (slow || fast) ? `Position Scale ${slow} / ${mid} / ${fast} (slow / medium / fast)`
                                      : mid && `Position Scale ${mid}`;
  const saved = [scale, saved_.push && `Push Required ${saved_.push}`].filter(Boolean).join(', ');
  if (!TR.wiz)
    return;
  TR.wiz.saved = `Saved ${saved} on both boards.<br /><br />` +
    'Optional next step on the PC with the <b>taller</b> screen(s): <b>Line up heights</b>, so the cursor ' +
    'arrives on the other PC at the height it left. Otherwise click Close.';
  trWizRender();
}

/* ---------- Line up heights with the other PC (border calibration) ----------
   Uses DeskHop's height estimate, streamed as POSITION telemetry, so it works on every monitor of
   this PC even though the page is full screen on one. Space marks a height: the page keeps the
   keyboard focus wherever the cursor is. Top first (pushed to the top to re-sync), then bottom. */

const ALIGN_WALL = 300;  /* how close to the top/bottom counts as "pushed against it" */
const ALIGN_TITLES = {top: 'Line up the top', bottom: 'Line up the bottom'};

function trAlignStart() {
  /* Space must mark heights, not press the button that started this */
  if (document.activeElement && document.activeElement.blur)
    document.activeElement.blur();
  TR.wiz = null;
  TR.align = {phase: 'top', synced: false, top: null, bottom: null};
  trWizHideButtons();
  el('tr-wiz-meter').style.display = 'none';
  el('tr-overlay-cal').style.display = 'none';
  el('tr-wiz-steps').innerHTML = '';
  el('tr-ghost').style.display = 'none';
  el('tr-wiz-wall').style.display = 'none';
  trAlignRender();
}

function trAlignUpdate() {
  const a = TR.align;
  if (!a || !TR.pos || a.phase === 'done')
    return;
  if (TR.pos.active === trRole()) {
    if (a.phase === 'top' && TR.pos.y <= ALIGN_WALL)
      a.synced = true;
    if (a.phase === 'bottom' && TR.pos.y >= MAX_COORD - ALIGN_WALL)
      a.synced = true;
  }
  trAlignRender();
}

function trAlignRender() {
  const a = TR.align;
  if (!a)
    return;

  const here = TR.pos && TR.pos.active === trRole();
  const y = TR.pos ? TR.pos.y : null;
  let text = '', warning = '';

  if (a.phase === 'top')
    text = !a.synced
      ? 'Push the cursor up against the <b>very top</b> of this PC\'s desktop (the top of your highest screen).'
      : 'Now move down until the cursor is level with the <b>top edge of the other PC\'s screen</b>, then press <b>Space</b>.';
  else if (a.phase === 'bottom')
    text = !a.synced
      ? 'Push the cursor down against the <b>very bottom</b> of this PC\'s desktop (the bottom of your lowest screen).'
      : 'Now move up until the cursor is level with the <b>bottom edge of the other PC\'s screen</b>, then press <b>Space</b>.';
  else
    text = a.result;

  if (a.phase !== 'done' && !here)
    warning = 'Move the cursor back to this PC.';

  el('tr-wiz-title').textContent = a.phase === 'done' ? 'Heights lined up' : ALIGN_TITLES[a.phase];
  el('tr-wiz-text').innerHTML = text;
  el('tr-wiz-progress').innerHTML = a.phase === 'done' ? '' :
    `height ${y === null ? '?' : Math.round(y / MAX_COORD * 100)}% of this desktop` +
    (a.top !== null ? ` · top set at ${Math.round(a.top / MAX_COORD * 100)}%` : '');
  el('tr-wiz-warning').textContent = warning;
}

async function trAlignMark() {
  const a = TR.align;
  if (!a || !a.synced || !TR.pos || TR.pos.active !== trRole())
    return;

  if (a.phase === 'top') {
    a.top = TR.pos.y;
    a.phase = 'bottom';
    a.synced = false;
    trAlignRender();
    return;
  }

  a.bottom = TR.pos.y;
  if (a.bottom <= a.top + 1000) {
    a.phase = 'top';
    a.synced = false;
    a.top = a.bottom = null;
    el('tr-wiz-warning').textContent = 'The bottom must be well below the top. Starting over.';
    return;
  }

  /* This PC's desktop is the taller one: the other PC's screen spans [top, bottom] here, and the
     other PC maps its full height */
  const other = trRole() === 1 ? 0 : 1;
  const base = role => (role === 1 ? 40 : 10);
  const updates = [[base(trRole()) + 4, a.top], [base(trRole()) + 5, a.bottom], [base(other) + 4, 0], [base(other) + 5, MAX_COORD]];

  for (const [key, value] of updates) {
    const element = document.querySelector(`[data-key="${key}"]`);
    if (!element)
      continue;
    element.value = value;
    if (!(await valueChangedHandler(element)))
      return;
  }
  if (!(await sendReport(packetType.saveConfigMsg, [], true))) {
    alert('Could not save to DeskHop. Check the connection and try again.');
    return;
  }

  a.phase = 'done';
  a.result = `Saved: the other PC's screen spans ${Math.round(a.top / MAX_COORD * 100)}% to ` +
             `${Math.round(a.bottom / MAX_COORD * 100)}% of this desktop's height. Close and try switching.`;
  trAlignRender();
}

document.addEventListener('keydown', event => {
  if (TR.align && event.code === 'Space') {
    event.preventDefault();
    trAlignMark();
  }
});
