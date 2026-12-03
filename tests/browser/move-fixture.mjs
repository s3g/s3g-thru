// Intercept Schwung's public browser endpoints. The page, MoveConnection,
// edit queue, DOM and pointer handling all run as shipped.
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {resolve, extname} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const root = resolve(process.env.THRU_BROWSER_ROOT || fileURLToPath(new URL('../../src/', import.meta.url)));
const modules = pathToFileURL(root + '/assets/composer/');
const {PANEL_BUILD, PANEL_PROTOCOL} = await import(new URL('protocol.mjs', modules));
const {newComposition, defaultTrig, MODES} = await import(new URL('format.mjs', modules));
const {PANEL_PARAMETERS} = await import(new URL('catalog.mjs', modules));
const catalog = new Map(PANEL_PARAMETERS.map(p => [p.id, p]));
const prefix = '/api/remote-ui/module-assets/s3g-thru/';
const origin = 'http://move.test:7700';
const library = '/data/UserData/UserLibrary/Samples/s3g Thru/Composer';
const mime = {'.html':'text/html', '.mjs':'text/javascript', '.css':'text/css',
  '.ttf':'font/ttf', '.png':'image/png', '.svg':'image/svg+xml'};

function documentFor(mode, name) {
  const doc = newComposition();
  const clip = doc.clips[0];
  clip.name = name;
  clip.mode = mode;
  if (mode !== 'sequence') delete clip.sequence;
  const count = {single:1, split:2, 'shared-dual':2, quad:4, bank:2, layers:1, sequence:4, material:1}[mode];
  clip.parts.length = count;
  if (mode === 'sequence') {
    clip.sequence.tracks[0].length = 13;
    clip.sequence.tracks[0].trigs[2].enabled = true;
  }
  return doc;
}

export class MoveFixture {
  active = 0;
  focus = 0;
  project = '1';
  owner = '1';
  epoch = 1;
  statusStamp = 1000;
  version = 0;
  editSequence = 0;
  playing = false;
  connections = 0;
  packets = [];
  receipts = new Map();
  replies = new Map();
  panels = new Map();
  settings = new Map();
  performance = new Map();
  clips = new Map([
    [0, documentFor('sequence', 'Sequence example')],
    [16, documentFor('single', 'Single example')],
    [17, documentFor('layers', 'Layers example')],
  ]);

  constructor(page) {
    this.page = page;
  }

  get clip() { return this.clips.get(this.active).clips[0]; }
  get revision() { return String(this.version); }
  get clipSettings() {
    if (!this.settings.has(this.active)) {
      this.settings.set(this.active, {warp_enabled:0, warp_cycle:2, warp1_type:1,
        warp1_from:.1, warp1_to:.9, warp1_shape:1.36, warp2_type:2, warp2_grid:8, warp2_pulses:5});
    }
    return this.settings.get(this.active);
  }

  async open() {
    await this.page.route('**/*', route => this.http(route));
    await this.page.routeWebSocket('**/ws/remote-ui', socket => {
      this.socket = socket;
      this.connections++;
      socket.onMessage(text => this.receive(JSON.parse(text)));
    });
    await this.page.goto(origin + prefix + 'web_ui.html?schwungStandalone=1&tool=1');
  }

  async http(route) {
    const url = new URL(route.request().url());
    if (url.origin !== origin) return route.abort();
    if (url.pathname === '/files/download') {
      const path = url.searchParams.get('path');
      if (path === library + '/status.json') return route.fulfill({json:this.status()});
      const reply = this.replies.get(path) || this.panels.get(path);
      if (reply) {
        if (path === this.delayedPath) await this.panelGate;
        return route.fulfill({json:reply});
      }
      return route.fulfill({status:404, body:'Pending'});
    }
    if (!url.pathname.startsWith(prefix)) return route.fulfill({status:404});
    const file = resolve(root, url.pathname.slice(prefix.length));
    if (!file.startsWith(root + '/')) return route.fulfill({status:404});
    const body = await readFile(file);
    return route.fulfill({body, contentType:mime[extname(file)] || 'application/octet-stream'});
  }

  status() {
    return {ok:true, client:this.client, epoch:String(this.epoch), emittedAt:++this.statusStamp,
      root:library, revision:this.revision, playing:this.playing, recordMode:0,
      activeClip:this.active, panelVersion:this.revision, panel:library + '/panel-' + this.version,
      edits:[...this.receipts.values()].map(entry => entry.value),
      editErrors:[...this.receipts.entries()].filter(([, entry]) => entry.reason).map(([id, entry]) => [id, entry.reason]),
      projects:{project:this.project, owner:this.owner, name:'Browser test project', job:0},
      ...(this.clock ? {sequenceClock:{...this.clock, clip:this.active}} : {}),
      ...(this.performance.has(this.active) ? {performance:library+'/performance-'+this.version,
        performanceVersion:this.revision} : {})};
  }

  publish() {
    this.version++;
    const patches = this.clip.parts.map((_, part) => this.clip.mode === 'split' ? part * 2 : this.clip.mode === 'quad' || this.clip.mode === 'sequence' ? part : 0);
    const common={client:this.client, epoch:String(this.epoch), project:this.project, owner:this.owner,
      revision:this.revision, activeClip:this.active};
    this.panels.set(library + '/panel-' + this.version, structuredClone({
      ...common, protocol:PANEL_PROTOCOL, build:PANEL_BUILD, editSequence:this.editSequence,
      focus:this.focus, patches, document:this.clips.get(this.active),
      settings:patches.map(() => ({...this.clipSettings})),
      clips:[...this.clips].map(([slot, doc]) => ({slot, occupied:true, mode:doc.clips[0].mode, name:doc.clips[0].name})),
    }));
    if (this.performance.has(this.active)) this.panels.set(library + '/performance-' + this.version,
      structuredClone({...common, clip:this.active, ...this.performance.get(this.active)}));
  }

  loadSample(lane, name, waveform) {
    const doc = this.clips.get(this.active);
    const id = 'sample-' + lane;
    doc.assets = doc.assets.filter(asset => asset.id !== id);
    doc.assets.push({id,name,frames:44100,sampleRate:44100,waveform});
    this.clip.sources[lane].asset = id;
    this.publish();
  }

  select(slot) {
    assert(this.clips.has(slot));
    this.active = slot;
    this.focus = 0;
    this.publish();
  }

  delayPanel() {
    this.delayedPath = library + '/panel-' + this.version;
    this.panelGate = new Promise(resolve => { this.releasePanel = resolve; });
    return this.delayedPath;
  }

  receive(message) {
    assert.equal(message.type, 'set_param');
    if (message.key === 'overtake_dsp:composer_command') {
      const [client, request, op] = message.value.split('|');
      if (op === 'hello') {
        this.client = client;
        this.owner = String(Number(this.owner) + 1);
        this.receipts.clear();
        this.editSequence = 0;
        this.publish();
        this.replies.set(library + '/replies/' + client + '-' + request + '.json',
          {...this.status(), request, phase:'ready', panelProtocol:PANEL_PROTOCOL, panelBuild:PANEL_BUILD});
      } else assert.equal(op, 'heartbeat');
      return;
    }
    assert.equal(message.key, 'overtake_dsp:composer_edit_scoped');
    const [scope, client, id, kind, slot, ...fields] = message.value.split('|');
    const packet = {scope, client, id:Number(id), kind, slot:Number(slot), values:fields.map(Number)};
    this.packets.push(packet);
    if (this.hold?.(packet)) return;
    this.apply(packet);
  }

  apply(packet) {
    const {scope, client, id, kind, slot, values} = packet;
    if (scope !== this.project + ',' + this.owner || client !== this.client || this.receipts.has(id)) return;
    const reason = this.reject?.(packet);
    const accepted = slot === this.active && reason === undefined;
    if (accepted) {
      const [part, parameter, value] = values;
      if (kind === 'p') {
        const spec = catalog.get(parameter);
        assert(spec, 'Unexpected parameter ' + parameter);
        this.clipSettings[spec.key] = value;
        if (spec.key.endsWith('_grid') && spec.key.startsWith('warp')) {
          const key = spec.key.replace(/_grid$/, '_pulses');
          this.clipSettings[key] = Math.min(this.clipSettings[key] ?? 5, value);
        }
      } else if (kind === 'f') this.focus = part;
      else if (kind === 'r') this.clips.get(this.active).tempo = parameter;
      else if (kind === 'play') this.playing = Boolean(parameter);
      else if (kind === 'c') {this.active = parameter; this.focus = 0;}
      else if (kind === 'mode') {
        const doc = documentFor(MODES[parameter], this.clip.name);
        this.clips.set(this.active, doc);
        this.focus = 0;
        this.playing = false;
      } else if (kind === 'q') {
        const [, step, child, field, next, clear] = values;
        const trigs = this.clip.sequence.tracks[part].trigs;
        let trig = trigs.find(t => t.step === step);
        if (!trig) {trig = defaultTrig(step); trigs.push(trig);}
        assert.equal(child, 0);
        if (field === 0) trig.enabled = next !== 0;
        else if (field === 2) {
          if (clear) delete trig.locks.pitch;
          else trig.locks.pitch = next;
        } else throw Error('Unexpected trig field ' + field);
      } else if (kind === 'at') {
        assert.equal(parameter, parameterId('tempo_bpm'));
        const performance = this.performance.get(this.active);
        performance.automation = [{target:{type:'timing',index:0,owner:0,take:0},points:[[0,120],[value,values[3]]]}];
        performance.pointIds = [[1,2]];
      } else if (!['watch','watchtrig','keyboardoff','keysalive','gestureoff','key','a','arm','armall','note'].includes(kind)) {
        throw Error('Unhandled editor operation ' + kind);
      }
    }
    this.editSequence = Math.max(id, this.editSequence);
    this.receipts.delete(id - 64);
    this.receipts.set(id, {value:id * 2 + Number(accepted), reason});
    this.publish();
  }
}

export const parameterId = key => PANEL_PARAMETERS.find(parameter => parameter.key === key)?.id;
