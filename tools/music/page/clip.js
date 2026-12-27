// The clip dialog (tools/music/README.md "Clipping"), shared by the songs page and the theme editor: an in-page
// preview of a video or a sound with an in and an out point, set from where the preview is or typed (seconds or
// m:ss.sss), and the clip's length. The server cuts that range out with ffmpeg (re-encoded, frame-accurate), so the
// file the engine gets is the clip itself: no seeking at play time, and a smaller file. Nothing plays by itself.
//
//   const r = await ClipDialog.open({ src, name, video, whole, ok });
//     src    a URL the page can play (an object URL for a file being added, /media/... for one in a theme)
//     video  a video (else a sound)
//     whole  offer "Use the whole file" (an import; a re-export of a theme's file needs a range)
//     ok     the main button's label
//   -> null (cancelled), {} (the whole file), or { start, end } in seconds (end null: to the end; start 0: the start)
'use strict';
window.ClipDialog = (function () {
  const fmt = (t) => {
    if (!isFinite(t)) return '';
    t = Math.max(0, t);
    const m = Math.floor(t / 60), x = t - m * 60;
    return m + ':' + (x < 10 ? '0' : '') + x.toFixed(3);
  };
  // "83.5", "1:23.5", "1:02:03": seconds; NaN when it isn't a time
  function parse(s) {
    s = String(s || '').trim();
    if (!s) return NaN;
    if (!/^[0-9:.]+$/.test(s)) return NaN;
    let t = 0;
    for (const p of s.split(':')) {
      if (p === '' || isNaN(+p)) return NaN;
      t = t * 60 + +p;
    }
    return t;
  }
  const esc = (s) => String(s == null ? '' : s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' })[c]);

  function open(o) {
    return new Promise((resolve) => {
      const wrap = document.createElement('div');
      wrap.className = 'cmodal';
      wrap.setAttribute('role', 'dialog');
      wrap.setAttribute('aria-modal', 'true');
      wrap.setAttribute('aria-label', 'Clip ' + (o.name || ''));
      const tag = o.video ? 'video' : 'audio';
      wrap.innerHTML = '<div class="cbox">' +
        '<div class="chead"><h3>Clip <code>' + esc(o.name || '') + '</code></h3><span class="loud">' +
        (o.whole ? 'Choose the part to import, or use the whole file.' : 'The part to keep goes to a new file; the old one stays until you delete it.') + '</span></div>' +
        '<' + tag + ' class="cmedia" controls playsinline preload="metadata"></' + tag + '>' +
        '<div class="cbar" title="Click to seek"><div class="csel"></div><div class="chead-pos"></div></div>' +
        '<div class="cnow"><span>At <b class="cat">0:00.000</b> of <span class="cdur">…</span></span>' +
        '<span class="cerr" hidden>The browser can\'t preview this file: type the in and out points.</span></div>' +
        '<div class="cio">' +
        '<label>In <input type="text" class="cin" placeholder="0:00.000 (the start)" aria-label="In point"></label>' +
        '<button type="button" class="quiet cset" data-set="in" title="The in point at the preview\'s position (key I)">Set in here</button>' +
        '<label>Out <input type="text" class="cout" placeholder="the end" aria-label="Out point"></label>' +
        '<button type="button" class="quiet cset" data-set="out" title="The out point at the preview\'s position (key O)">Set out here</button>' +
        '<span class="clen"></span></div>' +
        '<div class="cbtns"><button type="button" class="quiet cplay">▶ Play the clip</button><span class="cgap"></span>' +
        '<button type="button" class="quiet ccancel">Cancel</button>' +
        (o.whole ? '<button type="button" class="quiet cwhole">Use the whole file</button>' : '') +
        '<button type="button" class="cok">' + esc(o.ok || 'Clip') + '</button></div>' +
        '<p class="help">The cut is exact (the clip is re-encoded, not snapped to a keyframe) and the engine plays the clip as its own file. ' +
        'Its still (and a video\'s sound fallback) come from the clip.</p></div>';
      document.body.appendChild(wrap);
      const q = (c) => wrap.querySelector(c);
      const m = q('.cmedia'), cin = q('.cin'), cout = q('.cout'), ok = q('.cok');
      let dur = NaN, stopAt = null;
      m.src = o.src;

      function range() {
        const a = cin.value.trim() ? parse(cin.value) : 0;
        const b = cout.value.trim() ? parse(cout.value) : (isFinite(dur) ? dur : NaN);
        return { a, b, outSet: !!cout.value.trim() };
      }
      function update() {
        const r = range();
        cin.classList.toggle('bad', isNaN(r.a));
        cout.classList.toggle('bad', r.outSet && isNaN(r.b));
        let msg = '', good = !isNaN(r.a) && !(r.outSet && isNaN(r.b));
        if (good && isFinite(r.b)) {
          const len = r.b - r.a;
          if (len < 0.1) { good = false; msg = 'The out point is before the in point'; } else msg = 'Clip: <b>' + fmt(len) + '</b>' + (isFinite(dur) ? ' of ' + fmt(dur) : '');
        } else if (good) msg = 'Clip: from ' + fmt(r.a) + ' to the end';
        if (good && isFinite(dur) && r.a >= dur) { good = false; msg = 'The in point is past the end'; }
        const any = (cin.value.trim() && r.a > 0) || r.outSet;
        q('.clen').innerHTML = msg;
        ok.disabled = !good || (!o.whole && !any);
        if (isFinite(dur) && dur > 0) {
          const a = Math.max(0, Math.min(1, (isNaN(r.a) ? 0 : r.a) / dur));
          const b = Math.max(a, Math.min(1, (isFinite(r.b) ? r.b : dur) / dur));
          const s = q('.csel');
          s.style.left = (a * 100) + '%';
          s.style.width = ((b - a) * 100) + '%';
        }
      }
      function tick() {
        q('.cat').textContent = fmt(m.currentTime || 0);
        if (isFinite(dur) && dur > 0) q('.chead-pos').style.left = (Math.min(1, m.currentTime / dur) * 100) + '%';
        if (stopAt != null && m.currentTime >= stopAt) { m.pause(); stopAt = null; }
      }
      m.addEventListener('loadedmetadata', () => { dur = m.duration; q('.cdur').textContent = isFinite(dur) ? fmt(dur) : '?'; update(); tick(); });
      m.addEventListener('timeupdate', tick);
      m.addEventListener('seeked', tick);
      m.addEventListener('error', () => { q('.cerr').hidden = false; q('.cdur').textContent = '?'; });
      m.addEventListener('pause', () => { stopAt = null; });
      cin.addEventListener('input', update);
      cout.addEventListener('input', update);
      wrap.addEventListener('click', (e) => {
        const b = e.target.closest('button');
        const bar = e.target.closest('.cbar');
        if (bar && isFinite(dur)) {
          const r = bar.getBoundingClientRect();
          m.currentTime = Math.max(0, Math.min(1, (e.clientX - r.left) / r.width)) * dur;
          return;
        }
        if (!b) return;
        if (b.dataset.set) {
          (b.dataset.set === 'in' ? cin : cout).value = fmt(m.currentTime || 0);
          update();
        } else if (b.classList.contains('cplay')) {
          const r = range();
          if (isNaN(r.a)) return;
          m.currentTime = r.a;
          stopAt = isFinite(r.b) ? r.b : null;
          m.play().catch(() => {});
        } else if (b.classList.contains('ccancel')) done(null);
        else if (b.classList.contains('cwhole')) done({});
        else if (b.classList.contains('cok')) {
          const r = range();
          done({ start: r.a > 0 ? r.a : 0, end: r.outSet ? r.b : null });
        }
      });
      function key(e) {
        if (e.key === 'Escape') return done(null);
        if (e.target.tagName === 'INPUT') return;
        if (e.key === 'i' || e.key === 'I') { cin.value = fmt(m.currentTime || 0); update(); }
        if (e.key === 'o' || e.key === 'O') { cout.value = fmt(m.currentTime || 0); update(); }
      }
      document.addEventListener('keydown', key);
      function done(v) {
        document.removeEventListener('keydown', key);
        m.pause();
        m.removeAttribute('src');
        m.load();
        wrap.remove();
        resolve(v);
      }
      update();
    });
  }
  // A clip's query string for an upload (&start=&end=), '' for the whole file
  function query(c) {
    if (!c || (!c.start && c.end == null)) return '';
    return '&start=' + (c.start || 0).toFixed(3) + (c.end != null ? '&end=' + c.end.toFixed(3) : '');
  }
  const isVideo = (f) => /^video\//.test(f.type) || /\.(mp4|m4v|mov|webm|mkv|avi)$/i.test(f.name);
  const isSound = (f) => /^audio\//.test(f.type) || /\.(wav|ogg|mp3|opus|m4a|aac|flac)$/i.test(f.name);
  return { open, query, isVideo, isSound, fmt, parse };
})();
