// One Chiral computer inside a web page. It hands web.c a clock, a disk, keys,
// a mouse and a network cable, and draws the pixels that come back.
const CHIRAL_KEYS = { Escape: 1, Digit1: 2, Digit2: 3, Digit3: 4, Digit4: 5, Digit5: 6, Digit6: 7, Digit7: 8, Digit8: 9, Digit9: 10, Digit0: 11, Minus: 12, Equal: 13,
  Backspace: 14, Tab: 15, KeyQ: 16, KeyW: 17, KeyE: 18, KeyR: 19, KeyT: 20, KeyY: 21, KeyU: 22, KeyI: 23, KeyO: 24, KeyP: 25, BracketLeft: 26, BracketRight: 27,
  Enter: 28, NumpadEnter: 28, ControlLeft: 29, ControlRight: 29, KeyA: 30, KeyS: 31, KeyD: 32, KeyF: 33, KeyG: 34, KeyH: 35, KeyJ: 36, KeyK: 37, KeyL: 38, Semicolon: 39,
  Quote: 40, Backquote: 41, ShiftLeft: 42, Backslash: 43, KeyZ: 44, KeyX: 45, KeyC: 46, KeyV: 47, KeyB: 48, KeyN: 49, KeyM: 50, Comma: 51, Period: 52, Slash: 53,
  NumpadDivide: 53, ShiftRight: 54, NumpadMultiply: 55, AltLeft: 56, AltRight: 56, Space: 57, CapsLock: 58, F3: 61, NumpadSubtract: 12, NumpadDecimal: 52,
  Home: 102, ArrowUp: 103, ArrowLeft: 105, ArrowRight: 106, End: 107, ArrowDown: 108, Delete: 111, MetaLeft: 125, MetaRight: 125 };
const MAX_FETCH = 3 << 20;                                 // as in net/net.h
// Wikipedia lets other pages read its articles, but only at a second address.
// "Talk:Cat" is not an article; "Alien:_Covenant" is.
function readableAt(url) {
  const m = /^https:\/\/([a-z0-9-]+)\.wikipedia\.org\/wiki\/([^?#]+)(#.*)?$/.exec(url);
  if (!m || m[1] === 'www' || /^[^:]+:(?!_|%20| |$)/.test(m[2].replace(/%3A/gi, ':'))) return url;
  return `https://${m[1]}.wikipedia.org/api/rest_v1/page/html/${m[2].replace(/\//g, '%2F')}`;
}
const DISK_START = 2048, DISK_SECTORS = 9 + 64 * 64;

class ChiralComputer {
  // cable: every computer on it hears the others. stopped(why): 0 crashed, 1 off, 2 restart
  constructor({ module, width, height, disk, saveDisk, cable, stopped, log }) {
    Object.assign(this, { module, width, height, saveDisk, cable, stopped, log });
    this.disk = disk || new Uint8Array(DISK_SECTORS * 512);
    if (!disk) this.disk.set(new TextEncoder().encode('OSFILES2'));
    this.mail = [];
    this.asked = new Map(); this.asks = 0;                 // pages on their way: id -> what we know so far
    cable?.push(this);
  }
  async start() {
    const mem = (at, n) => new Uint8Array(this.x.memory.buffer, Number(at), n);
    const env = {
      switch_task: () => {
        if (this.x.asyncify_get_state() === 2) this.x.asyncify_stop_rewind();
        else { new Uint32Array(this.x.memory.buffer, this.saved, 1)[0] = this.saved + 8; this.x.asyncify_start_unwind(this.saved); }
      },
      wait: () => { if (this.x.asyncify_get_state() === 0) this.waiting = true; },
      micros: () => performance.now() * 1000,
      clock: i => { const d = new Date(); return [d.getFullYear(), d.getMonth() + 1, d.getDate(), d.getHours(), d.getMinutes(), d.getSeconds()][i]; },
      random: () => crypto.getRandomValues(new Uint32Array(1))[0],
      log: c => this.log?.(String.fromCharCode(c)),
      disk: (sector, buf, write) => {
        const at = (sector - DISK_START) * 512;
        if (at < 0 || at + 512 > this.disk.length) return 0;
        if (write) { this.disk.set(mem(buf, 512), at); this.saveDisk?.(this.disk); } else mem(buf, 512).set(this.disk.subarray(at, at + 512));
        return 1;
      },
      halt: why => { this.dead = true; this.why = why; throw new Error('halt'); },
      net_send: (frame, n) => { const copy = mem(frame, n).slice(); for (const c of this.cable || []) if (c !== this && !c.dead && c.mail.length < 256) c.mail.push(copy); },
      net_receive: frame => { const f = this.mail.shift(); if (!f) return 0; mem(frame, f.length).set(f); return f.length; },
      web_ask: (url, n) => this.ask(new TextDecoder().decode(mem(url, Number(n)))),
      web_state: id => this.asked.get(id)?.state ?? -2,
      web_take: (id, data, type, url) => {
        const a = this.asked.get(id);
        this.asked.delete(id);
        if (!a) return 0;
        if (!Number(data)) { a.stop.abort(); return 0; }
        if (a.state < 0) return 0;
        const text = (at, s, max) => { const b = new TextEncoder().encode(s).subarray(0, max), to = mem(at, b.length + 1); to.set(b); to[b.length] = 0; };
        let at = Number(data);
        for (const p of a.parts) { mem(at, p.length).set(p); at += p.length; }
        text(type, a.type, 47); text(url, a.url, 1023);
        return a.status;
      },
    };
    this.x = (await WebAssembly.instantiate(this.module, { env })).exports;
    // Where a paused task's record keeps things (struct frame in web.c)
    this.SP = 0; this.STARTED = 8; this.SAVED = 32;
    this.x.start(this.width, this.height);
    this.last = performance.now();
  }
  // The browser around us fetches the page. It says no unless the website allows it.
  ask(url) {
    const id = ++this.asks, stop = new AbortController(), a = { state: -1, stop, parts: [] };
    this.asked.set(id, a);
    (async () => {
      if (!/^https?:\/\//i.test(url)) throw new Error('not a web address');
      const to = readableAt(url), r = await fetch(to, { signal: stop.signal, credentials: 'omit', referrerPolicy: 'no-referrer' });
      let n = 0;
      if (r.body) for (const reader = r.body.getReader(); ;) {
        const { done, value } = await reader.read();
        if (done) break;
        if ((n += value.length) > MAX_FETCH) throw new Error('too big');
        a.parts.push(value);
      }
      a.status = r.status; a.type = r.headers.get('content-type') || '';
      const mark = url.indexOf('#');                       // the browser leaves out the #part, but the page needs it
      a.url = to !== url ? url : r.url.includes('#') || mark < 0 ? r.url : r.url + url.slice(mark);
      a.state = n;
    })().catch(() => { a.state = -2; a.parts = []; stop.abort(); });
    return id;
  }
  // Keys and the mouse arrive between tasks, on a stack of their own.
  outside(f) { if (this.dead) return; const sp = this.x.__stack_pointer.value; this.x.__stack_pointer.value = this.x.events(); const r = this.guard(f); this.x.__stack_pointer.value = sp; return r; }
  guard(f) {
    try { return f(); } catch (e) {
      if (!this.dead) { this.dead = true; this.why = 0; this.error = e; }
      this.stopped?.(this.why, this.error);
    }
  }
  key(code, down) { const k = CHIRAL_KEYS[code]; if (k) this.outside(() => this.x.key(k, down ? 1 : 0)); return !!k; }
  letter(c) { this.outside(() => this.x.letter(c.charCodeAt(0))); }
  mouse(x, y, buttons) { this.outside(() => this.x.mouse(x, y, buttons)); }
  mouseBy(dx, dy, buttons) { this.outside(() => this.x.mouse_by(dx, dy, buttons)); }
  wheel(n) { this.outside(() => this.x.wheel(n)); }
  type(text) { for (const c of text) this.outside(() => this.x.char(c.charCodeAt(0))); }
  resume() {
    const x = this.x, frame = Number(x.frame()), v = new DataView(x.memory.buffer);
    this.saved = frame + this.SAVED;
    const paused = v.getUint32(frame + this.STARTED, true);
    x.__stack_pointer.value = v.getBigUint64(frame + this.SP, true);
    if (paused) x.asyncify_start_rewind(this.saved);
    v.setUint32(frame + this.STARTED, 1, true);
    x.run(BigInt(frame));
    if (x.asyncify_get_state() !== 1) throw new Error('a task ended without saying so');
    x.asyncify_stop_unwind();
    v.setBigUint64(frame + this.SP, x.__stack_pointer.value, true);
    x.__stack_pointer.value = x.events();
    x.pick(0);
  }
  // Call this for every picture the browser shows.
  step(budget = 14) {
    if (this.dead) return;
    const now = performance.now();
    let n = Math.floor((now - this.last) / 10);
    this.last = n > 20 ? now : this.last + n * 10;
    this.guard(() => {
      this.x.__stack_pointer.value = this.x.events();
      for (n = Math.min(n, 20); n > 0; n--) this.x.pick(1);
      this.waiting = false;
      while (!this.x.idle() && !this.waiting && performance.now() - now < budget) this.resume();
    });
  }
  picture(force) {
    let at;
    if (this.dead) { if (!this.x || this.last_picture) return null; this.last_picture = true; this.x.__stack_pointer.value = this.x.events(); at = Number(this.x.picture(1)); }   // what it showed as it stopped
    else at = Number(this.outside(() => this.x.picture(force ? 1 : 0)) || 0);
    return at ? new ImageData(new Uint8ClampedArray(this.x.memory.buffer, at, this.width * this.height * 4), this.width, this.height) : null;
  }
  unplug() { for (const a of this.asked.values()) a.stop.abort(); this.asked.clear(); const i = this.cable?.indexOf(this); if (i >= 0) this.cable.splice(i, 1); this.dead = true; }
}
if (typeof module !== 'undefined') module.exports = { ChiralComputer };
