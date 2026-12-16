# World Servers guide

Run a shared world server so up to 4 players can build, explore and play through the story together on one persistent world, even when the original host is not playing.

**On this page**

- [What you need](#what-you-need)
- [Host a server from the launcher](#host-a-server-from-the-launcher)
- [Join a server from the launcher](#join-a-server-from-the-launcher)
- [Relay vs direct connect (port forwarding)](#relay-vs-direct-connect-port-forwarding)
- [World configuration (`server.toml`)](#world-configuration-servertoml)
- [Console commands](#console-commands)
- [Autosaves and backups](#autosaves-and-backups)
- [Developer and testing tools](#developer-and-testing-tools)
- [Troubleshooting](#troubleshooting)

## What you need

- **The same release on the server and every player's PC.** The server checks the build version when a player joins and refuses mismatched builds with a clear message.
- **Game files set up.** The server runs headless using the same prepared game executable and files as the launcher.
- **Up to 4 players per world.** Each player gets their own persistent bag, progression data and position on the server.

## Host a server from the launcher

1. Open the launcher and select **Co-op** (`Recompia: Co-op`) on the left rail.
2. On the **Host a world** tab, choose an existing world folder or click **New / Copy** to start a new blank world, copy your single-player save, or pick another save folder.
3. Choose how friends will connect:
   - **Relay (recommended):** No port forwarding required. Share the **Server ID** (and optional **Password**) with your friends.
   - **Direct connect:** Listen directly on a UDP port (default `47620`). Share your IP address, port and optional password.
4. Set **Max players** (`1` to `4`) and an optional **Password**, then press **Start server** (or **Start and join**).
5. Wait until the status changes to **Server ready**. You can press **Join local server** on the same PC to play on your own server, or leave it running for friends.
6. Use the **Server console** on the **Host a world** tab to run server commands or read live log output, and press **Stop server** when finished so the world saves cleanly.

## Join a server from the launcher

1. Select **Co-op** on the left rail and switch to **Join a world**.
2. Under **Add a world**, enter:
   - **World name:** any label you want to see in your list.
   - **Connection:** either the host's **Server ID** (for relay) or **Server address** and **Port** (for direct connect, default `47620`).
   - **Password:** if the host set one.
3. Press **Add world**, then **Join** next to it in **Saved worlds**. The launcher starts the game directly into the server's world without overwriting your local single-player save.

## Relay vs direct connect (port forwarding)

| Mode | Best for | Setup needed |
|---|---|---|
| **Relay** | Playing with friends over the internet | None. Both host and players connect out to the relay using the same **Server ID**. |
| **Direct connect** | Same home network (LAN), VPNs, or self-hosted servers with a public IP | On LAN, share your local IP and UDP port (`47620`). Over the internet, forward UDP port `47620` (or your chosen `port`) on your router to the host PC and allow the executable through your firewall. |

## World configuration (`server.toml`)

Each world folder has a `server.toml` file created automatically on first start. Command-line flags and environment variables override `server.toml` when set.

| Key | Default | What it does |
|---|---|---|
| `world_name` | `"My World"` | Display name of the world. |
| `port` | `47620` | UDP port for direct connections. |
| `max_players` | `4` | Maximum simultaneous players (`1` to `4`). |
| `password` | `""` | Optional password required to join (empty = open). |
| `autosave_minutes` | `10` | How often the server saves the world automatically (`0` disables timed autosave). |
| `backup_every` | `6` | Create a timestamped backup folder every N autosaves (`0` disables automatic backups). |
| `backups_kept` | `10` | Number of recent backups to keep before pruning the oldest ones. |
| `pause_when_empty` | `false` | When `true`, freezes the world clock and AI while 0 players are connected. |
| `log_level` | `"info"` | Log verbosity (`error`, `warn`, `info`, `debug`). |
| `relay` | `""` | Relay server address (`host:port`) when hosting via relay. |
| `server_id` | `""` | Unique ID (`1`–`32` letters, numbers, `-` or `_`) used to find this server on the relay. |
| `import_uuid` | `""` | Optional player UUID for one-time single-player save import on first boot. |

## Console commands

Type commands in the launcher's **Console** box or into standard input when running a headless server from a terminal:

| Command | What it does |
|---|---|
| `help` | Lists all available console commands. |
| `list` | Shows currently connected players and their slots. |
| `status` | Shows server uptime, current area, player count and save status. |
| `kick <name or UUID>` | Disconnects a player by name or UUID prefix. |
| `save` | Saves the world immediately. |
| `backup` | Takes a timestamped backup of the world folder right away. |
| `gather-logs` | Collects the logs of the server and of every connected player into one zip for a bug report: `world-logs-<date>-<time>.zip` in `<world>/world-server/`. Players are asked over the connection and have up to 60 seconds to answer; IP addresses are hidden. |
| `import [uuid]` | Requests a one-time single-player save import into the server world. |
| `give <slot> <item> <count>` | Adds `count` (`1`–`255`) of item `item` (`1`–`0x1fff`) to player slot `0`–`3`'s authoritative bag and syncs their bag record. |
| `setblock <x> <y> <z> <block>` | Sets the cell at `(x, y, z)` to block ID `block` (`0`–`0x7ff`) and streams the change to all connected clients. |
| `tp <slot> <x> <y> <z> <heading>` | Teleports player slot `0`–`3` to `(x, y, z)` facing `heading` (radians). |
| `tpnpc <chara> <slot>` | Teleports resident `chara` in front of player slot `0`–`3`. |
| `travel <stage>` | Moves the world to the given area stage number (`1`–`31`). |
| `dream <seed> [theme] [themed]` | Enters a Dream Island with the given seed, optional theme (`1` default), and optional themed flag (`0` or `1`). Use `dream leave` to return. |
| `weather <id> [lock]` | Sets the weather (`1`–`4`); pass `1` as the second argument to lock it. |
| `follow <chara> <slot>` | Assigns resident `chara` to follow player slot `0`–`3`. Use `unfollow <chara>` to release, or `followers` to list active followers. |
| `requests` | Lists currently active town requests. |
| `say <text>` | Logs an operator message to the server console (logged only; in-game chat broadcast is not yet implemented). |
| `stop` | Saves the world and shuts the server down cleanly. |

## Autosaves and backups

- The server writes world saves and per-player records inside `<world>/world-server/`.
- Timed autosaves run every `autosave_minutes` (default 10 minutes), and a clean `stop` always saves before exiting.
- Every `backup_every` autosaves (or whenever you run `backup`), the server copies the world into `<world>/world-server/backups/<YYYYMMDD-HHMMSS>/`, skipping temporary and log files, and keeps the newest `backups_kept` copies.
- **Restoring a backup:** stop the server, back up the current world folder just in case, copy the files from the chosen timestamped folder in `world-server/backups/` back into the world folder, and start the server again.
- **After an unexpected shutdown:** restart the server on the same world folder. The world resumes from the last completed save; only changes made since that save are lost.

## Developer and testing tools

These tools are intended for contributors and QA testing and are disabled or compiled out in release builds.

### Client write-wall mode (`[world] wall`)

The clean-room world client enforces that all authoritative world and save mutations happen on the server. The write-wall mode can be configured under `[world]`:

- `hard` (default in dev builds): intercepts and flags every unauthorized client write or cut gameplay-logic path.
- `detect` (default in release builds): logs violations without hard-failing.
- `census`: logs a summary of write-wall activity for diagnostics.

### Loopback JSON-RPC dev bridge (`NXRT_TEST_BRIDGE_PORT`)

In builds compiled with `NXRT_TESTTOOLS=1`, setting the environment variable `NXRT_TEST_BRIDGE_PORT=<port>` (or `[test] bridge_port` in config) opens a local TCP JSON-lines bridge on `127.0.0.1:<port>` across `pkp`, `recompia-world`, and `recompia-server`.

- **Read-only probes (all roles):** `ping`, `status`, `stores`, `pos`, `bag`, `ui.screen`, `talk.text`, `npcs`, `target`, `ability`, `r_digest`, `wall.violations`, `log`.
- **Renderer & virtual pad controls (solo and `recompia-world`):** `shot`, `camera.set`, `pad.set`, `pad.press`, `pad.release`, `pad.stick`, `pad.clear`, `pad.state`.
- **World-mutation controls (solo and `recompia-server` only — refused and logged as a logic violation on `recompia-world`):** `tp`, `time.freeze`, `weather`, `npc.hold`, `bag.give`.

### Differential & reconnect test harness (`tools/world-diff/run_diff.py`)

Run automated side-by-side verification comparing solo play (`pkp`) against `recompia-server` + `recompia-world` on the same save copy:

- `--mode diff --scenarios 1,2,3,4,5,6,7,8,9,10`: runs all 10 core gameplay scenarios (break, pickup, place, native Bag open, drop, pickup drop, walk & NPC replication, native talk/choices, quest/MainMenu, PC center), verifies save-domain parity and zero write/logic wall violations, and writes an HTML report.
- `--mode reconnect`: verifies persistent client UUID, player seating, and zero wall violations across 3 consecutive cold reconnects.

## Troubleshooting

- **Build mismatch when joining:** make sure the host and all players are on the exact same release and have completed **Set up** in the launcher.
- **Cannot connect via direct connect:** check that the server status is **Ready**, the UDP port matches on both sides, and your firewall/router allows UDP traffic on that port.
- **Cannot connect via relay:** confirm both host and players use the exact same **Relay** address and **Server ID**.
- **World folder has no save yet:** create a world through **New / Copy** in the launcher's **Co-op** section so the folder is initialized properly.
