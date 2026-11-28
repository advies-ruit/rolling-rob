// ---- race rooms: ?room=<name> in the address joins that room on the race server
// (mp-server/, a Cloudflare Durable Object; locally `wrangler dev` on port 8787).
// Everyone in the room presses K (ready); when all are (two at least), the room picks a seed
// and a level (2 to 10) and counts down 3 s, and all race it at once. Two seconds after the
// start a fire wall comes rolling in from behind, faster all the time: a Rob it catches is
// out (so is one who dies and goes back to the start behind it). First over the finish
// wins; if nobody makes it, whoever lasted longest. Only input goes over the
// wire: each racer's tape (the codes ghost.js records, 60 a second) in small pieces.
// Every page plays the others' tapes through the game's own physics (RRGhost.live), so
// the other Robs it shows are where their keys took them, and a finish time that does
// not follow from the keys is caught (shown with a cross). During a race R takes you
// back to the start (the clock runs on) and the number keys do nothing; leaving the
// level or letting the bot play takes you out of the race; after your finish you stay
// on the level (watching the others) until the race is over.
// Without ?room= nothing here runs and the game is as before.
(function () {
    const q = new URLSearchParams(location.search);
    const room = (q.get('room') || '').toLowerCase().replace(/[^a-z0-9-]/g, '').slice(0, 32);
    if (!room) return;
    const local = /^(localhost|127\.0\.0\.1|\[::1\])$/.test(location.hostname);
    const okServer = s => /^wss:\/\/[a-z0-9.-]+(:\d+)?$/i.test(s) || /^ws:\/\/(localhost|127\.0\.0\.1)(:\d+)?$/.test(s);
    const DEPLOYED = 'wss://rr-rooms.advies-ruit.workers.dev'; // mp-server/, on Cloudflare
    const SERVER = okServer(q.get('mp') || '') ? q.get('mp') : (local ? 'ws://127.0.0.1:8787' : DEPLOYED);
    const COLS = ['#ff5a5a', '#6dff7a', '#ffa040', '#b98cff', '#40ffe0', '#ffffff', '#c8ff40', '#ff4fa3']; // as rr3d.js
    const BATCH = 3, SHOW_BEHIND = 8; // codes per message; others shown this many steps behind, so they move smoothly
    // ---- the fire wall: where it is after i steps of the race. It follows from the step
    // and the level alone (not from anyone's clock), so every page puts it in the same
    // place and can check the others against it. Behind the start, still for 2 s, then
    // from 2 px a step evenly faster, so that it reaches the finish line when a Rob rolling
    // 5.5 px a step on average would (level 4: ~24 s); from there on no faster. Its top
    // speed so comes to ~9 px a step: a good run (10-15) stays ahead, a death (back to the
    // start, behind it) is the end.
    const WALL0 = -300, GRACE = 120, V0 = 2, VAVG = 5.5;
    let fin = 4000; // the race level's finish line (the game's finishLine), set at the start
    function wallAt(i) {
        const s = i - GRACE; if (s <= 0) return WALL0;
        const sT = (fin - 200) / VAVG, a = 2 * (fin - WALL0 - V0 * sT) / (sT * sT);
        if (s <= sT) return WALL0 + V0 * s + a / 2 * s * s;
        return fin + (V0 + a * sT) * (s - sT);
    }
    const esc = v => String(v).replace(/[&<>"']/g, c => '&#' + c.charCodeAt(0) + ';');
    const say = s => { if (window.RRGhost) RRGhost.say(s); };
    const loadName = () => { try { return JSON.parse(localStorage.getItem('rr3d.name')) || ''; } catch (e) { return ''; } };
    const saveName = n => { try { localStorage.setItem('rr3d.name', JSON.stringify(n)); } catch (e) {} };

    let ws = null, me = null, slot = 0, round = null, offset = 0, retry = 1000, status = 'connecting…';
    const peers = new Map(); // id -> { id, slot, name, ready, codes, p (live state with xs, ys, rs), claimed }
    const fresh = () => ({ xs: [], ys: [], rs: [], px: [] });
    let racing = false, hold = false, goAt = 0, raceTape = null, sent = 0, rt = 0, myTime;
    let race = null, result = '', myOut = null, endRt = null; // endRt: the step the race ended at (the wall stays there) // the last race started (stays after its end, to watch and check), its result

    // ---- the panel
    const pane = document.createElement('div'); pane.id = 'mp3d';
    pane.style.cssText = 'position:fixed;right:10px;top:90px;z-index:30;width:230px;box-sizing:border-box;padding:10px 12px;border-radius:10px;' +
        'background:rgba(18,22,30,.88);color:#eee;font:13px system-ui,sans-serif;box-shadow:0 4px 20px rgba(0,0,0,.4)';
    pane.innerHTML = `<div style="font-weight:600;margin-bottom:4px">Race · room ${esc(room)}</div>
        <div data-f="status" style="opacity:.8;margin-bottom:6px"></div>
        <label style="display:block;margin-bottom:6px">Name <input data-f="name" maxlength="24" style="width:120px;font:inherit;padding:2px 5px;border-radius:5px;border:1px solid #555;background:#111;color:#eee"></label>
        <div data-f="list" style="margin-bottom:8px"></div>
        <button data-a="ready">Ready (K)</button>`;
    for (const b of pane.querySelectorAll('button')) b.style.cssText = 'position:static;transform:none;font:inherit;padding:5px 10px;border-radius:7px;border:0;background:#2d6cdf;color:#fff;cursor:pointer';
    document.body.appendChild(pane);
    const F = n => pane.querySelector(`[data-f="${n}"]`);
    pane.addEventListener('mousedown', e => { if (e.target.tagName === 'BUTTON') e.preventDefault(); });
    pane.addEventListener('pointerdown', e => e.stopPropagation());
    pane.addEventListener('keydown', e => { if (e.target.tagName === 'INPUT') { e.stopPropagation(); if (e.key === 'Enter' || e.key === 'Escape') e.target.blur(); } });
    F('name').value = loadName();
    F('name').addEventListener('change', () => { const n = F('name').value.trim().slice(0, 24); saveName(n); send({ t: 'hello', name: n }); });
    pane.addEventListener('click', e => { if (e.target.dataset.a === 'ready') toggleReady(); });
    const big = document.createElement('div'); // the countdown
    big.style.cssText = 'display:none;position:fixed;left:50%;top:40%;transform:translate(-50%,-50%);z-index:44;pointer-events:none;font:bold 120px system-ui,sans-serif;color:#ffd700;text-shadow:0 4px 18px #000';
    document.body.appendChild(big);

    function myEntry() { return round && me ? peerList().find(p => p.id === me) : null; }
    function peerList() { return [...peers.values()].sort((a, b) => a.slot - b.slot); }
    function render() {
        const r = round;
        let st = status;
        if (ws && ws.readyState === 1 && r) {
            if (r.phase === 'race') st = racing ? (hold ? 'counting down…' : myTime !== undefined ? 'waiting for the others' : 'race!') : 'a race is on - you join the next one';
            else st = peers.size < 2 ? 'waiting for a second player' : 'everyone presses K: then the race starts';
        }
        F('status').textContent = st;
        const done = r ? r.done || {} : {};
        F('list').innerHTML = (r && r.phase === 'lobby' && result ? `<div style="opacity:.8;margin-bottom:4px">last race: ${result}</div>` : '') + peerList().map(p => {
            let right = '';
            if (r && r.phase === 'race' && r.racers.includes(p.id)) {
                const t = done[p.id], o = burnt(p);
                right = t === undefined ? (o != null ? `burnt ${(o / 60).toFixed(1)} s` : '…') : t === null ? (o != null ? `burnt ${(o / 60).toFixed(1)} s` : 'out') : (t / 60).toFixed(2) + ' s' + mark(p, t);
            } else right = p.ready ? '✓ ready' : '';
            return `<div style="display:flex;justify-content:space-between;gap:6px"><span><span style="color:${COLS[p.slot]}">●</span> ${esc(p.name || '…')}${p.id === me ? ' (you)' : ''}</span><span style="opacity:.85">${right}</span></div>`;
        }).join('');
        const mine = myEntry();
        pane.querySelector('[data-a="ready"]').textContent = mine && mine.ready ? 'Not ready (K)' : 'Ready (K)';
        pane.querySelector('[data-a="ready"]').style.display = r && r.phase === 'lobby' ? '' : 'none';
    }
    // a finish time as checked here: ✓ the tape played here reached the finish in that
    // many steps, ✗ it did not, nothing when it could not be played here (yet)
    function mark(p, t) {
        if (p.id === me) return '';
        if (p.p && p.p.burnt != null && p.p.burnt <= t) return ' ✗'; // the fire wall had them before that
        if (p.p && p.p.time != null) return p.p.time === t ? ' ✓' : ' ✗';
        if (onRaceLevel() && t != null && p.codes.length === t && (p.p.k || 0) >= t) return ' ✗'; // all of it played: no finish
        return '';
    }

    // ---- the connection
    function send(o) { if (ws && ws.readyState === 1) ws.send(JSON.stringify(o)); }
    function connect() {
        if (!SERVER) { status = 'no race server set'; render(); return; }
        status = 'connecting…'; render();
        try { ws = new WebSocket(SERVER.replace(/\/$/, '') + '/room/' + room); } catch (e) { status = 'cannot connect'; render(); return; }
        let pingAt = 0;
        ws.onopen = () => { retry = 1000; send({ t: 'hello', name: F('name').value.trim() }); pingAt = Date.now(); send({ t: 'ping', k: pingAt }); };
        ws.onmessage = e => { let m; try { m = JSON.parse(e.data); } catch (x) { return; } on(m, pingAt); };
        ws.onclose = () => {
            if (racing) out('connection lost');
            status = `connection lost - retrying in ${Math.round(retry / 1000)} s`; render();
            setTimeout(connect, retry); retry = Math.min(retry * 2, 30000);
        };
    }
    function on(m, pingAt) {
        if (m.t === 'pong' && m.k === pingAt) { offset = m.now - (pingAt + Date.now()) / 2; return; } // server clock - ours
        if (m.t === 'welcome') {
            me = m.id; slot = m.slot; round = m.round; offset = m.now - Date.now(); peers.clear();
            for (const id in m.tapes || {}) peer(id).codes = m.tapes[id].slice();
        }
        if (m.t === 'peers') {
            round = m.round;
            const seen = new Set();
            for (const x of m.peers) { const p = peer(x.id); Object.assign(p, { slot: x.slot, name: x.name, ready: x.ready }); seen.add(x.id); }
            for (const id of [...peers.keys()]) if (!seen.has(id) && !(round.racers || []).includes(id)) peers.delete(id);
        }
        if (m.t === 'start') start(m.round);
        if (m.t === 'tape' && round && m.n === round.n) {
            const p = peer(m.id);
            if (m.from === p.codes.length) for (const c of m.c) p.codes.push(c);
        }
        if (m.t === 'done' && round && m.n === round.n) {
            round.done[m.id] = m.time; const p = peer(m.id); p.claimed = m.time; p.out = m.out;
            if (m.id === me && m.lag && racing && myTime === undefined) { myTime = null; racing = false; say('you are out of the race (your game stood still)'); }
        }
        if (m.t === 'end') { round = m.round; finishRace(); }
        render();
    }
    // after how many steps the fire wall caught them: as played here, else as they said
    function burnt(p) { return p.id === me ? myOut : p.p.burnt ?? p.out ?? null; }
    function peer(id) {
        if (!peers.has(id)) peers.set(id, { id, slot: 0, name: '', ready: false, codes: [], p: fresh() });
        return peers.get(id);
    }
    function toggleReady() { const mine = myEntry(); send({ t: 'ready', on: !(mine && mine.ready) }); }

    // ---- a race
    function start(r) {
        round = r; race = { n: r.n, seed: r.seed, lv: r.lv, racers: r.racers.slice() }; endRt = null;
        racing = r.racers.includes(me); myTime = undefined; myOut = null; rt = 0; sent = 0;
        for (const p of peers.values()) Object.assign(p, { codes: [], p: fresh(), claimed: undefined, out: undefined, scan: 0 });
        if (!racing) { say('a race is starting - you join the next one'); return; }
        if (window.RRBot && RRBot.on) RRBot.stop(false);
        if (window.RRQol) RRQol.pause(false);
        RRSeed.seed = r.seed; hold = true;
        loadLevel(r.lv); raceTape = RRGhost.tape; fin = finishLine;
        goAt = r.at - offset;
    }
    function out(why, at) {
        if (!racing || myTime !== undefined) { racing = racing && myTime !== undefined; return; }
        myTime = null; hold = false; big.style.display = 'none';
        if (at != null) myOut = at;
        send({ t: 'done', n: round.n, time: null, out: at ?? undefined });
        say(`you are out of the race (${why})`);
        racing = false; render();
    }
    function finishRace() {
        hold = false; big.style.display = 'none'; endRt = rt;
        playOthers(); // all that came in is checked before the result is shown
        // finishers by time; then whoever the fire wall caught, the longest first; then
        // the rest. A time this page's check refused (✗) counts as out.
        const r = round, list = (r.racers || []).map(id => { const p = peers.get(id), t = r.done[id], m = p && t != null ? mark(p, t) : '';
            return { p, t: m === ' ✗' ? null : t, m, was: t, o: p ? burnt(p) : null }; })
            .sort((a, b) => (a.t == null) - (b.t == null) || (a.t != null ? a.t - b.t : (b.o ?? -1) - (a.o ?? -1)));
        const txt = list.map((x, i) => `${x.t != null || x.o != null ? i + 1 : '-'}. ${esc(x.p ? x.p.name || '?' : '?')} ${x.m === ' ✗' ? (x.was / 60).toFixed(2) + ' s ✗ does not add up'
            : x.t != null ? (x.t / 60).toFixed(2) + ' s' + x.m : x.o != null ? `burnt after ${(x.o / 60).toFixed(1)} s` : 'out'}`).join(' · ');
        result = txt;
        if (txt) say('result: ' + txt);
        racing = false;
    }
    // the countdown, and the start (hold lets go: the clock takes steps again)
    setInterval(() => {
        if (!hold) return;
        const left = goAt - (Date.now());
        if (left <= 0) { hold = false; big.style.display = 'none'; say('go!'); render(); return; }
        big.textContent = Math.ceil(left / 1000); big.style.display = 'block';
    }, 50);

    // once per game step (ghost.js calls it): send my new codes, play the others' on
    function step() {
        if (!race || hold) return;
        rt++;
        if (round.phase === 'race' && round.n === race.n && racing && myTime === undefined) {
            const tp = RRGhost.tape;
            if (tp !== raceTape || !onRaceLevel()) return out('another level');
            if (window.RRBot && RRBot.on) return out('the bot played');
            // the fire wall: Rob as this step begins (after rt - 1 steps and any reset since) against it
            if (!gameWon && rob.x < wallAt(rt - 1)) { flush(tp); burn(); return out('the fire wall', rt - 1); }
            if (tp.length - sent >= BATCH || gameWon) flush(tp);
            if (gameWon) { myTime = tp.length; send({ t: 'done', n: round.n, time: myTime }); say(`finish: ${(myTime / 60).toFixed(2)} s - waiting for the others`); render(); }
        }
        if (round.phase === 'race' && racing && myTime !== undefined && gameWon) autoAdvanceTimer = Math.min(autoAdvanceTimer, 1); // stay and watch the others
        playOthers();
    }
    // the others' tapes, played on as far as they came (only on the race's level: the
    // game's own level is the stage); keeps every step's position, to show a little behind
    function playOthers() {
        if (!race || !onRaceLevel()) return;
        for (const p of peers.values()) {
            if (p.id === me || p.p.time != null || (p.p.k || 0) >= p.codes.length) continue;
            RRGhost.live(p.p, p.codes);
            // px[i]: where Rob was as step i + 1 began (after i steps and any reset): caught
            // when that is behind the wall after i steps -- the same test as for yourself
            const L = p.p;
            for (; p.scan < L.px.length && L.burnt == null; p.scan++) if (L.px[p.scan] < wallAt(p.scan)) L.burnt = p.scan;
            if (p.p.time != null || L.burnt != null) render();
        }
    }
    // caught: the game's own explosion, Rob gone, a line of text
    function burn() {
        gameOver = true;
        try { if (typeof createExplosion === 'function') createExplosion(rob.x, rob.y); } catch (e) {}
        infoDisplay.textContent = 'Burnt by the fire wall!';
    }
    function flush(tp) {
        while (sent < tp.length) {
            const c = tp.slice(sent, sent + 600);
            send({ t: 'tape', n: round.n, from: sent, c }); sent += c.length;
        }
    }
    const onRaceLevel = () => race && currentLevel === race.lv && RRSeed.seed === race.seed;

    // the others for ghost.js to show: as far as they were SHOW_BEHIND steps ago
    // where the wall is now: during the race, and after it where it stopped, while you are
    // still on the race's level
    const wallNow = () => race && !hold && onRaceLevel() ? wallAt(endRt ?? rt) : null;
    // a glow at the screen's left edge, stronger as the fire comes closer (the wall itself
    // is mostly out of sight behind you: the camera looks ahead)
    const glow = document.createElement('div');
    glow.style.cssText = 'position:fixed;left:0;top:0;bottom:0;width:24vw;z-index:14;pointer-events:none;opacity:0;' +
        'background:linear-gradient(to right,rgba(255,70,0,.85),rgba(255,120,20,.35) 45%,rgba(255,120,20,0))';
    document.body.appendChild(glow);
    function edge(wx) {
        const d = wx == null || gameOver || gameWon || endRt != null ? Infinity : rob.x - wx; // px between Rob and the fire
        const a = d < 2000 ? Math.min(1, (1 - d / 2000) * 1.15) * (0.85 + 0.15 * Math.sin(performance.now() / 70)) : 0;
        glow.style.opacity = a.toFixed(2);
    }
    function ghosts() {
        const wx = wallNow();
        if (window.RR3D && RR3D.wall) RR3D.wall(wx);
        edge(wx);
        if (hold || !onRaceLevel()) return [];
        const list = [];
        for (const p of peers.values()) {
            const L = p.p;
            if (p.id === me || !L.xs.length || !race.racers.includes(p.id)) continue;
            const i = Math.max(0, Math.min(rt - SHOW_BEHIND, L.xs.length - 1));
            if (L.burnt != null && i + 1 >= L.burnt) continue; // gone in the fire
            const fin = L.time != null && i >= L.xs.length - 1;
            const d = (rob.x - L.xs[i]) / 10;
            list.push({ kind: 'peer', fig: 'p' + p.slot, col: COLS[p.slot], name: p.name, x: L.xs[i], y: L.ys[i], r: L.rs[i],
                time: fin ? L.time : null,
                status: fin ? 'finish' + mark(p, p.claimed ?? p.p.time) : p.claimed === null ? 'out' : Math.abs(d) < 1 ? 'level' : `${Math.abs(d).toFixed(0)} m ${d > 0 ? 'ahead' : 'behind'}` });
        }
        return list;
    }

    // ---- keys: K ready; while counting down space and enter wait
    window.addEventListener('keydown', e => {
        if (e.target && /^(INPUT|TEXTAREA|SELECT)$/.test(e.target.tagName || '')) return;
        const go = e.code === 'Space' || e.code === 'Enter' || e.code === 'NumpadEnter';
        // counting down: wait; finished while the others still race: stay to watch (and check) them
        const watching = round && round.phase === 'race' && racing && myTime != null && gameWon && onRaceLevel();
        if (go && (hold || watching)) { e.preventDefault(); e.stopImmediatePropagation(); if (watching && !e.repeat) say('the race is still on - the next level after the result'); return; }
        if (e.code === 'KeyK' && !e.repeat && !e.ctrlKey && !e.metaKey && !e.altKey && round && round.phase === 'lobby') toggleReady();
    }, true);

    window.RRNet = {
        step, ghosts,
        get hold() { return hold; },
        get racing() { return racing && myTime === undefined && round && round.phase === 'race'; },
        get wallX() { return endRt == null ? wallNow() : null; }, // for the label and the 2D view: only while it moves
        wallAt,
        get state() { return { me, slot, round, race, result, racing, hold, rt, sent, myTime, myOut, peers: peerList().map(p => ({ id: p.id, name: p.name, codes: p.codes.length, k: p.p.k || 0, x: p.p.x, time: p.p.time, claimed: p.claimed, burnt: p.p.burnt, out: p.out })) }; },
    };
    render(); connect();
})();
