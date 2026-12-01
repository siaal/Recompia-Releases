# Launcher command line

Every option the Recompia launcher takes. Started with no options it opens its window, which checks for updates before Play. The
options below are for shortcuts, scripts and terminals. `Recompia --help` prints a short version of this page.

The launcher file is `Recompia.exe` on Windows, `Recompia.AppImage` (or the `Recompia` program in an unpacked AppImage) on Linux,
and `Recompia.app/Contents/MacOS/Recompia` on macOS. The examples use `Recompia`.

## Modes

One mode per start. Without one, the window opens.

| Mode | What it does | Exit code |
|---|---|---|
| *(none)* | Opens the launcher window. With `--profile <name>` it opens with that profile selected; Play and the update check are as always. | |
| `--play` | Starts singleplayer with your mods, without the window, after the same checks as Play. Waits for the game to close. | the game's exit code; 1 if it could not start |
| `--set-up` | Builds the game and its shaders from your game files, without the window. Prints `progress <0..1> <text>` lines. | 0 done, 1 failed (the reason is the last line) |
| `--host` | Runs the Link Play relay alone, no window, until Ctrl+C. Listens on port 47610 by default. | 0 |
| `--help` (`-h`) | Prints the options. | 0 |

Every mode exits with 2 when an option is wrong or unknown.

`--play` and `--set-up` never check for launcher updates. A shortcut that uses them stays on its version until you open the window
(the shortcuts **Add to Steam** makes open it).

## Options

| Option | With | What it does |
|---|---|---|
| `--game <dir>` | `--play`, `--set-up` | The game folder for this start. Without it, the launcher's usual game folder. Quote paths with spaces. |
| `--profile <name>` / `--profile=<name>` | `--play`, *(none)* | Plays that profile's save, or, without `--play`, opens the window with it selected. The name as on the **Profiles** page, in any case: `--profile jake` plays "Jake". The profile's id works too, and goes before a name that looks like one. Quote names with spaces. The profile stays selected afterwards, as when you pick it in the window. A name that matches no profile prints the profiles there are (the window shows it). Refused while the game is running. |
| `--dump=<file or folder>` | `--set-up` | The game files: a decrypted `.nup` or `.nx` package, or a dump folder. Remembered, so later runs can leave it out. |
| `--dlc=<.nsp file>` | `--set-up` | Adds the add-on (DLC) from a decrypted `.nsp`. |

## Relay options (`--host`)

| Option | What it does |
|---|---|
| `--listen <IPv4>[:<port>]` | The address to listen on (default `0.0.0.0:47610`). |
| `--port N` | The port only (default 47610). |
| `--no-udp` | No relay UDP: game datagrams stay on the TCP links. |
| `--no-list` | No room list. |
| `--no-invites` | No invite codes. |
| `--rooms N` | Rooms open at once (64). |
| `--peers N` | Visitors in one room (7: Link Play has at most 8 players). |
| `--links N` | Connections in all (256). |
| `--per-ip N` | Connections from one address (24). |
| `--new-per-ip N` | New connections a second from one address (10). |
| `--nofind-per-min N` | Requests naming no open room, per address a minute (60). |
| `--list-per-min N` | Room lists one address may ask for, a minute (120). |
| `--invites N` | Invite codes kept at once (4096). |
| `--invite-per-min N` | Invites stored, deleted or looked up, per address a minute (10). |
| `--room-hours H` | How long a room lives at most (12). |
| `--room-mib M` | What one room may carry, both ways, in MiB (4096). |
| `--link-kib K` | What one connection may send a second, in KiB (256). |
| `--wait-s S` | How long a visitor waits for its host to dial in (10). |
| `--idle-s S` | A host silent this long closes its room (30). |
| `--stats S` | A counters line every S seconds (0: never). |
| `--quiet` | No log lines. |

## Examples

**One shortcut per player.** Make the profiles in the launcher (**Profiles**). In Steam you need nothing else: with two or more
profiles, **Add to Steam** (Settings) makes one shortcut per profile by itself, such as "Recompia Launcher (Jake)". Each opens the
window with that profile selected, so the update check still runs, and you press Play. After you add, rename or remove a profile,
press **Update** there.

For shortcuts that start the game straight away, without the window and its update check, make one each:

```text
Recompia --play --profile Jake
Recompia --play --profile "Mary Jane"
```

In Steam: **Add a Game > Add a Non-Steam Game**, pick the launcher file, then in the shortcut's **Properties > Launch Options**
write `--play --profile Jake`. Make one shortcut per player.

On Windows: right-click the launcher, **Create shortcut**, then in its **Properties > Target** add ` --play --profile Jake` after
the closing quote.

**Set up from a script:**

```text
Recompia --set-up --dump="D:\Games\game.nup" --dlc="D:\Games\dlc.nsp"
```

**A relay on a server:**

```text
Recompia --host --listen 0.0.0.0:47610 --stats 60
```

## Used by the launcher itself

You never need to type this one.

| Option | What it is |
|---|---|
| `--updated` | The new launcher is started with it right after an update, to finish the update. |
