Recompia @VERSION@ for Linux, SteamOS and the Steam Deck

1. You need a Vulkan driver: Mesa's AMD and Intel drivers or NVIDIA's proprietary one. Nothing else, because the game, the runtime and the shader translator are Linux binaries.
2. Run @LAUNCHER@ and pick your dump folder (base/ and updates/<version>/, each with exefs/ and romfs/) or a .nup or .nx package. Version 3.0.0 is required (2.0.1a still works for now, with limited support that will end).
3. Press Set up. The first time it downloads its build tools (Python and Zig, about 100 MB), then compiles the game and translates its shaders on this PC. You can pause and continue later.
4. Press Play. The game runs natively: no Proton, no Wine. The FSR 3 and DLSS upscalers are Windows-only.

If @LAUNCHER@ does not start (a system without FUSE): ./@LAUNCHER@ --appimage-extract-and-run
From Steam (Game Mode on the Deck): add the launcher with Settings, Add to Steam, or add @LAUNCHER@ as a non-Steam game with no launch options. It opens the launcher, which checks for updates; then press Play.

Updating: extract the new release over your install. If the update changes the game code, the launcher says so: press Set up again and it rebuilds pkp. Your shaders and saves are kept.

Community and help: https://discord.gg/VyRcUUQNKH

Licences: LICENSE.txt and licenses/.
