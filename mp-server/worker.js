// Rolling Rob race rooms. The page opens wss://<host>/room/<name>; the Worker sends it
// to the Durable Object of that name (one per room, anywhere in the world exactly one).
// The room keeps who is in it, starts a race when everyone is ready (same seed for all),
// passes each racer's input tape on to the others and collects the finish times.
// It never sends positions: every page plays the others' tapes through the game's own
// physics, so a position that does not follow from the keys cannot be shown.
// Uses the hibernation API: between messages the room may sleep with the sockets open.
import { DurableObject } from 'cloudflare:workers';

const MAX_PLAYERS = 8, MAX_MSG = 8192, MAX_CODES = 600, MAX_TAPE = 30000;
const COUNTDOWN_MS = 3000, ROUND_MS = 180000, LEVELS = 10;
const LAG_STEPS = 300, CHECK_MS = 2000; // a racer whose tape is 5 s behind the clock is out (a page that stopped)

export default {
    async fetch(req, env) {
        const url = new URL(req.url);
        const m = /^\/room\/([a-z0-9-]{1,32})$/.exec(url.pathname);
        if (!m) return new Response('Rolling Rob rooms: /room/<name>\n', { status: 404 });
        if (req.headers.get('Upgrade') !== 'websocket') return new Response('websocket only\n', { status: 426 });
        const allowed = String(env.ORIGINS || '').split(',').map(s => s.trim()).filter(Boolean);
        if (!allowed.includes(req.headers.get('Origin') || '')) return new Response('origin not allowed\n', { status: 403 });
        return env.ROOMS.get(env.ROOMS.idFromName(m[1])).fetch(req);
    },
};

const clean = s => String(s || '').replace(/[\u0000-\u001f\u007f<>&"']/g, '').trim().slice(0, 24);
const code = c => Number.isInteger(c) && c >= 0 && c < 8192;

export class Room extends DurableObject {
    constructor(ctx, env) {
        super(ctx, env);
        // the round lives in storage (survives hibernation); tapes only in memory: they
        // flow during a race, and a room with traffic does not sleep
        this.round = { phase: 'lobby', n: 0, seed: 0, lv: 0, at: 0, racers: [], done: {}, out: {} };
        this.tapes = new Map(); // id -> codes of this round
        ctx.blockConcurrencyWhile(async () => { const r = await ctx.storage.get('round'); if (r) this.round = r; });
    }

    async fetch(req) {
        const players = this.players();
        if (players.length >= MAX_PLAYERS) return new Response('room full\n', { status: 409 });
        const used = new Set(players.map(p => p.slot));
        let slot = 0; while (used.has(slot)) slot++;
        const [client, server] = Object.values(new WebSocketPair());
        this.ctx.acceptWebSocket(server);
        const me = { id: crypto.randomUUID().slice(0, 8), slot, name: '', ready: false };
        server.serializeAttachment(me);
        const r = this.round, tapes = {};
        if (r.phase !== 'lobby') for (const [id, c] of this.tapes) tapes[id] = c;
        server.send(JSON.stringify({ t: 'welcome', id: me.id, slot, round: this.public(), tapes, now: Date.now() }));
        this.sendPeers();
        return new Response(null, { status: 101, webSocket: client });
    }

    // a closing socket is still listed for a moment: `gone` leaves it out
    players(gone) { return this.ctx.getWebSockets().filter(ws => ws !== gone).map(ws => ({ ws, ...ws.deserializeAttachment() })); }
    public() { const r = this.round; return { phase: r.phase, n: r.n, seed: r.seed, lv: r.lv, at: r.at, racers: r.racers, done: r.done, out: r.out || {} }; }
    send(ws, o) { try { ws.send(JSON.stringify(o)); } catch (e) {} }
    all(o, gone) { const s = JSON.stringify(o); for (const ws of this.ctx.getWebSockets()) if (ws !== gone) try { ws.send(s); } catch (e) {} }
    sendPeers(gone) { this.all({ t: 'peers', peers: this.players(gone).map(({ id, slot, name, ready }) => ({ id, slot, name, ready })), round: this.public() }, gone); }
    async save() { await this.ctx.storage.put('round', this.round); }

    async webSocketMessage(ws, raw) {
        if (typeof raw !== 'string' || raw.length > MAX_MSG) return;
        let m; try { m = JSON.parse(raw); } catch (e) { return; }
        if (!m || typeof m !== 'object') return;
        const me = ws.deserializeAttachment(), r = this.round;
        if (m.t === 'ping') return this.send(ws, { t: 'pong', k: m.k, now: Date.now() });
        if (m.t === 'hello') { me.name = clean(m.name) || 'Rob ' + (me.slot + 1); ws.serializeAttachment(me); return this.sendPeers(); }
        if (m.t === 'ready') {
            me.ready = !!m.on && r.phase === 'lobby'; ws.serializeAttachment(me);
            this.sendPeers();
            return this.maybeStart();
        }
        if (m.t === 'tape') { // a racer's next codes: they must follow on exactly
            if (r.phase !== 'race' || m.n !== r.n || !r.racers.includes(me.id) || r.done[me.id] !== undefined) return;
            if (!Array.isArray(m.c) || m.c.length > MAX_CODES || !m.c.every(code)) return;
            const t = this.tapes.get(me.id) || [];
            if (m.from !== t.length || t.length + m.c.length > MAX_TAPE) return;
            for (const c of m.c) t.push(c);
            this.tapes.set(me.id, t);
            return this.all({ t: 'tape', id: me.id, n: r.n, from: m.from, c: m.c }, ws);
        }
        if (m.t === 'done') { // finished (steps since the start) or out (null; `out`: caught by the fire wall after that many steps)
            if (r.phase !== 'race' || m.n !== r.n || !r.racers.includes(me.id) || r.done[me.id] !== undefined) return;
            const steps = (this.tapes.get(me.id) || []).length;
            // the time is the tape's length; the pages check it by playing the tape
            r.done[me.id] = Number.isInteger(m.time) && m.time === steps ? steps : null;
            r.out = r.out || {};
            if (r.done[me.id] === null && Number.isInteger(m.out) && m.out >= 0 && m.out <= steps) r.out[me.id] = m.out;
            await this.save();
            this.all({ t: 'done', id: me.id, n: r.n, time: r.done[me.id], out: r.out[me.id] ?? null });
            if (r.racers.every(id => r.done[id] !== undefined)) await this.end();
        }
    }

    // everyone with a name ready (two at least): the race starts, a new seed for all
    async maybeStart(gone) {
        const r = this.round, ps = this.players(gone).filter(p => p.name);
        if (r.phase !== 'lobby' || ps.length < 2 || !ps.every(p => p.ready)) return;
        // a level from 2 on: on the first one the fire wall has too little to do
        r.phase = 'race'; r.n++; r.seed = 1 + Math.floor(Math.random() * 999999); r.lv = 1 + Math.floor(Math.random() * (LEVELS - 1));
        r.at = Date.now() + COUNTDOWN_MS; r.racers = ps.map(p => p.id); r.done = {}; r.out = {};
        this.tapes.clear();
        for (const p of ps) p.ws.serializeAttachment({ id: p.id, slot: p.slot, name: p.name, ready: false });
        await this.save();
        await this.ctx.storage.setAlarm(r.at + CHECK_MS);
        this.all({ t: 'start', round: this.public(), now: Date.now() }, gone);
        this.sendPeers(gone);
    }

    async end() {
        const r = this.round;
        if (r.phase !== 'race') return;
        for (const id of r.racers) if (r.done[id] === undefined) r.done[id] = null;
        r.phase = 'lobby';
        await this.save();
        await this.ctx.storage.deleteAlarm();
        this.all({ t: 'end', round: this.public() });
        this.sendPeers();
    }

    // every 2 s of a race: drop racers who stopped (their steps run at the game's 60 a
    // second, so the tape must keep up with the clock); at the round's limit, the end
    async alarm() {
        const r = this.round;
        if (r.phase !== 'race') return;
        const now = Date.now();
        if (now >= r.at + ROUND_MS) return this.end();
        const due = (now - r.at) / 1000 * 60;
        for (const id of r.racers) {
            if (r.done[id] !== undefined) continue;
            if ((this.tapes.get(id) || []).length < due - LAG_STEPS) {
                r.done[id] = null;
                this.all({ t: 'done', id, n: r.n, time: null, out: null, lag: true });
            }
        }
        await this.save();
        if (r.racers.every(id => r.done[id] !== undefined)) return this.end();
        await this.ctx.storage.setAlarm(Math.min(now + CHECK_MS, r.at + ROUND_MS));
    }

    async webSocketClose(ws) {
        const me = ws.deserializeAttachment(), r = this.round;
        try { ws.close(1000, 'bye'); } catch (e) {}
        if (r.phase === 'race' && r.racers.includes(me.id) && r.done[me.id] === undefined) {
            r.done[me.id] = null; await this.save();
            this.all({ t: 'done', id: me.id, n: r.n, time: null }, ws);
            if (r.racers.every(id => r.done[id] !== undefined)) await this.end();
        }
        this.sendPeers(ws);
        await this.maybeStart(ws); // the one who left may have been the last not ready
    }
    async webSocketError(ws) { await this.webSocketClose(ws); }
}
