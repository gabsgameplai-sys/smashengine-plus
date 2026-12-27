// The theme editor (tools/music/README.md "Theme editor"): every key of a theme.toml, edited through musictool.py's
// API (themeedit.py), which converts uploads with ffmpeg and runs each new theme.toml through the engine's parser
// before it lands. Media plays only when its play button is clicked, one at a time.
'use strict';
(function () {
  const $ = (id) => document.getElementById(id);
  const esc = (s) => String(s == null ? '' : s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' })[c]);
  const enc = encodeURIComponent;
  const GAME = { ssb64: 'SSB64', melee: 'Melee', brawl: 'Brawl', sm4sh: 'Smash 4', ultimate: 'Ultimate' };
  const SOUND_HELP = { hit: 'every hit sound', voice: 'every voice', step: 'footsteps', sfx: 'every other effect', all: 'every sound' };
  let S = null;
  let sel = null;
  let bust = Date.now();
  try { sel = localStorage.getItem('themeed.sel'); } catch (e) { /* (no storage: the first theme) */ }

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
      if (!S.themes.some((t) => t.folder === sel)) sel = (S.themes.find((t) => !t.error) || S.themes[0] || {}).folder || null;
      render();
    } catch (e) { status(e.message, true); }
  }
  async function act(label, fn) {
    status(label + '…');
    try {
      const r = await fn();
      status(r && r.notes && r.notes.length ? 'Saved: ' + r.notes.join('; ') : 'Saved');
      await load();
      return r;
    } catch (e) { status(e.message, true); await load(); }
  }
  const theme = () => S.themes.find((t) => t.folder === sel);
  const patch = (body) => act('Saving', () => api('PATCH', '/api/themes/' + enc(sel), body));
  const media = (rel) => '/media/' + rel.split('/').map(enc).join('/');
  const tmedia = (t, rel) => rel.startsWith('song:') ? songSrc(rel) : media(t.folder + '/' + rel);
  const thumb = (t, rel) => '/thumb/' + enc(t.folder) + '/' + rel.split('/').map(enc).join('/') + '?v=' + bust;
  const kindOf = (p) => /\.(wav|ogg|mp3)$/i.test(p) ? 'audio' : /\.(png|jpe?g)$/i.test(p) ? 'image' : /\.(mp4|m4v|mov|webm|mkv)$/i.test(p) ? 'video' : 'other';
  function songSrc(ref) {
    const s = S.songs.find((x) => 'song:' + x.id === ref);
    return s && s.present ? media(s.file) : '';
  }
  function label(ref) {
    if (!ref) return '';
    if (ref.startsWith('song:')) {
      const s = S.songs.find((x) => 'song:' + x.id === ref);
      return s ? (s.title || s.id) + ' (library)' : ref + ' (not in the library)';
    }
    return ref;
  }

  // --- playing (only on a click) ---
  const player = $('player');
  let playing = null;
  function setPlay() {
    document.querySelectorAll('.play').forEach((b) => {
      const on = b.dataset.src === playing && !player.paused;
      b.classList.toggle('on', on);
      b.textContent = on ? '❚❚' : '▶';
    });
  }
  function toggle(src) {
    if (kindOf(src.split('?')[0]) === 'video') return showVideo(src);
    if (playing === src && !player.paused) player.pause();
    else {
      if (playing !== src) { player.src = src; playing = src; }
      player.play().catch(() => {});
    }
    setPlay();
  }
  ['pause', 'ended', 'play'].forEach((e) => player.addEventListener(e, setPlay));
  function showVideo(src) {
    player.pause();
    const v = $('vplayer');
    v.src = src;
    $('vmodal').hidden = false;
    v.play().catch(() => {});
  }
  $('vclose').addEventListener('click', () => { const v = $('vplayer'); v.pause(); v.removeAttribute('src'); v.load(); $('vmodal').hidden = true; });
  // ✂: cut a sound or video of the theme's own to a range (a new file; clip.js, themeedit.py clip_file)
  const clipBtn = (ref) => ref && !ref.startsWith('song:') && /^(audio|video)$/.test(kindOf(ref)) && S.ffmpeg
    ? '<button type="button" class="clipb" data-act="clip" data-p="' + esc(ref) + '" title="Clip: keep a part of it (a new file)" aria-label="Clip ' + esc(ref) + '">✂</button>' : '';
  const playBtn = (src, title) => src ? '<button type="button" class="play" data-src="' + esc(src) + '" aria-label="Play ' + esc(title || '') + '">▶</button>' : '';

  // --- pieces ---
  function swatch(t, big) {
    // the background: a preset's colours, an image, or a video's first frame
    const bg = t.background || 'default';
    let inner = '';
    let style = '';
    if (t.bg_kind === 'image') inner = '<img alt="" src="' + esc(tmedia(t, bg)) + '?v=' + bust + '">';
    else if (t.bg_kind === 'video') inner = '<img alt="" src="' + esc(thumb(t, bg)) + '"><span class="vtag">video</span>';
    else {
      const p = S.presets.find((x) => x.name === bg) || S.presets[0];
      const c = p.colors;
      style = ' style="background:radial-gradient(circle at 50% 48%, ' + (c[3] || '#888') + ' 0%, ' + (c[4] || c[2] || '#444') + ' 14%, ' +
        (c[2] || c[0] || '#222') + ' 38%, ' + (c[0] || '#111') + ' 62%, ' + (c[1] || '#000') + ' 100%)"';
      inner = '<span class="pname">' + esc(bg) + '</span>';
    }
    let art = '';
    if (t.random_art) {
      const k = kindOf(t.random_art);
      art = '<span class="rart" title="Random button art">' + (k === 'image' ? '<img alt="" src="' + esc(tmedia(t, t.random_art)) + '?v=' + bust + '">'
        : '<img alt="" src="' + esc(thumb(t, t.random_art)) + '">') + '</span>';
    }
    return '<div class="swatch' + (big ? ' big' : '') + '"' + style + '>' + inner + art + '</div>';
  }

  function renderList() {
    // the shipped themes only (data/themes; a content-folder theme only where its folder is a shipped one's): the others are named, not listed
    const hid = S.hidden_themes || [];
    const hidden = hid.length ? '<div class="empty">Not listed: ' + hid.map(esc).join(', ') + ' (content-folder themes that are no shipped theme; their files are kept)</div>' : '';
    if (!S.themes.length) return '<div class="empty">No themes.</div>' + hidden;
    return S.themes.map((t) => {
      if (t.error) return '<button type="button" class="tcard err" data-sel="' + esc(t.folder) + '"><b>' + esc(t.folder) + '</b><span class="loud">' + esc(t.error) + '</span></button>';
      const ok = !t.check || t.check.ok;
      return '<button type="button" class="tcard' + (t.folder === sel ? ' on' : '') + '" data-sel="' + esc(t.folder) + '" aria-pressed="' + (t.folder === sel) + '">' +
        swatch(t) + '<span class="tname">' + esc(t.name) + '</span><span class="tmeta">' +
        (t.sample ? '' : '<span class="badge b-src">content folder</span>') + (ok ? '' : '<span class="badge b-rep">engine refuses it</span>') +
        (t.missing && t.missing.length ? '<span class="badge b-no">' + t.missing.length + ' missing</span>' : '') +
        '<span>' + t.featured.length + ' featured' + (t.menu_music ? ' · menu' : '') + '</span></span></button>';
    }).join('') + hidden;
  }

  // a <select> of files: the theme's own of these kinds, and (for sounds) the library's songs
  function fileSelect(t, kinds, act, opts) {
    opts = opts || {};
    const own = t.files.filter((f) => kinds.includes(f.kind) && !(opts.exclude || []).includes(f.path));
    let h = '<select data-act="' + act + '"' + (opts.data || '') + ' aria-label="' + esc(opts.aria || 'Choose a file') + '"><option value="">' + esc(opts.placeholder || '+ add…') + '</option>';
    if (own.length) h += '<optgroup label="The theme\'s files">' + own.map((f) => '<option value="' + esc(f.path) + '">' + esc(f.path) + '</option>').join('') + '</optgroup>';
    if (kinds.includes('audio') && !opts.noLibrary) {
      const lib = S.songs.filter((s) => !(opts.exclude || []).includes('song:' + s.id));
      if (lib.length) h += '<optgroup label="Song library">' + lib.map((s) => '<option value="song:' + esc(s.id) + '">' + esc(s.title || s.id) + '</option>').join('') + '</optgroup>';
    }
    if (opts.upload) h += '<option value="__upload">Upload a file…</option>';
    return h + '</select>';
  }
  function chip(t, ref, act, i, extra) {
    const src = tmedia(t, ref);
    return '<span class="chip">' + playBtn(src, label(ref)) + '<span>' + esc(label(ref)) + '</span>' + clipBtn(ref) + '<button type="button" data-act="' + act + '" data-i="' + i + '"' + (extra || '') +
      ' aria-label="Remove ' + esc(label(ref)) + '">×</button></span>';
  }
  function stageSelect(act, data, cur) {
    let h = '<select data-act="' + act + '"' + (data || '') + ' aria-label="Stage"><option value="">' + (cur ? esc(cur) : 'Choose a stage…') + '</option>';
    for (const g of Object.keys(GAME)) {
      const list = S.stages.filter((s) => s.game === g);
      if (!list.length) continue;
      h += '<optgroup label="' + GAME[g] + '">' + list.map((s) => '<option value="' + esc(s.key) + '"' + (s.key === cur ? ' selected' : '') + '>' + esc(s.label) + (s.picked ? ' ★' : '') + '</option>').join('') + '</optgroup>';
    }
    return h + '<option value="__type">Type a stage…</option></select>';
  }
  const panel = (id, title, body, help) => '<section class="panel" id="p-' + id + '"><h3>' + title + '</h3>' + (help ? '<p class="help">' + help + '</p>' : '') + body + '</section>';
  const upload = (role, accept, text, extra) => '<label class="btn small" title="Uploads are converted with ffmpeg to what the engine plays (' + S.max_upload_mb + ' MB at most)">' + esc(text) +
    '<input type="file" hidden accept="' + accept + '" data-upload="' + role + '"' + (extra || '') + '></label>';

  function renderEditor() {
    const t = theme();
    if (!t) return '<div class="empty">Pick a theme on the left, or make one.</div>';
    if (t.error) return '<div class="errors">' + esc(t.folder) + '/theme.toml: ' + esc(t.error) + '</div>';
    const where = t.sample ? 'data/themes/' + t.folder.slice(7) : S.content + '/' + t.folder;
    let h = '<div class="ehead">' + swatch(t, true) + '<div class="einfo">' +
      '<input type="text" class="tname-in" maxlength="' + S.limits.name + '" value="' + esc(t.name) + '" data-act="name" aria-label="Display name">' +
      '<div class="meta"><code>' + esc(where) + '/theme.toml</code>' +
      (t.check ? (t.check.ok ? '<span class="badge b-ok">the engine parses it</span>' : '<span class="badge b-rep">engine: ' + esc(t.check.error) + '</span>')
        : '<span class="badge b-no">smsong not built: not checked by the engine</span>') + '</div>' +
      (t.sample ? '<p class="help">A shipped theme (the repo\'s data/themes): edits land in the repo.</p>' : '') +
      (t.missing.length ? '<div class="errors">Missing files: ' + t.missing.map(esc).join(', ') + '</div>' : '') +
      (t.sample ? '' : '<div class="ebtns"><button type="button" class="del" data-act="delete">Delete theme</button></div>') + '</div></div>';

    // background
    const bg = t.background || 'default';
    let b = '<div class="presets">';
    for (const p of S.presets) {
      const c = p.colors;
      b += '<button type="button" class="preset' + (bg === p.name ? ' on' : '') + '" data-act="preset" data-v="' + esc(p.name) + '" title="' + esc(p.preset + ': ' + p.desc) + '">' +
        '<span class="pswatch" style="background:radial-gradient(circle at 50% 48%, ' + (c[3] || '#888') + ' 0%, ' + (c[4] || '#444') + ' 16%, ' + (c[2] || '#222') + ' 40%, ' +
        (c[0] || '#111') + ' 66%, ' + (c[1] || '#000') + ' 100%)"></span><span>' + esc(p.name) + (p.name === 'default' ? ' <span class="loud">(flame tunnel)</span>' : '') + '</span></button>';
    }
    b += '</div><div class="row2">' + (t.bg_kind !== 'preset' ? '<span>Now: <code>' + esc(bg) + '</code> ' + playBtn(t.bg_kind === 'video' ? tmedia(t, bg) : '', bg) + clipBtn(bg) + '</span>' : '') +
      upload('background', 'image/*,video/*,.png,.jpg,.jpeg,.webp,.gif,.heic,.mp4,.m4v,.mov,.webm,.mkv', 'Upload an image or video') +
      fileSelect(t, ['image', 'video'], 'bgfile', { placeholder: 'or one of its files…', aria: 'Background file' }) + '</div>';
    h += panel('bg', 'Background', b, 'The character select\'s background: one of the five presets (data/css/bg; “default” is the flame tunnel), or an image or a video (looped, muted; the grid\'s waves follow its brightness). Uploads are converted (H.264 MP4 within 1920×1080, muted; images within 1920×1080) and a video gets its first frame as its fallback still. Adding a video asks for the part to keep (in and out points; cut exactly); ✂ clips one the theme already has into a new file.');

    // random art
    let r = '<div class="row2">';
    if (t.random_art) {
      const k = kindOf(t.random_art);
      r += '<span class="artprev">' + (k === 'image' ? '<img alt="" src="' + esc(tmedia(t, t.random_art)) + '?v=' + bust + '">' : '<img alt="" src="' + esc(thumb(t, t.random_art)) + '">') + '</span>' +
        '<span><code>' + esc(t.random_art) + '</code> ' + playBtn(k === 'video' ? tmedia(t, t.random_art) : '', 'Random art') + clipBtn(t.random_art) + '</span>' +
        '<button type="button" class="del" data-act="noart">Remove</button>';
    } else r += '<span class="loud">None: the button draws its own “?” pattern in the background\'s colours.</span>';
    r += '</div><div class="row2">' + upload('random_art', 'image/*,video/*,.png,.jpg,.jpeg,.webp,.gif,.mp4,.m4v,.mov,.webm,.mkv', 'Upload an image or video') +
      fileSelect(t, ['image', 'video'], 'artfile', { placeholder: 'or one of its files…', aria: 'Random art file' }) + '</div>';
    h += panel('art', 'Random button art', r, 'Shown on the right of the character select\'s Random button, cropped to fit. A video loops, muted: a short loop (2–10 s) works best. Uploads become H.264 MP4 within 640×360, with a JPEG of the first frame as its fallback still.');

    // music
    let m = '<div class="mrow"><span class="lab">Menu music</span>' + (t.menu_music ? chip(t, t.menu_music, 'nomenu', 0) : '<span class="loud">none</span>') +
      fileSelect(t, ['audio', 'video'], 'menu', { placeholder: t.menu_music ? 'change…' : 'choose…', upload: true, aria: 'Menu music' }) + '</div>';
    h += panel('music', 'Music', m, 'The menus\' music. A stage\'s music is the song library\'s, the same under every theme (<a href="/pool.html">Music pool</a>); a weird theme\'s set stage plays its theme.toml `music`. From the theme\'s files or the song library (<a href="/">Songs</a> adds songs, titles and art). An upload is converted as the song tool does (WAV, OGG and MP3 kept; others to MP3; a video kept or made H.264 + AAC, with its still and its sound as fallbacks). Adding a sound or video asks for the part to keep; ✂ clips one of the theme\'s own into a new file.');

    // featured
    let f = '';
    t.featured.forEach((ft, i) => {
      f += '<div class="frow"><span class="fstage">' + stageSelect('fstage', ' data-i="' + i + '"', ft.stage) + '</span>' +
        '<button type="button" class="del" data-act="unfeature" data-i="' + i + '" aria-label="Remove this stage">×</button></div>';
    });
    if (t.featured.length < S.limits.featured) f += '<div class="frow">' + stageSelect('feature', '', '') + '</div>';
    h += panel('featured', 'Featured stages <span class="loud">' + t.featured.length + '/' + S.limits.featured + '</span>', f || '', 'Shown first on the classic stage select, in this order.');

    // sounds
    let s = '';
    const keys = Object.keys(t.sounds);
    keys.forEach((k) => {
      s += '<div class="srow"><code class="skey">' + esc(k) + '</code><span class="loud">' + esc(SOUND_HELP[k] || 'one sound of ' + (GAME[k.split(':')[0]] || k)) + '</span>' +
        '<span class="chip">' + playBtn(tmedia(t, t.sounds[k]), t.sounds[k]) + '<span>' + esc(t.sounds[k]) + '</span></span>' +
        fileSelect(t, ['audio'], 'sndfile', { data: ' data-k="' + esc(k) + '"', placeholder: 'change…', noLibrary: true, upload: true, aria: 'Sound file' }) +
        '<button type="button" class="del" data-act="unsound" data-k="' + esc(k) + '" aria-label="Remove">×</button></div>';
    });
    if (keys.length < S.limits.sounds) {
      s += '<div class="srow add"><select id="sndkey" aria-label="Event">' + S.sound_categories.filter((c) => !keys.includes(c)).map((c) => '<option value="' + c + '">' + c + ' — ' + SOUND_HELP[c] + '</option>').join('') +
        '<option value="__game">a game\'s sound by id…</option></select>' +
        '<select id="sndgame" aria-label="Game" hidden>' + S.games.map((g) => '<option value="' + g + '">' + GAME[g] + '</option>').join('') + '</select>' +
        '<input type="text" id="sndid" placeholder="sound id (12034)" aria-label="Sound id" hidden>' +
        fileSelect(t, ['audio'], 'sndadd', { placeholder: 'with the file…', noLibrary: true, upload: true, aria: 'Sound file' }) + '</div>';
    }
    h += panel('sounds', 'Sound replacements', s, 'Replace the games\' sounds with the theme\'s audio files: a category (hit, voice, step, sfx, all) or one game\'s sound by its id. Click ▶ to hear a file.');

    // fallbacks
    const vids = [];
    const addv = (x) => { if (x && kindOf(x) === 'video' && !x.startsWith('song:') && !vids.includes(x)) vids.push(x); };
    addv(t.background); addv(t.random_art); addv(t.menu_music);
    Object.keys(t.fallbacks).forEach(addv);
    let fb = vids.length ? '' : '<span class="loud">No videos in this theme.</span>';
    for (const v of vids) {
      const cur = t.fallbacks[v] || [];
      const still = cur.find((x) => kindOf(x) === 'image') || '';
      const aud = cur.find((x) => kindOf(x) === 'audio') || '';
      fb += '<div class="fbrow"><span class="artprev small"><img alt="" src="' + esc(thumb(t, v)) + '"></span><code>' + esc(v) + '</code>' +
        '<label>still ' + fileSelect(t, ['image'], 'fbstill', { data: ' data-v="' + esc(v) + '"', placeholder: still || 'none', upload: true, aria: 'Fallback still' }) + '</label>' +
        (still ? '<button type="button" class="del" data-act="fbnostill" data-v="' + esc(v) + '" aria-label="No still">×</button>' : '') +
        '<label>sound ' + fileSelect(t, ['audio'], 'fbaudio', { data: ' data-v="' + esc(v) + '"', placeholder: aud || 'none', noLibrary: true, upload: true, aria: 'Fallback sound' }) + '</label>' +
        (aud ? playBtn(tmedia(t, aud), aud) + '<button type="button" class="del" data-act="fbnoaudio" data-v="' + esc(v) + '" aria-label="No sound">×</button>' : '') + '</div>';
    }
    h += panel('fallbacks', 'Fallbacks', fb, 'What plays instead of a video where it can\'t (a build without video, a peer\'s video that is switched off or still arriving): a still image and/or a sound.');

    // costume
    let c = '<p class="help">A simple form: the <b>skin studio</b> in the app (its theme tab) is the visual editor, with the fighters recoloured as you go.</p>';
    t.costume.forEach((rule, i) => {
      c += '<div class="crow"><input type="color" value="' + esc(rule.color) + '" data-act="ccolor" data-i="' + i + '" aria-label="Colour"><code>' + esc(rule.color) + '</code>' +
        '<select data-act="cmode" data-i="' + i + '" aria-label="Mode">' + ['natural', 'bold', 'force'].map((x) => '<option' + (x === rule.mode ? ' selected' : '') + '>' + x + '</option>').join('') + '</select>' +
        '<label class="chk"><input type="checkbox" data-act="cshade" data-i="' + i + '"' + (rule.keep_shading ? ' checked' : '') + '> keep shading</label>' +
        '<button type="button" class="del" data-act="uncostume" data-i="' + i + '" aria-label="Remove rule">Remove</button>' +
        '<div class="ctags"><span class="lab">Targets</span>' + rule.targets.map((x, j) => '<span class="chip">' + esc(x) + '<button type="button" data-act="untarget" data-i="' + i + '" data-j="' + j + '" aria-label="Remove">×</button></span>').join('') +
        tagSelect('target', i, rule.targets) + '</div>' +
        '<div class="ctags"><span class="lab">Except</span>' + rule.exclude.map((x, j) => '<span class="chip">' + esc(x) + '<button type="button" data-act="unexclude" data-i="' + i + '" data-j="' + j + '" aria-label="Remove">×</button></span>').join('') +
        tagSelect('exclude', i, rule.exclude) + '</div></div>';
    });
    if (t.costume.length < S.limits.costume) c += '<div class="crow add">' + tagSelect('newrule', -1, []) + '<span class="loud">a new rule: pick its first target</span></div>';
    h += panel('costume', 'Costume rules <span class="loud">' + t.costume.length + '/' + S.limits.costume + '</span>', c, 'Recolour the fighters (Ultimate\'s, for now); the last rule taking a part wins. natural: only as far as the official costumes take that part; bold: to their (and the mods\') extremes; force: the colour. Eyes and logos (eye.*, mark.*) change only under force.');

    // files
    let fl = '<table class="files"><tbody>';
    for (const x of t.files) {
      const src = x.kind === 'audio' || x.kind === 'video' ? tmedia(t, x.path) : '';
      fl += '<tr><td>' + (x.kind === 'image' ? '<a href="' + esc(tmedia(t, x.path)) + '" target="_blank" rel="noopener">' + esc(x.path) + '</a>' : esc(x.path)) + '</td><td class="loud">' + x.kind + '</td><td class="loud num">' + kb(x.size) + '</td><td>' +
        (x.used ? '<span class="badge b-ok">used</span>' : '<span class="badge b-no">unused</span>') + '</td><td>' + playBtn(src, x.path) + clipBtn(x.path) +
        (!x.used ? '<button type="button" class="del" data-act="rmfile" data-p="' + esc(x.path) + '">Delete</button>' : '') + '</td></tr>';
    }
    fl += '</tbody></table>' + (t.files.length ? '' : '<span class="loud">No files yet.</span>') + '<div class="row2">' + upload('audio', 'audio/*,video/*,.wav,.ogg,.mp3,.opus,.m4a,.aac,.flac', 'Add a sound') + upload('still', 'image/*', 'Add an image') + '</div>';
    h += panel('files', 'Files <span class="loud">' + t.files.length + '</span>', fl, 'Everything in the theme\'s folder. A file the theme doesn\'t name can be deleted.');

    // props
    if (t.props.length) h += panel('props', '[[props]] <span class="loud">read only</span>', '<pre class="toml">' + esc(t.props.map((p) => Object.entries(p).map(([k, v]) => k + ' = ' + JSON.stringify(v)).join('\n')).join('\n\n')) + '</pre>', 'Kept as written; the engine reads them but doesn\'t use them yet.');

    h += '<details class="panel raw"><summary>theme.toml</summary><pre class="toml">' + esc(t.text) + '</pre></details>';
    return h;
  }
  const kb = (n) => n < 1024 ? n + ' B' : n < 1048576 ? (n / 1024).toFixed(0) + ' KB' : (n / 1048576).toFixed(1) + ' MB';
  function tagSelect(act, i, have) {
    let h = '<select data-act="' + act + '" data-i="' + i + '" aria-label="Add a part"><option value="">+ part…</option>';
    for (const g of S.labels.groups) {
      const opts = [g, g + '.*'].concat(S.labels.parts.filter((p) => p.startsWith(g + '.'))).filter((x) => !have.includes(x));
      h += '<optgroup label="' + esc(g) + '">' + opts.map((x) => '<option value="' + esc(x) + '">' + esc(x) + '</option>').join('') + '</optgroup>';
    }
    return h + '</select>';
  }

  function render() {
    $('sub').textContent = S.content + ' · ' + S.themes.length + ' themes' + (S.smsong ? ' · checked by the engine (smsong parse)' : ' · smsong not built: not checked by the engine') +
      (S.ffmpeg ? '' : ' · no ffmpeg: uploads are not converted');
    $('tlist').innerHTML = renderList();
    $('tedit').innerHTML = renderEditor();
    setPlay();
  }

  // --- edits ---
  const featured = () => theme().featured.map((f) => ({ stage: f.stage }));
  const costume = () => theme().costume.map((c) => JSON.parse(JSON.stringify(c)));
  const fallbacks = () => JSON.parse(JSON.stringify(theme().fallbacks));

  function pickUpload(role, then) {
    const inp = document.createElement('input');
    inp.type = 'file';
    inp.accept = role === 'still' ? 'image/*' : role === 'audio' ? 'audio/*,video/*' : 'audio/*,video/*';
    inp.addEventListener('change', () => { if (inp.files[0]) doUpload(role, inp.files[0], then); });
    inp.click();
  }
  async function doUpload(role, f, then) {
    const t = theme();
    let clip = '';
    if (role !== 'still' && S.ffmpeg && (ClipDialog.isVideo(f) || ClipDialog.isSound(f))) {
      // the part to keep, cut out by ffmpeg in the written file (nothing set: the whole file)
      const url = URL.createObjectURL(f);
      const c = await ClipDialog.open({ src: url, name: f.name, video: ClipDialog.isVideo(f), whole: true, ok: 'Clip and add' });
      URL.revokeObjectURL(url);
      if (!c) return status('Not added: ' + f.name);
      clip = ClipDialog.query(c);
    }
    status('Uploading ' + f.name + (S.ffmpeg ? ' (converting)…' : '…'));
    try {
      const r = await api('POST', '/api/themes/' + enc(t.folder) + '/upload?role=' + role + '&name=' + enc(f.name) + clip, undefined, f);
      bust = Date.now();
      if (then) await then(r);
      status('Saved ' + r.file + (r.notes && r.notes.length ? ': ' + r.notes.join('; ') : ''));
    } catch (e) { status(f.name + ': ' + e.message, true); }
    await load();
  }

  $('reload').addEventListener('click', load);
  function remember() { try { localStorage.setItem('themeed.sel', sel); } catch (e) { /* (fine) */ } }
  $('tlist').addEventListener('click', (e) => {
    const b = e.target.closest('[data-sel]');
    if (b) { sel = b.dataset.sel; remember(); render(); }
  });

  const ed = $('tedit');
  ed.addEventListener('click', (e) => {
    const p = e.target.closest('.play');
    if (p) return toggle(p.dataset.src);
    const b = e.target.closest('button[data-act]');
    if (!b) return;
    const t = theme();
    const i = +b.dataset.i;
    switch (b.dataset.act) {
      case 'delete':
        if (confirm('Delete the theme “' + t.name + '”? Its folder moves to ' + S.content + '/.trash.'))
          act('Deleting', () => api('DELETE', '/api/themes/' + enc(t.folder)));
        break;
      case 'preset': patch({ background: b.dataset.v }); break;
      case 'noart': patch({ random_art: '' }); break;
      case 'nomenu': patch({ menu_music: '' }); break;
      case 'unfeature': patch({ featured: featured().filter((_, k) => k !== i) }); break;
      case 'unsound': { const s = Object.assign({}, t.sounds); delete s[b.dataset.k]; patch({ sounds: s }); break; }
      case 'fbnostill': case 'fbnoaudio': {
        const fb = fallbacks();
        const want = b.dataset.act === 'fbnostill' ? 'audio' : 'image';
        fb[b.dataset.v] = (fb[b.dataset.v] || []).filter((x) => kindOf(x) === want);
        if (!fb[b.dataset.v].length) delete fb[b.dataset.v];
        patch({ fallbacks: fb });
        break;
      }
      case 'uncostume': if (confirm('Remove this costume rule?')) patch({ costume: costume().filter((_, k) => k !== i) }); break;
      case 'untarget': { const c = costume(); c[i].targets.splice(+b.dataset.j, 1); if (!c[i].targets.length) return status('a rule needs a target: remove the rule instead', true); patch({ costume: c }); break; }
      case 'unexclude': { const c = costume(); c[i].exclude.splice(+b.dataset.j, 1); patch({ costume: c }); break; }
      case 'clip': {
        const rel = b.dataset.p;
        ClipDialog.open({ src: tmedia(t, rel), name: rel, video: kindOf(rel) === 'video', whole: false, ok: 'Clip to a new file' }).then((c) => {
          if (!c) return;
          act('Clipping ' + rel, async () => { const r = await api('POST', '/api/themes/' + enc(t.folder) + '/clip', { file: rel, start: c.start, end: c.end }); bust = Date.now(); return r; });
        });
        break;
      }
      case 'rmfile': if (confirm('Delete ' + b.dataset.p + ' from the theme\'s folder?')) act('Deleting', () => api('DELETE', '/api/themes/' + enc(t.folder) + '/files?path=' + enc(b.dataset.p))); break;
    }
  });

  ed.addEventListener('change', (e) => {
    const el = e.target;
    const t = theme();
    if (el.dataset.upload) {
      const f = el.files && el.files[0];
      el.value = '';
      if (f) doUpload(el.dataset.upload, f);
      return;
    }
    if (el.id === 'sndkey') {
      const game = el.value === '__game';
      $('sndgame').hidden = !game;
      $('sndid').hidden = !game;
      return;
    }
    const a = el.dataset.act;
    if (!a) return;
    const v = el.type === 'checkbox' ? el.checked : el.value;
    const i = +el.dataset.i;
    // a file select's "Upload a file…": upload, then use it
    if (v === '__upload') {
      el.value = '';
      const role = a === 'fbstill' ? 'still' : a === 'sndfile' || a === 'sndadd' || a === 'fbaudio' ? 'audio' : 'clip';
      const key = a === 'sndadd' ? soundKey() : null;
      if (a === 'sndadd' && !key) return;
      return pickUpload(role, (r) => use(a, r.file, el, key));
    }
    if (a === 'name') return v.trim() ? patch({ name: v.trim() }) : status('a theme needs a name', true);
    if (a === 'fstage' || a === 'feature') {
      let st = v;
      if (st === '__type') {
        st = (prompt('The stage, as <game>:<stage> (ssb64, melee, brawl, sm4sh, ultimate; the stage\'s name in lower case without spaces, or its id): e.g. melee:battlefield') || '').trim();
        if (!st) return render();
      }
      if (!st) return;
      const f = featured();
      if (a === 'fstage') f[i].stage = st; else f.push({ stage: st });
      return patch({ featured: f });
    }
    if (a === 'ccolor') { const c = costume(); c[i].color = v; return patch({ costume: c }); }
    if (a === 'cmode') { const c = costume(); c[i].mode = v; return patch({ costume: c }); }
    if (a === 'cshade') { const c = costume(); c[i].keep_shading = v; return patch({ costume: c }); }
    if (a === 'target' || a === 'exclude') {
      if (!v) return;
      const c = costume();
      c[i][a === 'target' ? 'targets' : 'exclude'].push(v);
      return patch({ costume: c });
    }
    if (a === 'newrule') {
      if (!v) return;
      const c = costume();
      c.push({ targets: [v], color: '#ff70c0', mode: 'natural', keep_shading: true, exclude: [] });
      return patch({ costume: c });
    }
    if (!v) return;
    use(a, v, el, a === 'sndadd' ? soundKey() : null);
  });
  ed.addEventListener('keydown', (e) => { if (e.key === 'Enter' && e.target.dataset.act === 'name') e.target.blur(); });

  function soundKey() {
    const k = $('sndkey');
    if (!k) return null;
    if (k.value !== '__game') return k.value;
    const id = $('sndid').value.trim();
    if (!/^(0[xX][0-9a-fA-F]+|[0-9]+)$/.test(id)) { status('a game\'s sound is its number (12034 or 0x2f02)', true); return null; }
    return $('sndgame').value + ':' + id;
  }

  // a chosen (or just uploaded) file put where the select says
  function use(a, file, el, key) {
    const t = theme();
    if (!t) return;
    switch (a) {
      case 'bgfile': return patch({ background: file });
      case 'artfile': return patch({ random_art: file });
      case 'menu': return patch({ menu_music: file });
      case 'sndfile': { const s = Object.assign({}, t.sounds); s[el.dataset.k] = file; return patch({ sounds: s }); }
      case 'sndadd': { if (!key) return; const s = Object.assign({}, t.sounds); s[key] = file; return patch({ sounds: s }); }
      case 'fbstill': case 'fbaudio': {
        const fb = fallbacks();
        const keep = (fb[el.dataset.v] || []).filter((x) => kindOf(x) !== kindOf(file));
        fb[el.dataset.v] = a === 'fbstill' ? [file].concat(keep) : keep.concat([file]);
        return patch({ fallbacks: fb });
      }
    }
  }

  load();
})();
