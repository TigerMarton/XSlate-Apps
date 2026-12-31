// Daybook for the XSlate web UI. Reads and writes the same files the Daybook app keeps on the card
// (/.crosspoint/app-data/daybook/), so the device and this page always show one set of data.
CrossPoint.registerPlugin(async (container, api) => {
  'use strict';
  const DIR = '/.crosspoint/app-data/daybook/';
  const FILES = { e: DIR + 'events.txt', t: DIR + 'tasks.txt', l: DIR + 'lists.txt', s: DIR + 'settings.txt' };
  const LIM = { events: 400, tasks: 500, lists: 14, evFile: 96 * 1024, taskFile: 160 * 1024, title: 60, place: 60, note: 240, list: 30 };
  const MAIN = 1;
  const enc = new TextEncoder();

  // ---- dates: a day is a whole number of days since 1970-01-01, exactly as on the device ----
  const MS = 86400000;
  const pad = (n) => String(n).padStart(2, '0');
  const dim = (y, m) => (m === 2 ? ((y % 4 === 0 && y % 100 !== 0) || y % 400 === 0 ? 29 : 28) : [31, 0, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31][m - 1]);
  const dnum = (y, m, d) => Math.round(Date.UTC(y, m - 1, d) / MS);
  const civil = (day) => { const t = new Date(day * MS); return { y: t.getUTCFullYear(), m: t.getUTCMonth() + 1, d: t.getUTCDate() }; };
  const iso = (day) => { const c = civil(day); return String(c.y).padStart(4, '0') + '-' + pad(c.m) + '-' + pad(c.d); };
  const parseDay = (s) => {
    const m = /^(\d{4})-(\d{2})-(\d{2})$/.exec(s || '');
    if (!m) return null;
    const y = +m[1], mo = +m[2], d = +m[3];
    return y < 1970 || y > 2200 || mo < 1 || mo > 12 || d < 1 || d > dim(y, mo) ? null : dnum(y, mo, d);
  };
  const wd = (day) => (((day + 4) % 7) + 7) % 7;
  const isoWeek = (day) => { const th = day - ((wd(day) + 6) % 7) + 3; return Math.trunc((th - dnum(civil(th).y, 1, 1)) / 7) + 1; };
  const addMonths = (day, n) => { const c = civil(day), t = c.y * 12 + c.m - 1 + n, y = Math.floor(t / 12), m = (t % 12 + 12) % 12 + 1; return dnum(y, m, Math.min(c.d, dim(y, m))); };
  const now = new Date();
  const today = dnum(now.getFullYear(), now.getMonth() + 1, now.getDate());
  const DOW = ['Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat'];
  const DOWL = ['Sunday', 'Monday', 'Tuesday', 'Wednesday', 'Thursday', 'Friday', 'Saturday'];
  const MON = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October', 'November', 'December'];
  const nowMin = () => { const n = new Date(); return n.getHours() * 60 + n.getMinutes(); };
  const hm = (m) => pad(Math.floor(m / 60)) + ':' + pad(m % 60);
  const parseHm = (s) => { const p = /^(\d{1,2}):(\d{2})/.exec(s || ''); return p ? Math.min(+p[1] * 60 + +p[2], 1439) : 0; };
  const nice = (day) => { const c = civil(day); return DOW[wd(day)] + ' ' + c.d + ' ' + MON[c.m - 1].slice(0, 3); };

  // ---- text helpers ----
  // At most `max` bytes of UTF-8, never cutting a letter in half. Typed text also loses tabs and line breaks (the file's separators).
  const cut = (s, max) => {
    const cs = Array.from(String(s == null ? '' : s));
    while (cs.length && enc.encode(cs.join('')).length > max) cs.pop();
    return cs.join('');
  };
  const clip = (s, max) => cut(String(s == null ? '' : s).replace(/[\t\n\r]/g, ' '), max);
  const cap = (s) => { const cs = Array.from(s); if (cs.length) cs[0] = cs[0].toUpperCase(); return cs.join(''); };
  const esc = (s) => s.replace(/\\/g, '\\\\').replace(/\t/g, '\\t').replace(/\n/g, '\\n').replace(/\r/g, '');
  const unesc = (s) => {
    let o = '';
    for (let i = 0; i < s.length; i++) {
      if (s[i] === '\\' && i + 1 < s.length) { const n = s[++i]; o += n === 't' ? '\t' : n === 'n' ? '\n' : n; } else o += s[i];
    }
    return o;
  };
  const int = (s) => parseInt(s, 10) || 0;
  const clamp = (n, a, b) => Math.min(Math.max(n, a), b);

  // ---- the three files (same text format as DaybookCore.cpp) ----
  const parseEvents = (text) => {
    if (enc.encode(text).length > LIM.evFile) throw new Error('events file is too big');
    const out = [];
    for (const line of text.split('\n')) {
      if (out.length >= LIM.events) break;
      const f = line.split('\t');
      if (f[0] !== 'E' || f.length < 13) continue;
      const e = { id: int(f[1]) >>> 0, title: cut(unesc(f[2]), LIM.title) };
      e.start = parseDay(f[3]); e.end = parseDay(f[4]);
      if (e.start == null || e.end == null || e.end < e.start) continue;
      e.allDay = f[5] === '1';
      e.startMin = clamp(int(f[6]), 0, 1439); e.endMin = clamp(int(f[7]), 0, 1439);
      const r = int(f[8]); e.repeat = r >= 0 && r <= 5 ? r : 0;
      e.every = clamp(int(f[9]), 1, 999);
      e.until = f[10] !== '-' ? parseDay(f[10]) : null;
      e.place = cut(unesc(f[11]), LIM.place); e.note = cut(unesc(f[12]), LIM.note);
      e.from = f[13] ? cut(unesc(f[13]), 7) : '';  // who shared it, kept as the device wrote it
      e.dates = e.repeat === 5 && f[14] ? f[14].split(',').map(parseDay).filter((d) => d != null && d !== e.start).slice(0, 24) : [];  // hand-picked days
      out.push(e);
    }
    return out;
  };
  const putEvents = (v) => 'V1\n' + v.map((e) => ['E', e.id, esc(e.title), iso(e.start), iso(e.end), e.allDay ? 1 : 0, e.startMin, e.endMin, e.repeat, e.every, e.until != null ? iso(e.until) : '-', esc(e.place), esc(e.note)].concat(e.from || (e.dates && e.dates.length) ? [esc(e.from || '')] : [], e.dates && e.dates.length ? [e.dates.map(iso).join(',')] : []).join('\t') + '\n').join('');
  const parseTasks = (text) => {
    if (enc.encode(text).length > LIM.taskFile) throw new Error('tasks file is too big');
    const out = [];
    for (const line of text.split('\n')) {
      if (out.length >= LIM.tasks) break;
      const f = line.split('\t');
      if (f[0] !== 'T' || f.length < 8) continue;
      const t = { id: int(f[1]) >>> 0, list: int(f[2]) >>> 0, title: cut(unesc(f[3]), LIM.title) };
      t.created = parseDay(f[4]);
      if (!t.title || t.created == null) continue;
      t.due = f[5] !== '-' ? parseDay(f[5]) : null;
      t.doneOn = f[6] !== '-' ? parseDay(f[6]) : null;
      t.done = t.doneOn != null;
      t.note = cut(unesc(f[7]), LIM.note);
      t.doneMin = t.done && /^\d{1,4}$/.test(f[8] || '') && +f[8] < 1440 ? +f[8] : null;
      t.rep = t.due != null && +f[9] >= 1 && +f[9] <= 5 ? +f[9] : 0;
      t.every = t.rep && t.rep !== 5 ? Math.min(99, Math.max(1, +f[10] || 1)) : 1;
      t.from = f[11] ? cut(unesc(f[11]), 7) : '';
      t.star = f[12] === '1';
      t.dates = t.rep === 5 && f[13] ? [...new Set(f[13].split(',').map(parseDay).filter((d) => d != null && d !== t.due))].sort((a, b) => a - b).slice(0, 24) : [];
      if (t.rep === 5 && !t.dates.length) t.rep = 0;
      out.push(t);
    }
    return out;
  };
  const putTasks = (v) => 'V1\n' + v.map((t) => {
    const dates = t.rep === 5 && t.dates && t.dates.length ? t.dates : [];
    const f = ['T', t.id, t.list, esc(t.title), iso(t.created), t.due != null ? iso(t.due) : '-', t.done ? iso(t.doneOn) : '-', esc(t.note)];
    if (t.rep || t.from || t.star) {
      f.push(t.done && t.doneMin != null ? t.doneMin : '-', t.rep || 0, t.every || 1);
      if (t.from || t.star || dates.length) f.push(esc(t.from || ''));
      if (t.star || dates.length) f.push(t.star ? '1' : '0');
      if (dates.length) f.push(dates.map(iso).join(','));
    } else if (t.done && t.doneMin != null) f.push(t.doneMin);
    return f.join('\t') + '\n';
  }).join('');
  const parseLists = (text) => {
    const out = [];
    for (const line of text.split('\n')) {
      if (out.length >= LIM.lists) break;
      const f = line.split('\t');
      if (f[0] !== 'L' || f.length < 3) continue;
      const l = { id: int(f[1]) >>> 0, name: cut(unesc(f[2]), LIM.list) };
      if (l.id && l.name && !out.some((o) => o.id === l.id)) out.push(l);
    }
    return out;
  };
  const putLists = (v) => 'V1\n' + v.map((l) => 'L\t' + l.id + '\t' + esc(l.name) + '\n').join('');
  const repair = (d) => {
    if (!d.lists.some((l) => l.id === MAIN)) d.lists.unshift({ id: MAIN, name: "Main Tasks" });
    if (d.lists.length > LIM.lists) d.lists.length = LIM.lists;
    for (const t of d.tasks) if (!d.lists.some((l) => l.id === t.list)) t.list = MAIN;
  };
  const nextId = (v) => v.reduce((m, x) => Math.max(m, x.id), 0) + 1;

  // ---- the card: read, write ----
  // A missing file is empty; any other failure stops the operation, so a bad read can never be written back over good data.
  // Daybook 2.0 has no lock. A calendar locked by an older Daybook is opened once with its 2-digit number and written back plain.
  const SEALED = /^DBX1 ([0-9a-f]{8}) ([0-9a-f]{4})\n([0-9a-f]*)\s*$/;
  let KEY = -1;
  const nextRnd = (st) => { st.v = (st.v ^ (st.v << 13)) >>> 0; st.v = (st.v ^ (st.v >>> 17)) >>> 0; st.v = (st.v ^ (st.v << 5)) >>> 0; return st.v; };
  const seedFor = (key, nonce) => { const s = (Math.imul(key + 1, 0x9E3779B1) ^ nonce ^ 0x9E3779B9) >>> 0; return s === 0 ? 0x1234567 : s; };
  const chk = (bytes) => { let x = 2166136261; for (const b of bytes) { x = (x ^ b) >>> 0; x = Math.imul(x, 16777619) >>> 0; } return ((x >>> 16) ^ x) & 0xffff; };
  const lockOpen = (sealed, key) => {
    const m = SEALED.exec(sealed);
    if (!m || m[3].length % 2) return null;
    const st = { v: seedFor(key, parseInt(m[1], 16)) }, out = new Uint8Array(m[3].length / 2);
    for (let i = 0; i < out.length; i++) out[i] = (parseInt(m[3].substr(i * 2, 2), 16) ^ (nextRnd(st) >>> 16)) & 255;
    return chk(out) === parseInt(m[2], 16) ? new TextDecoder().decode(out) : null;
  };
  const rdRaw = async (path) => {
    const r = await fetch('/download?path=' + encodeURIComponent(path), { cache: 'no-store' });
    if (r.status === 404) return '';
    if (!r.ok) throw new Error('cannot read ' + path.split('/').pop() + ' (' + r.status + ')');
    return r.text();
  };
  const rd = async (path) => {
    const txt = await rdRaw(path);
    if (!txt.startsWith('DBX1')) return txt;
    if (KEY < 0) throw new Error('the calendar is locked: reload this page and enter the number');
    const plain = lockOpen(txt, KEY);
    if (plain == null) throw new Error('cannot open ' + path.split('/').pop() + ' with that number');
    return plain;
  };
  const wrBytes = async (path, bytes) => {
    let bin = '';
    for (let i = 0; i < bytes.length; i += 0x8000) bin += String.fromCharCode.apply(null, bytes.subarray(i, i + 0x8000));
    await api.writeFile(path, btoa(bin));
  };
  const wr = (path, text) => wrBytes(path, enc.encode(text));
  const load = async () => {
    const d = { events: parseEvents(await rd(FILES.e)), tasks: parseTasks(await rd(FILES.t)), lists: parseLists(await rd(FILES.l)), first: 1, weeks: true };
    repair(d);
    const s = await rd(FILES.s).catch(() => '');
    const first = /^first=(\d)/m.exec(s), weeks = /^weeks=(\d)/m.exec(s);
    if (first && [0, 1, 6].includes(+first[1])) d.first = +first[1];
    if (weeks) d.weeks = weeks[1] === '1';
    return d;
  };

  // ---- repeats: the same rules as occurrencesIn() on the device ----
  const occIn = (events, from, to) => {
    const out = [];
    events.forEach((ev, i) => {
      const dur = ev.end > ev.start ? ev.end - ev.start : 0;
      const add = (s) => { if (s + dur >= from && s <= to) out.push({ ev, i, start: s, end: s + dur }); };
      if (!ev.repeat) return add(ev.start);
      if (ev.repeat === 5) { add(ev.start); (ev.dates || []).forEach((d) => add(d)); return; }
      const every = Math.max(ev.every, 1), limit = ev.until != null ? Math.min(to, ev.until) : to;
      if (ev.repeat === 1 || ev.repeat === 2) {
        const per = every * (ev.repeat === 2 ? 7 : 1);
        let k = ev.start < from - dur ? Math.trunc((from - dur - ev.start) / per) : 0;
        for (let g = 0; g < 4000; g++, k++) { const s = ev.start + k * per; if (s > limit) break; add(s); }
      } else {
        const p = civil(ev.start), step = ev.repeat === 4 ? 12 * every : every, f = civil(from);
        let k = Math.max(Math.trunc((f.y * 12 + f.m - (p.y * 12 + p.m)) / step) - 1, 0);
        for (let g = 0; g < 4000; g++, k++) {
          const t = p.y * 12 + p.m - 1 + k * step, y = Math.floor(t / 12), m = t % 12 + 1;
          const s = dnum(y, m, Math.min(p.d, dim(y, m)));
          if (s > limit) break;
          add(s);
        }
      }
    });
    return out;
  };
  const sortOn = (list, day) => list.sort((a, b) => {
    const ka = a.ev.allDay || day !== a.start ? -1 : a.ev.startMin, kb = b.ev.allDay || day !== b.start ? -1 : b.ev.startMin;
    return ka - kb || (a.ev.title < b.ev.title ? -1 : a.ev.title > b.ev.title ? 1 : 0);
  });

  // Mark a task done / not done. A repeating task leaves a fresh copy for next time.
  const markDone = (tasks, t, want) => {
    t.done = want; t.doneOn = t.done ? today : null; t.doneMin = t.done ? nowMin() : null;
    if (t.done && t.rep && t.due != null && tasks.length < LIM.tasks) {
      const next = { ...t, id: nextId(tasks), created: today, done: false, doneOn: null, doneMin: null };
      let ok = true;
      if (t.rep === 5) {
        const pick = (t.dates || []).find((x) => x > t.due && x >= today);
        ok = pick != null;
        if (ok) { next.due = pick; next.dates = t.dates.filter((x) => x > pick); next.rep = next.dates.length ? 5 : 0; }
      } else {
        const n = Math.max(t.every || 1, 1);
        let due = t.due;
        for (let i = 0; i < 4000; i++) {
          due = t.rep === 1 ? due + n : t.rep === 2 ? due + 7 * n : addMonths(due, (t.rep === 4 ? 12 : 1) * n);
          if (due >= today) break;
        }
        next.due = due;
      }
      t.rep = 0; t.every = 1; t.dates = [];
      if (ok) tasks.push(next);
    }
  };
  // ---- operations: each re-reads the card first, changes one thing, writes it back, one at a time ----
  let chain = Promise.resolve();
  const op = (fn) => { const p = chain.then(fn); chain = p.catch(() => {}); return p; };
  const ops = {
    eventSave: (v) => op(async () => {
      const d = { events: parseEvents(await rd(FILES.e)) };
      const e = { title: cap(clip(v.title, LIM.title).trim()), place: clip(v.place, LIM.place), note: clip(v.note, LIM.note), allDay: !!v.allDay };
      if (!e.title) throw new Error('Give it a title');
      if (v.start == null) throw new Error('Pick a start date');
      e.start = v.start; e.end = v.end != null && v.end >= v.start ? v.end : v.start;
      e.startMin = e.allDay ? 0 : clamp(v.startMin | 0, 0, 1439); e.endMin = e.allDay ? 0 : clamp(v.endMin | 0, 0, 1439);
      e.repeat = clamp(v.repeat | 0, 0, 5); e.every = clamp(v.every | 0 || 1, 1, 999);
      e.dates = e.repeat === 5 ? [...new Set((v.dates || []).filter((x) => x != null && x !== e.start))].sort((a, b) => a - b).slice(0, 24) : [];
      if (e.repeat === 5 && !e.dates.length) e.repeat = 0;
      e.until = e.repeat && e.repeat !== 5 && v.until != null && v.until >= e.start ? v.until : null;
      const at = v.id ? d.events.findIndex((x) => x.id === v.id) : -1;
      if (at >= 0) { e.id = v.id; e.from = d.events[at].from || ''; d.events[at] = e; } else {
        if (d.events.length >= LIM.events) throw new Error('The event list is full');
        e.id = nextId(d.events); d.events.push(e);
      }
      await wr(FILES.e, putEvents(d.events));
    }),
    // from = the day of one occurrence: delete it and every later one (the whole event when it is the first).
    eventDelete: (id, from) => op(async () => {
      const ev = parseEvents(await rd(FILES.e)), at = ev.findIndex((x) => x.id === id);
      if (at < 0) throw new Error('That event is already gone');
      const was = { ...ev[at], dates: (ev[at].dates || []).slice() };
      const e = ev[at];
      if (from != null && e.repeat && from > e.start) {
        if (e.repeat === 5) { e.dates = e.dates.filter((d) => d < from); if (!e.dates.length) e.repeat = 0; } else e.until = from - 1;
        await wr(FILES.e, putEvents(ev));
        return { ev: was, at, replace: true };
      }
      ev.splice(at, 1);
      await wr(FILES.e, putEvents(ev));
      return { ev: was, at };
    }),
    eventRestore: (r) => op(async () => {
      const ev = parseEvents(await rd(FILES.e));
      const back = { ...r.ev };
      const same = r.replace ? ev.findIndex((x) => x.id === back.id) : -1;
      if (same >= 0) { ev[same] = back; await wr(FILES.e, putEvents(ev)); return; }
      if (ev.length >= LIM.events) throw new Error('The event list is full');
      if (ev.some((x) => x.id === back.id)) back.id = nextId(ev);
      ev.splice(Math.min(r.at, ev.length), 0, back);
      await wr(FILES.e, putEvents(ev));
    }),
    taskSave: (v) => op(async () => {
      const d = { tasks: parseTasks(await rd(FILES.t)), lists: parseLists(await rd(FILES.l)) };
      repair(d);
      const t = { title: cap(clip(v.title, LIM.title).trim()), note: clip(v.note, LIM.note), list: d.lists.some((l) => l.id === v.list) ? v.list : MAIN, due: v.due != null ? v.due : null, star: !!v.star };
      if (!t.title) throw new Error('Give it a title');
      t.rep = t.due != null ? clamp(v.rep | 0, 0, 5) : 0;
      t.every = t.rep && t.rep !== 5 ? clamp(v.every | 0 || 1, 1, 99) : 1;
      t.dates = t.rep === 5 ? [...new Set((v.dates || []).filter((x) => x != null && x !== t.due))].sort((a, b) => a - b).slice(0, 24) : [];
      if (t.rep === 5 && !t.dates.length) t.rep = 0;
      const at = v.id ? d.tasks.findIndex((x) => x.id === v.id) : -1;
      if (at >= 0) { const o = d.tasks[at]; Object.assign(t, { id: o.id, created: o.created, done: o.done, doneOn: o.doneOn, doneMin: o.doneMin, from: o.from || '' }); d.tasks[at] = t; } else {
        if (d.tasks.length >= LIM.tasks) throw new Error('The task list is full');
        Object.assign(t, { id: nextId(d.tasks), created: today, done: false, doneOn: null, doneMin: null }); d.tasks.push(t);
      }
      await wr(FILES.t, putTasks(d.tasks));
    }),
    taskToggle: (id) => op(async () => {
      const d = { tasks: parseTasks(await rd(FILES.t)) }, t = d.tasks.find((x) => x.id === id);
      if (!t) throw new Error('That task is already gone');
      markDone(d.tasks, t, !t.done);
      await wr(FILES.t, putTasks(d.tasks));
    }),
    // Select several: one read, one write per file. `was` holds the old text, so Undo can put it straight back.
    bulkDone: (ids, want) => op(async () => {
      const ts = parseTasks(await rd(FILES.t)), I = new Set(ids);
      let n = 0;
      for (const t of ts.slice()) if (I.has(t.id) && t.done !== want) { markDone(ts, t, want); n++; }
      if (!n) throw new Error(want ? 'Already done' : 'Already not done');
      await wr(FILES.t, putTasks(ts));
      return n;
    }),
    bulkDelete: (evIds, tkIds) => op(async () => {
      const was = { e: await rd(FILES.e), t: await rd(FILES.t) }, ev = parseEvents(was.e), ts = parseTasks(was.t);
      const E = new Set(evIds), T = new Set(tkIds), ne = ev.filter((x) => !E.has(x.id)), nt = ts.filter((x) => !T.has(x.id));
      const n = ev.length - ne.length + ts.length - nt.length;
      if (!n) throw new Error('Nothing to delete');
      const was2 = {};
      if (ne.length !== ev.length) { was2.e = was.e; await wr(FILES.e, putEvents(ne)); }
      if (nt.length !== ts.length) { was2.t = was.t; await wr(FILES.t, putTasks(nt)); }
      return { was: was2, n };
    }),
    // to = the day they should land on. Each item moves by (to - its own day), so a repeating event moves as a whole series.
    // days = Map of 'e<id>' / 't<id>' -> the day the item was shown on.
    bulkMoveDay: (days, to) => op(async () => {
      const was = { e: await rd(FILES.e), t: await rd(FILES.t) }, ev = parseEvents(was.e), ts = parseTasks(was.t), was2 = {};
      let n = 0;
      for (const e of ev) {
        const from = days.get('e' + e.id);
        if (from == null) continue;
        const dl = to - from;
        e.start += dl; e.end += dl;
        if (e.until != null) e.until += dl;
        e.dates = (e.dates || []).map((x) => x + dl);
        n++;
      }
      for (const t of ts) {
        if (!days.has('t' + t.id)) continue;
        const dl = t.due == null ? 0 : to - days.get('t' + t.id);
        t.due = to;
        t.dates = (t.dates || []).map((x) => x + dl);
        n++;
      }
      if (!n) throw new Error('Nothing to move');
      if (ev.some((e) => days.has('e' + e.id))) { was2.e = was.e; await wr(FILES.e, putEvents(ev)); }
      if (ts.some((t) => days.has('t' + t.id))) { was2.t = was.t; await wr(FILES.t, putTasks(ts)); }
      return { was: was2, n };
    }),
    bulkMoveList: (ids, list) => op(async () => {
      const d = { tasks: parseTasks(await rd(FILES.t)), lists: parseLists(await rd(FILES.l)) };
      repair(d);
      if (!d.lists.some((l) => l.id === list)) throw new Error('That list is gone');
      const I = new Set(ids), was = await rd(FILES.t);
      let n = 0;
      for (const t of d.tasks) if (I.has(t.id) && t.list !== list) { t.list = list; n++; }
      if (!n) throw new Error('Already in that list');
      await wr(FILES.t, putTasks(d.tasks));
      return { was: { t: was }, n };
    }),
    bulkUndo: (was) => op(async () => {
      if (was.e != null) await wr(FILES.e, was.e);
      if (was.t != null) await wr(FILES.t, was.t);
    }),
    taskDelete: (id) => op(async () => {
      const ts = parseTasks(await rd(FILES.t)), at = ts.findIndex((x) => x.id === id);
      if (at < 0) throw new Error('That task is already gone');
      const gone = ts.splice(at, 1)[0];
      await wr(FILES.t, putTasks(ts));
      return { t: gone, at };
    }),
    taskRestore: (r) => op(async () => {
      const ts = parseTasks(await rd(FILES.t)), ls = parseLists(await rd(FILES.l));
      if (ts.length >= LIM.tasks) throw new Error('The task list is full');
      const back = { ...r.t };
      if (ts.some((x) => x.id === back.id)) back.id = nextId(ts);
      if (!ls.some((l) => l.id === back.list)) back.list = MAIN;
      ts.splice(Math.min(r.at, ts.length), 0, back);
      await wr(FILES.t, putTasks(ts));
    }),
    listAdd: (name) => op(async () => {
      const d = { tasks: [], lists: parseLists(await rd(FILES.l)) };
      repair(d);
      name = cap(clip(name, LIM.list).trim());
      if (!name) throw new Error('Give the list a name');
      if (d.lists.length >= LIM.lists) throw new Error('That is the most lists there can be');
      const l = { id: nextId(d.lists), name };
      d.lists.push(l);
      await wr(FILES.l, putLists(d.lists));
      return l.id;
    }),
    listRename: (id, name) => op(async () => {
      const d = { tasks: [], lists: parseLists(await rd(FILES.l)) };
      repair(d);
      name = cap(clip(name, LIM.list).trim());
      const l = d.lists.find((x) => x.id === id);
      if (!name || !l) throw new Error('Cannot rename that list');
      l.name = name;
      await wr(FILES.l, putLists(d.lists));
    }),
    // dir -1 = one place earlier (left), +1 = later. The order is the order in lists.txt, and the order the app shows.
    listMove: (id, dir) => op(async () => {
      const d = { tasks: [], lists: parseLists(await rd(FILES.l)) };
      repair(d);
      const at = d.lists.findIndex((x) => x.id === id), to = at + dir;
      if (at < 0 || to < 0 || to >= d.lists.length) return;
      [d.lists[at], d.lists[to]] = [d.lists[to], d.lists[at]];
      await wr(FILES.l, putLists(d.lists));
    }),
    listDelete: (id) => op(async () => {
      const d = { tasks: parseTasks(await rd(FILES.t)), lists: parseLists(await rd(FILES.l)) };
      repair(d);
      if (id === MAIN || !d.lists.some((x) => x.id === id)) throw new Error('That list cannot be deleted');
      const list = d.lists.find((l) => l.id === id), at = d.lists.indexOf(list), tasks = d.tasks.filter((t) => t.list === id);
      d.tasks = d.tasks.filter((t) => t.list !== id);
      d.lists = d.lists.filter((l) => l.id !== id);
      await wr(FILES.t, putTasks(d.tasks));
      await wr(FILES.l, putLists(d.lists));
      return { list, at, tasks };
    }),
    listRestore: (r) => op(async () => {
      const d = { tasks: parseTasks(await rd(FILES.t)), lists: parseLists(await rd(FILES.l)) };
      repair(d);
      if (d.lists.length >= LIM.lists) throw new Error('That is the most lists there can be');
      const list = { ...r.list };
      if (d.lists.some((l) => l.id === list.id)) list.id = nextId(d.lists);
      d.lists.splice(Math.min(r.at, d.lists.length), 0, list);
      for (const t of r.tasks) if (d.tasks.length < LIM.tasks) d.tasks.push({ ...t, id: d.tasks.some((x) => x.id === t.id) ? nextId(d.tasks) : t.id, list: list.id });
      await wr(FILES.t, putTasks(d.tasks));
      await wr(FILES.l, putLists(d.lists));
    }),
  };
  // ---- backup: the whole calendar in one .ics file ----
  // Real VEVENT / VTODO entries (any calendar app can read them) plus X-DAYBOOK-* lines that hold the exact records,
  // so a restore brings back everything: repeats, picked days, lists, stars, @names and settings.
  const EOL = '\r\n';
  const icsEsc = (s) => String(s).replace(/\\/g, '\\\\').replace(/;/g, '\\;').replace(/,/g, '\\,').replace(/\r?\n/g, '\\n');
  const icsUnesc = (s) => {
    let o = '';
    for (let i = 0; i < s.length; i++) {
      if (s[i] === '\\' && i + 1 < s.length) { const n = s[++i]; o += n === 'n' || n === 'N' ? '\n' : n; } else o += s[i];
    }
    return o;
  };
  // 75 octets a line; a longer line continues on the next one after a space. Never cuts a letter in half.
  const fold = (line) => {
    const out = []; let cur = '', bytes = 0;
    for (const ch of line) {
      const n = enc.encode(ch).length;
      if (bytes + n > 75) { out.push(cur); cur = ' '; bytes = 1; }
      cur += ch; bytes += n;
    }
    out.push(cur);
    return out.join(EOL);
  };
  const d8 = (day) => iso(day).replace(/-/g, '');
  const dt8 = (day, min) => d8(day) + 'T' + pad(Math.floor(min / 60)) + pad(min % 60) + '00';
  const utc = (date) => date.toISOString().replace(/[-:]/g, '').replace(/\.\d+/, '');
  const utcAt = (day, min) => { const c = civil(day); return utc(new Date(c.y, c.m - 1, c.d, Math.floor(min / 60), min % 60)); };
  const FREQ = ['', 'DAILY', 'WEEKLY', 'MONTHLY', 'YEARLY'];
  const rrule = (rep, every, until, allDay) => 'RRULE:FREQ=' + FREQ[rep] + (every > 1 ? ';INTERVAL=' + every : '') + (until != null ? ';UNTIL=' + d8(until) + (allDay ? '' : 'T235959') : '');
  const recOf = (put, x) => put([x]).slice(3).replace(/\n$/, '');  // one record, without the "V1" line
  const makeIcs = (ev, ts, ls, settings, now) => {
    const stamp = utc(now), L = ['BEGIN:VCALENDAR', 'VERSION:2.0', 'PRODID:-//Daybook//Backup//EN', 'CALSCALE:GREGORIAN', 'X-WR-CALNAME:Daybook backup', 'X-DAYBOOK-BACKUP:1'];
    for (const l of ls) L.push('X-DAYBOOK-LIST:' + icsEsc(recOf(putLists, l)));
    for (const line of settings.split('\n')) if (line.trim()) L.push('X-DAYBOOK-SETTINGS:' + icsEsc(line.trim()));
    const listName = (id) => (ls.find((l) => l.id === id) || { name: '' }).name;
    for (const e of ev) {
      L.push('BEGIN:VEVENT', 'UID:e' + e.id + '@daybook', 'DTSTAMP:' + stamp, 'SUMMARY:' + icsEsc(e.title));
      if (e.allDay) L.push('DTSTART;VALUE=DATE:' + d8(e.start), 'DTEND;VALUE=DATE:' + d8(e.end + 1));
      else { L.push('DTSTART:' + dt8(e.start, e.startMin)); if (e.endMin > 0 || e.end > e.start) L.push('DTEND:' + dt8(e.end, e.endMin)); }
      if (e.repeat >= 1 && e.repeat <= 4) L.push(rrule(e.repeat, e.every, e.until, e.allDay));
      if (e.repeat === 5 && e.dates.length) L.push(e.allDay ? 'RDATE;VALUE=DATE:' + e.dates.map(d8).join(',') : 'RDATE:' + e.dates.map((d) => dt8(d, e.startMin)).join(','));
      if (e.place) L.push('LOCATION:' + icsEsc(e.place));
      if (e.note) L.push('DESCRIPTION:' + icsEsc(e.note));
      L.push('X-DAYBOOK-REC:' + icsEsc(recOf(putEvents, e)), 'END:VEVENT');
    }
    for (const t of ts) {
      L.push('BEGIN:VTODO', 'UID:t' + t.id + '@daybook', 'DTSTAMP:' + stamp, 'SUMMARY:' + icsEsc(t.title));
      if (t.created != null) L.push('CREATED:' + utcAt(t.created, 0));
      if (t.due != null) L.push('DTSTART;VALUE=DATE:' + d8(t.due), 'DUE;VALUE=DATE:' + d8(t.due));
      if (t.done) L.push('STATUS:COMPLETED', 'COMPLETED:' + utcAt(t.doneOn, t.doneMin != null ? t.doneMin : 0)); else L.push('STATUS:NEEDS-ACTION');
      if (t.star) L.push('PRIORITY:1');
      if (listName(t.list)) L.push('CATEGORIES:' + icsEsc(listName(t.list)));
      if (t.rep >= 1 && t.rep <= 4) L.push(rrule(t.rep, t.every, null, true));
      if (t.rep === 5 && t.dates.length) L.push('RDATE;VALUE=DATE:' + t.dates.map(d8).join(','));
      if (t.note) L.push('DESCRIPTION:' + icsEsc(t.note));
      L.push('X-DAYBOOK-REC:' + icsEsc(recOf(putTasks, t)), 'END:VTODO');
    }
    L.push('END:VCALENDAR');
    return L.map(fold).join(EOL) + EOL;
  };
  const makeBackup = async (now = new Date()) => {
    const ev = parseEvents(await rd(FILES.e)), d = { tasks: parseTasks(await rd(FILES.t)), lists: parseLists(await rd(FILES.l)) };
    repair(d);
    return makeIcs(ev, d.tasks, d.lists, (await rd(FILES.s).catch(() => '')).replace(/\s*$/, ''), now);
  };
  // The records out of a Daybook .ics (unfolded, unescaped), as the card's own file texts.
  const readIcs = (t) => {
    const lines = t.replace(/\r\n/g, '\n').replace(/\n[ \t]/g, '').split('\n');
    let mark = false;
    const ev = [], ts = [], ls = [], st = [];
    for (const raw of lines) {
      const i = raw.indexOf(':');
      if (i < 1) continue;
      const name = raw.slice(0, i).toUpperCase(), val = raw.slice(i + 1);
      if (name === 'X-DAYBOOK-BACKUP') mark = val.trim() === '1';
      else if (name === 'X-DAYBOOK-REC') { const r = icsUnesc(val); if (r.startsWith('E\t')) ev.push(r); else if (r.startsWith('T\t')) ts.push(r); }
      else if (name === 'X-DAYBOOK-LIST') { const r = icsUnesc(val); if (r.startsWith('L\t')) ls.push(r); }
      else if (name === 'X-DAYBOOK-SETTINGS') st.push(icsUnesc(val));
    }
    if (!mark) throw new Error('This is not a Daybook backup file. Only a .ics made by Daybook\u2019s Backup can be restored');
    const join = (v) => 'V1\n' + v.map((x) => x + '\n').join('');
    return { events: join(ev), tasks: join(ts), lists: join(ls), settings: st.join('\n') };
  };
  // The older text backup (kept readable): "=====name.txt=====" lines split the parts.
  const readTxt = (t) => {
    const marks = [...t.matchAll(/^=====(events|tasks|lists|settings)\.txt=====\n/gm)], part = {};
    marks.forEach((m, i) => { part[m[1]] = t.slice(m.index + m[0].length, i + 1 < marks.length ? marks[i + 1].index : t.length); });
    return { events: part.events, tasks: part.tasks, lists: part.lists, settings: part.settings || '' };
  };
  // Checks a backup file completely before anything is written. Throws a message the user can read.
  const parseBackup = (raw) => {
    const t = String(raw).replace(/^\uFEFF/, '').replace(/\r\n/g, '\n');
    let part;
    if (/^\s*BEGIN:VCALENDAR/i.test(t)) part = readIcs(t);
    else if (t.startsWith('DAYBOOK-BACKUP 1\n')) part = readTxt(t);
    else throw new Error('This is not a Daybook backup file');
    for (const k of ['events', 'tasks', 'lists']) if (part[k] == null || !part[k].startsWith('V1')) throw new Error('The backup is damaged: no ' + k);
    const ev = parseEvents(part.events), d = { tasks: parseTasks(part.tasks), lists: parseLists(part.lists) };
    repair(d);
    const out = { events: putEvents(ev), tasks: putTasks(d.tasks), lists: putLists(d.lists), settings: '', ne: ev.length, nt: d.tasks.length, nl: d.lists.length };
    if (out.events.length > LIM.evFile || out.tasks.length > LIM.taskFile) throw new Error('The backup is too big for the card');
    const st = (part.settings || '').replace(/\s*$/, '');
    if (st && st.length < 480 && st.split('\n').every((l) => /^[A-Za-z0-9_]+=.*$/.test(l))) out.settings = st + '\n';
    return out;
  };
  // Replaces the calendar on the card. Returns what was there before, so the page can offer Undo.
  const putCalendar = async (b) => {
    const was = { events: putEvents(parseEvents(await rd(FILES.e))), tasks: putTasks(parseTasks(await rd(FILES.t))), lists: putLists(parseLists(await rd(FILES.l))), settings: (await rd(FILES.s).catch(() => '')).replace(/\s*$/, '\n').replace(/^\n$/, '') };
    await wr(FILES.e, b.events); await wr(FILES.t, b.tasks); await wr(FILES.l, b.lists);
    if (b.settings) await wr(FILES.s, b.settings);
    return was;
  };
  ops.restore = (b) => op(() => putCalendar(b));
  // Merge: keeps everything on the card and adds what the backup has and the card lacks. Nothing is removed or changed.
  // Same rules as the app: an event with the same title, day(s), time and repeat, or a task with the same title, list and due day,
  // counts as already there; lists match by name (the main list always matches the main list). Settings are left alone.
  const mergeCalendar = (cur, b) => {
    const be = parseEvents(b.events), bd = { tasks: parseTasks(b.tasks), lists: parseLists(b.lists) };
    repair(bd);
    const out = { events: cur.events.slice(), tasks: cur.tasks.slice(), lists: cur.lists.slice(), ne: 0, nt: 0, nl: 0, had: 0, full: false };
    for (const e of be) {
      if (out.events.some((o) => o.title === e.title && o.start === e.start && o.end === e.end && o.allDay === e.allDay && (e.allDay || o.startMin === e.startMin) && o.repeat === e.repeat)) { out.had++; continue; }
      if (out.events.length >= LIM.events) { out.full = true; break; }
      out.events.push({ ...e, dates: (e.dates || []).slice(), id: nextId(out.events) }); out.ne++;
    }
    const map = new Map();
    for (const l of bd.lists) {
      let mine = out.lists.find((o) => o.name.toLowerCase() === l.name.toLowerCase() || (l.id === MAIN && o.id === MAIN));
      if (!mine && out.lists.length < LIM.lists) { mine = { id: nextId(out.lists), name: l.name }; out.lists.push(mine); out.nl++; }
      if (mine) map.set(l.id, mine.id);
    }
    const first = out.lists.length ? out.lists[0].id : MAIN;
    for (const t of bd.tasks) {
      const list = map.has(t.list) ? map.get(t.list) : first;
      if (out.tasks.some((o) => o.list === list && o.title === t.title && (o.due == null) === (t.due == null) && (t.due == null || o.due === t.due))) { out.had++; continue; }
      if (out.tasks.length >= LIM.tasks) { out.full = true; break; }
      out.tasks.push({ ...t, dates: (t.dates || []).slice(), id: nextId(out.tasks), list }); out.nt++;
    }
    return out;
  };
  // Returns { was, plan }: what the card held before (for Undo) and what was added.
  ops.merge = (b) => op(async () => {
    const d = { events: parseEvents(await rd(FILES.e)), tasks: parseTasks(await rd(FILES.t)), lists: parseLists(await rd(FILES.l)) };
    repair(d);
    const was = { events: putEvents(parseEvents(await rd(FILES.e))), tasks: putTasks(parseTasks(await rd(FILES.t))), lists: putLists(parseLists(await rd(FILES.l))), settings: (await rd(FILES.s).catch(() => '')).replace(/\s*$/, '\n').replace(/^\n$/, '') };
    const plan = mergeCalendar(d, b);
    if (plan.ne) await wr(FILES.e, putEvents(plan.events));
    if (plan.nl) await wr(FILES.l, putLists(plan.lists));
    if (plan.nt) await wr(FILES.t, putTasks(plan.tasks));
    return { was, plan };
  });


  // ---- sleep image: a picture with the day's agenda baked into it, saved as the card's /sleep.bmp ----
  // The device's own agenda card only shows on its built-in sleep screens. A custom picture cannot get one, so the text is
  // drawn into the picture here. It shows the time it was made ("as of"): it is only as fresh as the last time it was saved.
  const SW = 480, SH = 800, SLEEP = '/sleep.bmp', BG = DIR + 'sleep-bg.jpg', CARD = DIR + 'sleep-card.txt';
  const clock = (min, twelve) => {
    const m = ((min % 1440) + 1440) % 1440, hr = Math.floor(m / 60);
    return twelve ? (hr % 12 === 0 ? 12 : hr % 12) + ':' + pad(m % 60) + ' ' + (hr < 12 ? 'AM' : 'PM') : hm(m);
  };
  // As on the device: a timed event is over once its end has passed (no end = one hour), an all-day one never is.
  const evOver = (e, o, day, nowM) => {
    if (e.allDay || o.end > day) return false;
    let end = 1440;
    if (o.start < day) { if (e.endMin > 0) end = e.endMin; } else end = e.endMin > e.startMin ? e.endMin : e.startMin + 60;
    return nowM >= end;
  };
  const agendaOf = (events, tasks, day, nowM, twelve) => {
    const tag = (f) => (f ? ' @' + f : '');
    const occ = (dy) => sortOn(occIn(events, dy, dy).filter((o) => o.start <= dy && dy <= o.end), dy);
    const when = (e, o, dy) => (e.allDay ? '' : o.start < dy ? (o.end === dy && e.endMin > 0 ? 'until ' + clock(e.endMin, twelve) : '') : clock(e.startMin, twelve));
    const evLine = (o, dy) => { const w = when(o.ev, o, dy); return (w ? w + ' - ' : '') + o.ev.title + tag(o.ev.from); };
    const open = (dy) => tasks.filter((t) => !t.done && t.due === dy).sort((x, y) => (+!!y.star) - (+!!x.star) || x.id - y.id);
    const taskLine = (t) => (t.star ? '\u2605 ' : '') + t.title + tag(t.from);
    const a = { today: [], tomorrow: [], overdue: tasks.filter((t) => !t.done && t.due != null && t.due < day).length, past: 0 };
    for (const o of occ(day)) { if (evOver(o.ev, o, day, nowM)) a.past++; else a.today.push({ k: 'ev', text: evLine(o, day) }); }
    open(day).forEach((t) => a.today.push({ k: 'task', text: taskLine(t) }));
    occ(day + 1).forEach((o) => a.tomorrow.push({ k: 'ev', text: evLine(o, day + 1) }));
    open(day + 1).forEach((t) => a.tomorrow.push({ k: 'task', text: taskLine(t) }));
    return a;
  };
  // Size 0 = the heading and the counts, 1 = normal, 2 = large. Rows that do not fit become "+N more".
  const sleepLines = (a, o) => {
    if (o.size === 0) return [{ k: 'sum', text: 'Due ' + a.overdue + '  \u00b7  Today ' + a.today.length + (o.tomorrow ? '  \u00b7  Tomorrow ' + a.tomorrow.length : '') }];
    const cap = o.size === 1 ? 7 : 12, tcap = o.size === 1 ? 2 : 4, tom = [];
    if (o.tomorrow && a.tomorrow.length) {
      const n = Math.min(a.tomorrow.length, tcap);
      tom.push({ k: 'tomh', text: 'Tomorrow' });
      a.tomorrow.slice(0, n).forEach((it) => tom.push({ k: it.k === 'task' ? 'ttask' : 'tev', text: it.text }));
      if (a.tomorrow.length > n) tom.push({ k: 'more', text: '+' + (a.tomorrow.length - n) + ' more' });
    }
    const rows = [];
    if (a.overdue) rows.push({ k: 'over', text: a.overdue + ' overdue' });
    a.today.forEach((it) => rows.push({ k: it.k, text: it.text }));
    if (!rows.length) rows.push({ k: 'none', text: 'Nothing today' });
    const room = Math.max(cap - tom.length, 4);
    const out = rows.length > room ? rows.slice(0, room - 1).concat({ k: 'more', text: '+' + (rows.length - (room - 1)) + ' more' }) : rows;
    return tom.length ? out.concat({ k: 'rule', text: '' }, tom) : out;
  };
  const headText = (day, nowM, twelve) => { const c = civil(day); return DOW[wd(day)] + ' ' + c.d + ' ' + MON[c.m - 1].slice(0, 3) + ' - as of ' + clock(nowM, twelve); };
  // [font px, line px] of each kind of row. No drawing here: the heights are known before anything is painted.
  const ROW = { head: [34, 46], sum: [26, 40], over: [27, 38], ev: [27, 36], task: [27, 36], none: [27, 38], more: [23, 30], rule: [0, 18], tomh: [25, 34], tev: [25, 32], ttask: [25, 32] };
  const cardPlan = (head, lines, size) => {
    const K = size === 2 ? 0.88 : 1, M = 14, PAD = 20;
    let y = M + PAD;
    const items = [{ k: 'head', text: head }].concat(lines).map((r) => {
      const fs = Math.round(ROW[r.k][0] * K), lh = Math.round(ROW[r.k][1] * K), it = { k: r.k, text: r.text, fs, lh, top: y, base: Math.round(y + (lh - fs) / 2 + fs * 0.8) };
      y += lh; return it;
    });
    const ph = y + PAD - M;
    return { items, h: ph + 2 * M, panel: { x: M, y: M, w: SW - 2 * M, h: ph }, pad: PAD };
  };
  // Photo: RGBA -> gray with brightness and contrast (-50..50 each).
  const toGray = (rgba, bright, contrast) => {
    const n = rgba.length >> 2, g = new Uint8ClampedArray(n), c = 1 + contrast / 100, b = bright * 1.28;
    for (let i = 0; i < n; i++) g[i] = (((77 * rgba[i * 4] + 150 * rgba[i * 4 + 1] + 29 * rgba[i * 4 + 2]) >> 8) - 128) * c + 128 + b;
    return g;
  };
  const quant4 = (g) => Math.min(3, Math.max(0, Math.round(g / 85)));
  // Floyd-Steinberg onto the screen's four grays (0, 85, 170, 255), alternating direction row by row. Returns 0..3 per pixel.
  const dither4 = (gray, w, h) => {
    const out = new Uint8Array(w * h);
    let e0 = new Float32Array(w + 2), e1 = new Float32Array(w + 2);
    for (let y = 0; y < h; y++) {
      const ltr = (y & 1) === 0, dir = ltr ? 1 : -1;
      e1.fill(0);
      for (let i = 0; i < w; i++) {
        const x = ltr ? i : w - 1 - i, v = Math.min(255, Math.max(0, gray[y * w + x] + e0[x + 1])), q = quant4(v), err = v - q * 85;
        out[y * w + x] = q;
        e0[x + 1 + dir] += (err * 7) / 16; e1[x + 1 - dir] += (err * 3) / 16; e1[x + 1] += (err * 5) / 16; e1[x + 1 + dir] += err / 16;
      }
      const t = e0; e0 = e1; e1 = t;
    }
    return out;
  };
  // The card (RGBA, SW wide, on a transparent ground) over the picture: its pixels are snapped to the four grays, not dithered, so the text stays crisp.
  const overlayCard = (idx, rgba, y0) => {
    const ch = rgba.length / 4 / SW;
    for (let y = 0; y < ch; y++) {
      const yy = y0 + y;
      if (yy < 0 || yy >= SH) continue;
      for (let x = 0; x < SW; x++) { const p = (y * SW + x) * 4; if (rgba[p + 3] >= 128) idx[yy * SW + x] = quant4((77 * rgba[p] + 150 * rgba[p + 1] + 29 * rgba[p + 2]) >> 8); }
    }
  };
  // A 2-bit BMP with the four grays as its palette: the device shows each index as that gray, no further dithering.
  const bmp2 = (idx, w, h) => {
    const rb = ((w * 2 + 31) >> 5) << 2, size = 70 + rb * h, b = new Uint8Array(size), v = new DataView(b.buffer);
    b[0] = 0x42; b[1] = 0x4d; v.setUint32(2, size, true); v.setUint32(10, 70, true);
    v.setUint32(14, 40, true); v.setInt32(18, w, true); v.setInt32(22, h, true); v.setUint16(26, 1, true); v.setUint16(28, 2, true);
    v.setUint32(34, rb * h, true); v.setUint32(38, 2835, true); v.setUint32(42, 2835, true); v.setUint32(46, 4, true); v.setUint32(50, 4, true);
    [0, 85, 170, 255].forEach((g, i) => { b[54 + i * 4] = g; b[55 + i * 4] = g; b[56 + i * 4] = g; });
    for (let y = 0; y < h; y++) {
      const row = 70 + (h - 1 - y) * rb;
      for (let x = 0; x < w; x++) b[row + (x >> 2)] |= idx[y * w + x] << (6 - (x & 3) * 2);
    }
    return b;
  };
  // The card's own settings, kept next to the picture so a later "Save" needs no new pick. A line each: key=value.
  const CARD_DEF = { size: 1, tomorrow: true, pos: 'b', panel: 'l', bright: 0, contrast: 0, auto: false, clock12: false };
  const parseCard = (text) => {
    const c = { ...CARD_DEF }, g = (k) => { const m = new RegExp('^' + k + '=(.*)$', 'm').exec(text || ''); return m ? m[1].trim() : null; };
    const int = (k, lo, hi, d) => { const v = g(k); return v != null && /^-?\d+$/.test(v) && +v >= lo && +v <= hi ? +v : d; };
    c.size = int('size', 0, 2, c.size); c.bright = int('bright', -50, 50, 0); c.contrast = int('contrast', -50, 50, 0);
    for (const k of ['tomorrow', 'auto', 'clock12']) { const v = g(k); if (v === '0' || v === '1') c[k] = v === '1'; }
    if (['t', 'b'].includes(g('pos'))) c.pos = g('pos');
    if (['l', 'd'].includes(g('panel'))) c.panel = g('panel');
    return c;
  };
  const putCard = (c) => 'V1\nsize=' + c.size + '\ntomorrow=' + +c.tomorrow + '\npos=' + c.pos + '\npanel=' + c.panel + '\nbright=' + c.bright + '\ncontrast=' + c.contrast + '\nauto=' + +c.auto + '\nclock12=' + +c.clock12 + '\n';
  const bakeIdx = (photoRgba, c, d, when) => {
    const idx = dither4(toGray(photoRgba, c.bright, c.contrast), SW, SH), day = dnum(when.getFullYear(), when.getMonth() + 1, when.getDate()), nowM = when.getHours() * 60 + when.getMinutes();
    const plan = cardPlan(headText(day, nowM, c.clock12), sleepLines(agendaOf(d.events, d.tasks, day, nowM, c.clock12), c), c.size);
    return { idx, plan, day, nowM };
  };

  if (window.__dbkTest) window.__dbkTest = { parseEvents, putEvents, parseTasks, putTasks, parseLists, putLists, occIn, ops, makeBackup, makeIcs, parseBackup, mergeCalendar, agendaOf, sleepLines, cardPlan, headText, toGray, dither4, overlayCard, bmp2, quant4, parseCard, putCard, load, lockOpen, iso, parseDay, dnum, clip, cap };

  // ---- the page ----
  const h = (tag, props, ...kids) => {
    const n = document.createElement(tag);
    for (const [k, v] of Object.entries(props || {})) {
      if (k === 'class') n.className = v; else if (k.startsWith('on')) n[k] = v; else if (k in n) n[k] = v; else n.setAttribute(k, v);
    }
    for (const c of kids.flat()) if (c != null && c !== false) n.append(c);
    return n;
  };
  const css = `
.dbk{--ac:#4338ca;--bd:rgba(128,128,128,.35);--soft:rgba(128,128,128,.12);--bad:#c62828;font:15px/1.4 system-ui,-apple-system,sans-serif;position:relative}
.dbk *{box-sizing:border-box}
.dbk button,.dbk input,.dbk select{font:inherit;color:inherit;background:Canvas;border:1px solid var(--bd);border-radius:8px;padding:6px 11px}
.dbk button{cursor:pointer;transition:background .12s,transform .06s}.dbk button:hover{background:var(--soft)}.dbk button:active{transform:scale(.97)}
.dbk button.pri{background:var(--ac);border-color:var(--ac);color:#fff}.dbk button.pri:hover{filter:brightness(1.12)}
.dbk button.bad{color:var(--bad)}.dbk .grow{flex:1;min-width:0}
.dbk .top{display:flex;gap:8px;align-items:center;flex-wrap:wrap;margin-bottom:10px}.dbk .top h2{margin:0;font-size:22px;letter-spacing:-.01em}
.dbk .seg{display:inline-flex;border:1px solid var(--bd);border-radius:10px;overflow:hidden}.dbk .seg button{border:0;border-radius:0;background:none;padding:6px 14px}
.dbk .seg button.on{background:var(--ac);color:#fff}
.dbk .bar{display:flex;gap:6px;align-items:center;flex-wrap:wrap;margin:8px 0}
.dbk .mt{font-size:19px;font-weight:700;text-align:center}
.dbk .grid{display:grid;grid-template-columns:repeat(7,minmax(0,1fr));gap:3px}.dbk .grid.wk{grid-template-columns:26px repeat(7,minmax(0,1fr))}
.dbk .dow{text-align:center;font-size:12px;color:GrayText;padding:3px 0}.dbk .wn{font-size:11px;color:GrayText;display:flex;align-items:center;justify-content:center}
.dbk .cell{min-height:84px;border:1px solid var(--bd);border-radius:8px;padding:3px 4px;cursor:pointer;overflow:hidden;background:Canvas;transition:background .12s}
.dbk .cell:hover{background:var(--soft)}.dbk .cell.out{opacity:.45}.dbk .cell.sel{outline:2px solid var(--ac);outline-offset:-1px}
.dbk .n{display:inline-block;min-width:22px;text-align:center;font-weight:700;font-size:13px;border-radius:11px;padding:0 4px}.dbk .cell.today .n{background:var(--ac);color:#fff}
.dbk .chip{font-size:11.5px;line-height:1.35;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;border-radius:4px;margin-top:2px;padding:0 4px;background:rgba(67,56,202,.16)}
.dbk .chip.t{background:none;border:1px solid var(--bd)}.dbk .chip.o{background:var(--bad);color:#fff;border-color:var(--bad)}.dbk .chip.m{color:GrayText;background:none}
.dbk .dot{display:none}
.dbk .card{border:1px solid var(--bd);border-radius:12px;padding:12px;margin:10px 0;animation:dbkin .18s ease-out}
@keyframes dbkin{from{opacity:0;transform:translateY(4px)}to{opacity:1;transform:none}}
.dbk .day-h{font-weight:700;font-size:16px}.dbk .sub{color:GrayText;font-size:13px}
.dbk .row{display:flex;align-items:center;gap:10px;padding:8px 6px;border-bottom:1px solid var(--soft);cursor:pointer;border-radius:6px}.dbk .row:hover{background:var(--soft)}.dbk .row:last-child{border:0}
.dbk .row .tt{font-weight:600}.dbk .row.done .tt{text-decoration:line-through;color:GrayText;font-weight:400}.dbk .row.over .tt,.dbk .row.over .sub{color:var(--bad)}
.dbk .row .x{flex:none;padding:2px 9px;opacity:.55}.dbk .row:hover .x{opacity:1}.dbk .toast button{margin-left:8px}
.dbk .row input[type=checkbox]{width:20px;height:20px;accent-color:var(--ac);flex:none}
.dbk .row.sel{background:var(--soft)}.dbk .pb{position:sticky;top:0;background:Canvas;z-index:5;padding:6px 0;border-bottom:1px solid var(--bd)}.dbk button:disabled{opacity:.4;cursor:default}
.dbk .tag{font-size:12px;font-weight:700;color:var(--ac);flex:none;min-width:46px}
.dbk .gh{font-weight:700;margin:14px 0 2px;padding-bottom:3px;border-bottom:2px solid var(--ac)}.dbk .gh.ov{color:var(--bad);border-color:var(--bad)}.dbk .gm{font-size:19px;font-weight:700;margin:18px 0 0}
.dbk .tabs{display:flex;gap:6px;flex-wrap:wrap}.dbk .tabs button.on{background:var(--ac);border-color:var(--ac);color:#fff}
.dbk .prog{height:8px;border-radius:4px;background:var(--soft);overflow:hidden;margin:8px 0}.dbk .prog i{display:block;height:100%;background:var(--ac);transition:width .25s}
.dbk .quick{display:flex;gap:6px;margin:8px 0}.dbk .quick input{flex:1;min-width:0}
.dbk dialog{border:1px solid var(--bd);border-radius:14px;padding:16px;width:min(440px,94vw);max-height:92vh;overflow:auto;background:Canvas;color:CanvasText}.dbk dialog::backdrop{background:rgba(0,0,0,.4)}
.dbk dialog h3{margin:0 0 6px}.dbk dialog label{display:block;margin:9px 0 2px;font-size:13px;color:GrayText}.dbk dialog input[type=text],.dbk dialog input[type=date],.dbk dialog input[type=time],.dbk dialog input[type=number],.dbk dialog select{width:100%}
.dbk dialog .two{display:flex;gap:10px}.dbk dialog .two>div{flex:1;min-width:0}.dbk dialog .chk{display:flex;align-items:center;gap:8px;color:inherit;font-size:15px}.dbk .wk-l{font-size:12px;color:var(--ac);min-height:1.2em}
.dbk .daychips{display:flex;flex-wrap:wrap;gap:6px;margin:6px 0}.dbk .daychips button{padding:2px 8px}
.dbk .toast{position:fixed;left:50%;bottom:22px;transform:translateX(-50%);background:#222;color:#fff;border-radius:10px;padding:8px 16px;z-index:20;box-shadow:0 4px 18px rgba(0,0,0,.3);max-width:90vw}.dbk .toast.err{background:var(--bad)}
.dbk.busy .top h2::after{content:' \u2026';color:GrayText}
@media(max-width:600px){.dbk .cell{min-height:56px}.dbk .chip{display:none}.dbk .dot{display:inline-block;width:6px;height:6px;border-radius:3px;background:var(--ac);margin:1px}.dbk .wn{font-size:9px}.dbk .grid.wk{grid-template-columns:18px repeat(7,minmax(0,1fr))}}`;

  const root = h('div', { class: 'dbk' });
  container.replaceChildren(root);
  root.append(h('style', {}, css));
  const S = { view: 'm', sel: today, cur: MAIN, y: civil(today).y, m: civil(today).m, d: null };
  const app = h('div');
  const toast = (msg, bad) => {
    const t = h('div', { class: 'toast' + (bad ? ' err' : '') }, msg);
    root.append(t);
    setTimeout(() => t.remove(), bad ? 4500 : 1600);
  };
  // After a delete: a bar with Undo for a few seconds, instead of asking first.
  let undoBar = null;
  const undoToast = (msg, undo) => {
    if (undoBar) undoBar.remove();
    const t = undoBar = h('div', { class: 'toast' }, msg + ' ', h('button', { class: 'pri', onclick: () => { t.remove(); undoBar = null; undo(); } }, 'Undo'));
    root.append(t);
    setTimeout(() => { if (undoBar === t) undoBar = null; t.remove(); }, 8000);
  };
  const delThen = async (p, label, restore) => { const r = await run(p); if (r) undoToast('Deleted ' + label, () => run(restore(r), 'Restored')); };
  const delEvent = (ev, day) => {
    const label = '\u201c' + clip(ev.title, 24) + '\u201d';
    if (!ev.repeat || day == null || day <= ev.start) return delThen(ops.eventDelete(ev.id), label, ops.eventRestore);
    const d = dlg('Delete repeating event', h('div', { class: 'sub' }, label + ' repeats. Delete which?'), [
      h('button', { class: 'bad', onclick: () => { d.close(); delThen(ops.eventDelete(ev.id), label, ops.eventRestore); } }, 'All of it'),
      h('button', { class: 'bad', onclick: () => { d.close(); delThen(ops.eventDelete(ev.id, day), label, ops.eventRestore); } }, 'This + future'),
      h('button', { onclick: () => d.close() }, 'Cancel')]);
  };
  const delTask = (t) => delThen(ops.taskDelete(t.id), '\u201c' + clip(t.title, 24) + '\u201d', ops.taskRestore);
  const xBtn = (fn) => h('button', { class: 'bad x', title: 'Delete', onclick: (e) => { e.stopPropagation(); fn(); } }, '\u2715');
  const reload = async () => { S.d = await load(); draw(); autoSleep(); };
  const run = async (p, ok) => {
    root.classList.add('busy');
    try { const r = await p; await reload(); if (ok) toast(ok); return r; } catch (e) { toast(String(e.message || e), true); try { await reload(); } catch (x) {} } finally { root.classList.remove('busy'); }
  };

  const evText = (o, day) => (o.ev.allDay || day !== o.start ? '' : hm(o.ev.startMin) + ' ') + o.ev.title;
  const evSub = (o) => nice(o.start) + (o.ev.allDay ? '' : ' \u00b7 ' + hm(o.ev.startMin) + (o.ev.endMin ? '\u2013' + hm(o.ev.endMin) : '')) + (o.ev.end > o.ev.start ? ' \u2192 ' + nice(o.end) : '') + (o.ev.repeat ? ' \u00b7 repeats' : '') + (o.ev.place ? ' \u00b7 ' + o.ev.place : '');
  const listName = (id) => (S.d.lists.find((l) => l.id === id) || { name: '' }).name;
  const taskSub = (t, withList) => [t.due != null ? 'due ' + nice(t.due) : '', t.done && t.doneOn != null ? 'done ' + nice(t.doneOn) + (t.doneMin != null ? ' ' + hm(t.doneMin) : '') : '', withList ? listName(t.list) : '', t.note].filter(Boolean).join(' \u00b7 ');
  const isOver = (t) => !t.done && t.due != null && t.due < today;

  // ---- select several (like the app): tick items, then Done / Undone / Delete / Move ----
  const sigOf = () => [S.view, S.sel, S.cur, S.y, S.m].join();
  const startPick = () => { S.pick = { sig: sigOf(), sel: new Map() }; draw(); };
  const pickFlip = (key, day) => { if (S.pick.sel.has(key)) S.pick.sel.delete(key); else S.pick.sel.set(key, day); draw(); };
  const pickIds = (k) => [...S.pick.sel.keys()].filter((x) => x[0] === k).map((x) => +x.slice(1));
  const selBtn = () => !S.pick && h('button', { title: 'Select several', onclick: startPick }, 'Select');
  const pickCheck = (key, day) => h('input', { type: 'checkbox', checked: S.pick.sel.has(key), onclick: (e) => e.stopPropagation(), onchange: () => pickFlip(key, day) });
  const confirmDel = () => {
    const ei = pickIds('e'), ti = pickIds('t'), n = ei.length + ti.length;
    if (!n) return;
    const rep = ei.some((id) => { const e = S.d.events.find((x) => x.id === id); return e && e.repeat; });
    const d = dlg('Delete ' + plural(n, 'item', 'items') + '?', h('div', {},
      h('div', { class: 'sub' }, [ei.length && plural(ei.length, 'event', 'events'), ti.length && plural(ti.length, 'task', 'tasks')].filter(Boolean).join(' and ') + ' will be deleted. Undo stays for a few seconds.'),
      rep && h('div', { class: 'sub' }, 'A repeating event is deleted whole, with all its days.')), [
      h('button', { class: 'bad', onclick: async () => {
        d.close(); S.pick = null;
        const r = await run(ops.bulkDelete(ei, ti));
        if (r) undoToast('Deleted ' + plural(r.n, 'item', 'items'), () => run(ops.bulkUndo(r.was), 'Restored'));
      } }, 'Delete'),
      h('button', { onclick: () => d.close() }, 'Cancel')]);
  };
  const moveDayDlg = () => {
    if (!S.pick.sel.size) return;
    const f = dateField('Move to day', S.view === 'm' ? S.sel : today);
    const d = dlg('Move ' + plural(S.pick.sel.size, 'item', 'items'), h('div', {}, f.node, h('div', { class: 'sub' }, 'A repeating event moves as a whole series. A task gets this due day.')), [
      h('button', { class: 'pri', onclick: async () => {
        const to = parseDay(f.inp.value);
        if (to == null) return toast('Pick a day', true);
        d.close();
        const days = new Map(S.pick.sel); S.pick = null;
        const r = await run(ops.bulkMoveDay(days, to));
        if (r) undoToast('Moved ' + plural(r.n, 'item', 'items') + ' to ' + nice(to), () => run(ops.bulkUndo(r.was), 'Undone'));
      } }, 'Move here'),
      h('button', { onclick: () => d.close() }, 'Cancel')]);
  };
  const moveListDlg = () => {
    if (!S.pick.sel.size) return;
    const sel = h('select', {}, S.d.lists.filter((l) => l.id !== S.cur).map((l) => h('option', { value: String(l.id) }, l.name)));
    if (!sel.options.length) return toast('There is no other list', true);
    const d = dlg('Move ' + plural(S.pick.sel.size, 'task', 'tasks') + ' to', h('div', {}, field('List', sel)), [
      h('button', { class: 'pri', onclick: async () => {
        const id = +sel.value, nm = listName(id);
        d.close();
        const ids = pickIds('t'); S.pick = null;
        const r = await run(ops.bulkMoveList(ids, id));
        if (r) undoToast('Moved ' + plural(r.n, 'task', 'tasks') + ' to ' + clip(nm, 20), () => run(ops.bulkUndo(r.was), 'Undone'));
      } }, 'Move'),
      h('button', { onclick: () => d.close() }, 'Cancel')]);
  };
  // rows = everything that can be ticked on this screen: [{ key, day }]; mode 'day' moves to a day, 'list' to another list.
  const pickBar = (rows, mode) => {
    if (!S.pick) return null;
    const n = S.pick.sel.size, tk = pickIds('t').length, dis = (b) => { if (!n) b.disabled = true; return b; };
    return h('div', { class: 'bar pb' }, h('div', { class: 'grow sub' }, n ? n + ' selected' : 'Tick items'),
      h('button', { onclick: () => { rows.forEach((r) => S.pick.sel.set(r.key, r.day)); draw(); } }, 'Tick all'),
      dis(h('button', { onclick: () => run(ops.bulkDone(pickIds('t'), true), 'Marked done') }, 'Done')),
      dis(h('button', { onclick: () => run(ops.bulkDone(pickIds('t'), false), 'Marked not done') }, 'Undone')),
      dis(h('button', { class: 'bad', onclick: confirmDel }, 'Delete')),
      dis(h('button', { onclick: mode === 'list' ? moveListDlg : moveDayDlg }, 'Move\u2026')),
      mode === 'list' && (() => {
        const dn = S.d.tasks.filter((t) => t.list === S.cur && t.done).map((t) => t.id);
        const b = h('button', { class: 'bad', onclick: () => {
          const dd = dlg('Delete done tasks?', h('div', { class: 'sub' }, plural(dn.length, 'done task', 'done tasks') + ' in \u201c' + clip(listName(S.cur), 30) + '\u201d will be deleted. Undo stays for a few seconds.'), [
            h('button', { class: 'bad', onclick: async () => {
              dd.close(); S.pick = null;
              const r = await run(ops.bulkDelete([], dn));
              if (r) undoToast('Deleted ' + plural(r.n, 'done task', 'done tasks'), () => run(ops.bulkUndo(r.was), 'Restored'));
            } }, 'Delete done'),
            h('button', { onclick: () => dd.close() }, 'Cancel')]);
        } }, 'Del done');
        if (!dn.length) b.disabled = true;
        return b;
      })(),
      h('button', { onclick: () => { S.pick = null; draw(); } }, 'Cancel'));
  };

  const taskRow = (t, withList) => S.pick
    ? h('div', { class: 'row' + (S.pick.sel.has('t' + t.id) ? ' sel' : '') + (t.done ? ' done' : isOver(t) ? ' over' : ''), onclick: () => pickFlip('t' + t.id, t.due) },
      pickCheck('t' + t.id, t.due),
      h('div', { class: 'grow' }, h('div', { class: 'tt' }, (t.star ? '\u2605 ' : '') + t.title), h('div', { class: 'sub' }, taskSub(t, withList) + (t.from ? ' \u00b7 @' + t.from : ''))))
    : h('div', { class: 'row' + (t.done ? ' done' : isOver(t) ? ' over' : ''), onclick: () => taskDialog(t) },
      h('input', { type: 'checkbox', checked: t.done, onclick: (e) => e.stopPropagation(), onchange: () => { run(ops.taskToggle(t.id)); } }),
      h('div', { class: 'grow' }, h('div', { class: 'tt' }, (t.star ? '\u2605 ' : '') + t.title), h('div', { class: 'sub' }, taskSub(t, withList) + (t.from ? ' \u00b7 @' + t.from : ''))),
      xBtn(() => delTask(t)));
  // anchor = the day this row is shown under (a repeating event is moved by the distance from it)
  const evRow = (o, anchor = o.start) => S.pick
    ? h('div', { class: 'row' + (S.pick.sel.has('e' + o.ev.id) ? ' sel' : ''), onclick: () => pickFlip('e' + o.ev.id, anchor) },
      pickCheck('e' + o.ev.id, anchor), h('div', { class: 'tag' }, o.ev.allDay ? 'all day' : hm(o.ev.startMin)),
      h('div', { class: 'grow' }, h('div', { class: 'tt' }, o.ev.title), h('div', { class: 'sub' }, evSub(o) + (o.ev.from ? ' \u00b7 @' + o.ev.from : ''))))
    : h('div', { class: 'row', onclick: () => eventDialog(o.ev, o.start) },
      h('div', { class: 'tag' }, o.ev.allDay ? 'all day' : hm(o.ev.startMin)),
      h('div', { class: 'grow' }, h('div', { class: 'tt' }, o.ev.title), h('div', { class: 'sub' }, evSub(o) + (o.ev.from ? ' \u00b7 @' + o.ev.from : ''))),
      xBtn(() => delEvent(o.ev, o.start)));

  const drawMonth = () => {
    const d = S.d, first = dnum(S.y, S.m, 1), lead = (wd(first) - d.first + 7) % 7, start = first - lead;
    const occ = occIn(d.events, start, start + 41);
    const byDay = (day) => sortOn(occ.filter((o) => o.start <= day && day <= o.end).map((o) => ({ ...o })), day);
    const nav = h('div', { class: 'bar' },
      h('button', { onclick: () => { S.m--; if (S.m < 1) { S.m = 12; S.y--; } draw(); } }, '\u2039'),
      h('div', { class: 'grow mt' }, MON[S.m - 1] + ' ' + S.y),
      h('button', { onclick: () => { S.y = civil(today).y; S.m = civil(today).m; S.sel = today; draw(); } }, 'Today'),
      h('button', { onclick: () => { S.m++; if (S.m > 12) { S.m = 1; S.y++; } draw(); } }, '\u203a'));
    const grid = h('div', { class: 'grid' + (d.weeks ? ' wk' : '') });
    if (d.weeks) grid.append(h('div'));
    for (let i = 0; i < 7; i++) grid.append(h('div', { class: 'dow' }, DOW[(d.first + i) % 7]));
    for (let w = 0; w < 6; w++) {
      if (d.weeks) grid.append(h('div', { class: 'wn' }, isoWeek(start + w * 7 + 3)));
      for (let k = 0; k < 7; k++) {
        const day = start + w * 7 + k, evs = byDay(day), ts = d.tasks.filter((t) => t.due === day);
        const chips = evs.map((o) => h('div', { class: 'chip' }, evText(o, day))).concat(ts.map((t) => h('div', { class: 'chip ' + (isOver(t) ? 'o' : 't') }, (t.done ? '\u2611 ' : '\u2610 ') + t.title)));
        const extra = chips.length - 3;
        grid.append(h('div', { class: 'cell' + (civil(day).m !== S.m ? ' out' : '') + (day === today ? ' today' : '') + (day === S.sel ? ' sel' : ''), onclick: () => { S.sel = day; draw(); }, ondblclick: () => eventDialog(null, day) },
          h('span', { class: 'n' }, civil(day).d), chips.slice(0, 3), extra > 0 && h('div', { class: 'chip m' }, '+' + extra + ' more'), chips.map(() => h('span', { class: 'dot' }))));
      }
    }
    const evs = byDay(S.sel), ts = d.tasks.filter((t) => t.due === S.sel);
    const panel = h('div', { class: 'card' },
      h('div', { class: 'bar' }, h('div', { class: 'grow' }, h('div', { class: 'day-h' }, DOWL[wd(S.sel)] + ', ' + MON[civil(S.sel).m - 1] + ' ' + civil(S.sel).d), h('div', { class: 'sub' }, iso(S.sel))),
        h('button', { class: 'pri', onclick: () => eventDialog(null, S.sel) }, '+ Event'), h('button', { onclick: () => taskDialog(null, S.sel) }, '+ Task'), selBtn()),
      pickBar(evs.map((o) => ({ key: 'e' + o.ev.id, day: S.sel })).concat(ts.map((t) => ({ key: 't' + t.id, day: t.due }))), 'day'),
      evs.map((o) => evRow(o, S.sel)), ts.map((t) => taskRow(t, true)), !evs.length && !ts.length && h('div', { class: 'sub' }, 'Nothing planned.'));
    app.append(nav, grid, panel);
  };

  const drawList = () => {
    const d = S.d, horizon = today + 365, items = [];
    occIn(d.events, today, horizon).forEach((o) => items.push({ day: Math.max(o.start, today), o, k: 1 }));
    d.tasks.forEach((t) => { if (!t.done && t.due != null && t.due >= today && t.due <= horizon) items.push({ day: t.due, t, k: 2 }); });
    items.sort((a, b) => a.day - b.day || a.k - b.k || (a.o && b.o ? (a.o.ev.allDay === b.o.ev.allDay ? a.o.ev.startMin - b.o.ev.startMin : a.o.ev.allDay ? -1 : 1) : 0));
    const late = d.tasks.filter(isOver).sort((a, b) => a.due - b.due);
    app.append(h('div', { class: 'bar' }, h('div', { class: 'grow mt', style: 'text-align:left' }, 'Upcoming'), h('button', { class: 'pri', onclick: () => eventDialog(null, today) }, '+ Event'), h('button', { onclick: () => taskDialog(null, today) }, '+ Task'), selBtn()));
    const card = h('div', { class: 'card' });
    if (S.pick) card.append(pickBar(late.map((t) => ({ key: 't' + t.id, day: t.due })).concat(items.map((it) => (it.o ? { key: 'e' + it.o.ev.id, day: it.day } : { key: 't' + it.t.id, day: it.day }))), 'day'));
    if (late.length) card.append(h('div', { class: 'gh ov' }, 'Overdue'), ...late.map((t) => taskRow(t, true)));
    let lm = -1, ld = -1;
    for (const it of items) {
      const c = civil(it.day), mk = c.y * 12 + c.m;
      if (mk !== lm) { lm = mk; ld = -1; card.append(h('div', { class: 'gm' }, MON[c.m - 1] + ' ' + c.y)); }
      if (it.day !== ld) { ld = it.day; card.append(h('div', { class: 'gh' }, DOWL[wd(it.day)] + ' ' + c.d + (it.day === today ? ' \u00b7 today' : ''))); }
      card.append(it.o ? evRow({ ...it.o, start: it.day }, it.day) : taskRow(it.t, true));
    }
    if (!late.length && !items.length) card.append(h('div', { class: 'sub' }, 'Nothing coming up.'));
    app.append(card);
  };

  const drawTodo = () => {
    const d = S.d;
    if (!d.lists.some((l) => l.id === S.cur)) S.cur = MAIN;
    const open = (id) => d.tasks.filter((t) => t.list === id && !t.done).length;
    const tasks = d.tasks.filter((t) => t.list === S.cur);
    const done = tasks.filter((t) => t.done).length;
    tasks.sort((a, b) => (a.done - b.done) || (a.done ? (b.doneOn || 0) - (a.doneOn || 0) : (a.due == null) - (b.due == null) || (a.due || 0) - (b.due || 0)));
    const quick = h('input', { type: 'text', maxlength: 60, placeholder: 'Add a task and press Enter', onkeydown: (e) => { if (e.key === 'Enter' && quick.value.trim()) { const v = quick.value; quick.value = ''; run(ops.taskSave({ title: v, list: S.cur, note: '', due: null })); } } });
    const more = () => { const v = quick.value; quick.value = ''; taskDialog(null, null, v); };
    app.append(
      h('div', { class: 'tabs' }, d.lists.map((l) => h('button', { class: l.id === S.cur ? 'on' : '', onclick: () => { S.cur = l.id; draw(); } }, l.name + ' (' + open(l.id) + ')')),
        h('button', { onclick: () => { const n = prompt('New list name'); if (n) run(ops.listAdd(n).then((id) => { S.cur = id; })); } }, '+')),
      h('div', { class: 'card' },
        h('div', { class: 'bar' }, h('div', { class: 'grow day-h' }, listName(S.cur)),
          h('button', { title: 'Move this list one place left', disabled: d.lists[0].id === S.cur, onclick: () => run(ops.listMove(S.cur, -1)) }, '\u2190'),
          h('button', { title: 'Move this list one place right', disabled: d.lists[d.lists.length - 1].id === S.cur, onclick: () => run(ops.listMove(S.cur, 1)) }, '\u2192'),
          h('button', { onclick: () => { const n = prompt('Rename list', listName(S.cur)); if (n) run(ops.listRename(S.cur, n)); } }, 'Rename'),
          S.cur !== MAIN && h('button', { class: 'bad', onclick: () => {
            const id = S.cur, nm = listName(id), n = d.tasks.filter((t) => t.list === id).length;
            const dd = dlg('Delete this list?', h('div', { class: 'sub' }, '\u201c' + clip(nm, 30) + '\u201d and its ' + plural(n, 'task', 'tasks') + ' will be deleted. Undo stays for a few seconds.'), [
              h('button', { class: 'bad', onclick: () => { dd.close(); S.cur = MAIN; delThen(ops.listDelete(id), 'list \u201c' + clip(nm, 20) + '\u201d', ops.listRestore); } }, 'Delete list'),
              h('button', { onclick: () => dd.close() }, 'Cancel')]);
          } }, 'Delete'),
          selBtn()),
        pickBar(tasks.map((t) => ({ key: 't' + t.id, day: t.due })), 'list'),
        tasks.length > 0 && h('div', { class: 'sub' }, done + ' of ' + tasks.length + ' done'),
        tasks.length > 0 && h('div', { class: 'prog' }, h('i', { style: 'width:' + Math.round((100 * done) / tasks.length) + '%' })),
        h('div', { class: 'quick' }, quick, h('button', { class: 'pri', onclick: more }, 'More\u2026')),
        tasks.map((t) => taskRow(t, false)), !tasks.length && h('div', { class: 'sub' }, 'No tasks yet.')));
  };

  const draw = () => {
    if (!S.d) return;
    if (S.pick && S.pick.sig !== sigOf()) S.pick = null;
    app.replaceChildren();
    ({ m: drawMonth, l: drawList, t: drawTodo })[S.view]();
    seg.querySelectorAll('button').forEach((b) => b.classList.toggle('on', b.dataset.v === S.view));
  };
  const seg = h('div', { class: 'seg' }, [['m', 'Month'], ['l', 'List'], ['t', 'Task']].map(([v, n]) => h('button', { 'data-v': v, onclick: () => { S.view = v; draw(); } }, n)));
  root.append(h('div', { class: 'top' }, h('h2', {}, 'Daybook'), h('div', { class: 'grow' }), seg, h('button', { title: 'Put the agenda on a sleep-screen picture', onclick: () => sleepDialog() }, 'Sleep image'), h('button', { title: 'Backup and restore', onclick: () => backupDialog() }, 'Backup'), h('button', { title: 'Reload from the card', onclick: () => run(Promise.resolve()) }, '\u27f3')), app);

  // ---- editors ----
  const field = (label, input, extra) => h('div', {}, h('label', {}, label), input, extra);
  const dateField = (label, init) => {
    const inp = h('input', { type: 'date', value: init != null ? iso(init) : '' }), wl = h('div', { class: 'wk-l' });
    const upd = () => { const v = parseDay(inp.value); wl.textContent = v == null ? '' : DOWL[wd(v)]; };
    inp.oninput = upd; upd();
    return { inp, node: field(label, inp, wl) };
  };
  // The other days of a "pick days" repeat: pick a date to add it, tap a day to remove it.
  const daysField = (init) => {
    const set = new Set(init || []), inp = h('input', { type: 'date' }), chips = h('div', { class: 'daychips' });
    const list = () => [...set].sort((a, b) => a - b);
    const paint = () => chips.replaceChildren(...list().map((d) => h('button', { title: 'Remove', onclick: () => { set.delete(d); paint(); } }, nice(d) + ' \u2715')));
    inp.onchange = () => { const v = parseDay(inp.value); inp.value = ''; if (v != null && set.size < 24) { set.add(v); paint(); } };
    paint();
    return { node: field('Other days (pick a date to add it)', inp, chips), get: list };
  };
  const dlg = (title, body, buttons) => {
    const d = h('dialog', {}, h('h3', {}, title), body, h('div', { class: 'bar' }, buttons));
    d.onclose = () => d.remove();
    root.append(d); d.showModal();
    return d;
  };
  // ---- backup and restore ----
  const download = (name, text) => {
    const a = h('a', { href: URL.createObjectURL(new Blob([text], { type: 'text/calendar' })), download: name });
    root.append(a); a.click(); a.remove();
    setTimeout(() => URL.revokeObjectURL(a.href), 4000);
  };
  const plural = (n, one, many) => n + ' ' + (n === 1 ? one : many);
  const askRestore = (b) => {
    const m = mergeCalendar(S.d, b);
    const body = h('div', {},
      h('div', { class: 'sub' }, 'Backup: ' + plural(b.ne, 'event', 'events') + ', ' + plural(b.nt, 'task', 'tasks') + ', ' + plural(b.nl, 'list', 'lists') + '.'),
      h('div', { class: 'sub' }, 'Now: ' + plural(S.d.events.length, 'event', 'events') + ', ' + plural(S.d.tasks.length, 'task', 'tasks') + ', ' + plural(S.d.lists.length, 'list', 'lists') + '.'),
      h('div', { class: 'sub' }, h('b', {}, 'Merge'), ' keeps what you have and adds what is missing: +' + plural(m.ne, 'event', 'events') + ', +' + plural(m.nt, 'task', 'tasks') + ', +' + plural(m.nl, 'list', 'lists') + (m.had ? ' (' + m.had + ' already here)' : '') + '.'),
      h('div', { class: 'sub' }, h('b', {}, 'Replace all'), ' deletes everything on the card first, then restores the backup.'),
      h('div', { class: 'sub' }, 'Undo stays for a few seconds.'));
    const d = dlg('Restore this backup?', body, [h('button', { class: 'pri', onclick: async () => {
      d.close();
      const r = await run(ops.merge(b));
      if (!r) return;
      const p = r.plan, parts = [p.ne && '+' + plural(p.ne, 'event', 'events'), p.nt && '+' + plural(p.nt, 'task', 'tasks'), p.nl && '+' + plural(p.nl, 'list', 'lists')].filter(Boolean);
      if (!parts.length) return toast('Nothing to add: everything in the backup is already here');
      undoToast('Merged ' + parts.join(', '), () => run(ops.restore(r.was), 'Undone'));
    } }, 'Merge'), h('button', { class: 'bad', onclick: async () => {
      d.close();
      const was = await run(ops.restore(b));
      if (was) undoToast('Restored backup', () => run(ops.restore({ ...was, settings: was.settings }), 'Undone'));
    } }, 'Replace all'), h('button', { onclick: () => d.close() }, 'Cancel')]);
  };
  const backupDialog = () => {
    const file = h('input', { type: 'file', accept: '.ics,.txt,text/calendar,text/plain' });
    file.onchange = async () => {
      const f = file.files && file.files[0];
      if (!f) return;
      try { const b = parseBackup(await f.text()); S.d = await load(); d.close(); askRestore(b); } catch (e) { toast(String(e.message || e), true); file.value = ''; }
    };
    const body = h('div', {}, h('div', { class: 'sub' }, 'One .ics file with every event, task, list and setting. Calendar apps can read the events and tasks in it; only Daybook restores everything.'),
      h('div', {}, h('button', { class: 'pri', onclick: async () => {
        try { download('daybook-backup-' + iso(today) + '.ics', await makeBackup()); toast('Backup downloaded'); } catch (e) { toast(String(e.message || e), true); }
      } }, 'Download backup')),
      field('Restore from a backup file (.ics)', file));
    const d = dlg('Backup', body, [h('button', { onclick: () => d.close() }, 'Close')]);
  };

  // ---- sleep image: drawing and the dialog ----
  const FONT = 'system-ui, "Segoe UI", Roboto, "Helvetica Neue", Arial, sans-serif';
  const canvasOf = (w, h) => { const k = document.createElement('canvas'); k.width = w; k.height = h; return k; };
  const roundRect = (g, x, y, w, h, r) => { g.beginPath(); g.moveTo(x + r, y); g.arcTo(x + w, y, x + w, y + h, r); g.arcTo(x + w, y + h, x, y + h, r); g.arcTo(x, y + h, x, y, r); g.arcTo(x, y, x + w, y, r); g.closePath(); };
  const fitText = (g, text, maxW) => {
    if (g.measureText(text).width <= maxW) return text;
    const cs = Array.from(text);
    let lo = 0, hi = cs.length;
    while (lo < hi) { const mid = (lo + hi + 1) >> 1; if (g.measureText(cs.slice(0, mid).join('') + '\u2026').width <= maxW) lo = mid; else hi = mid - 1; }
    return cs.slice(0, lo).join('').trimEnd() + '\u2026';
  };
  // The card on a transparent ground: black on white, or white on black, in the screen's own grays.
  const renderCard = (plan, c) => {
    const k = canvasOf(SW, plan.h), g = k.getContext('2d', { willReadFrequently: true }), p = plan.panel, dark = c.panel === 'd';
    const ink = dark ? '#fff' : '#000', soft = dark ? '#aaa' : '#555', paper = dark ? '#000' : '#fff', L = p.x + plan.pad, maxW = p.w - 2 * plan.pad;
    g.fillStyle = paper; g.strokeStyle = ink; g.lineWidth = 3;
    roundRect(g, p.x + 1.5, p.y + 1.5, p.w - 3, p.h - 3, 16); g.fill(); g.stroke();
    g.textBaseline = 'alphabetic';
    for (const it of plan.items) {
      const bold = it.k === 'head' || it.k === 'over' || it.k === 'tomh' || it.k === 'sum', faint = it.k === 'more' || it.k === 'none';
      const fnt = (px) => (bold ? '700 ' : '600 ') + px + 'px ' + FONT;
      let fs = it.fs;
      g.font = fnt(fs);
      if (it.k === 'head') while (fs > 22 && g.measureText(it.text).width > maxW) g.font = fnt(fs -= 2);  // the heading shrinks rather than loses its time
      g.fillStyle = faint ? soft : ink; g.strokeStyle = ink;
      if (it.k === 'rule') { g.fillStyle = soft; g.fillRect(L, it.top + it.lh / 2 - 1, maxW, 2); continue; }
      let x = L;
      if (it.k === 'task' || it.k === 'ttask') {
        const bs = Math.round(fs * 0.72);
        g.lineWidth = 2.5; g.strokeRect(L + 1.5, it.base - bs, bs, bs); x = L + bs + 12;
      }
      g.fillText(fitText(g, it.text, maxW - (x - L)), x, it.base);
    }
    return k;
  };
  // The picture on a 480x800 canvas. Fill crops to the screen (pan moves the crop), Fit keeps all of it on a plain ground.
  const placeImage = (img, c) => {
    const k = canvasOf(SW, SH), g = k.getContext('2d', { willReadFrequently: true }), iw = img.naturalWidth || img.width, ih = img.naturalHeight || img.height;
    g.fillStyle = c.panel === 'd' ? '#000' : '#fff'; g.fillRect(0, 0, SW, SH);
    const f = c.fit === 'fit' ? Math.min(SW / iw, SH / ih) : Math.max(SW / iw, SH / ih), w = iw * f, hh = ih * f;
    g.imageSmoothingQuality = 'high';
    g.drawImage(img, (SW - w) * c.pan, (SH - hh) * c.pan, w, hh);
    return k;
  };
  const bakeCanvas = (photo, c, d, when) => {
    const { idx, plan } = bakeIdx(photo.getContext('2d').getImageData(0, 0, SW, SH).data, c, d, when);
    overlayCard(idx, renderCard(plan, c).getContext('2d').getImageData(0, 0, SW, plan.h).data, c.pos === 't' ? 0 : SH - plan.h);
    return idx;
  };
  const paintIdx = (k, idx) => {
    const g = k.getContext('2d'), im = g.createImageData(SW, SH);
    for (let i = 0; i < idx.length; i++) { const v = idx[i] * 85; im.data[i * 4] = v; im.data[i * 4 + 1] = v; im.data[i * 4 + 2] = v; im.data[i * 4 + 3] = 255; }
    g.putImageData(im, 0, 0);
  };
  const loadImage = (blob) => new Promise((ok, no) => {
    const u = URL.createObjectURL(blob), im = new Image();
    im.onload = () => { URL.revokeObjectURL(u); ok(im); };
    im.onerror = () => { URL.revokeObjectURL(u); no(new Error('The browser cannot open that file as a picture')); };
    im.src = u;
  });
  const jpegOf = async (k) => {
    for (const q of [0.85, 0.7, 0.55, 0.4]) { const b = await new Promise((r) => k.toBlob(r, 'image/jpeg', q)); if (b && b.size <= 200 * 1024) return new Uint8Array(await b.arrayBuffer()); }
    throw new Error('The picture is too detailed to keep on the card');
  };
  const getFile = (path) => fetch('/download?path=' + encodeURIComponent(path), { cache: 'no-store' });
  const hasFile = async (path) => { const r = await getFile(path); if (r.body && r.body.cancel) r.body.cancel().catch(() => {}); return r.ok; };
  const storedPhoto = async () => {
    const r = await getFile(BG);
    if (!r.ok) return null;
    const img = await loadImage(await r.blob()), k = canvasOf(SW, SH);
    k.getContext('2d', { willReadFrequently: true }).drawImage(img, 0, 0, SW, SH);
    return k;
  };
  const devSettings = async () => {
    const s = await rd(FILES.s).catch(() => ''), g = (k) => { const m = new RegExp('^' + k + '=(\\d)', 'm').exec(s); return m ? +m[1] : null; };
    return { size: g('size') != null && g('size') <= 2 ? g('size') : 1, tomorrow: g('tomorrow') !== 0, bottom: g('bottom') !== 0, clock12: g('clock12') === 1 };
  };
  const SL = { cfg: null };  // the saved card settings, once a picture has been saved from here
  // Bakes today's agenda into the picture and writes the three files. k = the picture to use (fresh = a new one to keep), or null for the kept one.
  const saveSleep = async (c, k, fresh) => {
    const d = await load(), dev = await devSettings();
    c = { ...c, clock12: dev.clock12 };
    if (!k) { k = await storedPhoto(); if (!k) throw new Error('No picture is saved yet: open Sleep image and choose one'); } else if (fresh) await wrBytes(BG, await jpegOf(k));
    const idx = bakeCanvas(k, c, d, new Date());
    await wr(CARD, putCard(c));
    await wrBytes(SLEEP, bmp2(idx, SW, SH));
    SL.cfg = c;
  };
  // "Keep it current": save again a moment after the page opens and after each change made here.
  let sleepTimer = 0;
  const autoSleep = () => {
    if (!SL.cfg || !SL.cfg.auto) return;
    clearTimeout(sleepTimer);
    sleepTimer = setTimeout(() => { saveSleep(SL.cfg, null, false).catch(() => {}); }, 2000);
  };
  const askYes = (title, text, label) => new Promise((done) => {
    const d = dlg(title, h('div', { class: 'sub' }, text), [h('button', { class: 'bad', onclick: () => { done(true); d.close(); } }, label), h('button', { onclick: () => d.close() }, 'Cancel')]);
    d.addEventListener('close', () => done(false));
  });
  const sleepDialog = async () => {
    const dev = await devSettings();
    try { S.d = await load(); } catch (e) { return toast(String(e.message || e), true); }
    const base = SL.cfg || { ...CARD_DEF, size: dev.size, tomorrow: dev.tomorrow, pos: dev.bottom ? 'b' : 't', clock12: dev.clock12 };
    let src = null, photo = null, timer = 0;
    const view = h('canvas', { width: SW, height: SH, style: 'width:240px;height:400px;display:block;margin:8px auto;border:1px solid var(--bd);background:#fff' });
    const file = h('input', { type: 'file', accept: 'image/*' });
    const sel = (opts, now) => h('select', {}, opts.map(([v, n]) => h('option', { value: v, selected: String(now) === String(v) }, n)));
    const range = (lo, hi, v) => h('input', { type: 'range', min: lo, max: hi, value: v });
    const fit = sel([['fill', 'Fill the screen (crop)'], ['fit', 'Fit the whole picture']], 'fill'), pan = range(0, 100, 50), bright = range(-50, 50, base.bright), contrast = range(-50, 50, base.contrast);
    const size = sel([[0, 'Small (counts only)'], [1, 'Normal'], [2, 'Large']], base.size), pos = sel([['t', 'Top'], ['b', 'Bottom']], base.pos), panel = sel([['l', 'Light'], ['d', 'Dark']], base.panel);
    const tom = h('input', { type: 'checkbox', checked: base.tomorrow }), auto = h('input', { type: 'checkbox', checked: base.auto });
    const cur = () => ({ size: +size.value, tomorrow: tom.checked, pos: pos.value, panel: panel.value, bright: +bright.value, contrast: +contrast.value, auto: auto.checked, clock12: dev.clock12, fit: fit.value, pan: +pan.value / 100 });
    const fitBox = h('div', { style: 'display:none' }, field('Picture', fit), field('Move', pan)), status = h('div', { class: 'sub', style: 'margin-top:6px;min-height:1.3em' });
    const render = () => {
      if (!src) return;
      const c = cur();
      photo = src.fresh ? placeImage(src.img, c) : src.canvas;
      paintIdx(view, bakeCanvas(photo, c, S.d, new Date()));
    };
    const later = () => { clearTimeout(timer); timer = setTimeout(render, 60); };
    for (const el of [fit, pan, bright, contrast, size, pos, panel, tom]) { el.oninput = later; el.onchange = later; }
    file.onchange = async () => {
      const f = file.files && file.files[0];
      if (!f) return;
      try { src = { fresh: true, img: await loadImage(f) }; fitBox.style.display = ''; render(); } catch (e) { toast(String(e.message || e), true); file.value = ''; }
    };
    const save = h('button', { class: 'pri', onclick: async () => {
      if (!src) { status.style.color = 'var(--bad)'; status.textContent = 'Choose a picture first'; return; }
      save.disabled = true; status.textContent = '';
      try {
        if (!SL.cfg && (await hasFile(SLEEP)) && !(await askYes('Replace the sleep picture?', 'The card already has a /sleep.bmp that Daybook did not make. Saving replaces it.', 'Replace'))) return;
        render();
        await saveSleep(cur(), photo, src.fresh);
        src = { fresh: false, canvas: photo }; fitBox.style.display = 'none';
        status.style.color = ''; status.textContent = 'Saved as /sleep.bmp (' + clock(new Date().getHours() * 60 + new Date().getMinutes(), dev.clock12) + '). On the device: Settings \u203a Sleep screen \u203a Custom.';
        autoSleep();
      } catch (e) { status.style.color = 'var(--bad)'; status.textContent = String(e.message || e); } finally { save.disabled = false; }
    } }, 'Save to card');
    const body = h('div', {}, h('div', { class: 'sub' }, 'Puts today\u2019s agenda on a picture and saves it as the sleep screen. On the device choose Settings \u203a Sleep screen \u203a Custom.'),
      view, field('Choose a picture', file), fitBox, h('div', { class: 'two' }, field('Brightness', bright), field('Contrast', contrast)),
      h('div', { class: 'two' }, field('Agenda size', size), field('Position', pos)),
      h('div', { class: 'two' }, field('Panel', panel), h('div', {}, h('label', {}, '\u00a0'), h('label', { class: 'chk' }, tom, 'Show tomorrow'))),
      h('label', { class: 'chk' }, auto, 'Keep it current while this page is open'),
      h('div', { class: 'sub' }, 'The text becomes part of the picture, so it only changes when this page saves again. It shows the time it was made.'), status);
    const d = dlg('Sleep image', body, [save, h('button', { onclick: () => d.close() }, 'Close')]);
    d.addEventListener('close', () => clearTimeout(timer));
    if (SL.cfg) { try { const k = await storedPhoto(); if (k && !src) { src = { fresh: false, canvas: k }; render(); } } catch (e) {} }
  };

  const eventDialog = (ev, day) => {
    const title = h('input', { type: 'text', maxlength: 60, value: ev ? ev.title : '' });
    const s = dateField('Start', ev ? ev.start : day), e = dateField('End', ev ? ev.end : null);
    const all = h('input', { type: 'checkbox', checked: ev ? ev.allDay : true });
    const from = h('input', { type: 'time', value: ev && !ev.allDay ? hm(ev.startMin) : '09:00' }), to = h('input', { type: 'time', value: ev && ev.endMin ? hm(ev.endMin) : '' });
    const times = h('div', { class: 'two' }, field('From', from), field('To', to));
    const rep = h('select', {}, ['Never', 'Daily', 'Weekly', 'Monthly', 'Yearly', 'Pick days'].map((n, i) => h('option', { value: i, selected: ev ? ev.repeat === i : i === 0 }, n)));
    const days = daysField(ev ? ev.dates : []);
    const every = h('input', { type: 'number', min: 1, max: 999, value: ev ? ev.every : 1 });
    const until = dateField('Repeat until', ev ? ev.until : null);
    const place = h('input', { type: 'text', maxlength: 60, value: ev ? ev.place : '' }), note = h('input', { type: 'text', maxlength: 240, value: ev ? ev.note : '' });
    const everyBox = field('Every', every);
    const sync = () => { times.style.display = all.checked ? 'none' : ''; const r = +rep.value; everyBox.style.display = r >= 1 && r <= 4 ? '' : 'none'; until.node.style.display = r >= 1 && r <= 4 ? '' : 'none'; days.node.style.display = r === 5 ? '' : 'none'; };
    all.onchange = sync; rep.onchange = sync; sync();
    const body = h('div', {}, field('Title', title), h('div', { class: 'two' }, s.node, e.node), h('label', { class: 'chk' }, all, 'All day'), times,
      h('div', { class: 'two' }, field('Repeat', rep), everyBox), until.node, days.node, field('Place', place), field('Note', note));
    const save = h('button', { class: 'pri', onclick: () => {
      const v = { id: ev ? ev.id : 0, title: title.value, place: place.value, note: note.value, start: parseDay(s.inp.value), end: parseDay(e.inp.value), allDay: all.checked, startMin: parseHm(from.value), endMin: to.value ? parseHm(to.value) : 0, repeat: +rep.value, every: +every.value, until: parseDay(until.inp.value), dates: days.get() };
      if (!v.title.trim() || v.start == null) return toast(!v.title.trim() ? 'Give it a title' : 'Pick a start date', true);
      d.close(); run(ops.eventSave(v), 'Saved');
    } }, 'Save');
    const d = dlg(ev ? 'Edit event' : 'New event', body, [save, h('button', { onclick: () => d.close() }, 'Cancel'), h('span', { class: 'grow' }),
      ev && h('button', { class: 'bad', onclick: () => { d.close(); delEvent(ev, day); } }, 'Delete')]);
    title.focus();
  };
  const taskDialog = (t, day, pre) => {
    const title = h('input', { type: 'text', maxlength: 60, value: t ? t.title : pre || '' });
    const list = h('select', {}, S.d.lists.map((l) => h('option', { value: l.id, selected: t ? t.list === l.id : l.id === S.cur }, l.name)));
    const due = dateField('Due', t ? t.due : day);
    const note = h('input', { type: 'text', maxlength: 240, value: t ? t.note : '' });
    const star = h('input', { type: 'checkbox', checked: !!(t && t.star) });
    const rep = h('select', {}, ['Never', 'Daily', 'Weekly', 'Monthly', 'Yearly', 'Pick days'].map((n, i) => h('option', { value: i, selected: t ? t.rep === i : i === 0 }, n)));
    const every = h('input', { type: 'number', min: 1, max: 99, value: t ? t.every : 1 });
    const days = daysField(t ? t.dates : []);
    const everyBox = field('Every', every), repBox = h('div', { class: 'two' }, field('Repeat', rep), everyBox);
    const sync = () => { const r = +rep.value, has = parseDay(due.inp.value) != null; repBox.style.display = has ? '' : 'none'; everyBox.style.display = r >= 1 && r <= 4 ? '' : 'none'; days.node.style.display = has && r === 5 ? '' : 'none'; };
    rep.onchange = sync; due.inp.addEventListener('input', sync); sync();
    const body = h('div', {}, field('Task', title), field('List', list), due.node, repBox, days.node, field('Note', note), h('label', { class: 'chk' }, star, 'Starred (important)'));
    const save = h('button', { class: 'pri', onclick: () => {
      if (!title.value.trim()) return toast('Give it a title', true);
      d.close(); run(ops.taskSave({ id: t ? t.id : 0, title: title.value, list: +list.value, note: note.value, due: parseDay(due.inp.value), star: star.checked, rep: +rep.value, every: +every.value, dates: days.get() }), 'Saved');
    } }, 'Save');
    const d = dlg(t ? 'Edit task' : 'New task', body, [save, h('button', { onclick: () => d.close() }, 'Cancel'), h('span', { class: 'grow' }),
      t && h('button', { class: 'bad', onclick: () => { d.close(); delTask(t); } }, 'Delete')]);
    title.focus();
  };

  // A calendar locked by an older Daybook: ask the 2-digit number once and write the files back plain.
  const askKey = (sealed) => new Promise((done) => {
    const inp = h('input', { type: 'text', inputmode: 'numeric', maxlength: 2, placeholder: '00', style: 'width:5em;font-size:22px;text-align:center' });
    const msg = h('div', { class: 'sub' }, '');
    const go = () => {
      if (/^\d\d$/.test(inp.value) && (lockOpen(sealed, +inp.value) || '').startsWith('V1')) { KEY = +inp.value; box.remove(); done(); } else { msg.textContent = 'Wrong number'; inp.value = ''; }
    };
    inp.onkeydown = (e) => { if (e.key === 'Enter') go(); };
    const box = h('div', { class: 'card' }, h('h3', {}, 'Locked by an older Daybook'), h('div', { class: 'sub' }, 'Daybook 2.0 has no lock. Enter the 2-digit lock number once: the calendar is then unlocked for good.'), inp, ' ', h('button', { class: 'pri', onclick: go }, 'Unlock'), msg);
    app.append(box); inp.focus();
  });
  const unlockAll = async () => {
    for (const f of [FILES.e, FILES.t, FILES.l]) {
      const raw = await rdRaw(f);
      if (!raw.startsWith('DBX1')) continue;
      const plain = lockOpen(raw, KEY);
      if (plain == null) throw new Error('cannot open ' + f.split('/').pop() + ' with that number');
      await wr(f, plain);
    }
    KEY = -1;
  };
  try {
    const raws = await Promise.all([FILES.e, FILES.t, FILES.l].map((f) => rdRaw(f).catch(() => '')));
    const sealed = raws.find((r) => r.startsWith('DBX1'));
    if (sealed) { await askKey(sealed); await unlockAll(); toast('Unlocked'); }
    S.d = await load(); draw();
    // Calendar Feeds (.ics) card — shares /.crosspoint/app-data/daybook/feeds.txt with Daybook on-device sync
    const FEEDS_FILE = DIR + 'feeds.txt';
    let feeds = [];
    try {
      const fraw = await rdRaw(FEEDS_FILE).catch(() => '');
      feeds = fraw.split('\n').map((l) => l.trim()).filter(Boolean).map((l) => {
        const i = l.indexOf('|');
        return i > 0 ? { name: l.slice(0, i), url: l.slice(i + 1) } : null;
      }).filter(Boolean);
    } catch (_) {}
    const feedBox = h('div', { class: 'card', style: 'margin-top:16px' });
    const renderFeeds = () => {
      feedBox.innerHTML = '';
      feedBox.append(h('h3', {}, 'Calendar Feeds (.ics)'),
        h('div', { class: 'sub' }, 'Paste private Google or iCloud .ics URLs here, then tap Sync Now on the device (Daybook > Settings > Calendar feeds).'));
      feeds.forEach((f, idx) => {
        const row = h('div', { style: 'display:flex;gap:8px;align-items:center;margin:8px 0' },
          h('div', { style: 'flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis' },
            h('strong', {}, f.name), ' ', h('span', { class: 'sub' }, f.url)),
          h('button', { onclick: async () => {
            feeds.splice(idx, 1);
            await wr(FEEDS_FILE, feeds.map((x) => x.name + '|' + x.url).join('\n') + (feeds.length ? '\n' : ''));
            renderFeeds();
          } }, 'Remove'));
        feedBox.append(row);
      });
      const nInp = h('input', { type: 'text', placeholder: 'Name (e.g. Work)', style: 'width:140px;margin-right:6px' });
      const uInp = h('input', { type: 'url', placeholder: 'https://... or webcal://...', style: 'flex:1;min-width:200px;margin-right:6px' });
      const addBtn = h('button', { class: 'pri', onclick: async () => {
        const name = (nInp.value || '').replace(/[\|\r\n]/g, '').trim() || ('Calendar ' + (feeds.length + 1));
        const url = (uInp.value || '').replace(/[\|\r\n]/g, '').trim();
        if (!url) return;
        feeds.push({ name, url });
        await wr(FEEDS_FILE, feeds.map((x) => x.name + '|' + x.url).join('\n') + '\n');
        renderFeeds();
      } }, 'Add Feed');
      feedBox.append(h('div', { style: 'display:flex;flex-wrap:wrap;gap:6px;margin-top:8px' }, nInp, uInp, addBtn));
    };
    renderFeeds();
    container.append(feedBox);
    const raw = await rdRaw(CARD).catch(() => '');
    if (raw.startsWith('V1')) { SL.cfg = parseCard(raw); autoSleep(); }
  } catch (e) { app.append(h('div', { class: 'card' }, 'Could not read the Daybook files from the card: ' + (e.message || e))); }
});
