const assert = require('node:assert/strict');
const fs = require('node:fs');
const {join} = require('node:path');
const vm = require('node:vm');

const source = fs.readFileSync(join(__dirname, '../webconfig/templates/script.js'), 'utf8');
const max = 32767;
const incomplete = -2147483648;
const full = [0, max, 0, max];
const borderKeys = [14, 15, 44, 45];

function setup(borders = full, role = 0, version = 182) {
  const hardware = [new Map(), new Map()];
  for (const board of hardware)
    borderKeys.forEach((key, index) => board.set(key, borders[index]));
  const elements = new Map(), listeners = new Map(), timeouts = [];
  const writes = [], saves = [];
  let failedWrite, failedRead;
  function element(id) {
    if (!elements.has(id)) {
      const field = /data-key="(\d+)"/.exec(id);
      const attrs = new Map(field ? [['data-key', field[1]], ['data-type', 'int32']] : []);
      elements.set(id, {
        style: {}, value: '', dataset: {}, addEventListener() {}, dispatchEvent() {},
        classList: {add() {}, remove() {}},
        hasAttribute(key) { return attrs.has(key); },
        setAttribute(key, value) { attrs.set(key, String(value)); },
        getAttribute(key) { return attrs.get(key) ?? null; },
      });
    }
    return elements.get(id);
  }

  const context = vm.createContext({
    console: {warn() {}}, Event: class {},
    window: {addEventListener() {}},
    document: {
      getElementById: element, querySelector: element,
      addEventListener(event, callback) { listeners.set(event, callback); },
    },
    setInterval() {}, setTimeout(callback) { timeouts.push(callback); },
    alert(message) { assert.fail(message); },
  });
  const run = script => vm.runInContext(script, context);
  const settle = () => new Promise(resolve => setImmediate(resolve));
  run(source);
  context.device = {
    opened: true,
    async sendReport(id, report) {
      assert.equal(id, 6);
      const proxy = report[2] === 23;
      const type = report[proxy ? 3 : 2];
      const board = proxy ? 1 - role : role;
      const offset = proxy ? 4 : 3;
      const key = report[offset];
      if (type === 20 && key !== failedRead) {
        const response = new DataView(new ArrayBuffer(12));
        response.setUint8(2, 20);
        response.setUint8(3, key);
        response.setInt32(4, key === 86 ? role : key === 78 ? version : hardware[board].get(key), true);
        await context.handleInputReport({data: response});
      } else if (type === 21) {
        if (failedWrite === key && !proxy) {
          failedWrite = undefined;
          throw new Error('board disconnected during the write');
        }
        const value = new DataView(report.buffer).getInt32(offset + 1, true);
        writes.push([board, key, value]);
        hardware[board].set(key, value);
      } else if (type === 18) {
        saves.push(board);
      }
    },
  };

  return {
    run, settle, writes, saves, element,
    borders(board) { return borderKeys.map(key => hardware[board].get(key)); },
    failNextWrite(key) { failedWrite = key; },
    failRead(key) { failedRead = key; },
    timeout() { timeouts.at(-1)(); },
    async start() { run('trAlignStart()'); await settle(); },
    go(y, output = role) { run(`TR.pos = {active: ${output}, y: ${y}}; trAlignUpdate()`); },
    mark(key = 'Space') { return run(`trAlignMark('${key}')`); },
    keydown(code, repeat = false, target = 'DIV') {
      listeners.get('keydown')({code, repeat, target: {tagName: target}, preventDefault() {}});
    },
    get phase() { return run('TR.align.phase'); },
  };
}

async function main() {
  const existing = [11989, 31963, 0, max];
  const wrongPC = setup(existing, 1);
  // A page loaded before the other PC finished must still detect the currently saved alignment.
  wrongPC.element('.api[data-key="14"]').value = '0';
  await wrongPC.start();
  assert.equal(wrongPC.phase, 'confirm');
  await wrongPC.mark();
  assert.equal(wrongPC.writes.length, 0);
  wrongPC.run('trAlignContinue()');
  wrongPC.go(0);
  await wrongPC.mark();
  wrongPC.go(max);
  await wrongPC.mark();
  assert.equal(wrongPC.phase, 'confirm-equal');
  assert.equal(wrongPC.writes.length, 0);
  assert.deepEqual(wrongPC.borders(1), existing);
  wrongPC.run('trWizStop()');
  await wrongPC.start();
  wrongPC.run('trAlignContinue()');
  await wrongPC.mark('ArrowUp');
  await wrongPC.mark('ArrowDown');
  assert.equal(wrongPC.element('tr-wiz-title').textContent, 'Run this on the other PC');
  assert.equal(wrongPC.writes.length, 0);

  const contained = setup();
  await contained.start();
  contained.go(0, 1); // Firmware telemetry says the cursor is on the other PC.
  await contained.mark();
  contained.go(0);
  contained.go(11989);
  contained.keydown('Space', true);
  contained.keydown('Space', false, 'BUTTON');
  assert.equal(contained.phase, 'top');
  contained.keydown('Space');
  contained.go(max);
  contained.go(31963);
  contained.failNextWrite(15);
  await contained.mark();
  assert.equal(contained.phase, 'bottom');
  assert.match(contained.element('tr-wiz-warning').textContent, /retry/);
  assert.deepEqual(contained.saves, []);
  await Promise.all([contained.mark(), contained.mark()]);
  assert.equal(contained.phase, 'done');
  assert.deepEqual(contained.borders(0), existing);
  assert.deepEqual(contained.borders(1), existing);
  assert.deepEqual(contained.saves, [1, 0]);
  assert.equal(contained.run('pct(16383)'), `${16383 / max * 100}%`);

  for (const higher of [true, false]) {
    const start = setup();
    await start.start();
    start.go(0);
    if (!higher) start.go(8192);
    await start.mark(higher ? 'ArrowUp' : 'Space');
    start.go(max);
    if (higher) start.go(max - 8192);
    await start.mark(higher ? 'Space' : 'ArrowDown');
    const pending = higher ? [incomplete, max - 8192, 0, max] : [8192, incomplete, 0, max];
    assert.deepEqual(start.borders(0), pending);
    assert.deepEqual(start.borders(1), pending);

    const finish = setup(pending, 1);
    await finish.start();
    assert.equal(finish.phase, higher ? 'top' : 'bottom');
    finish.go(higher ? 0 : max);
    await finish.mark(); // A mark pinned to a wall cannot resolve an offset.
    assert.equal(finish.writes.length, 0);
    finish.go(higher ? 8192 : max - 8192);
    await finish.mark();
    const finished = higher ? [-8192, max - 8192, 0, max] : [8192, max + 8192, 0, max];
    assert.deepEqual(finish.borders(0), finished);
    assert.deepEqual(finish.borders(1), finished);
  }

  const equal = setup(existing);
  await equal.start();
  equal.go(0);
  await equal.mark();
  equal.go(max);
  await equal.mark();
  assert.equal(equal.writes.length, 0);
  equal.run('trAlignContinue()');
  await equal.settle();
  assert.deepEqual(equal.borders(0), full);
  assert.deepEqual(equal.borders(1), full);

  const old = setup(full, 0, 181);
  await old.start();
  assert.match(old.element('tr-wiz-title').textContent, /Update DeskHop/);
  assert.equal(old.writes.length, 0);

  const disconnected = setup();
  disconnected.failRead(45);
  await disconnected.start();
  disconnected.timeout();
  assert.match(disconnected.element('tr-wiz-title').textContent, /Could not read/);
  assert.equal(disconnected.writes.length, 0);
  console.log('PASS height alignment guide');
}

main().catch(error => {
  console.error(error);
  process.exitCode = 1;
});
