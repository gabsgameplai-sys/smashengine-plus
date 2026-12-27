// The stage and music picker (tools/inventory/page; FRONTEND §3.16). Plain JS, no build step, opened via file://.
// Data: window.INVENTORY (inventory.js, generated). Picks: localStorage, exported and imported as picks.toml
// (README.md has the format). Audio plays only when a play button is clicked.
'use strict';

(function () {
  const INV = window.INVENTORY || { sources: [], summary: [], generated: '' };
  const KEY = 'smashengine.inventory.picks.v1';
  const PAGE = 200;
  const $ = (id) => document.getElementById(id);

  // --- the data, indexed ------------------------------------------------------------------------
  const SRC = {};          // sid -> source
  const TRACK = {};        // "sid:tid" -> track (with .src)
  const STAGES = [], TRACKS = [];
  for (const s of INV.sources) {
    SRC[s.source] = s;
    for (const st of s.stages) { st.src = s.source; STAGES.push(st); }
    for (const t of s.tracks) { t.src = s.source; TRACK[s.source + ':' + t.id] = t; TRACKS.push(t); }
  }
  // a stage's track refs -> "sid:tid" keys (a bare id is its own source's)
  const ref = (sid, r) => (r.indexOf(':') >= 0 ? r : sid + ':' + r);
  const stageNames = {};   // "sid:tid" -> [stage titles]
  for (const st of STAGES)
    for (const r of st.tracks) (stageNames[ref(st.src, r)] = stageNames[ref(st.src, r)] || []).push(st.title);

  // --- picks ------------------------------------------------------------------------------------
  // picks[sid] = { stages: Set, tracks: Set, st: { stageId: Set of track refs (bare when the stage's own source) } }
  let picks = {};
  const P = (sid) => (picks[sid] = picks[sid] || { stages: new Set(), tracks: new Set(), st: {} });
  function load() {
    picks = {};
    try {
      const j = JSON.parse(localStorage.getItem(KEY) || '{}');
      for (const sid in j.src || {}) {
        const p = P(sid), v = j.src[sid];
        (v.stages || []).forEach((x) => p.stages.add(x));
        (v.tracks || []).forEach((x) => p.tracks.add(x));
        for (const k in v.stage_tracks || {}) p.st[k] = new Set(v.stage_tracks[k]);
      }
    } catch (e) { /* storage unavailable or corrupt: start empty */ }
  }
  function save() {
    const out = { v: 1, src: {} };
    for (const sid in picks) {
      const p = picks[sid], st = {};
      for (const k in p.st) if (p.st[k].size) st[k] = [...p.st[k]];
      if (p.stages.size || p.tracks.size || Object.keys(st).length)
        out.src[sid] = { stages: [...p.stages], tracks: [...p.tracks], stage_tracks: st };
    }
    try { localStorage.setItem(KEY, JSON.stringify(out)); } catch (e) { /* private mode: picks last this visit */ }
    countPicks();
  }
  function countPicks() {
    let ns = 0, nt = 0;
    for (const sid in picks) {
      ns += picks[sid].stages.size;
      nt += picks[sid].tracks.size;
      for (const k in picks[sid].st) nt += picks[sid].st[k].size;
    }
    $('pickcount').textContent = ns + ' stage' + (ns === 1 ? '' : 's') + ', ' + nt + ' track pick' + (nt === 1 ? '' : 's');
  }
  // a stage track's ref as stored under its stage: bare for the stage's source, else "sid:tid"
  const stRef = (stageSrc, key) => (key.startsWith(stageSrc + ':') ? key.slice(stageSrc.length + 1) : key);

  // --- picks.toml -------------------------------------------------------------------------------
  const ORDER = INV.sources.map((s) => s.source);
  const bare = (k) => /^[A-Za-z0-9_-]+$/.test(k);
  const tkey = (k) => (bare(k) ? k : JSON.stringify(k));
  const tarr = (a) => '[' + a.map((x) => JSON.stringify(x)).join(', ') + ']';
  function toToml() {
    const lines = ['# smashengine picks: stages and music chosen in the inventory picker (FRONTEND §3.16)',
      '# generated ' + new Date().toISOString().slice(0, 16).replace('T', ' ') + ' from the inventory of ' + INV.generated, '',
      'version = 1'];
    const sids = Object.keys(picks).sort((a, b) => (ORDER.indexOf(a) + 1 || 99) - (ORDER.indexOf(b) + 1 || 99) || a.localeCompare(b));
    for (const sid of sids) {
      const p = picks[sid];
      const st = Object.keys(p.st).filter((k) => p.st[k].size).sort();
      if (!p.stages.size && !p.tracks.size && !st.length) continue;
      lines.push('', '[' + tkey(sid) + ']' + (SRC[sid] ? '   # ' + SRC[sid].label : ''));
      lines.push('stages = ' + tarr([...p.stages].sort()));
      lines.push('tracks = ' + tarr([...p.tracks].sort()));
      if (st.length) {
        lines.push('', '[' + tkey(sid) + '.stage_tracks]');
        for (const k of st) lines.push(tkey(k) + ' = ' + tarr([...p.st[k]].sort()));
      }
    }
    return lines.join('\n') + '\n';
  }
  // The TOML subset picks.toml uses: comments, [table] / [a.b] headers (bare or "quoted" parts), key = value with
  // strings, integers and arrays of strings (across lines too). Returns {table path: {key: value}} or throws.
  function parseToml(text) {
    const res = {};
    let cur = res, i = 0, line = 1;
    const err = (m) => { throw new Error('line ' + line + ': ' + m); };
    const ws = () => { while (i < text.length && (text[i] === ' ' || text[i] === '\t')) i++; };
    const wsnl = () => {
      for (;;) {
        ws();
        if (text[i] === '#') while (i < text.length && text[i] !== '\n') i++;
        if (text[i] === '\n' || text[i] === '\r') { if (text[i] === '\n') line++; i++; continue; }
        break;
      }
    };
    function str() {
      const q = text[i++];
      let s = '';
      while (i < text.length && text[i] !== q) {
        if (text[i] === '\n') err('unterminated string');
        if (q === '"' && text[i] === '\\') {
          const c = text[++i];
          if (c === 'u') { s += String.fromCharCode(parseInt(text.substr(i + 1, 4), 16)); i += 5; continue; }
          s += { n: '\n', t: '\t', '"': '"', '\\': '\\' }[c] ?? err('bad escape');
          i++;
          continue;
        }
        s += text[i++];
      }
      if (text[i] !== q) err('unterminated string');
      i++;
      return s;
    }
    function key() {
      ws();
      if (text[i] === '"' || text[i] === "'") return str();
      const m = /^[A-Za-z0-9_-]+/.exec(text.slice(i));
      if (!m) err('expected a key');
      i += m[0].length;
      return m[0];
    }
    function value() {
      ws();
      const c = text[i];
      if (c === '"' || c === "'") return str();
      if (c === '[') {
        i++;
        const a = [];
        for (;;) {
          wsnl();
          if (text[i] === ']') { i++; return a; }
          a.push(value());
          wsnl();
          if (text[i] === ',') { i++; continue; }
          if (text[i] === ']') { i++; return a; }
          err('expected , or ] in an array');
        }
      }
      const m = /^[+-]?\d+/.exec(text.slice(i));
      if (m) { i += m[0].length; return parseInt(m[0], 10); }
      if (text.startsWith('true', i)) { i += 4; return true; }
      if (text.startsWith('false', i)) { i += 5; return false; }
      err('unsupported value');
    }
    for (;;) {
      wsnl();
      if (i >= text.length) break;
      if (text[i] === '[') {
        i++;
        const path = [key()];
        ws();
        while (text[i] === '.') { i++; path.push(key()); ws(); }
        if (text[i] !== ']') err('expected ]');
        i++;
        cur = res;
        for (const p of path) cur = cur[p] = cur[p] || {};
      } else {
        const k = key();
        ws();
        if (text[i] !== '=') err('expected =');
        i++;
        cur[k] = value();
      }
      ws();
      if (text[i] === '#') while (i < text.length && text[i] !== '\n') i++;
      if (i < text.length && text[i] !== '\n' && text[i] !== '\r') err('junk after a value');
    }
    return res;
  }
  function fromToml(text) {
    const t = parseToml(text);
    if (t.version !== 1) throw new Error('version must be 1 (got ' + t.version + ')');
    const np = {};
    let unknown = [];
    for (const sid in t) {
      if (sid === 'version') continue;
      const v = t[sid];
      if (typeof v !== 'object' || Array.isArray(v)) throw new Error(sid + ' is not a table');
      if (!SRC[sid]) unknown.push(sid);
      const p = (np[sid] = { stages: new Set(v.stages || []), tracks: new Set(v.tracks || []), st: {} });
      for (const k in v.stage_tracks || {}) p.st[k] = new Set(v.stage_tracks[k]);
    }
    return { picks: np, unknown };
  }

  // --- view state -------------------------------------------------------------------------------
  const view = { tab: 'stages', source: '', q: '', status: '', playable: false, hasart: false, hasclip: false, picked: false };
  try { Object.assign(view, JSON.parse(localStorage.getItem(KEY + '.view') || '{}')); } catch (e) { /* defaults */ }
  const saveView = () => { try { localStorage.setItem(KEY + '.view', JSON.stringify(view)); } catch (e) { /* ignore */ } };
  let shown = 0, rows = [];

  const fmtDur = (s) => (s == null ? '' : Math.floor(s / 60) + ':' + String(Math.floor(s % 60)).padStart(2, '0'));
  const esc = (s) => String(s ?? '').replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
  function statusBadge(x) {
    if (x.status === 'new') return '<span class="badge b-new">new</span>';
    if (x.status === 'replaces') return '<span class="badge b-rep" title="replaces ' + esc(x.replaces || '') + '">replaces ' +
      esc(x.replaces ? (x.replaces.split(':').pop()) : 'vanilla') + '</span>';
    return '';
  }
  const srcBadge = (sid) => '<span class="badge b-src">' + esc(SRC[sid] ? SRC[sid].label : sid) + '</span>';

  function matches(x, fields) {
    if (view.source && x.src !== view.source) return false;
    if (view.status && x.status !== view.status) return false;
    if (!view.q) return true;
    const q = view.q.toLowerCase();
    return fields.some((f) => String(f ?? '').toLowerCase().includes(q));
  }
  function stagePicked(st) {
    const p = picks[st.src];
    if (!p) return false;
    return p.stages.has(st.id) || (p.st[st.id] && p.st[st.id].size > 0);
  }
  function filter() {
    if (view.tab === 'stages')
      return STAGES.filter((st) => (!view.playable || st.playable) && (!view.hasart || st.image) &&
        (!view.picked || stagePicked(st)) &&
        matches(st, [st.title, st.id, st.internal, st.notes, st.series, ...st.tracks.map((r) => (TRACK[ref(st.src, r)] || {}).title)]));
    return TRACKS.filter((t) => (!view.hasclip || t.clip) && (!view.picked || (picks[t.src] && picks[t.src].tracks.has(t.id))) &&
      matches(t, [t.title, t.id, t.file, t.notes, t.series, ...(stageNames[t.src + ':' + t.id] || [])]));
  }

  // --- audio: one element, only on a click ---------------------------------------------------------
  const player = $('player');
  let playing = null;   // the "sid:tid" key playing
  function setPlayButtons() {
    document.querySelectorAll('.play').forEach((b) => {
      const on = b.dataset.k === playing && !player.paused;
      b.classList.toggle('on', on);
      b.textContent = on ? '❚❚' : '▶';
      b.setAttribute('aria-label', (on ? 'Pause ' : 'Play ') + (b.dataset.title || 'preview'));
    });
  }
  function toggle(k) {
    const t = TRACK[k];
    if (!t || !t.clip) return;
    if (playing === k && !player.paused) player.pause();
    else {
      if (playing !== k) { player.src = t.clip; playing = k; }
      player.play().catch(() => {});
    }
    setPlayButtons();
  }
  player.addEventListener('pause', setPlayButtons);
  player.addEventListener('ended', setPlayButtons);
  player.addEventListener('play', setPlayButtons);
  const playBtn = (k, t) => (t && t.clip
    ? '<button type="button" class="play" data-k="' + esc(k) + '" data-title="' + esc(t.title || t.id) + '" aria-label="Play">▶</button>'
    : '<span class="noclip" title="no preview">–</span>');

  // --- rendering --------------------------------------------------------------------------------
  function stageRow(st) {
    const p = picks[st.src];
    const on = p && p.stages.has(st.id);
    const img = st.image ? '<img loading="lazy" src="' + esc(st.image) + '" alt="">' : esc(st.image_kind === 'none' ? '' : 'no art');
    const eng = st.playable ? '<span class="badge b-ok" title="the engine loads and plays it today">playable now</span>'
      : '<span class="badge b-no" title="not in the engine\'s stage list yet">not yet</span>';
    let tk = '';
    if (st.tracks.length) {
      tk = '<div class="tracks">' + st.tracks.map((r) => {
        const k = ref(st.src, r), t = TRACK[k];
        const sr = stRef(st.src, k);
        const c = p && p.st[st.id] && p.st[st.id].has(sr);
        return '<label class="tk"><input type="checkbox" data-act="st" data-stage="' + esc(st.id) + '" data-ref="' + esc(sr) + '"' +
          (c ? ' checked' : '') + '>' + playBtn(k, t) + '<span class="t" title="' + esc(t ? t.title + ' (' + t.id + ')' : k) + '">' +
          esc(t ? (t.title || t.id) : k) + (k.startsWith(st.src + ':') ? '' : ' <small>(' + esc(k.split(':')[0]) + ')</small>') +
          '</span><span class="d">' + fmtDur(t && t.seconds) + '</span></label>';
      }).join('') + '</div>';
    }
    return '<div class="row' + (on ? ' picked' : '') + '" data-src="' + esc(st.src) + '" data-id="' + esc(st.id) + '">' +
      '<input type="checkbox" data-act="stage" aria-label="Pick ' + esc(st.title) + '"' + (on ? ' checked' : '') + '>' +
      '<div class="thumb">' + img + '</div><div class="main"><div class="name">' + esc(st.title) + '</div>' +
      '<div class="meta">' + srcBadge(st.src) + eng + statusBadge(st) + '<code>' + esc(st.id) + '</code>' +
      (st.internal && st.internal !== st.id ? '<code>' + esc(st.internal) + '</code>' : '') + (st.series ? '<span>' + esc(st.series) + '</span>' : '') +
      '</div>' + (st.notes ? '<div class="notes">' + esc(st.notes) + '</div>' : '') + tk + '</div></div>';
  }
  function trackRow(t) {
    const k = t.src + ':' + t.id, on = picks[t.src] && picks[t.src].tracks.has(t.id);
    const stn = stageNames[k] || [];
    const loop = t.loop ? 'loop ' + fmtDur(t.loop[0]) + '–' + fmtDur(t.loop[1]) : '';
    return '<div class="row track' + (on ? ' picked' : '') + '" data-src="' + esc(t.src) + '" data-id="' + esc(t.id) + '">' +
      '<input type="checkbox" data-act="track" aria-label="Pick ' + esc(t.title || t.id) + '"' + (on ? ' checked' : '') + '>' +
      playBtn(k, t) + '<div class="main"><div class="name">' + esc(t.title || t.id) + '</div><div class="meta">' + srcBadge(t.src) +
      statusBadge(t) + '<code>' + esc(t.file || t.id) + '</code>' + (t.series ? '<span>' + esc(t.series) + '</span>' : '') +
      (stn.length ? '<span>on ' + esc(stn.slice(0, 4).join(', ') + (stn.length > 4 ? ' +' + (stn.length - 4) : '')) + '</span>' : '') +
      (loop ? '<span>' + loop + '</span>' : '') + (t.format ? '<span>' + esc(t.format) + '</span>' : '') +
      (!t.title ? '<span>untitled</span>' : '') + '</div>' + (t.notes ? '<div class="notes">' + esc(t.notes) + '</div>' : '') +
      '</div><span class="dur">' + fmtDur(t.seconds) + '</span></div>';
  }
  function renderMore() {
    const list = $('list');
    const end = Math.min(rows.length, shown + PAGE);
    const html = [];
    for (let i = shown; i < end; i++) html.push(view.tab === 'stages' ? stageRow(rows[i]) : trackRow(rows[i]));
    list.insertAdjacentHTML('beforeend', html.join(''));
    shown = end;
    $('more').textContent = shown < rows.length ? 'showing ' + shown + ' of ' + rows.length + ' (scroll for more)' : '';
    setPlayButtons();
  }
  function render() {
    document.body.className = view.tab;
    for (const b of document.querySelectorAll('.tabs button')) b.setAttribute('aria-selected', String(b.dataset.tab === view.tab));
    $('summary').hidden = view.tab !== 'summary';
    $('list').hidden = $('more').hidden = view.tab === 'summary';
    if (view.tab === 'summary') { renderSummary(); return; }
    rows = filter();
    shown = 0;
    $('list').innerHTML = rows.length ? '' : '<div class="more">Nothing matches.</div>';
    $('count').textContent = rows.length + ' ' + (view.tab === 'stages' ? 'stage' : 'track') + (rows.length === 1 ? '' : 's');
    renderMore();
  }
  function renderSummary() {
    const S = INV.summary || [];
    let h = '<div class="wrap"><table><thead><tr><th>Source</th><th>Stages</th><th>Playable now</th><th>With art</th><th>New</th>' +
      '<th>Tracks</th><th>Titled</th><th>With preview</th><th>Gaps</th></tr></thead><tbody>';
    const tot = [0, 0, 0, 0, 0, 0, 0, 0];
    for (const s of S) {
      const r = [s.stages, s.playable, s.stage_art, s.new_stages, s.tracks, s.titled, s.clips, s.gaps];
      r.forEach((v, i) => (tot[i] += v));
      h += '<tr><td>' + esc(s.label) + '</td>' + r.map((v) => '<td>' + v + '</td>').join('') + '</tr>';
    }
    h += '<tr><th>Total</th>' + tot.map((v) => '<th>' + v + '</th>').join('') + '</tr></tbody></table></div>';
    for (const s of INV.sources) {
      if (!s.gaps.length && !s.notes) continue;
      h += '<h2>' + esc(s.label) + '</h2><div class="gaps">' + (s.notes ? '<p>' + esc(s.notes) + '</p>' : '') +
        (s.gaps.length ? '<ul>' + s.gaps.slice(0, 60).map((g) => '<li><b>' + esc(g.kind) + '</b> ' + esc(g.what) + ': ' + esc(g.reason) + '</li>').join('') +
          (s.gaps.length > 60 ? '<li>… ' + (s.gaps.length - 60) + ' more (data/' + esc(s.source) + '.json)</li>' : '') + '</ul>' : '') + '</div>';
    }
    $('summary').innerHTML = h;
  }

  // --- controls ---------------------------------------------------------------------------------
  function initControls() {
    const sel = $('source');
    const games = INV.sources.filter((s) => s.kind === 'game'), packs = INV.sources.filter((s) => s.kind !== 'game');
    const opt = (s) => '<option value="' + esc(s.source) + '">' + esc(s.label) + (s.base ? ' (' + esc(SRC[s.base] ? SRC[s.base].label.split(' (')[0] : s.base) + ')' : '') + '</option>';
    sel.innerHTML = '<option value="">All games and variants</option><optgroup label="Games">' + games.map(opt).join('') +
      '</optgroup><optgroup label="Variants">' + packs.map(opt).join('') + '</optgroup>';
    if (view.source && !SRC[view.source]) view.source = '';
    sel.value = view.source;
    $('q').value = view.q;
    $('status').value = view.status;
    for (const k of ['playable', 'hasart', 'hasclip', 'picked']) $(k).checked = !!view[k];
    let qt = 0;
    $('q').addEventListener('input', () => { clearTimeout(qt); qt = setTimeout(() => { view.q = $('q').value.trim(); saveView(); render(); }, 150); });
    sel.addEventListener('change', () => { view.source = sel.value; saveView(); render(); });
    $('status').addEventListener('change', () => { view.status = $('status').value; saveView(); render(); });
    for (const k of ['playable', 'hasart', 'hasclip', 'picked'])
      $(k).addEventListener('change', () => { view[k] = $(k).checked; saveView(); render(); });
    for (const b of document.querySelectorAll('.tabs button'))
      b.addEventListener('click', () => { view.tab = b.dataset.tab; saveView(); render(); window.scrollTo(0, 0); });
    $('list').addEventListener('click', (e) => {
      const b = e.target.closest('.play');
      if (b) { e.preventDefault(); toggle(b.dataset.k); }
    });
    $('list').addEventListener('change', (e) => {
      const c = e.target;
      if (c.type !== 'checkbox') return;
      const row = c.closest('.row'), sid = row.dataset.src, id = row.dataset.id, p = P(sid);
      if (c.dataset.act === 'stage' || c.dataset.act === 'track') {
        const set = c.dataset.act === 'stage' ? p.stages : p.tracks;
        if (c.checked) set.add(id); else set.delete(id);
        row.classList.toggle('picked', c.checked);
      } else if (c.dataset.act === 'st') {
        const s = (p.st[c.dataset.stage] = p.st[c.dataset.stage] || new Set());
        if (c.checked) s.add(c.dataset.ref); else s.delete(c.dataset.ref);
      }
      save();
    });
    new IntersectionObserver((es) => { if (es[0].isIntersecting && shown < rows.length) renderMore(); }, { rootMargin: '800px' }).observe($('more'));
    $('export').addEventListener('click', () => {
      const blob = new Blob([toToml()], { type: 'text/plain' });
      const a = document.createElement('a');
      a.href = URL.createObjectURL(blob);
      a.download = 'picks.toml';
      document.body.appendChild(a);
      a.click();
      setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 1000);
    });
    $('import').addEventListener('change', async (e) => {
      const f = e.target.files[0];
      e.target.value = '';
      if (!f) return;
      try {
        const r = fromToml(await f.text());
        if (!confirm('Replace the current picks with ' + f.name + '?' + (r.unknown.length ? '\n(Not in this inventory: ' + r.unknown.join(', ') + ')' : ''))) return;
        picks = r.picks;
        save();
        render();
      } catch (err) { alert('Could not read ' + f.name + ': ' + err.message); }
    });
    $('clear').addEventListener('click', () => { if (confirm('Forget every pick?')) { picks = {}; save(); render(); } });
  }

  load();
  countPicks();
  $('n-stages').textContent = STAGES.length;
  $('n-music').textContent = TRACKS.length;
  $('sub').textContent = INV.sources.length + ' games and packs, ' + STAGES.length + ' stages, ' + TRACKS.length + ' tracks' +
    (INV.generated ? ' · generated ' + INV.generated : '');
  initControls();
  render();
  // for console checks: the TOML round trip
  window.__picks = { toToml, fromToml, parseToml, get: () => picks, set: (p) => { picks = p; save(); } };
})();
