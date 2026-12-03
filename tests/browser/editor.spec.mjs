import {test, expect} from '@playwright/test';
import {MoveFixture, parameterId} from './move-fixture.mjs';

const field = (page, key) => page.locator('[data-parameter="' + key + '"]');
const slider = (page, key) => page.locator('[data-slider="' + key + '"]');
const linked = page => expect(page.locator('#connection-status')).toHaveText('Linked');
const section = (page, name) => page.getByRole('tab',{name,exact:true}).click();
const parameter = (packet, key) => packet.kind === 'p' && packet.values[1] === parameterId(key);
async function enter(page, key, value) {
  const control = field(page, key);
  await control.fill(String(value));
  await control.press('Enter');
}

const editor = test.extend({
  move: async ({page}, use) => {
    const errors = [];
    page.on('pageerror', error => errors.push(error.message));
    const move = new MoveFixture(page);
    await use(move);
    expect(errors, 'Uncaught browser errors').toEqual([]);
  },
});

async function boot(move) {
  await move.open();
  await linked(move.page);
}

editor('WARP keeps a continuous drag and updates dependent limits', async ({page, move}) => {
  await boot(move);
  await section(page, 'Performance');
  await field(page, 'warp_enabled').selectOption('1');
  await linked(page);
  const from = slider(page, 'warp1_from');
  await from.scrollIntoViewIfNeeded();
  const box = await from.boundingBox();
  const first = await from.elementHandle();
  const y = box.y + box.height/2;
  await page.mouse.move(box.x + .17*box.width, y);
  await page.mouse.down();
  try {
    for (const x of [.3,.4,.56]) {
      await page.mouse.move(box.x + x*box.width, y, {steps:4});
      await expect.poll(() => first.evaluate(el => el.isConnected)).toBe(true);
    }
  } finally { await page.mouse.up(); }
  await expect.poll(() => move.clipSettings.warp1_from).toBeGreaterThan(.4);
  await expect.poll(() => slider(page, 'warp1_to').getAttribute('min').then(Number)).toBeGreaterThan(.41);

  const to = slider(page, 'warp1_to');
  const toNode = await to.elementHandle();
  await to.press('Home');
  await expect.poll(() => toNode.evaluate(el => el.isConnected)).toBe(true);
  await expect.poll(() => slider(page, 'warp1_from').getAttribute('max').then(Number)).toBeLessThan(.89);

  await slider(page, 'warp1_shape').press('Home');
  await expect.poll(() => move.clipSettings.warp1_shape).toBe(.33);
  await page.getByRole('button',{name:'Pass 2',exact:true}).click();
  const grid = slider(page, 'warp2_grid');
  const gridNode = await grid.elementHandle();
  await grid.press('Home');
  await expect.poll(() => gridNode.evaluate(el => el.isConnected)).toBe(true);
  await expect(slider(page, 'warp2_pulses')).toHaveAttribute('max','2');
  await linked(page);
});

editor('live controls and device edits agree while playback tempo is modulated', async ({page, move}) => {
  await boot(move);
  await section(page, 'Performance');
  move.playing = true;
  move.clock = {bpm:169,timingFlags:3};
  await expect(field(page, 'tempo_bpm')).toHaveValue('169');
  await enter(page, 'tempo_bpm', 137);
  await expect.poll(() => move.clips.get(0).tempo).toBe(137);
  await expect(field(page, 'tempo_bpm')).toHaveValue('169');
  move.clock = null;
  await enter(page, 'warp1_shape', 1.7);
  await expect.poll(() => move.clipSettings.warp1_shape).toBe(1.7);
  await linked(page);
  await expect(field(page, 'tempo_bpm')).toHaveValue('137');
  move.clipSettings.warp1_shape = 2.4;
  move.publish();
  await expect(field(page, 'warp1_shape')).toHaveValue('2.4');
});

editor('an acknowledged rejection leaves the panel editable', async ({page, move}) => {
  await boot(move);
  await section(page, 'Performance');
  move.reject = packet => parameter(packet, 'warp1_shape') ? '' : undefined;
  await enter(page, 'warp1_shape', 2.25);
  await expect(page.locator('#panel-message')).toContainText('Move rejected an edit');
  await linked(page);
  await expect(field(page, 'warp1_shape')).toHaveValue('1.36');
  await expect(field(page, 'warp1_shape')).toBeEnabled();
  move.reject = undefined;
  await enter(page, 'warp1_shape', 2.5);
  await expect.poll(() => move.clipSettings.warp1_shape).toBe(2.5);
  await linked(page);
});

editor('refresh rejects a delayed frame from the previous clip and project', async ({page, move}) => {
  await boot(move);
  await section(page, 'Performance');
  // Hold the old panel HTTP response before changing project and clip.
  move.clipSettings.warp1_shape = 2.7;
  move.publish();
  const oldPanel = move.delayPanel();
  try {
    await page.waitForRequest(request => new URL(request.url()).searchParams.get('path') === oldPanel);
    move.project = '2';
    move.owner = '6';
    move.select(16);
    await expect(page.locator('#connection-status')).not.toHaveText('Linked');
  } finally { move.releasePanel(); }
  await linked(page);
  await expect(page.locator('#clip-title')).toContainText('Single example');
  await expect(page.locator('#sequence-editor')).toBeHidden();
  await enter(page, 'warp1_shape', 1.8);
  await expect.poll(() => move.clipSettings.warp1_shape).toBe(1.8);
  expect(move.packets.findLast(packet => parameter(packet, 'warp1_shape'))).toMatchObject({slot:16,scope:'2,6'});
  expect(move.settings.get(0).warp1_shape).toBe(2.7);
});

editor('a pending edit cannot overwrite a newly selected clip', async ({page, move}) => {
  await boot(move);
  await section(page, 'Performance');
  move.hold = packet => parameter(packet, 'warp1_shape');
  await enter(page, 'warp1_shape', 2.1);
  await expect.poll(() => move.packets.some(packet => parameter(packet, 'warp1_shape'))).toBe(true);
  const oldEdit = move.packets.findLast(packet => parameter(packet, 'warp1_shape'));
  move.select(17);
  move.hold = undefined;
  await linked(page);
  await expect(page.locator('#clip-title')).toContainText('Layers example');
  move.apply(oldEdit);
  await enter(page, 'warp1_shape', 1.9);
  await expect.poll(() => move.clipSettings.warp1_shape).toBe(1.9);
  expect(move.settings.get(0).warp1_shape).toBe(1.36);
  expect(move.packets.findLast(packet => parameter(packet, 'warp1_shape')).slot).toBe(17);
  await linked(page);
});

editor('a socket loss and restarted Thru reconnect to the new edit session', async ({page, move}) => {
  await boot(move);
  const client = move.client;
  move.epoch++;
  await move.socket.close({code:1000,reason:'Restart'});
  await expect.poll(() => move.client).not.toBe(client);
  await linked(page);
  await section(page, 'Performance');
  await enter(page, 'warp1_shape', 1.7);
  await expect.poll(() => move.clipSettings.warp1_shape).toBe(1.7);
  expect(move.connections).toBe(2);
});

editor('Sequence edits stay on the selected trig and clear back to lane defaults', async ({page, move}) => {
  await boot(move);
  const step = page.locator('[data-lane="0"][data-step="2"]');
  await expect(step).toHaveAttribute('aria-pressed','true');
  await expect(page.locator('[data-lane="0"][data-step="13"]')).toBeDisabled();
  await step.click();
  await expect(step).toHaveClass(/selected/);
  await expect(step).toHaveAttribute('aria-pressed','true');
  await enter(page.locator('[data-page="TRIG"]'), 'seq_note', 7);
  await expect.poll(() => move.clip.sequence.tracks[0].trigs[2].locks.pitch).toBe(7);
  await expect(step).toHaveClass(/has-locks/);
  await step.click();
  await expect(step).toHaveAttribute('aria-pressed','false');
  await expect.poll(() => move.clip.sequence.tracks[0].trigs[2].enabled).toBe(false);
  await expect(step).toHaveClass(/has-locks/);
  await page.locator('#lane-defaults').click();
  await expect(page.locator('#edit-target')).toHaveText('LANE A DEFAULTS');
  await expect(step).not.toHaveClass(/selected/);
});

editor('a horizontal piano-roll drag preserves the pitch of an out-of-scale note', async ({page, move}) => {
  move.active = 16;
  move.clip.parts[0].scale = 1;
  move.performance.set(16, {
    notes:[{part:0,note:61,timeMs:250,durationMs:250,velocity:100}],
    noteIds:[7], automation:[], pointIds:[],
    loop:{timing:'free',durationMs:2000,recordedTempo:120}, parts:1,
  });
  await boot(move);
  const note = page.locator('#clip-notes [data-note="7"] rect:first-child');
  await note.scrollIntoViewIfNeeded();
  const box = await note.boundingBox();
  const x = box.x + box.width/2, y = box.y + box.height/2;
  await page.mouse.move(x,y);
  await page.mouse.down();
  try{await page.mouse.move(x+100,y,{steps:8});}finally{await page.mouse.up();}
  await expect.poll(() => move.packets.some(packet => packet.kind === 'note')).toBe(true);
  const edit = move.packets.findLast(packet => packet.kind === 'note');
  expect(edit.slot).toBe(16);
  expect(edit.values.slice(1,2)).toEqual([7]);
  expect(edit.values[2]).toBeGreaterThan(250);
  expect(edit.values[4]).toBe(61);
});

editor('a dropped edit is retried with the same sequence number', async ({page, move}) => {
  await boot(move);
  await section(page, 'Performance');
  let first = true;
  move.hold = packet => {
    if (!first || !parameter(packet, 'warp1_shape')) return false;
    first = false;
    return true;
  };
  await enter(page, 'warp1_shape', 1.8);
  await expect.poll(() => move.clipSettings.warp1_shape).toBe(1.8);
  const writes = move.packets.filter(packet => parameter(packet, 'warp1_shape'));
  expect(writes).toHaveLength(2);
  expect(writes[1]).toEqual(writes[0]);
  await linked(page);
});

editor('a second browser owner pauses editing until Reconnect is chosen', async ({page, move}) => {
  await boot(move);
  const first = move.client;
  move.client = 'other-browser';
  await expect(page.locator('#panel-message')).toContainText('Another browser is using this panel');
  await expect(page.locator('#mode')).toBeDisabled();
  await page.locator('#reconnect').click();
  await linked(page);
  expect(move.client).not.toBe(first);
  expect(move.connections).toBe(2);
  await expect(page.locator('#mode')).toBeEnabled();
});

editor('device sample replacement updates the waveform and preserves the active lane', async ({page, move}) => {
  move.active = 16;
  move.loadSample(0, 'Original.wav', [-.1,.1,-.4,.3,-.2,.2]);
  await boot(move);
  await expect(page.locator('#sample-file')).toHaveText('Original.wav');
  const waveform = page.locator('#sample-wave path').first();
  const original = await waveform.getAttribute('d');
  move.loadSample(0, 'Replacement.wav', [-.1,.1,-.8,.8,-.4,.4]);
  await expect(page.locator('#sample-file')).toHaveText('Replacement.wav');
  await expect(waveform).not.toHaveAttribute('d',original);
  await page.locator('#sample-percent').fill('36');
  await page.locator('#sample-percent').press('Enter');
  await expect.poll(() => move.clipSettings.locus).toBe(.36);
  expect(move.packets.findLast(packet => parameter(packet, 'locus')).values.slice(-2)).toEqual([0,1]);
  await linked(page);
});

editor('an exact-time tempo edit writes a point and retains the manual BPM', async ({page, move}) => {
  move.active = 16;
  move.performance.set(16, {notes:[],noteIds:[],automation:[],pointIds:[],
    loop:{timing:'free',durationMs:2000,recordedTempo:120},parts:1});
  await boot(move);
  await section(page, 'Performance');
  await page.locator('#clip-unit').selectOption('ms');
  const cursor = page.locator('#clip-cursor');
  await cursor.fill('480');
  await cursor.press('Tab');
  await expect(page.locator('#dock-selection')).toHaveText('Points at cursor');
  await expect(field(page, 'warp1_shape')).toBeDisabled();
  await enter(page, 'tempo_bpm', 151);
  await expect.poll(() => move.packets.findLast(packet => packet.kind === 'at')?.values.slice(1,4))
    .toEqual([parameterId('tempo_bpm'),480,151]);
  expect(move.clips.get(16).tempo).toBe(120);
  await page.locator('#automation-live').click();
  await expect(field(page, 'tempo_bpm')).toHaveValue('120');
  await expect(field(page, 'warp1_shape')).toBeEnabled();
});

editor('a short keyboard click sends both note edges in order', async ({page, move}) => {
  await boot(move);
  await page.getByRole('tab',{name:'Notes / motion',exact:true}).click();
  await page.locator('#tool-keys').click();
  const key = page.locator('#browser-keys button[data-note="60"]');
  await key.click();
  await expect.poll(() => move.packets.filter(packet => packet.kind === 'key').map(packet => packet.values))
    .toEqual([[0,60,100,1],[0,60,100,0]]);
  await expect(key).not.toHaveClass(/held/);
  await linked(page);
});

editor('browser mode changes keep the clip and replace the correct menu as the dock narrows', async ({page, move}) => {
  await boot(move);
  await page.setViewportSize({width:760,height:910});
  await page.locator('#mode').selectOption('layers');
  await linked(page);
  await expect(page.locator('#clip-title')).toContainText('Sequence example');
  await expect(page.locator('#sequence-editor')).toBeHidden();
  await expect(page.locator('#layers-browser')).toBeVisible();
  await page.locator('#pane-controls').click();
  await section(page, 'Performance');
  await enter(page, 'warp1_shape', 2.1);
  await expect.poll(() => move.clipSettings.warp1_shape).toBe(2.1);
  await page.locator('#mode').selectOption('sequence');
  await linked(page);
  await page.locator('#pane-editor').click();
  await expect(page.locator('#sequence-editor')).toBeVisible();
  await expect(page.locator('#layers-browser')).toBeHidden();
  expect(move.active).toBe(0);
});
