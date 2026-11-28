# Race rooms for Rolling Rob 3D

A Cloudflare Worker with one Durable Object per room. The game page (`three/`) joins a
room with `?room=<name>` in its address. Everyone presses **K** (ready); with two or more
players all ready, the room picks a seed and a level (2 to 10) and counts down 3 s.

**The fire wall.** Two seconds after the start a wall of fire rolls in from behind the
start, faster all the time: from 2 px a step, evenly faster, so that it reaches the finish line
when a Rob rolling 5.5 px a step on average would; from there on no faster (~9 px a step). A Rob it catches is
out, and so is one who dies and goes back behind it. First over the finish wins; otherwise
whoever lasted longest. The wall's place follows from the race step alone (`wallAt` in
`three/mp.js`), so every page puts it in the same place and checks the others against it:
Rob's x as each step begins, after any reset, against the wall after that many steps.
No pausing during a race; the room drops a racer whose tape falls 5 s behind the clock.

Only input travels: each racer's tape (the per-step codes `three/ghost.js` records) in
pieces of 3 steps. Every page plays the other tapes through the game's own physics
(`RRGhost.live`), so the other Robs shown are where their keys took them, and a finish time
that does not follow from the tape gets a ✗ and counts as out on that page.

## Locally (no account needed)

```bash
cd mp-server && npx wrangler@4.158.0 dev --port 8787 --ip 127.0.0.1
```

```bash
cd three && python3 -m http.server 8935 --bind 127.0.0.1
```

Then open http://127.0.0.1:8935/rolling-rob-3d.html?room=test in two windows.
A page on localhost uses `ws://127.0.0.1:8787` by itself; `?mp=ws://...` picks another.

## Messages

Page to room: `hello {name}`, `ready {on}`, `tape {n, from, c[]}`, `done {n, time, out}`, `ping {k}`.
Room to page: `welcome`, `peers`, `start {round}`, `tape {id, n, from, c[]}`, `done {id, time, out, lag}`, `end`, `pong`.
`n` is the round number; a tape piece must start exactly where the last one ended.

## Deployed

Running at `wss://rr-rooms.advies-ruit.workers.dev` (`DEPLOYED` in `three/mp.js`); the
published 3D page joins a room with `?room=<name>`, e.g.
https://advies-ruit.github.io/rolling-rob/3d/?room=friday. Only pages whose Origin is in
`ORIGINS` (`wrangler.toml`) may open a room.

To deploy a change: `npx wrangler@4.158.0 login` once, then
`cd mp-server && npx wrangler@4.158.0 deploy`. Another Cloudflare account gets another
address: put it in `DEPLOYED`.
