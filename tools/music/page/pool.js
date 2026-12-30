// The music page (tools/music/musicpool.py; FRONTEND §3.12 "Music (2026-12-23)"): the night playlist (add, remove, reorder any
// library song: saved to playlist.toml as a whole) and every stage's game tracks with their chance by day and at night. Every number
// shown is the engine's: the server runs smsong pool after each change and the page draws what it says. Nothing plays here.
'use strict';

const GAME_LABELS = { ssb64: 'SSB64', melee: 'Melee', brawl: 'Brawl', sm4sh: 'Smash 4', ultimate: 'Ultimate' };
const $ = (id) => document.getElementById(id);
let state = null;

function status(t, bad) {
  const s = $('status');
  s.textContent = t || '';
  s.style.color = bad ? 'var(--rep)' : '';
}

function el(tag, attrs, ...kids) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs || {})) {
    if (k === 'class') e.className = v;
    else if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
    else if (v !== undefined && v !== null && v !== false) e.setAttribute(k, v === true ? '' : v);
  }
  for (const k of kids) if (k !== null && k !== undefined) e.append(k.nodeType ? k : String(k));
  return e;
}

const pct = (ppm) => (ppm / 10000).toFixed(ppm && ppm < 1000 ? 2 : 1) + ' %';

async function load() {
  status('Reading…');
  const r = await fetch('/api/pool');
  const d = await r.json();
  if (!r.ok) return status(d.error || 'failed', true);
  state = d;
  $('sub').textContent = `${d.night.length} songs on the night playlist · ${d.stages.length} stages on offer · songs from ${d.content} · game odds in ${d.game_songs}`;
  draw();
  status('');
}

async function savePlaylist(night) {
  status('Saving…');
  const r = await fetch('/api/playlist', { method: 'PUT', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ night }) });
  const d = await r.json().catch(() => ({}));
  if (!r.ok) {
    status(d.error || 'failed', true);
    return load();
  }
  await load();
  status('Saved');
}

function drawPlaylist() {
  const box = $('playlist');
  box.replaceChildren();
  const lib = Object.fromEntries(state.library.map((s) => [s.id, s]));
  const night = state.night;
  const each = night.length ? 500000 / night.length : 0;
  box.append(el('h3', {}, 'Night playlist', el('span', { class: 'id' }, state.playlist_file)),
    el('p', { class: 'note' }, night.length
      ? `At night each song here plays ${pct(Math.floor(each))} of the matches (half of them over ${night.length}); by day none.`
      : 'Empty: at night every match plays the stage\'s game music, as by day.'));
  const ol = el('ol', { class: 'playlist' });
  night.forEach((id, i) => {
    const s = lib[id];
    const move = (to) => {
      const n = night.slice();
      n.splice(i, 1);
      n.splice(to, 0, id);
      savePlaylist(n);
    };
    ol.append(el('li', { class: s ? '' : 'gone' },
      el('span', { class: 't' }, s ? (s.title || id) : `${id} (not in the library: left out)`, s && s.artist ? el('span', { class: 'artist' }, ' · ' + s.artist) : null,
        ' ', el('span', { class: 'ref' }, 'song:' + id), s && !s.present ? el('span', { class: 'fb' }, ' file missing') : null),
      el('button', { type: 'button', class: 'quiet', disabled: i === 0, title: 'Up', onclick: () => move(i - 1) }, '↑'),
      el('button', { type: 'button', class: 'quiet', disabled: i === night.length - 1, title: 'Down', onclick: () => move(i + 1) }, '↓'),
      el('button', { type: 'button', class: 'quiet', title: 'Take it off the playlist', onclick: () => savePlaylist(night.filter((x) => x !== id)) }, 'Remove')));
  });
  box.append(ol);
  const free = state.library.filter((s) => !night.includes(s.id));
  if (!free.length) return;
  const pick = el('select', { class: 'stagepick', 'aria-label': 'A library song to add' }, el('option', { value: '' }, '+ add a library song…'),
    ...free.map((s) => el('option', { value: s.id }, (s.title || s.id) + (s.artist ? ' · ' + s.artist : ''))));
  pick.addEventListener('change', () => pick.value && savePlaylist(night.concat([pick.value])));
  box.append(el('div', { class: 'add' }, pick));
}

function row(c) {
  const title = c.kind === 'own' ? "the game's own pick" : (c.title || c.ref);
  const cell = (ppm) => el('td', { class: 'pct' + (ppm ? '' : ' zero') }, pct(ppm), el('div', { class: 'bar', style: `width:${ppm / 10000}%` }));
  return el('tr', {},
    el('td', { class: 'kind' }, el('span', { class: 'tag ' + c.kind }, c.kind === 'song' || c.kind === 'theme' ? 'playlist' : c.kind === 'pick' ? 'pick' : 'game')),
    el('td', { class: 'title' }, title, c.artist ? el('span', { class: 'artist' }, ' · ' + c.artist) : null, el('span', { class: 'ref' }, c.ref)),
    cell(c.day_ppm), cell(c.night_ppm));
}

function draw() {
  drawPlaylist();
  const list = $('list');
  list.replaceChildren();
  let game = null;
  const nplay = state.playlist.length;
  for (const s of state.stages) {
    if (s.game !== game) {
      game = s.game;
      list.append(el('h2', {}, GAME_LABELS[game] || game));
    }
    const head = el('h3', {}, s.label, el('span', { class: 'id' }, `${s.game}:${s.id}`));
    const t = el('table', { class: 'cands' }, el('tr', {}, el('th', {}), el('th', {}, 'Song'), el('th', {}, 'Day'), el('th', {}, 'Night')));
    for (const c of s.candidates) if (c.kind === 'game' || c.kind === 'own') t.append(row(c));
    const tail = nplay
      ? el('p', { class: 'note' }, `At night: the game music above ${pct(500000)} in all, the night playlist ${pct(500000)} (${nplay} songs, ${pct(Math.floor(500000 / nplay))} each).`)
      : null;
    // by day the stage's game's picked tracks (data/picks.toml [<game>].tracks): half the matches, each as likely
    const picks = s.candidates.filter((c) => c.kind === 'pick');
    const day = picks.length
      ? el('details', { class: 'note' },
        el('summary', {}, `By day: the game music above ${pct(500000)} in all, the game's picked tracks ${pct(500000)} (${picks.length} tracks, ${pct(picks[0].day_ppm)} each).`),
        el('table', { class: 'cands' }, ...picks.map(row)))
      : null;
    list.append(el('div', { class: 'stage' }, head, t, day, tail));
  }
  // the weird themes' set stages: their own songs, one drawn evenly per match (theme.toml's `music`; read only here)
  const w = $('weird');
  w.replaceChildren();
  if (!(state.weird || []).length) return;
  w.append(el('h2', {}, "Weird themes' set stages"),
    el('p', { class: 'note' }, "A weird theme skips the stage select and plays its set stage (the first of these the fighters' game has) with one of its own songs, each as likely. theme.toml's `music`; edit it there."));
  for (const t of state.weird) {
    const ol = el('ol', {});
    for (const s of t.songs) ol.append(el('li', {}, s.title || s.ref, s.artist ? el('span', { class: 'artist' }, ' · ' + s.artist) : null, el('span', { class: 'ref' }, s.ref)));
    w.append(el('div', { class: 'stage' },
      el('h3', {}, t.name, el('span', { class: 'id' }, t.stages.join(', ')), t.night_only ? el('span', { class: 'night' }, 'night only') : null), ol));
  }
}

$('reload').addEventListener('click', load);
load();
