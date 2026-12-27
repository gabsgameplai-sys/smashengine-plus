// The music tool's page (tools/music/README.md): the content folder's song library, its themes and the picked game
// tracks, edited through musictool.py's API. Audio plays only when a play button is clicked, one at a time.
'use strict';
(function () {
  const $ = (id) => document.getElementById(id);
  const esc = (s) => String(s == null ? '' : s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' })[c]);
  const enc = encodeURIComponent;
  const GAME = { ssb64: 'SSB64', melee: 'Melee', brawl: 'Brawl', sm4sh: 'Smash 4', ultimate: 'Ultimate' };
  const GAME_NAME = { ssb64: 'Super Smash Bros.', melee: 'Super Smash Bros. Melee', brawl: 'Super Smash Bros. Brawl',
    sm4sh: 'Super Smash Bros. for Wii U', ultimate: 'Super Smash Bros. Ultimate' };
  let S = null;                       // the server's state
  const view = { tab: 'songs', q: '' };
  const loud = {};                    // song id -> the last import's loudness (this session)
  let bust = Date.now();              // art URLs change after an upload

  function status(msg, err) {
    const el = $('status');
    el.textContent = msg || '';
    el.className = 'status' + (err ? ' err' : '');
  }

  async function api(method, url, body, raw) {
    const opt = { method, headers: {} };
    if (raw) opt.body = raw;
    else if (body !== undefined) { opt.body = JSON.stringify(body); opt.headers['Content-Type'] = 'application/json'; }
    const r = await fetch(url, opt);
    const j = await r.json().catch(() => ({}));
    if (!r.ok) throw new Error(j.error || r.statusText);
    return j;
  }

  async function load() {
    try {
      S = await api('GET', '/api/state');
      render();
    } catch (e) { status(e.message, true); }
  }

  async function act(label, fn) {
    status(label + '…');
    try {
      await fn();
      status('Saved');
      await load();
    } catch (e) { status(e.message, true); }
  }

  // --- playing (only on a click) ---
  const player = $('player');
  let playing = null, stopAt = 0;   // stopAt: a preview of a song's part pauses on its end (seconds; 0 none)
  function setPlay() {
    document.querySelectorAll('.play').forEach((b) => {
      const on = b.dataset.src === playing && !player.paused;
      b.classList.toggle('on', on);
      b.textContent = on ? '❚❚' : '▶';
      b.setAttribute('aria-label', (on ? 'Pause ' : 'Play ') + (b.dataset.title || ''));
    });
  }
  function toggle(src, at, until) {
    if (playing === src && !player.paused && at === undefined) player.pause();
    else {
      if (playing !== src) { player.src = src; playing = src; }
      if (at !== undefined) player.currentTime = at;   // (the song's start: as the game seeks there)
      stopAt = until || 0;
      player.play().catch(() => {});
    }
    setPlay();
  }
  player.addEventListener('timeupdate', () => {   // (as the game stops at the song's end)
    if (stopAt && player.currentTime >= stopAt) { player.pause(); player.currentTime = stopAt; stopAt = 0; }
  });
  // seconds as m:ss.s
  const clock = (t) => { t = +t || 0; const m = Math.floor(t / 60), x = t - m * 60; return m + ':' + (x < 10 ? '0' : '') + x.toFixed(x % 1 ? 1 : 0); };
  player.addEventListener('pause', setPlay);
  player.addEventListener('ended', setPlay);
  player.addEventListener('play', setPlay);
  const playBtn = (src, title) => src
    ? '<button type="button" class="play" data-src="' + esc(src) + '" data-title="' + esc(title) + '" aria-label="Play ' + esc(title) + '">▶</button>'
    : '<span class="noclip" title="no audio">–</span>';
  const media = (rel) => '/media/' + rel.split('/').map(enc).join('/');

  // --- pieces ---
  const cover = (art, kind, key, extra) => '<label class="cover" title="Set the album art (PNG or JPEG)">' +
    (art ? '<img alt="" src="' + esc(media(art)) + '?v=' + bust + '">' : 'No art') +
    '<input type="file" accept="image/*,.png,.jpg,.jpeg,.webp,.gif,.bmp,.tif,.tiff,.avif,.heic" hidden data-art="' + kind + '" data-key="' + esc(key) + '"' + (extra || '') + '></label>';

  // Whether the song is on the night playlist (where a match plays a library song: the music page edits it, FRONTEND §3.12
  // "Music (2026-12-23)"; the songs' `stages` mean nothing since).
  function nightSect(song) {
    return '<div class="sect"><span class="lab">Night playlist</span>' + (song.night ? '<span class="chip" style="padding-right:9px">on it</span>' : '<span style="color:var(--muted);font-size:12px">not on it</span>') +
      ' <a class="navlink" href="/pool.html">edit the playlist →</a></div>';
  }
  // The themes whose menu music the song is: chips (× to unset) and a picker. Where a song plays in a match is the night playlist
  // above, the same under every theme.
  function themeGrid(song) {
    const themes = S.themes.filter((t) => !t.error);
    if (!themes.length) return '';
    const on = themes.filter((t) => (song.themes[t.folder] || {}).menu);
    let h = '<div class="sect"><span class="lab">Menu music of</span>';
    for (const t of on) h += '<span class="chip">' + esc(t.name) + '<button type="button" data-unmenu="' + esc(t.folder) + '" data-song="' + esc(song.id) + '" aria-label="Not its menu music">×</button></span>';
    h += '<select class="stagepick" data-menu="' + esc(song.id) + '" aria-label="Make it a theme\'s menu music"><option value="">+ theme…</option>';
    for (const t of themes) if (!on.includes(t)) h += '<option value="' + esc(t.folder) + '">' + esc(t.name) + '</option>';
    return h + '</select></div>';
  }
  const fields = (kind, key, title, artist, phTitle, phArtist, play, extra, del) => '<div class="fields">' + play +
    '<input type="text" class="title" maxlength="63" value="' + esc(title) + '" placeholder="' + esc(phTitle || 'Title') + '" data-field="title" data-kind="' + kind + '" data-key="' + esc(key) + '"' + (extra || '') + ' aria-label="Title">' +
    '<input type="text" class="artist" maxlength="63" value="' + esc(artist) + '" placeholder="' + esc(phArtist || 'Artist or source') + '" data-field="artist" data-kind="' + kind + '" data-key="' + esc(key) + '"' + (extra || '') + ' aria-label="Artist or source">' +
    (del || '<span></span>') + '</div>';

  // Where the song starts and ends in the game (it seeks to the start; at the end it fades out, or a loop comes back to
  // the start; without an end a loop comes back to the file's beginning). Nothing is cut from the file.
  const TO_END = 5;   // "▶ to end" plays the last seconds before the end
  const startSect = (kind, key, start, end, src, title, extra) => {
    const at = (which, v, ph, label) => '<input type="text" class="startat" value="' + (v ? esc(clock(v)) : '') + '" placeholder="' + ph + '" data-field="' + which +
      '" data-kind="' + kind + '" data-key="' + esc(key) + '"' + (extra || '') + ' aria-label="' + label + ' (seconds or m:ss)">';
    const mark = (which) => src ? '<button type="button" class="mark" data-which="' + which + '" data-src="' + esc(src) + '" data-kind="' + kind + '" data-key="' + esc(key) + '"' +
      (extra || '') + ' title="Set the ' + which + ' to where the preview is now">Use playhead</button>' : '';
    const a = +start || 0, b = +end || 0;
    return '<div class="sect start"><span class="lab">Starts at</span>' + at('start', start, '0:00 (the beginning)', 'Starts at') +
      (src ? '<button type="button" class="from" data-src="' + esc(src) + '" data-at="' + a + '" data-until="' + b + '" data-title="' + esc(title) + '">▶ from start</button>' : '') +
      mark('start') + '</div>' +
      '<div class="sect start"><span class="lab">Ends at</span>' + at('end', end, 'the file’s end', 'Ends at') +
      (src && b ? '<button type="button" class="from" data-src="' + esc(src) + '" data-at="' + Math.max(a, b - TO_END) + '" data-until="' + b + '" data-title="' + esc(title) +
        '" title="Play the last ' + TO_END + ' seconds before the end">▶ to end</button>' : '') + mark('end') +
      '<span class="loud len">' + (b ? 'plays ' + clock(b - a) + ' (' + clock(a) + '–' + clock(b) + ')' : a ? 'plays from ' + clock(a) + ' to the file’s end' : '') + '</span></div>';
  };

  const match = (...xs) => !view.q || xs.join(' ').toLowerCase().includes(view.q);

  function renderSongs() {
    const list = S.songs.filter((s) => match(s.title, s.artist, s.id, s.file));
    $('count').textContent = list.length + ' of ' + S.songs.length;
    if (!S.songs.length) return '<div class="empty">No songs yet. Add audio files (WAV, OGG or MP3) with “Add songs” or drop them here.</div>';
    return list.map((s) => {
      const l = loud[s.id];
      const meta = '<div class="meta"><code>song:' + esc(s.id) + '</code><code>' + esc(s.file) + '</code>' +
        (s.present ? '' : '<span class="badge b-rep">file missing</span>') +
        (l ? '<span class="loud">' + (l.error ? esc(l.error) : l.loudness_db.toFixed(1) + ' dBFS, gain ' + l.gain.toFixed(2) + (l.stored ? ' (cached)' : '')) + '</span>' : '') + '</div>';
      return '<div class="row song">' + cover(s.art, 'song', s.id) + '<div class="main">' +
        fields('song', s.id, s.title, s.artist, 'Title', 'Artist or source', playBtn(s.present ? media(s.file) : '', s.title || s.id), '',
          '<button type="button" class="del" data-del="' + esc(s.id) + '">Delete</button>') +
        meta + startSect('song', s.id, s.start, s.end, s.present ? media(s.file) : '', s.title || s.id) + nightSect(s) + themeGrid(s) + '</div></div>';
    }).join('');
  }

  // A theme's menu music, the same row whatever it is: the theme's own file, a library song or a game's track. The title and the
  // artist are saved where that kind keeps them (the theme's [[song]] block, the library's song, the library's [track] titles).
  const MENU_FROM = { own: 'the theme\'s own file', song: 'a library song', track: 'a game track' };
  function menuRow(t) {
    const m = t.menu;
    if (!m) return '';
    const extra = m.kind === 'own' ? ' data-theme="' + esc(t.folder) + '"' : '';
    const artOf = m.kind === 'own' ? (m.art ? t.folder + '/' + m.art : '') : m.art;
    const src = !m.clip ? '' : m.kind === 'own' ? media(t.folder + '/' + m.clip) : m.kind === 'song' ? media(m.clip) : m.clip;
    const where = m.kind === 'song' ? 'song:' + m.key : m.kind === 'track' ? 'game:' + m.key : m.key;
    let h = '<div class="row own menu">';
    if (m.kind === 'shell') {   // the high-level UI's own songs (data/menu_music.txt): one row each, its info line's title and artist
      let r = '';
      for (const sg of m.songs || []) {
        const src = sg.present ? '/shellmedia/' + enc(sg.file) : '';
        r += '<div class="row own menu"><div class="cover">' + (sg.art ? '<img alt="" src="/shellmedia/' + enc(sg.art) + '">' : 'No art') + '</div><div class="main">' +
          fields('shell', sg.file, sg.title, sg.artist, sg.file, 'Artist or source', playBtn(src, sg.title || sg.file)) +
          '<div class="meta"><span class="badge b-ok">menu music</span><span>the high-level UI\'s song</span><code>data/menu_music/' + esc(sg.file) + '</code>' +
          (sg.present ? '' : '<span class="loud">not imported on this machine</span>') + '</div></div></div>';
      }
      return r || h + '<div class="main"><div class="meta"><span class="badge b-ok">menu music</span><span>' + esc(m.hint) + ': none listed</span></div></div></div>';
    }
    h += cover(artOf, m.kind, m.key, extra) + '<div class="main">' +
      fields(m.kind, m.key, m.title, m.artist, m.hint || 'Title', m.kind === 'track' ? (GAME_NAME[m.game] || 'Artist or source') : 'Artist or source',
             playBtn(src, m.title || m.hint || m.key), extra) +
      '<div class="meta"><span class="badge b-ok">menu music</span><span>' + MENU_FROM[m.kind] + '</span><code>' + esc(where) + '</code>' +
      (m.missing ? '<span class="loud">not in the library</span>' : '') + (m.kind === 'song' ? '<span>the title is the library song\'s, shared with every theme</span>' : '') +
      (m.kind === 'track' ? '<span>the title shows wherever this track plays</span>' : '') + '</div>';
    if (m.kind === 'own') {
      const o = (t.own || []).find((x) => x.file === m.key);
      if (o) h += startSect('own', o.file, o.start, o.end, src, o.title || o.file, extra);
    }
    return h + '</div></div>';
  }

  function renderThemes() {
    const list = S.themes.filter((t) => match(t.name, t.folder, ...(t.own || []).map((o) => o.title + ' ' + o.file)));
    $('count').textContent = list.length + ' of ' + S.themes.length;
    const hidden = (S.hidden_themes || []).length
      ? '<div class="empty">Not listed: ' + S.hidden_themes.length + ' theme' + (S.hidden_themes.length > 1 ? 's' : '') + ' in the content folder that ' +
        (S.hidden_themes.length > 1 ? 'are' : 'is') + ' no shipped theme (' + esc(S.hidden_themes.join(', ')) + '). Their files are kept.</div>' : '';
    if (!S.themes.length) return '<div class="empty">No themes.</div>' + hidden;
    return list.map((t) => {
      if (t.error) return '<div class="theme-card"><h2>' + esc(t.folder) + '</h2><div class="errors">' + esc(t.error) + '</div></div>';
      const ref = (x) => x && x.startsWith('song:') ? (S.songs.find((s) => 'song:' + s.id === x) || { title: x }).title || x : x;
      const where = t.sample ? 'data/themes/' + t.folder.slice(7) : t.folder;   // (a sample: "sample:<folder>", in the repo)
      let h = '<div class="theme-card"><h2>' + esc(t.name) + (t.sample ? '' : ' <span class="badge b-src">content folder</span>') + '</h2><div class="meta"><code>' + esc(where) + '/theme.toml</code>' +
        (t.menu_music ? '<span>menu: ' + esc((t.menu && t.menu.title) || ref(t.menu_music)) + '</span>' : '') +
        '<span>' + t.featured.length + ' featured stages</span></div>';
      h += '<div class="list">';
      h += menuRow(t);
      for (const o of t.own || []) {
        if (o.menu) continue;   // (the menu music's own row, above)
        const extra = ' data-theme="' + esc(t.folder) + '"';
        h += '<div class="row own">' + cover(o.art ? t.folder + '/' + o.art : '', 'own', o.file, extra) + '<div class="main">' +
          fields('own', o.file, o.title, o.artist, o.file, 'Artist or source', playBtn(media(t.folder + '/' + o.file), o.title || o.file), extra) +
          '<div class="meta"><code>' + esc(o.file) + '</code>' + (o.menu ? '<span class="badge b-ok">menu music</span>' : '') +
          '</div>' +
          startSect('own', o.file, o.start, o.end, media(t.folder + '/' + o.file), o.title || o.file, extra) + '</div></div>';
      }
      if (!(t.own || []).length) h += '<div class="loud">No audio files of its own.</div>';
      return h + '</div></div>';
    }).join('') + hidden;
  }

  function renderTracks() {
    const list = S.tracks.filter((t) => match(t.key, t.title, t.inv_title, t.artist));
    $('count').textContent = list.length + ' of ' + S.tracks.length;
    if (!S.tracks.length) return '<div class="empty">No picked game tracks (data/picks.toml\'s stage_tracks).</div>';
    return list.map((t) => '<div class="row gtrack">' + cover(t.art, 'track', t.key) + '<div class="main">' +
      fields('track', t.key, t.title, t.artist, t.inv_title || t.id, GAME_NAME[t.game], playBtn(t.clip, t.inv_title || t.id)) +
      '<div class="meta"><span class="badge b-src">' + esc(GAME[t.game]) + '</span><code>' + esc(t.key) + '</code>' +
      '<span>' + (t.title ? 'your title' : t.inv_title ? 'the inventory\'s title' : 'no title: the id shows') + '</span></div></div></div>').join('');
  }

  function render() {
    document.body.className = view.tab;
    $('sub').textContent = S.content + (S.exists ? '' : ' (new)') + ' · ' + S.stages.length + ' stages' + (S.smsong ? '' : ' · smsong not built: imports are not measured');
    $('n-songs').textContent = S.songs.length;
    $('n-themes').textContent = S.themes.length;
    $('n-tracks').textContent = S.tracks.length;
    document.querySelectorAll('.tabs button').forEach((b) => b.setAttribute('aria-selected', String(b.dataset.tab === view.tab)));
    $('errors').hidden = !S.errors.length;
    $('errors').innerHTML = S.errors.map(esc).join('<br>');
    $('list').innerHTML = view.tab === 'songs' ? renderSongs() : view.tab === 'themes' ? renderThemes() : renderTracks();
    setPlay();
  }

  // --- edits ---
  function patchFor(kind, key, theme, body) {
    if (kind === 'song') return api('PATCH', '/api/songs/' + enc(key), body);
    if (kind === 'shell') return api('PATCH', '/api/shell', Object.assign({ file: key }, body));
    if (kind === 'own') return api('PATCH', '/api/themes/' + enc(theme) + '/own', Object.assign({ file: key }, body));
    return api('PATCH', '/api/tracks/' + enc(key), body);
  }
  async function addFiles(files) {
    let n = 0;
    for (const f of files) {
      status('Adding ' + f.name + '…');
      // a video: the part to keep (its sound, and its art frame, come from that range; an audio file has "Starts at")
      let clip = '';
      if (S.ffmpeg && ClipDialog.isVideo(f)) {
        const url = URL.createObjectURL(f);
        const c = await ClipDialog.open({ src: url, name: f.name, video: true, whole: true, ok: 'Clip and add' });
        URL.revokeObjectURL(url);
        if (!c) { status('Not added: ' + f.name); continue; }
        clip = ClipDialog.query(c);
        status('Adding ' + f.name + '…');
      }
      try {
        const r = await api('POST', '/api/songs?name=' + enc(f.name) + clip, undefined, f);
        if (r.loudness) loud[r.id] = r.loudness;
        n++;
      } catch (e) { status(f.name + ': ' + e.message, true); await load(); return; }
    }
    status(n + ' added');
    await load();
  }

  $('add').addEventListener('change', (e) => { addFiles([...e.target.files]); e.target.value = ''; });
  $('reload').addEventListener('click', load);
  $('q').addEventListener('input', (e) => { view.q = e.target.value.trim().toLowerCase(); render(); });
  document.querySelector('.tabs').addEventListener('click', (e) => {
    const b = e.target.closest('button[data-tab]');
    if (b) { view.tab = b.dataset.tab; render(); }
  });
  document.addEventListener('dragover', (e) => { e.preventDefault(); document.body.classList.add('drop'); });
  document.addEventListener('dragleave', (e) => { if (!e.relatedTarget) document.body.classList.remove('drop'); });
  document.addEventListener('drop', (e) => {
    e.preventDefault();
    document.body.classList.remove('drop');
    // audio and video (the server converts what the engine doesn't decode, with ffmpeg); art is dropped on its own button
    const files = [...e.dataTransfer.files].filter((f) => /^(audio|video)\//.test(f.type) || /\.(wav|ogg|mp3|opus|m4a|aac|flac|mp4|mkv|webm|mov)$/i.test(f.name));
    if (files.length) addFiles(files);
  });

  const list = $('list');
  list.addEventListener('click', (e) => {
    const p = e.target.closest('.play');
    if (p) return toggle(p.dataset.src);
    const fr = e.target.closest('.from');
    if (fr) return toggle(fr.dataset.src, +fr.dataset.at || 0, +fr.dataset.until || 0);
    const mk = e.target.closest('.mark');
    if (mk) {
      const which = mk.dataset.which || 'start';
      if (playing !== mk.dataset.src) return status('Play this song first, then mark where it should ' + (which === 'end' ? 'end' : 'start'), true);
      const body = {};
      body[which] = Math.round(player.currentTime * 10) / 10;
      return act('Saving the ' + which, () => patchFor(mk.dataset.kind, mk.dataset.key, mk.dataset.theme, body));
    }
    const d = e.target.closest('[data-del]');
    if (d && confirm('Delete “' + d.dataset.del + '” from the library and every theme? Its copied files are removed.'))
      return act('Deleting', () => api('DELETE', '/api/songs/' + enc(d.dataset.del)));
    const um = e.target.closest('[data-unmenu]');
    if (um) return act('Saving', () => api('PATCH', '/api/songs/' + enc(um.dataset.song), { themes: { [um.dataset.unmenu]: { menu: false } } }));
  });
  list.addEventListener('change', (e) => {
    const t = e.target;
    if (t.dataset.field) {
      const body = {};
      body[t.dataset.field] = t.value;
      act('Saving', () => patchFor(t.dataset.kind, t.dataset.key, t.dataset.theme, body));
    } else if (t.dataset.menu && t.value) {
      act('Saving', () => api('PATCH', '/api/songs/' + enc(t.dataset.menu), { themes: { [t.value]: { menu: true } } }));
    } else if (t.dataset.art && t.files && t.files[0]) {
      const f = t.files[0], kind = t.dataset.art, key = t.dataset.key;
      const url = kind === 'song' ? '/api/songs/' + enc(key) + '/art?name=' + enc(f.name)
        : kind === 'own' ? '/api/themes/' + enc(t.dataset.theme) + '/own/art?file=' + enc(key) + '&name=' + enc(f.name)
          : '/api/tracks/' + enc(key) + '/art?name=' + enc(f.name);
      act('Saving the art', async () => { await api('POST', url, undefined, f); bust = Date.now(); });
    }
  });
  list.addEventListener('keydown', (e) => {
    if (e.key === 'Enter' && e.target.dataset.field) e.target.blur();
  });

  load();
})();
