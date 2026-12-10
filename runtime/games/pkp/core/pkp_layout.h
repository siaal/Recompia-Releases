// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer (main 2.0.1a): game globals, struct offsets and functions that more than one hook file uses. Main-image values are
// offsets from main's base; struct values are offsets into the object named in the group. A value one file alone uses stays in that file.
#pragma once
#include <cstddef>
#include <cstdint>

namespace nxrt::games::pkp::layout {

// ---- globals in main (qword pointers) ----
constexpr uint64_t kPlayerManager = 0x3561928;   // the player manager (26344 bytes, made in 0x71000ae380)
constexpr uint64_t kManagerPlayer = 0x30;        // player manager: the local player's character (+0x38 the second one)
constexpr uint64_t kManagerPlayers = 4;          // player manager + kManagerPlayer + 8 * i: the session's player characters
constexpr uint64_t kPlayerMemberIndex = 0x5a38;  // player character + : u8 its member index (its session slot)
constexpr uint64_t kSaveRoot = 0x3561930;        // the save data (the save/options block)
constexpr uint64_t kSaveStory = 0x4a26a0;         // save root: m_story, the story quest history (the story quest history)
constexpr uint8_t kQuestDone = 4;                // m_story: a quest's state byte once it is completed
// save root: the areas' progress (coop-v2 ENVIRONMENT-RE 3, AREA-GATE-RE; m_lastGate and m_playSkitInGateNum are likely, from
// save_fields.tsv). The getter 0x58042c(stage) reads the mirror on a visitor (0x376c4) and the Cloud Island byte for its stage; the
// setter is 0x5804ec(stage, level). Gates: setter 0x5c059c(id) sets bit 0 of history+id, but writes nothing while a session is open
// (0x207b0); getter 0x5c0504(id) reads the visitor mirror on a visitor, else the history.
constexpr uint64_t kSaveAreaLevel = 0x741494;         // u8[32] m_developmentLevel by stage (this save's own)
constexpr uint64_t kSaveAreaLevelMax = 0x7414b4;      // u8[32] m_maxDevelopmentLevel by stage
constexpr uint64_t kSaveAreaLevelMirror = 0x1718490;  // u8[32] the host's levels as a visitor sees them
constexpr uint64_t kSaveCloudLevel = 0xfd84a7;        // u8 Cloud Island's level
constexpr uint8_t kCloudStage = 0x11;
constexpr size_t kAreaStages = 32;
constexpr uint64_t kLevelOf = 0x58042c;               // (stage) -> u8 the Environment Level the game reads here
// GM + this: the stage-change record (u32 phase, 0xffffffff idle; a filer files only from phase 5 up). Active while the phase is below 5.
constexpr uint64_t kStageRecord = 0x3bb600;
constexpr uint32_t kStageRecordReady = 5;
// The PC's object (class vtable main + this): +0x4c a press waits to open, +0x4e its menu is open. Slot 48, 0x7d5b04(obj), is its cancel.
constexpr uint64_t kPcClass = 0x326b918, kPcCancel = 0x7d5b04;
constexpr uint64_t kPcPending = 0x4c, kPcMenuOpen = 0x4e;
constexpr size_t kGateHistoryBytes = 32;
constexpr uint64_t kSaveLastGate = 0x13d3a59;         // u8 STGDAT m_lastGate (the current stage's)
constexpr uint64_t kSaveSkitInGate = 0x7416d1;        // u8 m_playSkitInGateNum
constexpr uint64_t kSaveTrainerLevel = 0x4a4400;      // u8 m_trainerLevel (the rank a gate asks for; own save, a co-op group record field)
constexpr uint64_t kSaveCleanCount = 0x4a4401;        // u8 the sludge cleanings counted (1..99; unique request type 0x2c reads it)
constexpr uint64_t kSaveStoryFlags = 0x4a26c8;        // u8[4] m_storyCtrlFlag: flag n (1..20) is bit n & 7 of byte n >> 3
constexpr size_t kStoryFlagBytes = 4;
constexpr uint32_t kStoryFlagMax = 20;
// The home record per character index (0x20 bytes: +8 u8 its kind 1..3, +0xc u8 its stage); a visitor reads the copy of the host's.
constexpr uint64_t kSaveHome = 0x8b860, kSaveHomeMirror = 0x154e468, kHomeSize = 0x20, kHomeKind = 8, kHomeStage = 0xc;
constexpr uint32_t kHomeCount = 0x41a;
// A creature's friend record, through its component (a resident's part + 0x2ca0; a talk target with none has the stand-in).
constexpr uint64_t kNoComponent = 0x3567db0;     // main + : the stand-in component
constexpr uint64_t kHasParents = 0x285100;       // (comp) -> bit 0: its record (as this process selects it) has a parents user id
constexpr uint64_t kCloudIsland = 0x77ecb0;      // () -> bit 0: the stage is Cloud Island
constexpr uint64_t kGameState = 0x3561710;       // the game state (stage, session)
constexpr uint64_t kStateStage = 0x18;           // game state: u8, the stage the player is in
constexpr uint64_t kStateSession = 0x90;         // game state: u8 Link Play session bits (kSession*); 0 offline
constexpr uint64_t kStateOwnBag = 0x11;          // game state: u8, bit 0 set: the bag selectors 0x2ecc04 / 0x2e70e0 take the offline bag
                                                 // even in a visit (coop-v2 P0-RE 0x2e70e0)
constexpr uint8_t kSessionOnline = 0x01, kSessionHost = 0x02, kSessionVisitor = 0x04;
constexpr uint64_t kInputMgr = 0x3561718;        // the input manager
constexpr uint64_t kTables = 0x35618f0;          // the data-table manager (the sprite sheet lookups read it too)
constexpr uint64_t kUiMgr = 0x35aebf8;           // the UI manager (UI resource manager: holds the loaded sprite sheets and the layout pools)
constexpr uint64_t kLanguage = 0x36ca680;        // -> u32 language 0..8
constexpr uint64_t kWorld = 0x34efc98;           // the world ([GOT 0x3483b10] points here)
// world: -> the chunk map, u16[64*64], the chunk slot of each 32 x 32 column at (x >> 5) + (z >> 5) * 64 (256 or more: none), and
// -> the cells, kChunkBytes per slot, 3 bytes per cell at (y << 10) | ((z & 31) << 5) | (x & 31), block id = u16 & 0x7ff
constexpr uint64_t kWorldChunkMap = 0x6000030, kWorldCells = 0x6000018;
constexpr uint64_t kChunkBytes = 0x60000;
constexpr uint32_t kChunkSlots = 256, kChunkColumns = 64 * 64;
constexpr uint64_t kWorldRequests = 0x9218378;   // world: Link Play's request queue, u16 q[0..4] (visitor: q[0] sent, q[1] answers taken,
                                                 // q[4] the strict kind in flight, 0xffff none)

// ---- KTGL layouts and their panes ----
// A layout's panes are a list: u16 count, the first node (node +8 the next one, +16 its pane), and the node that ends it (layout + 64).
constexpr size_t kLayPaneCount = 146, kLayFirstNode = 32, kLaySentinel = 64;
constexpr size_t kPaneName = 176, kPaneParent = 208, kPaneWorld = 224, kPaneNameLen = 272;
// kPaneWorld and kPaneLocal point to the pane's two 4x4 float matrices (X axis at [0], Y axis at [4], position at [12]); the update
// before the draw builds them from the animation every frame, world = local x the parent's world.
constexpr size_t kPaneLocal = 232;
constexpr size_t kPaneLayout = 216;   // the layout instance the pane belongs to (a key guide part is one instance per entry)
constexpr size_t kPaneSize = 240, kPaneAnchor = 268;   // u16 width, u16 height; u8 anchor (high nibble x: left / centre / right, low y)
// A picture pane's texture record: the four corner UVs of its sprite (8 floats: u, v of top left, top right, bottom left, bottom right),
// not animated. The record is the pane's own: setting a sprite (0xa7c05c) copies the sprite's UVs into it.
constexpr size_t kPaneTexture = 0x1b0, kTextureUv = 8;
// u8, the pane's kind: 2 a text box; 1 and 3 the kinds 0xa7bba0 sets a sprite on (the tab cells' icons are 1).
constexpr size_t kPaneKind = 0x112;
constexpr uint8_t kTextPane = 2;
// A text pane's text box settings (pane + 0x1c0, copied out by 0x1f77930 at each of its draws: 0x1f7b10c in the draw body 0x1f7b090):
// f32 font size x and y (+0x20, +0x24; 0.5625 on the key guide labels at 1280 x 720) and the character spacing (+0x34; -5 there). The
// glyphs are drawn at the font size whatever the pane's matrix scale (desk run).
constexpr size_t kTextFontW = 0x1e0, kTextFontH = 0x1e4, kTextSpacingField = 0x1f4;

// ---- the quad builder (0x7101f98aa4): one quad of a pane into the vertex buffer, in the pane's own units ----
// mid: just before the vertices are written: s0 and s1 are the quad's half width and half height, s2 and s3 its centre. Every frame,
// for every quad that is drawn. Where it returns to says which pane class builds; its callers' registers are saved on its stack.
constexpr uint64_t kQuadGeometry = 0x1f98b98;
constexpr size_t kQuadReturn = 8;                  // x29-relative: the return address
constexpr uint64_t kPictureQuadReturn = 0x1f772ec;   // the return into a picture pane's build
constexpr size_t kQuadPictureDraw = 0x58;          // SP-relative: that build's draw object (its x21)
constexpr size_t kDrawPane = 8;                    // draw object: the pane
// The quad builder called from a window pane's build (nine-slice): the return address, and the SP-relative draw object of the part that
// is built (that build's x20; kDrawPane of it is the part). A window pane holds its nine parts itself, within kWindowPaneSize of it.
constexpr uint64_t kWindowQuadReturn = 0x1f8172c;
constexpr size_t kQuadWindowDraw = 0x60, kWindowPaneSize = 0xcb0;
// Its nine parts (a 3 x 3 grid, column-major: left column first, top row first in each), kWindowPartStride apart from kWindowParts. The
// quad of each is about its own origin, the box's edge or centre of its column and row (pkp_prompt_scale.cpp; desk probe).
constexpr size_t kWindowParts = 0x260, kWindowPartStride = 0x120;

// ---- the pane draws: each KTGL pane class's draw (vtable slot +0x2b0) ORs 0x20 into the pane's flags at its start; mid hooks on that
// store see the pane in x<reg> before the draw reads its world matrix (ui/pkp_menu_draw.cpp) ----
struct DrawSite { uint64_t off; int reg; };
constexpr DrawSite kDrawSites[] = {
    {0x1f5ac6c, 0}, {0x1f5b26c, 0}, {0x1f63094, 0}, {0x1f642a8, 0}, {0x1f6a028, 0}, {0x1f6a8c4, 0},
    {0x1f76168, 0}, {0x1f765b4, 0}, {0x1f78030, 21}, {0x1f78124, 0}, {0x1f7aa2c, 0}, {0x1f7fe48, 0},
};

// ---- the data-table manager: table i at +0x10 + its offset (pkp_tables.h looks a row up) ----
// u32: how many tables it holds (8-byte slots from +0x10; a table at off is there while this is above off / 8, pkp_tables.h).
constexpr uint64_t kTableCount = 0x2b70;
constexpr uint64_t kItemTable = 0x638;
constexpr uint64_t kItemNameId = 0x22;           // item record: u16 name id (1..kNameIdMax, for kNameOf)
constexpr uint16_t kNameIdMax = 3000;

// ---- the input manager ----
// Its vector at +0xcd8 (end at +0xce0) maps an action to its button (u32 per action, low byte: 0..3 the d-pad, 4 Y, 5 A, 6 X, 7 B, 8 (-),
// 9 (+), 0xa L, 0xb R, 0xc ZL, 0xd ZR, 0xe / 0xf the stick clicks; 0x7101126e18 reads it for the key guide icons).
constexpr uint64_t kActionButtons = 0xcd8;
// main+0x1126e18: u8 (mgr, u16 action, bool remap, bool): the button code of an action, with the game's own L/R swap applied.
constexpr uint64_t kActionButton = 0x1126e18;

// ---- character (a player's) ----
constexpr uint64_t kPosition = 0x20c0;           // world position (vec4; 3 floats, Y up; vtable slot 2 0x71002e40d8 returns it)
constexpr uint64_t kHeading = 0x2404;            // heading (radians, atan2(x, z)), a copy of the movement controller's (vtable slot 3 0x71002e4478)
// The local player's class (vtable main+0x322fda8) overrides both getters (0x71002e4084, 0x71002e4420): while its mode word at +0x5a34 is 0
// and the byte at +0x5a39 is 0 (vtable slots 504/512), the position and heading come from the save data instead (+0x7419f0, +0x741a10).
constexpr uint64_t kPlayerMode = 0x5a34, kPlayerModeByte = 0x5a39;
constexpr uint64_t kMouseModeOn = 0xaa81;        // the game's Joy-Con 2 mouse mode is on (u8)
constexpr uint64_t kMouseHitValid = 0xaa82;      // the pointer's hit is valid (u8)
constexpr uint64_t kMouseSwingPos = 0xaa50, kMouseSwingValid = 0xaa84;   // the swing tools' position under the pointer (vec4), its flag
constexpr uint64_t kAction = 0x18b8;             // the action component (pointer)
constexpr uint64_t kInputLock = 0xa9ec;          // u8 flags; bit kInputLockBit set: the character takes no input (verified at runtime)
constexpr uint8_t kInputLockBit = 0x20;

// ---- action component ([character + kAction]) ----
// u16: the action running now. StartAction stores the started id at 0x710027e5d8 (its only non-zero writer); every end path writes 0.
constexpr uint64_t kActionId = 0x984;

// ---- save data ----
constexpr uint64_t kSaveHeading = 0x741a10;      // the local player's heading while kPlayerMode and kPlayerModeByte are 0
constexpr uint64_t kSavePlayTime = 0x4a5418;     // double: the save's play time in seconds (0x71011358e0 reads it for "PlayHour")
// The items (pkp_items.h has a slot's fields and how they were measured).
constexpr uint64_t kSaveCommon = 0x13d4920;      // the common block
constexpr uint64_t kBagOffline = 0x830;          // common block: the bag's slots while offline (m_useItemInventoryOffline)
constexpr uint32_t kBagSlots = 120;
constexpr uint64_t kBagOnline = 0x10;           // common block: the bag's slots in a Link Play visit and on Cloud Island (R+0x13d4930)
constexpr uint32_t kBagWholeSlots = 130;        // a whole bag: the 120 slots, then inventory kind 4's 10 (bag + 0x780); 0x820 bytes, as
                                                // the game copies one (its per-user table, the host's visitor mirror)
constexpr uint64_t kCommonFlags = 0xc074;       // common block: u8; bit 1 set while a second local player (GameShare) has the online bag
constexpr uint8_t kCommonFlagShare = 2;
// The host's working copy of each visitor's bag (save root +, kMemberCount whole bags by member table index; its getter 0x5bc840 has
// none for the index at kOwnMirrorIndex): the host's request checks read and change it.
constexpr uint64_t kBagMirror = 0x17154a8;
constexpr uint64_t kOwnMirrorIndex = 0xb3380;   // u8 of **(main + kOwnMemberIndexRef): the member index 0x5bc840 has no mirror for
constexpr uint64_t kMirrorOf = 0x5bc840;        // (member index) -> that member's mirror; 0 for the own index, >= 4 or offline
constexpr uint64_t kShopEntryItem = 0xa9577c;   // (&{u16 shop entry, u8 flag}, out slot): the entry's item into slot +8 (id only) / +0xc
constexpr uint64_t kStageContainerStore = 0x13ea9a8; // save root: stage item slots (pkp_items.h)
constexpr uint64_t kCabinetRecords = 0xa0ee28;   // save root: stage cabinet records (m_gimmickSaveData)
constexpr uint32_t kCabinetRecordCount = 0x610;
constexpr uint64_t kCabinetRecordSize = 0x10;
constexpr uint64_t kCabinetCellX = 8, kCabinetCellY = 0xa, kCabinetCellZ = 0xc;  // u16 each
constexpr uint64_t kCabinetFlags = 0xe, kCabinetType = 0xf;  // u8 each
constexpr uint8_t kCabinetOccupied = 1;
constexpr uint64_t kCabinetCounts = 0x280bb6c, kCabinetBases = 0x280bbaa;  // main: u16 per container type
constexpr uint64_t kContainerSlotCounts = 0x280baf0, kContainerSlotBases = 0x280bb2e;  // main: u16 per container type

// ---- items in main ----
constexpr uint64_t kItemSlotVtable = 0x322c1d8;  // the vtable every item slot holds
constexpr uint64_t kItemTempFlag = 0x36bbfd8;    // u8 per player: the bag / container screen works on a temp copy (an item is held)
constexpr uint64_t kHeldItem = 0x3684310;        // per player (stride 0x18): the item held in the bag / container screen: +8 packed u32, +0xc u8
                                                 // count at pick-up, +0x10 / +0x16 u16 slot / u8 panel kind it goes back to, +0x12 / +0x17 the
                                                 // last cell it came from, +0x14 u16 count held
constexpr uint64_t kHeldItemSize = 0x18;
constexpr uint64_t kStagedBag = 0x3684340;       // per player (stride 0x838): the bag's temp copy while an item is held {data, len, cap, slots}
constexpr uint64_t kStagedBagSize = 0x838;
constexpr uint64_t kBagScreenVtable = 0x333ba70; // the vtable pointer the bag / container screen object (UI class 0x8d) holds
constexpr uint64_t kItemBarRefresh = 0xa8e724;   // (local player slot, 0, 0): the HUD's item bar reads the bag again
constexpr uint64_t kResourceWaitEnd = 0x46aa6c;  // (): clears the two wait bytes of the object at main+0x35650f8 that a request kind 0xb
                                                 // reply releases on either answer

// ---- movement component ----
constexpr uint64_t kController = 0xbc0;          // the movement controller (embedded)

// ---- the autosave (ui/pkp_save_now.cpp): the game's own Save and Quit saves through it ----
constexpr uint64_t kStateAutosaveObj = 0x3b9590;  // game state + this: the autosave machine
constexpr uint64_t kAutosaveNow = 0x4577e4;       // (autosave, now, backup): asks it to save; does nothing unless it is on and idle
constexpr uint64_t kStateAutosave = 0x3bb5e0;     // game state: u32, the autosave's step: 0 idle, 1 snapshot, 2 writing, 3..5 finishing
constexpr uint64_t kStateAutosaveFlags = 0x3bb5e8;   // game state: u32, bit 0 the autosave is on, bit 2 a save was asked for now
constexpr uint64_t kWorldDirty = 0x3558bc4;       // main + : u8, "the world changed since the last save"; the autosave's step 1 stops
                                                  // without writing while it is 0 (0x5adc94); saves clear it (pkp_coop_savenow.cpp)
constexpr uint64_t kSaveManager = 0x35619d0;      // main + : the save manager (its job queue; the autosave's step 2 waits on it)
constexpr uint64_t kSaveMgrJob = 0xb8, kSaveJobResult = 0x608;   // manager + : the last job; job + : u32 its result, 0 written
                                                  // (the autosave's step 2 / 3, 0x5add04 / 0x5add68: null job or 0 = written)
constexpr uint64_t kStateEvent = 0xd0, kEventBusy = 0x6ea;   // game state: the event bus, its busy byte

// ---- the event queue Q = *(main + kEventQueue) (coop-v2 QUEUE-ENQUEUE-RE.md, HELD-EVENTS-RE.md) and runners R = *(main + kEventRunners) ----
// Per player slot (0, 1) at Q + slot * kQueueSlot: kQueueRecords records of kQueueRecSize (free when u16 id - 1 >= 0x18ff and u32 kind > 0xd0),
// then kQueueRecords nodes of kQueueNodeSize at +kQueueNodes (+8 its record, +0x10 u32 child count, +0x128 u8 started; free when record and
// started are both 0), +kQueueChain the node new offers join as children, +kQueuePending u32 count and u64 nodes[0x30] the roots the
// dispatcher 0x479380 walks. Runner = R + slot * kRunnerSize: u32 +8 the state it runs, +0xc the state asked for (both >= 9 idle), u16 +0x10 its event.
constexpr uint64_t kEventQueue = 0x3565100, kQueueSlot = 0x20fa0, kQueueRecSize = 0x708, kQueueNodes = 0x1c200, kQueueNodeSize = 0x130;
constexpr uint64_t kQueueChain = 0x20e00, kQueuePending = 0x20e08, kQueuePendingList = 0x20e10;
constexpr uint64_t kQueueRecId = 0, kQueueRecKind = 0x664, kQueueRecFlags = 0x704;
constexpr uint64_t kQueueNodeRec = 8, kQueueNodeChildren = 0x10, kQueueNodeStarted = 0x128;
constexpr uint32_t kQueueRecords = 0x40, kQueuePendingMax = 0x30;
constexpr uint64_t kEventRunners = 0x35650f8, kRunnerSize = 0x2010, kRunnerNow = 8, kRunnerNext = 0xc, kRunnerEvent = 0x10;
// The vote prompt of the game's polls (coop-v2 wave-1127 SHOP-POLL-DOWSING-RE.md): 0xa891f8 queues this event on a participant that is
// not the requester, with flag bit 15 (the ready test waits while 0xa89480 says the screen is busy).
constexpr uint16_t kVotePromptEvent = 4220;

// ---- the main loop ----
// mid: the frame step (0xbfc404) where its frame multiplier is joined (s0 the multiplier, s8 the frame time): the game thread, once a
// frame. The feature registry's game-frame tick (pkp_game.cpp) and the frame-rate hook (pkp_frame_rate.cpp) sit here, in that order.
constexpr uint64_t kFrameStep = 0xbfc4fc;

// ---- game functions ----
constexpr uint64_t kOnline = 0x376c4;            // () -> bit 0: Link Play session
constexpr uint64_t kIsOnline = 0x207b0;          // () -> bit 0: a Link Play session is open, host and visitor alike (kOnline is the visitor's bit only)
constexpr uint64_t kMaxStack = 0x2a7f0c;         // () -> the max stack (u16), one value for every item
constexpr uint64_t kNameOf = 0xa34e1c;           // (name id, form) -> UTF-8 name in the game's language
constexpr uint64_t kLayoutOf = 0x9132fc;         // (source) -> layout
constexpr uint64_t kChildOf = 0xa6f92c;          // (children (screen + 0x48), element id, u16* class) -> child widget
constexpr uint64_t kTextString = 0xf35f20;       // (widget, text slot, text id, const char*): a text id with a string argument
constexpr uint32_t kStringText = 0xa8;           // text id "<string;0(lstr1)>"
// The role getters as co-op's role answers name them (pkp_coop_role.cpp; kOnline above is IsVisitor under its older name).
constexpr uint64_t kIsVisitor = 0x376c4;         // () -> GM+0x90 bit 2: a Link Play visitor (0 with no game state)
constexpr uint64_t kIsHost = 0xa40bc;            // () -> GM+0x90 bit 1: the Link Play host (0 with no game state)
// The key guide widget's functions, offsets and tables are in pkp_key_guide.cpp, its one user.

// ---- story and characters (read by co-op and its test probe) ----
constexpr uint64_t kQuestWords = 0x4a3702;       // save root: u16 per quest id 1..1000 (index id - 1; 0x4a3700 + id * 2), low byte the state,
                                                 // 0x100 the flag (a flag set on quest 2 in state 3 turned 0x4a3704 0x3 -> 0x103 -> 0x4)
constexpr uint32_t kQuestWordCount = 1000;
// Ids 801..1000 (the DLC quests) are not in that run: the state reader 0x5d85c0 and setter 0x5d865c send them through 0x11e884
// (id - 0x20, low byte: id - 800) to m_story + 0x1860 + (id - 800) * 2, save root 0x4a3f00 + (id - 800) * 2.
constexpr uint32_t kQuestBaseCount = 800;
constexpr uint64_t kQuestDlcWords = 0x4a3f02;    // save root: u16 per quest id 801..1000 (index id - 801)
constexpr uint64_t kQuestWordsEnd = kQuestDlcWords + (kQuestWordCount - kQuestBaseCount) * 2;
// Save root + this: the state word of quest id 1..1000, where the game keeps it.
constexpr uint64_t quest_word(uint32_t id) {
    return id <= kQuestBaseCount ? kQuestWords + (id - 1) * 2 : kQuestDlcWords + (id - kQuestBaseCount - 1) * 2;
}
constexpr uint64_t kSaveAbilities = 0x4a26a8;    // save root: the ability bits, id 1..0xf9 at byte id >> 3, bit id & 7
constexpr size_t kAbilityBytes = 0x20;
// m_story[b] (CMNDAT): story line b 1..0xfe at save root + kSaveStoryLines + b * kStoryLineSize; its data is +8 u16 m_StoryId (the
// line id, the low byte read), +0xa s16 m_StoryCounter (its step, >= 0 valid), +0xc u16 m_StoryConditionFlags; +0..+7 are not data.
constexpr uint64_t kSaveStoryLines = 0x4a4410;
constexpr uint64_t kStoryLineSize = 0x10, kStoryLineData = 8, kStoryLineDataEnd = 0xe;
constexpr uint32_t kStoryLineMax = 0xfe;
constexpr size_t kStoryLinesBytes = 0x100 * kStoryLineSize;
constexpr uint64_t kSaveUniqueRequests = 0x6fabd9;   // save root + id * 4: the record of unique request id 1..200 (+0 its state)
constexpr uint32_t kUniqueRequestCount = 200;
constexpr uint64_t kSaveRecipes = 0x6cfdec;      // save root + id * kRecipeSize: m_recipeHistory, the record of recipe id 1..0x5db
constexpr uint64_t kRecipeSize = 6;              // record: +2 u16 the learn order, +4 u8 flags (kRecipeKnown: learned)
constexpr uint64_t kRecipeFlags = 4;
constexpr uint8_t kRecipeKnown = 0x02;
constexpr uint32_t kRecipeMax = 0x5db;          // the learn 0x2e7240 takes id < 0x5dc; its callers test id - 1 <= 0x5da
// ---- m_itemHistory: save root + item id, one byte per item (0..0x11f7; modding-docs coop-v2/HAIRSTYLES-RE.md) ----
// Bit 0 obtained (0x2e51d8 on a pickup, 0x2f6700 / 0x2f5f20 for a learned hairstyle / look); bit 1 the first obtain's mark and bit 6
// (0x2e51d8), bit 4 tested with bit 0 (`& 0x11`) by the known tests 0x2f6580 / 0x2f5da0. A learned hairstyle is bit 0 of its hidden
// hair item (item kind 20, items kHairItemFirst..+kHairItemCount-1), a learned look (outfit) of its look item (kind 19).
constexpr uint64_t kSaveItemHistory = 0x6d6179;
constexpr uint32_t kHairItemFirst = 2460, kHairItemCount = 13;
constexpr uint32_t kLookItemFirst = 2400, kLookItemCount = 25;
// ---- area gates (modding-docs coop-v2/AREA-GATE-RE.md) ----
// Save root + id: m_gateHistory, bit 0 per gate id 0..kGateCount-1 (opened; the door's second press enters). Setter 0x5c059c refuses
// whenever a Link Play session is open; getter 0x5c0504 reads kSaveGateMirror + id on a visitor (0x376c4), which no game code fills.
constexpr uint64_t kSaveGateHistory = 0x73b1aa;
constexpr uint64_t kSaveGateMirror = 0x1718470;
constexpr uint32_t kGateCount = 0x20;
// ---- the player's move power-ups (m_PokemonSkill, CMNDAT; the journal's player watcher) ----
// kSkillCount records of kSkillSize from save root + kSaveSkills. The first record's fields are the generated field table's
// (pkp_coop_schema.inc, offsets back to back); the record stride is the save file's (field_paths.tsv: 4 x 0x3d4), likely in memory
// too. Each field has a "ForNotMyWorld" twin, the value the game keeps while the player is in another player's world. Which one a
// food item writes, and which one a Link Play visitor reads, is not read yet.
constexpr uint64_t kSaveSkills = 0x250c58;
constexpr uint64_t kSkillSize = 0x3d4;
constexpr uint32_t kSkillCount = 4;
constexpr uint32_t kSkillMoves = 0x3d;           // entries per array, likely one per move (0xf4 / 0x7a / 0x3d bytes = 61 x 4 / 2 / 1)
constexpr uint64_t kSkillPP = 0x0, kSkillPPOther = 0x2;                  // u16 m_PowerPointValue (+ForNotMyWorld)
constexpr uint64_t kSkillUses = 0x4, kSkillUsesOther = 0xf8;             // 0xf4 bytes m_EnhancedNum (u32 per move, likely)
constexpr uint64_t kSkillUsesMax = 0x1ec, kSkillUsesMaxOther = 0x266;    // 0x7a bytes m_EnhancedNumMax_v2 (u16 per move, likely)
constexpr uint64_t kSkillOn = 0x2e0, kSkillOnOther = 0x31d;              // u8[0x3d] m_IsEnhanced
constexpr uint64_t kSkillSuper = 0x35a, kSkillSuperOther = 0x397;        // u8[0x3d] m_isSuperEnhanced
// ---- Life Coins and challenges (town goals; modding-docs coop-v2/MONEY-RE.md) ----
constexpr uint64_t kSaveMoney = 0x7416ac;        // save root: u32 Life Coins (CMNDAT; getter 0x645ee8, setter 0x645ebc caps it)
constexpr uint32_t kMoneyMax = 999999;
constexpr uint64_t kChallengeManager = 0x3565170;   // *(main + this): CM, the challenge manager (a visitor's mirror: CM + id * 0x12)
constexpr uint64_t kSaveChallenges = 0x6fb0ae;   // save root + id * kChallengeSize: u8 the state of challenge id 1..kChallengeMax,
                                                 // the player's own (m_challengeStateHistory, CMNDAT; stage 0x11 has its own set)
constexpr uint64_t kChallengeSize = 0xd8;
constexpr uint32_t kChallengeMax = 0x4b0;
constexpr uint8_t kChallengeClaimed = 4;         // 1..2 open, 3 done (to claim), 4 claimed: the coins were paid
constexpr uint8_t kStageCloudIsland = 0x11;      // kStateStage: Cloud Island (0x77ecb0), whose challenges are its own
// the per-player claims (pkp_coop_money.cpp): CM + id * kChallengeMirrorSize is a visitor's mirror of challenge id
constexpr uint8_t kChallengeDone = 3;
constexpr uint64_t kChallengeMirrorSize = 0x12;
constexpr uint64_t kMirrorState = 0xc;           // u8 this player's view (the PC's list 0x645f20 offers a claim at 3)
constexpr uint64_t kMirrorHostState = 0xd;       // u8 the host's own state, as its goal update 0x6355c0 last sent it (@0x635964)
// CM + kChallengeAreas + area * kChallengeAreaSize, area 0..31: the per-area entry the refresh 0x62f62c clears (0x140 bytes) and
// 0x62f7e0 then fills, on the host only (it returns at once on a visitor). +0 / +4 s16 pairs (first, count) into the area's challenge
// lists, +8 u8 the area is open (the host's current area, or its visited bit; all of 1..31 on Cloud Island), which the area gate
// 0x630fb0 reads for area 1..kChallengeAreaMax on the host (shop and challenge UI). modding-docs coop-v2/SHOP-CATALOG-RE.md
constexpr uint64_t kChallengeAreas = 0x17dd6, kChallengeAreaSize = 10, kChallengeAreaOpen = 8;
constexpr uint32_t kChallengeAreaMax = 31;
constexpr uint64_t kChallengeList = 0x18114;     // CM +: u16 ids of the listed challenges (the PC's; the kind 7 raise needs the id here)
constexpr uint64_t kChallengeListCount = 0x18600;   // CM +: s16 how many
constexpr int16_t kChallengeListMax = 0x276;
constexpr uint64_t kCharaStatusRoot = 0x3483b60; // **(main + this): the stage data holding the CharacterStatus records
constexpr uint64_t kCharaStatus = 0x835af0;      // + chara * kCharaStatusStride: m_position (vec4, w 1.0) at +0x10, m_id (u16, data id) at +0x24
constexpr uint64_t kCharaStatusStride = 0x30;
constexpr uint32_t kCharaCount = 1050;           // chara 0..1049 (the save's character arrays)
// AIState (STGDAT), one record per chara (< kCharaCount): **(main + kCharaStatusRoot) + kAiState + chara * kAiStateSize. The NPC
// command sink 0x29205c writes +0x40 the order kind and +0x78 its priority (a lower one is refused), 0x336214 the order's fields
// +0x50..+0x74; this process's memory only, no message. The AI state tick 0x31bc10 (-> 0x31d05c, likely the one that carries the
// order out) reads it and returns at once on a visitor (0x376c4) and, online, for an actor that is not IsMine (vt+0x478).
// modding-docs coop-v2/ESCORT-WALK-RE.md
constexpr uint64_t kAiState = 0x7b26e8, kAiStateSize = 0x1e0, kAiStateOrder = 0x40, kAiStatePriority = 0x78;
// u8 +0xb of the same record, from the save root (STGDAT m_saveStage): the roster flag 0x2c0998, "the chara is in this world"; the
// population candidates need it before m_Home (modding-docs coop/HOME-RE.md 19, 51; meaning likely)
constexpr uint64_t kAiStateRoster = 0xb;

// ---- m_CraftRefine: a character's item-making job, per chara (< kCharaCount), kCraftWorkSize bytes (VISITOR-SERVICES-RE) ----
// Save root +: the own records (a host, offline), or a visitor's copy of the host's. Every reader selects on the visitor bit (and on
// Cloud Island, a third set at +0xab3db8). A job is recipe 1..kRecipeMax.
constexpr uint64_t kCraftWorkOwn = 0x62820, kCraftWorkHostCopy = 0x1525428, kCraftWorkSize = 0x40;
constexpr uint64_t kCraftWorkTimer = 0x18;       // f32, seconds left (only the host ticks it, 0x3b38f0)
constexpr uint64_t kCraftWorkRecipe = 0x1c;      // u16
constexpr uint64_t kCraftWorkCount = 0x1e;       // u8, items asked for
constexpr uint64_t kCraftWorkMade = 0x1f;        // u8, made so far
constexpr uint64_t kCraftWorkTaken = 0x20;       // u8, taken so far
constexpr uint64_t kCraftWorkDummyEnd = 0x21;    // u8, dummy end approach
constexpr uint64_t kCraftWorkEnd = 0x22;         // u8, finished
constexpr uint64_t kCraftWorkUser = 0x23;        // 16 bytes, the user id the job is for
// ---- user ids (save root +): this process's own, and the session's member table (kMemberCount entries) ----
constexpr uint64_t kOwnUserId = 0x13d3a89, kMemberTable = 0x14c2a48, kMemberSize = 0xb8, kMemberUserId = 0x11;
constexpr uint32_t kMemberCount = 4;
// This player's index in the member table: u8 at kOwnMemberIndex of **(main + kOwnMemberIndexRef) (0x2cfc88 / 0x31d3a0 use the own id
// when it equals the player's index).
constexpr uint64_t kOwnMemberIndexRef = 0x3484d68, kOwnMemberIndex = 0xb3381;
constexpr size_t kUserIdSize = 16;

// ---- the story records (pkp_coop_records.cpp; modding-docs coop-v2/role-census/followup/STORY-RECORDS.md) ----
// Save root +: m_effectCommandSaveData (STGDAT, m_saveStage R+0x7419b0 + 0x2311f0 = R+0x972ba0, serializer 0x5f82ec): its fields
// m_flags +0x8 .. m_sRealTimer +0x1c4..+0x1eb; +0x0..+0x7 is the field object's vtable pointer, not data.
constexpr uint64_t kSaveEffectRecord = 0x972ba0;    // W, the object (its getters and setters take W)
constexpr uint64_t kSaveEffectCommands = 0x972ba8;  // W + 8: the record's data
constexpr size_t kEffectCommandsBytes = 0x1e4;
static_assert(kSaveEffectCommands == kSaveEffectRecord + 8);
// W + this: u16 the waiting tip's id (0 none). Contents action 0x836 (0x12b94c; id [cmd+4] 1..500, mode [cmd+8] 1..2, anything else
// returns with nothing done): mode 1 closes the stored tip, shows the new one with no time (0xa8cc30(0, id, 0, 1)) and stores it
// (0x5fa240); mode 2 closes the stored tip and clears it (tail call 0x5fa260(W)); getter 0x5fa258. pkp_coop_tutorials.cpp owns it in
// a session; story record 1 leaves it out of the copy.
constexpr uint64_t kEffectTipId = 0x18e;
// CMNDAT m_story (R+0x4a26a0) +0x12c m_charaTownFlag and +0xc40 m_targetStageForEnableMoveStage (u8 per chara index, raw 0x400 each),
// +0x2c m_storyStageUniqueFlag (8 bytes per stage 0..31); the hint-group flags (128 group bits).
constexpr uint64_t kSaveTownFlags = 0x4a27cc, kSaveTownTargets = 0x4a32e0;
constexpr size_t kTownRecordBytes = 0x400;
constexpr uint64_t kSaveStageFlags = 0x4a26cc;
constexpr size_t kStageFlagsBytes = 0x100;
// m_story +0x52c m_storyStageState (8 bytes per stage 0..31). Bit 0 of byte stage * 8: the stage's story building stands in state 1,
// set (state 1) or cleared (state 2) with the building's own state vt+0x2b0 by contents action 0x122a (0x12e1d0) and event command
// 0x9f (0x44a724), read live by 0x114c1c from the PC object (0x7d4174, 0x7d4bfc). Quest effect 0x22 (0x122a8c, stage 2 only) sets
// bit 1 of byte 0x10. No other writer in the lift; the co-op group record carries these bits (field 11).
constexpr uint64_t kSaveStoryStageState = 0x4a2bcc;
constexpr size_t kStoryStageStateBytes = 0x100, kStoryStageStride = 8, kStoryStageEffectByte = 0x10;
constexpr uint8_t kStoryStageBuilt = 0x01, kStoryStageEffect22 = 0x02;
// m_stageHistoryVer2 (0x34 bytes per stage 0..31), its byte +1: bit 2 "a home is registered in this stage" (getter 0xabe940, stages
// 1..31; set for the current stage only by the registered point gimmick 0x7df8b0 / 0x7e02e8, never on a visitor), bit 4 "visited"
// (pkp_coop_unlocks.cpp). Bit 2 is read only by the map / Return Home page (0xfbbb6c, 0xfc6c38, 0xfc7170, 0xfc74e0); the co-op
// group record carries it (field 12, the home areas).
constexpr uint64_t kSaveStageHistory = 0x6d7775;
constexpr size_t kStageHistoryStride = 0x34, kStageHistoryStages = 32;
constexpr uint8_t kStageHistoryHome = 0x04;
// m_storyQuestUIState (u8 per mission row 1..200, written by 0x1188c0), the co-op group record's (pkp_coop_group.cpp).
constexpr uint64_t kSaveMissionUi = 0x4a4100;
constexpr size_t kMissionUiBytes = 0x100;
// The co-op history census's watched rows (pkp_coop_census.cpp; modding-docs coop-v2/HISTORY-CENSUS-RE.md): m_cropHistory (only
// writer 0x1f21b8), m_honeyItemHistory {u16 species, u16 option[4]} (a visitor's mirror R+0x17184b2, likely; zeroed by 0x9a8fc8 ->
// 0x5bf3cc) and the once-only m_RelicCompleteEventWatchedFlag (no writer found).
constexpr uint64_t kSaveCropHistory = 0x6d7374;
constexpr size_t kCropHistoryBytes = 0x400;
constexpr uint64_t kSaveHoneyGift = 0x73b1ca, kSaveHoneyGiftMirror = 0x17184b2;
constexpr size_t kHoneyGiftBytes = 0xa;
constexpr uint64_t kSaveRelicWatched = 0x7416de;
constexpr uint64_t kSaveHintGroups = 0x7416bc;
constexpr size_t kHintGroupsBytes = 0x10;
// ---- co-op friendship (pkp_coop_friendship.cpp): a creature's 0x180-byte record, per chara (< kFriendCount), save root + ----
// The own records (a host, offline), a visitor's copy of the host's, Cloud Island's own set; every reader selects on the visitor bit
// and on Cloud Island (0x3b7708, 0x3b7e48). The once-gates: a gain's caller skips it while its byte is set and sets it after.
constexpr uint64_t kFriendOwn = 0x120, kFriendHostCopy = 0x14c2d28, kFriendCloud = 0xa516b8, kFriendSize = 0x180;
constexpr uint32_t kFriendCount = 0x41a;
constexpr uint64_t kFriendPoints = 0x2c;     // u16, the friendship points (0x31fb00 reads, 0x3bb660 writes)
constexpr uint64_t kFriendMeter = 0x2e;      // u16, filled at a friendship level-up (0x3bc034), emptied by the reward list
constexpr uint64_t kFriendGift = 0x175;      // u8 once-gate of a gift's friendship (0x46e308; m_bDailyPresent)
constexpr uint64_t kFriendEatGate = 0x176;   // u8 once-gate of the eat step's meter add (0x333be0 reads it, sets it after the add;
                                             // m_bDailyAddThankPointByPresent): the eat's reaction 0x333fa0 runs either way
constexpr uint64_t kFriendDaily = 0x177;     // u8 once-gate of the talk / play friendship (0x4aae54 slot 174 and five more callers)
constexpr uint64_t kFriendAcquainted = 0x178;   // u8 "ours" with no parents (0x28538c reads; 0x296770 on Cloud Island, 0x3b83c4 set)
constexpr uint64_t kFriendFlag17a = 0x17a;   // u8 set by script callback slot 175 (0x4ab268)
constexpr uint64_t kFriendOnce17d = 0x17d;   // u8 once-gate of 0x3a83a0's friendship (0x3a8954 reads, 0x3a8d44 sets)
// ---- gimmick ownership (pkp_coop_owner.cpp; modding-docs coop-v2/role-census/build/owner.md) ----
constexpr uint64_t kOwnIndexOf = 0x25a480;          // () -> u8 this process's member index (NM+0xb3381), the owner byte's value
constexpr uint64_t kGimmickOwnerApply = 0x538f60;   // (&kind, x, y, z, &idx, take, quiet, slot): an ownership take or release
constexpr uint64_t kGimmickOwnerMsg = 0x74fd48;     // (msg): builds a SyncGimmickOwnership message
constexpr uint64_t kSendToHostForced = 0x30c69c;    // (msg): sends a message to the host, past the NM+0xb3348 send gate
constexpr uint64_t kSendGate = 0x25af7c;            // () -> u8 NM+0xb3348, the gate 0x2cb584 drops a message at
// ---- a building's completion (pkp_coop_builddone.cpp; modding-docs coop-v2/sync-overhaul/RE-Q3-Q4-Q6-scenes.md Q3) ----
constexpr uint64_t kBuildDoneNotice = 0x136308;     // (SC, s8 type >= 1): contents notice kind 23 "building completed" on list kBuildListDone
constexpr uint64_t kBuildTypeSlot = 0x5a8;          // building vt+: (obj) -> s8 its building type (id 1..0x7f)
constexpr uint64_t kBuildState = 0x51, kBuildSlot = 0x59;   // building +: s8 its build state (0xc done), u8 its build record (0xff none)
constexpr uint64_t kBuildStep = 0x57;   // building +: u8 its scaffold step, advanced only past the tick 0x86adb0's gates (BUILD-KIT-TIMER-RE.md)
// The stage data's 16 build records, **(main + kCharaStatusRoot) + kBuildRecords + i * kBuildRecordSize: +0 the object's 6-byte key
// (0x7716c0 takes a pointer to it), +6 bit 0 active, +0x18 s8 the state SetBuildState mirrors (0x129b40, BUILDING-RE 2).
constexpr uint64_t kBuildRecords = 0xa316b0, kBuildRecordSize = 0x30, kBuildRecordActive = 6, kBuildRecordState = 0x18;
constexpr uint32_t kBuildRecordCount = 16;
constexpr uint64_t kPlacedObjectByKey = 0x7716c0;   // (&6-byte key) -> the placed object, or 0 (a tree lookup)
// Building vt+0x6b8, the completer (obj): state 9 -> 0xc. Host arm: SetBuildState(obj, 0xc, 0xff, 0), kBuildDoneNotice, +0x61 = 1;
// visitor arm: 0xb here, 0xc sent. Does not check +0x51 == 9 (its caller does); reads no cutscene or runner state.
constexpr uint64_t kBuildConfirm = 0x863d48;
// Building vt+0x4b8 (obj), one slot, two bodies (lift c_049; caller not settled statically: no 1-argument vt+0x4b8 call found).
// kBuildComplete, class 0x327d8d8: type vt+0x5a8 < 1 returns; row +0x40 == 7 calls vt+0x6c0; then the same two arms as kBuildConfirm
// (host: SetBuildState(obj, 0xc, 0xff, 0), kBuildDoneNotice, +0x61 = 1; visitor: +0x51 = 0xb, tail vt+0x4f8(obj, 0xc)). No state test.
// 0x8739f8, classes 0x327cf68 / 0x327e248: if vt+0x890(obj), host SetBuildState(obj, 0xa, 0xff, 0), visitor vt+0x4f8(obj, 0xa).
constexpr uint64_t kBuildComplete = 0x85ec8c;
constexpr uint64_t kBuildVtComplete = 0x4b8;        // building vt+: the slot both bodies above fill
constexpr uint64_t kQuestStage = 0x11ac38;          // (quest id) -> u8 the quest's stage (its row +0xad)
// ---- the contents scheduler SC = *(*(main + kGameState) + kContentsScheduler) (RE-Q5-Q11-Q14-scheduler.md 14.1) ----
constexpr uint64_t kContentsScheduler = 0xd8;
constexpr uint64_t kContentsLists = 0x786b8, kContentsListSize = 0x4208;   // SC +: 39 trigger lists; 0..2 the polled ones
constexpr uint64_t kContentsPolled = kContentsLists;   // SC +: the first polled records' list (trigger mask 0, script ids < 6000)
constexpr uint64_t kBuildListDone = kContentsLists + 24 * kContentsListSize;   // = 0xdb778: list 24, the one 0x136308 posts kind 23 on
// The lists the member's notices evaluate (a notice evaluates its own list only, 14.3.1), with the condition leaf each one's
// records test (RE-Q5-Q11-Q14-scheduler.md, the leaves): talked to 0x1355ec, the three "event ended" notifiers, "object used" 0x135cf4 / 0x135d80.
constexpr uint64_t kContentsTalkedList = kContentsLists + 4 * kContentsListSize;    // = 0x88ed8
constexpr uint64_t kContentsEndedList = kContentsLists + 5 * kContentsListSize;     // = 0x8d0e0
constexpr uint64_t kContentsUsedModeList = kContentsLists + 14 * kContentsListSize; // = 0xb2328
constexpr uint64_t kContentsUsedList = kContentsLists + 15 * kContentsListSize;     // = 0xb6530
// Leaves: [kind, negate, args...]: 0x3f2 u16 +8 the data id; 0x3fc u16 +8 the scene; 0x406 u16 +8 the id; 0x51e u16 +8 the object,
// u16 +12 the use; 0x514 the same and u32 +16 the mode (1: any).
constexpr uint32_t kCondTalked = 0x3f2, kCondSceneEnded = 0x3fc, kCondIdEnded = 0x406, kCondUsed = 0x51e, kCondUsedMode = 0x514;
static_assert(kContentsTalkedList == 0x88ed8 && kContentsEndedList == 0x8d0e0 && kContentsUsedModeList == 0xb2328 &&
              kContentsUsedList == 0xb6530, "the notices' lists");
// A trigger list: +0x10 its first node, u32 +0x24 its record count; a node: +0 the record, +0x10 the next node; a record: u32 +0
// its content entry index, u32 +4 its record id; entry i < 0x2d at SC + 0x180 + i * 0x25c8: u16 +4 its content id, u32 +8 its
// status (alive below 3).
constexpr uint64_t kContentsListFirst = 0x10, kContentsListCount = 0x24, kContentsNodeNext = 0x10;
constexpr uint64_t kContentsRecEntry = 0, kContentsRecId = 4;
constexpr uint64_t kContentsEntries = 0x180, kContentsEntrySize = 0x25c8, kContentsEntryId = 4, kContentsEntryStatus = 8;
constexpr uint32_t kContentsEntryCount = 0x2d, kContentsEntryAlive = 3;
// A record's state (RE-Q5-Q11-Q14-scheduler.md 14.1): u8 +0xc (bits 0..1: disabled), u32 +0x10 its mode (1: edge), u16 +0x2c (bit 0
// an edge record is done, bit 1 queued to run), u64 +0x38 its condition words ([kind, negate, args...]; 0x1869e AND / 0x1869f OR
// nodes have u32 +0xc their body's size in words, children from +0x10).
constexpr uint64_t kContentsRecOff = 0xc, kContentsRecMode = 0x10, kContentsRecState = 0x2c, kContentsRecCond = 0x38;
constexpr uint32_t kContentsCondAnd = 0x1869e, kContentsCondOr = 0x1869f;
// The active entries the tick 0xb50a0 walks: u32 SC + 0 their count, then u64 pointers at SC + 8 + i * 8 (its free pass reads
// entry 0's at SC + 0x170); an entry whose status is below kContentsEntryLoaded is still loading (the tick returns there).
constexpr uint64_t kContentsActive = 0, kContentsActiveList = 8, kContentsActiveFirst = 0x170;
constexpr uint32_t kContentsEntryLoaded = 2;
// The gate 0x1353a0 and the tick open with (RE-Q5-Q11-Q14-scheduler.md 5.1): GM + kStateStoryOn bit 0 set, kContentsHold() bit 0
// clear, kContentsPlayerHold(GM) bit 0 clear. Closed, the notifier returns 0 and queues nothing (the notice is lost).
constexpr uint64_t kStateStoryOn = 0x8c;
constexpr uint64_t kContentsHold = 0x538750, kContentsPlayerHold = 0xb530c;
// ---- the pool of every loaded content's records, and the content files (RE-Q17-Q22.md Q17; self-checked by pkp_coop_reconcile.cpp) ----
// SC + kContentsPoolCount u32 the pool's records (< kContentsPoolMax), record i at SC + kContentsPool + i * kContentsPoolRecSize; the pool
// is never compacted, a spent record stays in it. A record: u32 +0 its entry index, +4 its id, +0x10 its mode, u64 +0x40 its action
// list (in the content file), +0x48 its progress (the save's record: u8 +0xc the state, 2 = a mode-0 record that ran its last action).
// Each active entry holds its records: u32 entry + kContentsEntryRecCount their count, u64 pointers from entry + kContentsEntryRecs.
// A content's file: SC + kContentsFiles + content * 8 -> a descriptor (u8 +kContentsFileLoaded set), u64 +kContentsFilePtr the file:
// u32 [0] the record count, [1 + i] the byte offset of header i; a header's words: [0] id, [3] mode, [9] the action list's offset,
// [10] its action count (actions.md section 0).
constexpr uint64_t kContentsPoolCount = 0x6cb30, kContentsPool = 0x6cb38, kContentsPoolRecSize = 0x50;
constexpr uint32_t kContentsPoolMax = 600;
constexpr uint64_t kContentsRecActions = 0x40, kContentsRecProgress = 0x48, kContentsProgId = 8, kContentsProgState = 0xc;
constexpr uint8_t kContentsProgSpent = 2;
// Progress u8 +0xe flags: bit 0 an edge record is done; bit 1 the record was queued to run, set only by the queue paths 0x133020 (the
// poller's fill) and 0x132a40 (the resume) beside the record's queued bit and progress state 1, and read by the condition 0x1266a0
// (leaf kCondRecordRan, "record N ran"). A record's +0x2c bit 0 (kContentsRecState) is its edge done bit.
constexpr uint64_t kContentsProgFlags = 0xe;
constexpr uint8_t kContentsProgRanBit = 0x2;
constexpr uint16_t kContentsRecDoneBit = 0x1;
constexpr uint64_t kContentsRecRuns = 0x22;   // u16: the record's finished runs since its content's load
constexpr uint64_t kContentsEntryRecCount = 0x12e8, kContentsEntryRecs = 0x12f0;
constexpr uint64_t kContentsFiles = 0x6a5a8, kContentsFileLoaded = 0x28, kContentsFilePtr = 0x30;
constexpr uint32_t kContentsFileMax = (kContentsPoolCount - kContentsFiles) / 8;   // the table ends at the pool's count
// The notices a record waits on again: "scene ended" 0x1356b8(SC, scene) on kContentsEndedList, "building completed" kBuildDoneNotice
// on kBuildListDone; the first live creature of a data id 0x28cc60(player manager, id); a walk to a block point 0x11a544.
constexpr uint64_t kSceneEndedNotice = 0x1356b8, kFirstResidentOf = 0x28cc60, kWalkToPoint = 0x11a544;
constexpr uint32_t kCondRecordRan = 0x1, kCondBuildDone = 0x5eb, kCondCharInBox = 0xd52;
constexpr uint32_t kActPlayScene = 0x7d0, kActWalk = 0xdc3;
// ---- a content's own saved state (pkp_contents_state.h) ----
// Each content entry keeps a 0x540-byte block in the save, found from the entry's u32 +0 (its save slot): slots 0..4 at
// R + kContentSaveCommon + slot * kContentSaveBlock (CMNDAT), 5..44 at R + kContentSaveStage + (slot - 5) * kContentSaveBlock
// (STGDAT), 45 and up at R + kContentSaveCommon. Inside: +0x330 s32 counters[32], +0x3b0 flag bits[32] (bit f & 7 of byte f >> 3),
// +0x3fc timers[16] x 0x14 (+0 float seconds, +4 u32 running). Six actions write it, and nothing else: each handler is
// (words, entry index), checks the entry (alive, status <= 2) and its argument range, then stores; no call but 0x12be94's setter
// 0x12bf24, no role test (REA / capstone of 0x12be94, 0x12bfb8, 0x12c074, 0x12c12c, 0x12c1e4, 0x12c2a4 and their cases in 0x12f690):
//   [0x1, flag 0..31, 1 set | 2 clear]   0x12be94   flag      [0xa, timer 0..15]   0x12bfb8   timer running = 1
//   [0x14, counter 0..31, n]             0x12c1e4   counter += n   [0xb, timer]   0x12c074   timer running = 0
//   [0x15, counter 0..31, n]             0x12c2a4   counter = n    [0xc, timer]   0x12c12c   timer seconds = 0
// Leaf [0xa, negate, flag, 1 set | 2 clear]: 0x1267b4 reads the bit through 0x126868(entry, flag).
constexpr uint32_t kActContentFlag = 0x1, kActContentTimerOn = 0xa, kActContentTimerOff = 0xb, kActContentTimerZero = 0xc;
constexpr uint32_t kActContentAdd = 0x14, kActContentSet = 0x15;
constexpr uint64_t kContentFlagAction = 0x12be94, kContentTimerOnAction = 0x12bfb8, kContentTimerOffAction = 0x12c074;
constexpr uint64_t kContentTimerZeroAction = 0x12c12c, kContentAddAction = 0x12c1e4, kContentSetAction = 0x12c2a4;
constexpr uint32_t kCondContentFlag = 0xa, kContentFlagCount = 32, kContentCounterCount = 32, kContentTimerCount = 16;
constexpr uint32_t kContentFlagSet = 1, kContentFlagClear = 2;
constexpr uint64_t kContentSaveCommon = 0x6a54f0, kContentSaveStage = 0x9659a0, kContentSaveBlock = 0x540;
constexpr uint64_t kContentCounters = 0x330, kContentFlags = 0x3b0, kContentTimers = 0x3fc, kContentTimerSize = 0x14;
constexpr uint64_t kContentTimerRunning = 4;
constexpr uint32_t kContentSaveStageSlot = 5, kContentSaveSlotEnd = 45;
// ---- a content's "play scene" command 2000 (pkp_coop_contents.cpp) ----
// kPlayScene(cmd) queues the scene, u16 at cmd + kPlaySceneCmdScene (valid 1..kPlaySceneMax), with 0x2e6ce0. Its only caller is
// the content interpreter's case 0x12fa1c, so a call that returns to kPlaySceneFromRecord is a record's run.
constexpr uint64_t kPlayScene = 0x12b544, kPlaySceneCmdScene = 4, kPlaySceneFromRecord = 0x12fa20;
constexpr uint32_t kPlaySceneMax = 2999;   // scene ids 1..2999 (0x3ad540's bound 0xbb7 too)
// ---- an event chain that ends faded out (pkp_coop_fadeout.cpp; RE in its header) ----
// The fades: kFadeIn(s0 seconds, w0 layer, w1, w2, w3) as the runner's cleanup calls it (1.0, slot, 0, 0, 0); kFadeIsOut(layer) is
// true while that layer's fade stands out (black); kFadeBusy(layer) while a fade runs. The cleanup's tail gates (0x480124..0x4801dc):
// runner +kRunnerFlags bit 1 clear, byte FM + kFieldFadeHold == 0 (FM = *(main + kFieldMgr)), no stage-change request,
// kMinigameHalves(X) >= 2 and X + kMinigameMode >= 2 (X = *(main + kMinigame)), slot == 0xbde18() (always 0).
constexpr uint64_t kFadeIn = 0xa9fa34, kFadeIsOut = 0xaa01c8, kFadeBusy = 0xa9ff4c;
constexpr uint64_t kRunnerFlags = 0x2006, kRunnerSlot = 0x2000;   // runner (kEventRunners above) +: u16 flags, u8 slot
constexpr uint64_t kFieldMgr = 0x3561900, kFieldFadeHold = 0x327f19;
constexpr uint64_t kMinigame = 0x35616e8, kMinigameHalves = 0xd7818, kMinigameMode = 0x510;
// ---- rooms: a house / the Center entered through its door (#1220; RE in pkp_coop_fadeout.h) ----
// The room manager *(main + kRoomMgr) holds one room sequence per local player p at + kRoomSeq + p * kRoomSeqSize (p 0 or 1). Sequence
// +: u32 state (0..9 entering 0x95a608, 10..19 leaving 0x95b258, kRoomSeqIdle and up (-1) idle), u32 the host's answer (-1 asked,
// 1 granted, set by 0x95d120 from AccessRoom_Response), u32 room key (the door's), f32 the game's own timer of states 2..6.
constexpr uint64_t kRoomMgr = 0x3577da0, kRoomSeq = 0x4810, kRoomSeqSize = 0x80;
constexpr uint64_t kRoomSeqState = 0x60, kRoomSeqAnswer = 0x64, kRoomSeqKey = 0x44, kRoomSeqTimer = 0x6c;
constexpr uint32_t kRoomSeqIdle = 0x14;
// The room entry 0x7b25a0(mgr, w1 player, x2 record: +8 u32 room id, +0xc u32, +0x10 u8 kind, +0x12 u8), the room exit
// 0x7b3ca0(mgr, w1 player, w2 room index + 1, ...); the host's AccessRoom_Request handler 0x54dde4(msg: +0x34 u8 member,
// +0x38 u32 room, +0x40 u8 kind 0 enter / 1 leave / 2) and a member's AccessRoom_Response apply 0x54e0ac(msg: +0x34 u32 room,
// +0x38 u8 result, +0x39 u8, +0x3a u8 granted); the answer setter 0x95d120(seq, w1, w2).
constexpr uint64_t kRoomEnter = 0x7b25a0, kRoomLeave = 0x7b3ca0, kRoomAskHost = 0x54dde4, kRoomAnswer = 0x54e0ac, kRoomAnswerSet = 0x95d120;
// What else the cleanup releases for its slot (RE: CAMERA-HOLD-RE). The slot hold table T = *(main + kSlotHolds), row = T + slot * kSlotHoldRow:
// kSlotHoldCount entries of {u8 flag at row + kSlotHoldFlag + 8 i, u32 kind at row + kSlotHoldKind + 8 i}, u8 row + kSlotHoldTop the entry
// 0x10a2c4 picked as the top one. A script command sets one (0x43b0e0 -> 0xc8b68, kind 6); kSlotHoldRelease(slot, s0 -1.0) clears the
// entries of kind kSlotHoldScript and re-picks the top (the cleanup 0x480100 and the script's release command are its only callers).
// Also in the cleanup: character +kCharState bit kCharEventBit cleared (0x47f3b0), the object at runner +kRunnerObject let go (0x47fa28).
constexpr uint64_t kSlotHolds = 0x35618e0, kSlotHoldRow = 0x40, kSlotHoldFlag = 0x18, kSlotHoldKind = 0x1c, kSlotHoldTop = 0x48;
constexpr uint64_t kSlotHoldRelease = 0xca1e8;
constexpr uint32_t kSlotHoldScript = 6, kSlotHoldCount = 6;
constexpr uint64_t kCharState = 0x2426, kRunnerObject = 0x1f50, kInputLockBytes = 0xa9ea;   // kInputLockBytes: 3 bytes, lock bit id i = bit i
constexpr uint8_t kCharEventBit = 0x08;
constexpr uint64_t kTimeZonePhase = 0x4a4402;   // save root +: m_eTimeZoneDirectionPhase (1: the clock tick 0x1f9e68 still fades in)
// ---- id bounds, one definition each (census A-251; pkp_coop_schema.h checks the ones the generated field table counts) ----
constexpr uint32_t kCreatureMax = 0x3ff;   // creature data ids 1..0x3ff
constexpr uint32_t kDexMax = 999, kHabitatMax = 500, kTipMax = 0x1f3;   // dex no. 1..999, habitat 1..500, tip / tutorial id 1..0x1f3
// ---- the session's doors and the start (pkp_coop_doors.cpp, pkp_coop_title.cpp) ----
// The PC's Link Play screen: u32 +kLinkMenuState its state; kLinkMenuEnter(screen, state) enters one (it calls the entry 0xf282a8).
constexpr uint64_t kLinkMenuEnter = 0xf266d0, kLinkMenuState = 0xa4;
// The pause menu (UI class 0xba): u32 +kPauseMenuState its state, u8 +kPauseMenuMember the member a choice names (0xff: none);
// kPauseMenuEnter(menu, state, 1) enters one (it calls the entry 0xfb9ea0).
constexpr uint64_t kPauseMenuEnter = 0xfb8f58, kPauseMenuState = 0xa4, kPauseMenuMember = 0x108;
// The UI objects: *(main+kUiOwner) +kUiList the list (8-byte entries), +kUiCount their number; the title is entry kTitleClass. The
// title object: u32 +kTitleState, u32 +kTitleResult (-1 until answered; 1 continue), u8 +kTitleInput (input on).
constexpr uint64_t kUiOwner = 0x3561780, kUiList = 0x18, kUiCount = 0x20, kTitleClass = 0x65;
constexpr uint64_t kTitleState = 0xa4, kTitleResult = 0xa8, kTitleInput = 0xb8;
constexpr uint64_t kTitleNameMissing = 0xf71250;   // () -> bit 0: the player's name needs the name entry before the save continues
// Save root + kSaveFlags (the CMNDAT header copy): bit kSaveUncleanExit = the last save was written online ("did not disconnect").
constexpr uint64_t kSaveFlags = 0xa0;
constexpr uint8_t kSaveUncleanExit = 0x2;
constexpr uint8_t kSaveFlagStory = 0x1;   // bit 0: story-line step action 9 sets it (L); a co-op group record field
// ---- the open screens (ui/pkp_screens.cpp) ----
// A player's open-screen stack: [[main+kUiOwner] + kUiStacks + 8 * player] -> {screen** data, u64 count}, the last entry on top (0
// entries in the world: the world HUD is not on it; the title screen, class kClassTitle, is on it before the save loads). A screen or
// widget object: +kUiId -> {u16 class, u32 instance}, +kUiChildren its children (kChildOf), +kUiSelectors -> {.., +kSelList selector**
// data, +kSelListCount u64 count}. A selector: +kSelModel -> {entries, +8 i32 entry count}, +kSelColumns i32, +kSelIndex i32 the
// selected index (row * columns + column).
constexpr uint64_t kUiStacks = 0x10f8, kUiId = 0x38, kUiChildren = 0x48, kUiSelectors = 0x80, kSelList = 0x8, kSelListCount = 0x10;
constexpr uint64_t kSelModel = 0x8, kSelModelCount = 0x8, kSelColumns = 0x78, kSelIndex = 0x98;
// UI classes of the screens the touch code tells apart (the id record's u16 class).
constexpr uint16_t kClassBag = 0x8d, kClassMainMenu = 0xba, kClassTalk = 0xa9, kClassRequests = 0xcb, kClassDlc = 0x16d, kClassTips = 0xdd;
constexpr uint16_t kClassTitle = 0x65, kClassDex = 0xc3;
constexpr uint16_t kClassPcTop = 0x10a;   // the PC's top page (its entry buttons)
constexpr uint16_t kClassPhoto = 0xa2;         // photo mode: its own stack screen, no selector (a probe run)
// ---- direct selection (ui/pkp_select.cpp) ----
// A selector (above): +kSelCallback the changed callback fn(owner, arg) -> bool (true: play the move sound), +kSelOwner / +kSelArg its
// arguments, u16 +kSelSound the move sound id, u8 +kSelNoInput nonzero while it takes no input. kSelSet(selector, index, as a move)
// stores index and previous and scrolls to it (an index outside the model is not stored); it does not call the callback.
constexpr uint64_t kSelCallback = 0x18, kSelOwner = 0x20, kSelArg = 0x28, kSelSound = 0x70, kSelNoInput = 0xa5;
constexpr uint64_t kSelSet = 0xe993a0;
constexpr uint64_t kPlaySound = 0x8f870;          // (player index, sound id), as the selector's input step plays the move sound
// The bag screen: i32 +kBagState (1 browsing, 3 an item carried, 5 the page slide, 6 a dialog); u8 +kBagContainer the open
// container's panel kind, 0 the bag alone (a storage box opens the same screen with its panel; ui/pkp_box_tabs.cpp reads it so).
constexpr uint64_t kBagState = 0x160, kBagContainer = 0x168;
constexpr int32_t kBagBrowsing = 1, kBagCarrying = 3, kBagPageSlide = 5;   // kBagState values
// i32 +kBagGridFirst / +kBagGridLast and +kBagHandyFirst / +kBagHandyLast: selector 0's first and last index of the bag grid (the
// shown page's slots: up to 30, fewer on a smaller bag or a short last page) and of the handy bag row (0..29 and 30..39 offline with
// no container and a 40-slot bag). With no handy bag the build (main+0xfeea6c) stores -1 into both handy fields. Selector 1 is the
// bag's L / R page selector, its index the page shown.
constexpr uint64_t kBagGridFirst = 0x180, kBagGridLast = 0x184, kBagHandyFirst = 0x188, kBagHandyLast = 0x18c;
constexpr int kBagPageSlots = 30, kHandySlots = 10;   // the grid's slots per page; the handy bag row's slots (the bag and the HUD pouch)
// The main menu screen: i32 +kMenuInput 1 while it takes input; a node graph, 0x28 bytes a node {u32 id, node* up, down, left,
// right}: +kMenuNodes -> the nodes, u64 +kMenuNodeCount, +kMenuCurrent / +kMenuPrevious the node pair its d-pad handlers write.
// kMenuMoved(screen, direction) redraws cursor, highlight and title for the current node (direction matters on a page change only).
constexpr uint64_t kMenuInput = 0xa4, kMenuNodes = 0xd8, kMenuNodeCount = 0xe0, kMenuCurrent = 0xf0, kMenuPrevious = 0xf8;
constexpr uint64_t kMenuNodeSize = 0x28, kMenuMoved = 0xfc8208;
// The talk window screen (choice boxes): kTalkChoices(screen) -> its choice list widget (child 0x4eb, class 0x27), selector 0 the
// choices, i32 +kWidgetShown its state (kWidgetShowing, kWidgetStateShown while shown; the prompt list's states below). Its layout has
// kChoiceParts parts (kLayChoices), one window per count 2..6 (6 the most a box holds): parts 0..4 are the bottom five rows,
// bottom-aligned (count c shows parts 5 - c..4), part 5 is drawn one row above part 0 and only a 6-row box shows it (a phone log
// 2026-12-01: part 5 at y 254..362 over part 0 at 345, a 91 px pitch). Proven for counts 2, 4, 5 and 6, inferred for 3.
constexpr uint64_t kTalkChoices = 0xfdf514, kWidgetShown = 0x90;
constexpr int32_t kWidgetShowing = 1, kWidgetStateShown = 2;
constexpr int kChoiceParts = 6;
// The Pokedex / Habitat Dex screen (kClassDex): selector 0 the category tabs (three). Its Pokedex list is the
// child kDexList of class kClassDexList: the screen's tab change (main+0xf99920) and its other list code ask
// kChildOf(screen + 0x48, 0x560) and check the class 0xbd (static RE; 0x55f is a second 0xbd child the screen refreshes with it, the
// Habitat Dex lists are 0x561 / 0x565, class 0xb9). The list's selector 0 is the grid cursor (8 columns, set up by the list's init
// main+0xf964c0); its changed callback main+0xf9669c redraws the cells (main+0xf973a0): cell k (0..55, element 0x335 + k, the pane
// numbered k) shows entry (first row + shift) * columns + k, i32 +kSelFirstRow the first row shown, the shift (rows) by the selector's
// i32 scroll state +kSelScroll: i32 kDexRowShift[state] for states below 12 but 3, -3 for 3 and 12, else 0 (states seen at rest: 9
// after the open, run 2026-11-30).
constexpr uint32_t kDexList = 0x560;
constexpr uint16_t kClassDexList = 0xbd;
constexpr uint64_t kSelScroll = 0x90, kSelFirstRow = 0xa0, kDexRowShift = 0x283ec94;
// i32 +kSelRows: a list selector's visible rows (Pokedex 4, Habitat Dex 3, Tips 6, Settings 3; probe run 2026-11-30).
constexpr uint64_t kSelRows = 0x7c;
// The other child lists the touch map reads (kChildOf(screen + kUiChildren, id) and its class; probe run 2026-11-30, each one's
// selector 0 the cursor and its d-pad moving it): the Habitat Dex grid (on kClassDex, 4 columns, 3 rows; 0x564 is a second 0xb9 that
// takes no input), a Pokedex entry page's tabs (three: R moved it), the Tips topic list (on kClassTips, 6
// rows), the Settings rows (on kClassSettings, 3 rows and a fourth half under the description strip).
constexpr uint32_t kHabitatList = 0x565, kDexPage = 0x561, kTipsList = 0x2cd, kSettingsList = 0x159;
constexpr uint16_t kClassHabitatList = 0xb9, kClassDexPage = 0xc4, kClassTipsList = 0xdb, kClassSettingsList = 0x5c;
constexpr uint16_t kClassSettings = 0x62;      // Settings opened from the main menu (0x61 is the title's, not mapped)
// The Habitat Dex details page (a habitat card opened, on kClassDex): child kHabitatDetails, class kClassHabitatDetails, selector 0 the
// habitat's Pokemon (count up to 6, 2 columns, 3 rows; the Habitat grid 0x565 reads not shown meanwhile). Each is a round button
// part kLayRoundButton (kHeadRoundButton, numbered 1 when selected, else 0; 216 px) in two columns, x 142 (left) and 1474 (right),
// rows from y 204 at a 218 px pitch; index = row * 2 + column (a phone probe 2026-12-01, and a phone run's taps on them).
constexpr uint32_t kHabitatDetails = 0x566, kLayRoundButton = 749005939u;
constexpr uint16_t kClassHabitatDetails = 0xc6;
constexpr float kRoundTop = 204.f, kRoundPitch = 218.f;
// Daily challenges (kClassChallenges, pushed by the PC's top-left button): the cards are child kChallengeCards, class
// kClassChallengeList (static RE 2026-11-30: the screen's code at main+0xf021ac.. asks kChildOf(screen + 0x48, 0x332) and checks 0x115).
constexpr uint16_t kClassChallenges = 0x110, kClassChallengeList = 0x115;
constexpr uint32_t kChallengeCards = 0x332;
// The PC's Shop (pushed by its top-right button; the same screen layout as kClassChallenges): its item cards are child kShopList, class
// kClassShopList (a phone probe 2026-12-01, kChildOf ids 0..0x7ff at a finger landing: selector 0 the cursor, count 177, 5 columns, 2
// rows reported and a third in view, first row and scroll state as the Pokedex list's).
constexpr uint16_t kClassShop = 0x111, kClassShopList = 0x10b;
constexpr uint32_t kShopList = 0x32e;
// The PC's item list (bottom row, middle button): its three rows are child
// kPcItemsList, class kClassPcItemsList, selector 0 (count 3, 1 column; a phone probe 2026-12-01). Each row is a kNameButton [item] of
// layout kLayPcItemsRow, 884 x 190 at x 128 (one column: a row's own x is its column), y kPcItemsTop + kPcItemsPitch * row.
constexpr uint16_t kClassPcItems = 0x12d, kClassPcItemsList = 0x149;
constexpr uint32_t kPcItemsList = 0x2e4, kLayPcItemsRow = 3777591150u;
constexpr float kPcItemsTop = 207.f, kPcItemsPitch = 210.f;
// The L / R header (layout kLayHeader, the Pokedex's, Settings', Tips'): its tab icons at the top are parts numbered by tab, their
// names' stem (the name without its number) hashed FNV-1a 32 to kHeaderTabStem (pane dump of the Pokedex, run 2026-11-30: three
// parts 200 x 90 at a 96 px pitch, centres x 864 / 960 / 1056, part n = the Pokedex's selector 0 index n).
constexpr uint32_t kLayHeader = 1538580510u, kHeaderTabStem = 1461005959u;
// The player's selected slot (the world HUD's handy bag cursor): u16 at save root + kSelectedSlot (player 1), kHandySlot0 + n the
// handy bag row's slot n. kSetSlot(player character, slot) stores it; the HUD follows after kItemBarRefresh(player index, 1, 1).
constexpr uint64_t kSelectedSlot = 0x13e0990, kSetSlot = 0x2e8678;
constexpr uint32_t kHandySlot0 = 0x78;
// ---- from a finger to a target (ui/pkp_touch_map.cpp) ----
// Layout ids (stable across runs and devices) of the entry panes the touch map reads, with the entry pane names it numbers.
constexpr uint32_t kLayBagGrid = 4084873301u;    // item slots (kStemItemSlot) numbered NN = 30 * page + slot
constexpr uint32_t kLayBoxGrid = 2781949366u;    // the same slots 0..19 (2 rows of 10): an open storage box's own grid, above the bag
// A standard storage box's slots: selector 0 indexes 0..19, so the bag grid starts at 20 (+kBagGridFirst; a probe run 2026-11-27 and the
// a phone run 2026-11-30: count 60, bag slot k = 20 + k). A big box (three pages of 20) is the same: its selector 0 holds the shown
// page's 20 slots (a phone probe 2026-12-01).
constexpr int kBoxPageSlots = 20;
constexpr uint32_t kLayDexList = 3762217574u;    // the Pokedex list (class 0xbd): its cells are cursor-flagged panes numbered k (kDexList)
// The child lists' cells, fixed in place while the content scrolls through them, numbered k in reading order like the Pokedex's (probe
// run 2026-11-30): the Habitat Dex cells kStemHabitatCard (0..11, 344 x 240 at a 322 x 240 pitch, the card's own part
// marks the selected one), the Tips topics kStemTip (0..5, 732 x 120).
constexpr uint32_t kLayHabitatList = 2589110226u, kLayTipsList = 3635617455u;
// The challenge cards: one instance of the card part per card shown, no number (a phone run 2026-12-01, 80 challenges,
// 3 columns, 2 rows in view and a third under the prompts): kHeadChallengeCard [item] the card, 608 x 344, at
// x kChallengeLeft + kChallengeColPitch * column, y kChallengeTop + kChallengePitch * row at rest.
constexpr uint32_t kLayChallengeCard = 1054866666u;
constexpr float kChallengeLeft = 48.f, kChallengeTop = 210.f, kChallengeColPitch = 608.f, kChallengePitch = 368.f;
// The Shop's cards: one instance of layout kLayShopCard per card shown, no number: kNameShopCard [item], 312 x 308, at x
// kShopLeft + kShopColPitch * column, y kShopTop + kShopPitch * row at rest (a phone probe 2026-12-01: 196 / 804 x 183 at first row 0,
// 196 x 182 / 500 at first row 4).
constexpr uint32_t kLayShopCard = 859201789u;
constexpr float kShopLeft = 196.f, kShopTop = 182.f, kShopColPitch = 304.f, kShopPitch = 318.f;
// Panels drawn inside the PC's screen (static reading): the environment level details' comfort lines (0x11a, drawn only while the
// details are open; the level badge of the details' own layout 2759345121 is drawn on the top page too; five lines 1386 x 128 at
// x 267 from y 378, d-pad down / up scrolls them a line, a phone run 2026-12-01) and the checkbox popup 0x109. The PC's popup 0x100's
// layout is not known: 3540116391, taken for it from the static reading, is the event badge on the Shop button (a phone probe
// 2026-12-01), drawn on the PC's own page, so it is no panel.
constexpr uint32_t kLayComfortLine = 1579343493u, kLayPcCheckbox = 3535661297u;
constexpr float kComfortPitch = 128.f;   // a comfort line's height (static reading 1386 x 128): one step of the details' scroll
// A push button part kHeadInputButton: a PC page's button (1363..1875 x 823..951, its
// screen 0x127 has no selector; A confirms it; a phone probe 2026-12-01).
constexpr uint32_t kLayInputButton = 2103664201u;
// The Shop item detail's (screen 0x10f) one button, buy: part layout kLayShopBuyButton (class 0x10e), kHeadBuyButton
// 774..1146 x 743..863 with a Confirm (A) prompt (a phone probe 2026-12-01).
constexpr uint32_t kLayShopBuyButton = 90529354u;
// Settings rows: one instance of the row part per row shown, no number: kNameSettingsRow the row (1424 x 180), rows at y kSettingsTop +
// kSettingsPitch * slot at rest; a 2 to 4 value row has a strip of layout kLaySettingsValues inside it: kStemSettingsValue value k
// left to right, kNameValueCursor on the current value (probe run 2026-11-30).
constexpr uint32_t kLaySettingsRow = 2408049848u, kLaySettingsValues = 628456233u;
constexpr float kSettingsTop = 172.f, kSettingsPitch = 190.f;
constexpr float kSettingsLeft = 248.f, kSettingsRight = 1672.f;   // the rows' x range (kNameSettingsRow 248..1672, same probe)
// A Pokedex entry page's tab strip: kStemDexPageTab k (60 x 60 at a 92 px pitch) over tab k's icon (probe run 2026-11-30).
constexpr uint32_t kLayDexPageTabs = 2602808363u;
constexpr uint32_t kLayHandyRow = 2043459221u;   // the same slots 0..9: the bag's handy bag row and the world HUD's quick pouch
constexpr uint32_t kLayMainMenu = 2816112205u;   // kStemMainMenuNode N, N = the node
constexpr uint32_t kLayChoices = 936515796u;     // kStemChoicePart N, six parts (kChoiceParts): index as touch_map's choice_index
constexpr uint32_t kLayRequests = 1923091978u;   // kStemRequestCard N, N = selector 0's index
constexpr uint32_t kLayDlc = 2862752903u;        // kStemDlcTile N (selector 0), kStemDlcButton M (selector 1 = M + 1)
// The PC (kClassPcTop): its buttons are parts of layout kLayPcTopRow (the top row, two: selector 1's
// columns) and kLayPcBottomRow (the bottom row, three: selector 2's), one kNamePcTopRow / kNamePcBottomRow [item] per
// instance; selector 0 is the row (a probe run 2026-11-27).
constexpr uint32_t kLayPcTopRow = 993504250u, kLayPcBottomRow = 1550248833u;
// The bag's carried stack (an item picked up with Swap): its own layout, kNameFrame its root, a tile,
// kNameDragIcon, kNameDragCount the count; drawn above the right of the cursor's slot (a phone run 2026-11-30).
constexpr uint32_t kLayDragItem = 3437266175u;
// Photo mode's round buttons: kNameButton [item] instances, five: Y (frame), X (selfie), A (the shutter), left to right, each with a glyph
// pane, and two small ones beside Y and X with none. The glyph panes all have one name (kHeadKeyGlyphWide; the game sets each
// one's sprite), so the button is the instance's place (a phone run 2026-11-30); the drawn disc is kNamePhotoDisc (Y, X) or kNamePhotoShutterDisc (A).
// The zoom bar's ZL / ZR glyphs are panes of another layout, named alike.
constexpr uint32_t kLayPhotoButtons = 1366979507u;
// The key guide action of the world's put-away prompt (B), shown while an item is in hand.
constexpr uint16_t kActionPutAway = 26;
// The bag's drop prompt (+): drops the selected stack at the player's feet, no picker or confirm (a desktop test 2026-12-01). The storage
// box's prompt sets have none (a phone shot). The touch modes give it no grown or finger margin; mode 2 presses it only
// after a hold (ui/pkp_menu_touch.cpp).
constexpr uint16_t kActionDrop = 136;
// A key guide row (data table 1523, 8 bytes: u16 input action, u8 second key, u8, u8 label, u8, u16 flags) asks for a hold when its
// label is one of these (static reading of the table): Y's pull and retrieve (20, 30), the bag's sort (120), D-up's part ways (123), A's
// visualize (177), ZL's focus (234). The action alone cannot tell them: the sort shares X's a130 with the swap, pull a153 with pick up.
constexpr uint32_t kGuideLabel = 4;   // the label byte's offset in the row
constexpr uint8_t kGuideHoldLabels[] = {20, 30, 120, 123, 177, 234};
// Key guide labels by meaning (static reading of the label table LD 4655; several labels share a word), for mode 2's prompt icons
// (ui/pkp_touch_feedback.cpp): close, back or quit; confirm; info or details; favourite; sort; settings.
constexpr uint8_t kGuideCloseLabels[] = {2, 3, 5, 58, 59, 67, 178};
constexpr uint8_t kGuideConfirmLabels[] = {4, 6, 63, 93, 205, 227};
constexpr uint8_t kGuideInfoLabels[] = {64, 76, 82, 111, 167, 212, 237};
constexpr uint8_t kGuideFavoriteLabel = 75, kGuideSortLabel = 89, kGuideSettingsLabel = 216;
// The world's interaction cross (the A / Y / X bubble beside a resident, Leave at the house exit; key guide cross 0x83): layout 291948134,
// kNameFrame its body (the large key and the three faint ones), kHeadCrossBackdrop + <set> its backdrop under the key and
// the text. Only the shown set's panes are drawn (a probe run). Also found by the pane scan beside the house exit
// bubble (x panes while it showed: the one layout id present only then).
constexpr uint32_t kLayBubbleCross = 291948134u;
constexpr uint32_t kLayMoveHud = 1387503661u;    // the world HUD's move wheel, bottom right: kNameMoveCentre = its centre (ZR, use the move)
// Pane names the touch map matches, hashed FNV-1a 32 (ui/pkp_menu_picture.h): kName* the whole name, kStem* the name without its
// trailing number (the number is the part's), kHead* its first `len` bytes (pane dumps and probe runs 2026-11-27 .. 2026-12-01).
struct NameHead { uint32_t hash; size_t len; };
constexpr uint32_t kNameFrame = 32807288u;           // a part's frame (its root): as wide as the longest text the part may hold
constexpr uint32_t kNameButton = 155426747u;         // a part's button pane (a PC item list row; the photo buttons' instances)
constexpr uint32_t kNameMoveCentre = 3510864501u;    // the move wheel's centre (kLayMoveHud)
constexpr uint32_t kNamePcTopRow = 2569326287u, kNamePcBottomRow = 2384772478u;   // the PC's buttons, per row part
constexpr uint32_t kNameShopCard = 859770681u;       // a Shop card (kLayShopCard)
constexpr uint32_t kNameSettingsRow = 4286629693u;   // a Settings row's frame (kLaySettingsRow)
constexpr uint32_t kNameValueCursor = 2748116859u;   // the marker on a Settings value strip's current value (kLaySettingsValues)
constexpr uint32_t kNameGaugeBar = 2718253064u, kNameGaugeKnob = 1981676328u;   // a Settings slider's bar and knob
constexpr uint32_t kNameDexPageL = 3235539828u, kNameDexPageR = 2614182138u;   // a Pokedex entry page's own L / R
constexpr uint32_t kNameHeaderL = 2914723992u, kNameHeaderR = 3149610658u;     // the L / R header's page buttons
constexpr uint32_t kNameKeyGuidePill0 = 2964010325u; // a key guide part's pill, instance 0 (a prompt's backdrop, never an entry)
constexpr uint32_t kNameDragIcon = 831974634u, kNameDragCount = 887662785u;   // the carried stack's icon and count text (kLayDragItem)
constexpr uint32_t kNamePhotoDisc = 3386197382u, kNamePhotoShutterDisc = 364106635u;   // a photo button's drawn disc (Y, X; the shutter A)
constexpr uint32_t kStemItemSlot = 923379525u;       // an item slot: bag grid, storage box grid, handy bag row, HUD pouch
constexpr uint32_t kStemMainMenuNode = 2111442524u;  // a main menu icon (kLayMainMenu), N = the node
constexpr uint32_t kStemChoicePart = 1626259655u;    // a choice part (kLayChoices), N = 0..5 (kChoiceParts)
constexpr uint32_t kStemRequestCard = 544788199u;    // a Requests card (kLayRequests), N = selector 0's index
constexpr uint32_t kStemDlcTile = 245124790u, kStemDlcButton = 4196290977u;   // DLC: a tile (selector 0 N), a button (selector 1 N + 1)
constexpr uint32_t kStemHabitatCard = 1847529947u, kStemTip = 37125696u;      // a Habitat Dex cell, a Tips topic (numbered k)
constexpr uint32_t kStemDexPageTab = 479005959u;     // a Pokedex entry page's tab hit area (kLayDexPageTabs), k = the tab
constexpr uint32_t kStemSettingsValue = 188509788u;  // a Settings value strip's value k, left to right (kLaySettingsValues)
constexpr NameHead kHeadGroup = {3241650433u, 5};          // a grouping pane (no drawn entry of its own)
constexpr NameHead kHeadRoundButton = {1620731481u, 15};   // a habitat's round Pokemon button (kLayRoundButton)
constexpr NameHead kHeadChallengeCard = {155605183u, 19};  // a challenge card (kLayChallengeCard)
constexpr NameHead kHeadBagPage = {524510031u, 18};        // the bag's own L / R page buttons (left half L, right half R)
constexpr NameHead kHeadBoxPage = {3569542384u, 27}, kHeadBoxPageInner = {2954084914u, 24};   // a big box's own L / R (kLayBoxGrid)
constexpr NameHead kHeadKeyGuidePill = {2350543010u, 21};  // a key guide part's pill, drawn kPillMargin inside its pane
constexpr NameHead kHeadKeyGlyph = {3013365931u, 9}, kHeadKeyGlyphWide = {2280016886u, 11};   // a button glyph (two part families)
constexpr NameHead kHeadKey = {3561374648u, 8};            // any key pane of a key guide part
constexpr NameHead kHeadCrossBackdrop = {1755638872u, 32}; // the interaction cross's backdrop under the key and the text (+ its set)
constexpr NameHead kHeadInputButton = {2406722854u, 15};   // a push button part's button (kLayInputButton)
constexpr NameHead kHeadBuyButton = {2896524413u, 14};     // the Shop item detail's button (kLayShopBuyButton)
constexpr NameHead kHeadChoiceWindow = {893618954u, 16};   // a choice box's window, one per count 2..6 (kLayChoices)
constexpr NameHead kHeadTalkArrow = {2442164028u, 14};     // the talk window's advance arrow
constexpr NameHead kHeadWindow = {2638302034u, 4};        // a window sprite pane (a key guide pill, a backdrop)
constexpr NameHead kHeadGroupAny = {4147353540u, 4};      // a grouping pane, by its name's first four bytes
// The move wheel screen (L held, screen class 0xd8; found by x panes with the wheel open): 8 slots (its [item] panes)
// on a ring centred near canvas 960, 504, clockwise from the top; a learned move's slot holds an icon instance (kLaySkillIcon), an empty one does not.
constexpr uint32_t kLayMoveWheel = 3265178779u;
constexpr uint32_t kClsWheel = 0xd8;           // the wheel screens' class (move wheel, emote wheel; screens::Top::cls)
// Screens with no adapter where a tap beside the screen must never press B, whatever prompts they draw (touch map's unmapped outside,
// classes from the static reading): the minigames 0x99, text input 0x4c / 0x37, the passcode keypad 0x165 /
// 0x167 / 0x168 and character creation 0x13b / 0x140. The title is a kind of its own (screens::Kind::Title).
constexpr uint32_t kClsNoOutside[] = {0x99, 0x4c, 0x37, 0x165, 0x167, 0x168, 0x13b, 0x140};
// The amount picker (how many to craft, take, put in: screen class 0x2d, static reading): d-pad up / down step its number (+ / -).
constexpr uint32_t kClsAmountPicker = 0x2d;
// The bag's inline handy bag display toggle (hide it / always show it, the right stick's click, action a247; it opens a
// Yes / No talk): layout 4181028139 (sub 6), its pill (layout::kNameKeyGuidePill0) at 1346,667..1618,739 (desk pane dump). The
// bag fills it outside the key guide hook, so no prompt record knows its button.
constexpr uint32_t kLayHandyToggle = 4181028139u;
// The key guide part (one instance per entry of a key guide widget, ui/pkp_key_guide.h): its frame (kNameFrame), its pill
// (kHeadKeyGuidePill, instance 0 kNameKeyGuidePill0), the glyph (kHeadKeyGlyph) and two label text panes. Two-button prompts (a bag
// prompt while a stack is carried, a handy row prompt on ZL + Y) are another layout with the same pill name, drawn in the row with no
// fill reported by the key guide hook (a phone run).
constexpr uint16_t kActionChangeMoves = 246;   // L (the wheel key, action 246)
// The part layout of a move's icon (x panes): one instance in the world HUD's move wheel at its centre button (the current move) and one in every
// learned slot of the move wheel screen (an empty slot has none). Its picture pane (kind 1 or 3 at kPaneKind) carries the sprite's UV record (kPaneTexture):
// the HUD's equals that of the slot showing the same move.
constexpr uint32_t kLaySkillIcon = 4022056759u;
// ---- the world's prompt list held shown (ui/pkp_touch_guide.cpp) ----
// The bottom-left prompt list (Bag, Menu, ...) is the UI object of class kClassPromptList in the kUiOwner list: entry -> holder ->
// {widget** data, u64 count}, data[player]; vtable main+kPromptListVtable. i32 +kWidgetShown its state: 1 showing (in-animation),
// 2 shown, 3 hiding (out-animation), 4 hidden (main+0xeaeea0), 0 before its first show. Its frame update (main+0xf62efc) hides it
// while kHudAllows(player) is false or the player's state lacks the "guide may show" bit (walking, acting), and while its timer f32
// +kPromptListTimer (seconds, reloaded from data, about 4.2, while that holds) runs down after; then it calls kWidgetShow(widget)
// (it asks the widget's vtable slot 0x30 first; plays the in-animation +0x20, or with none jumps to 2). kWidgetPlayer(widget +
// kWidgetPlayerArg) -> the player index the update passes to kHudAllows (true while class 0x8c's widget is up and active).
constexpr uint16_t kClassPromptList = 0x73;
constexpr uint64_t kPromptListVtable = 0x3338368, kPromptListTimer = 0xa4;
// u8 widget + kPromptListCamera: set while the right stick click changes the camera distance here (its chooser main+0xf6290c lists
// the camera distance prompt and hides the run prompt while it is set; the feeder, vtable slot 5 main+0xf62e0c, writes it from the
// player's zone test main+0x4af08)
constexpr uint64_t kPromptListCamera = 0xa8;
// The feeder's source: the local player's class (vtable main+kPlayerVtable) slot kPlayerInZone (main+0x2df72c): bool (player) "stands
// inside a zone" ([[main+0x3561710] + 0x98], main+0x4af08 with its position). The flag itself goes stale while mode 2 holds the list
// hidden (phone run: 0 in the house and outdoors; the feeder runs only while the widget is active)
constexpr uint64_t kPlayerVtable = 0x322fda8, kPlayerInZone = 0x238;
constexpr uint64_t kWidgetShow = 0xe75028, kHudAllows = 0xab7448, kWidgetPlayer = 0xa6fd58, kWidgetPlayerArg = 0x30;
// kWidgetHide(widget, 0): no-op in states 0 / 4, else plays the out-animation (+0x28, state 3).
constexpr uint64_t kWidgetHide = 0xe74780;
// The handy bag row's key guide ids (rows of the key guide table) that mode 2 drops (ui/pkp_touch_guide.cpp): found by a log of
// the row widget's entries (key_guide::Entries) and each id's table row: idle {250 (action 141, ZL, label 47), 175 (action 246, L,
// label 163)} drawn as the take-out and the move change prompts; a berry in hand {0 (the item verb), 128 (action 26, the
// put-away prompt), 121 (action 141, label 142, the put-in-bag prompt), 175}.
// Id 0 is the in-hand item's verb (its use prompt), whose text the game sets by another path than the key guide fill.
constexpr uint16_t kGuideChangeMoves = 175, kGuideTakeOut = 250, kGuideItemVerb = 0;

// ---- gimmick ownership, the tester log (pkp_coop_owner.cpp) ----
constexpr uint64_t kPlacedObjects = 0x35616f0;      // [main+]: the placed-object manager (its map at +0x46d0)
constexpr uint64_t kPlacedObjectAt = 0x753200;      // (manager, x, y, z) -> the placed object at the cell, 0 when none
// ---- the story's materials drop (pkp_coop_deposit.cpp, pkp_coop_records.cpp; modding-docs coop-v2/role-census/build/
// materials-deposit.md): class 0x326dc98, placed kind 0x1d9, container type 0x11 (one record, slots 1295..1297 of the common store) ----
constexpr uint64_t kDropClass = 0x326dc98;          // main +: the class's vtable
constexpr uint16_t kDropKind = 0x1d9;
constexpr uint8_t kDropType = 0x11;                 // its container type (gimmick +0x4b)
constexpr uint64_t kDropStage = 0x4a, kDropScreen = 0x4c, kDropTimer = 0x50;   // gimmick +: u8 stage, u8 screen up, f32 open timer
constexpr uint64_t kDropUse = 0x7e77a4;             // (g, player selector): the class's use after the press's free check
constexpr uint64_t kDropBlock = 0x7e7f20;           // (g, open): the block's open state, as the use and the close set it
constexpr uint64_t kPlayerEvent = 0x74fb80;         // (event, on, ptr, selector, 0): the use's and the close's event 0xf
constexpr uint64_t kDropEventPtr = 0x3483b38;       // GOT: the pointer the close passes to kPlayerEvent as x2
constexpr uint64_t kSceneQueue = 0x2e6ce0;          // (selector, scene, &u16, -1, 0, 0, 0, 0; stack u8 +0, u16 +8, u8 +0x10)
constexpr uint64_t kSceneActorPtr = 0x3482ef8;      // GOT: the u16 the close passes by address as x2 of kSceneQueue
constexpr uint64_t kStoreSlice = 0x5b1c84;          // (holder, type, id, temp, &first, &count) -> the store the slice is in
constexpr uint64_t kStoreHolder = 0x13d4920;        // save root +: the item holder (common store at +0x1050)
constexpr uint64_t kFlagTest = 0x377cc;             // (flag) -> bit 0: the save's flag is set
constexpr uint64_t kDropTest = 0x5b8e34, kDropTestArg = 0x1718bb0;   // (save root + arg) -> bit 0: stage 8's condition (category 0x13)
constexpr uint64_t kSaveDrop = 0x73b258;            // save root +: m_rocketHouse (2 x 16 B): +0 u32 x | y << 16, +4 u16 z,
constexpr uint64_t kSaveCampaignHistory = 0x6cec38; // save root +: m_eventCampaignHistory, 15 slots x 6 B (slot 0 unused, areas 1..14):
constexpr size_t kCampaignHistoryBytes = 0x5a;      //   byte 0 bit 0 / bit 3 read by the campaign creatures' talk test 0x29d910 / 0x284660
constexpr size_t kDropRecordBytes = 0x20;           //   +8 u32 electricity (category 1), +0xc u16 the stage
constexpr uint64_t kDropStagesTable = 0xa20;        // data-table manager +0x10 +: #1108, the stages (16 B rows)
constexpr uint64_t kDropItemsTable = 0x3d0;         // data-table manager +0x10 +: #514, u16 item and u8 category per row (101 rows)
constexpr uint64_t kPlayedScenes = 0x4a2cec;        // save root +: m_playedContentsSkitFlag, scene s at bit s & 7 of byte s / 8
// ---- co-op, a creature's talk record (pkp_coop_talkrec.cpp): 0x38 bytes per chara (< kFriendCount), save root + ----
constexpr uint64_t kTalkRecOwn = 0x93ba0, kTalkRecHostCopy = 0x15567a8, kTalkRecCloud = 0xae5138, kTalkRecSize = 0x38;
constexpr uint64_t kTalkRecArmed = 0x10;   // u8, set by script callback slot 195 (0x4ae68c), read by conditions 29 / 31 of main+0x34c3060
// talk record + : m_TalkComponentSaveParam (+8 f32 walk-up timer, +0xc u16, +0xe / +0xf / +0x10 / +0x11 u8, +0x12 pad); the story
// skit fields follow from +0x14 (serializer 0x5eb6c0)
constexpr uint64_t kTalkRecParams = 0x8, kTalkRecParamBytes = 0xc;
// ---- co-op stage mode (pkp_coop_stage.cpp): the save and area-load points of Cloud Island's record set (m_saveStage, STGDAT) ----
// The pre-save fixups (R): called by the autosave snapshot 0x5ae428 (game thread) and by the serialize 0x5aa0e0 for every save type
// but 5 (TaskMgr thread), before either copies the save data.
constexpr uint64_t kPreSave = 0x5aa8b8;
// The save request (MGR, req*, mode, flag), game thread: the type-5 CMNDAT saves (menu save, save_now, the pause menu's Save and
// Quit), which 0x5aa0e0 later serializes from live data without the pre-save fixups.
constexpr uint64_t kSaveRequest = 0x241324;
// A stage data load posted (job, &GM+0x18, mode, slot), from the loader 0x241b20 (0x241cf0 / 0x241e14) and the boot load 0x2458c0:
// mode 0 with the entry kind (x1 + kLoadEntryKind, GM+0x24) 1 reads a visited area's STGDAT, which replaces all of m_saveStage, the
// Cloud set included. u8 [x1] is the load's stage.
constexpr uint64_t kLoadJob = 0x5a8748;
constexpr uint64_t kLoadEntryKind = 0xc;
// The post-STGDAT-load fix-up (R), called from stage start 0xb2920 (at 0xb29d4) only when GM+0x24 == 1, before the actors spawn.
constexpr uint64_t kLoadFixup = 0x5af540;
constexpr uint64_t kArrivalEvent = 0x24319c;   // the stage loader's arrival step: w1 = event 0x1084 / 0x1085 before the start 0x2400e0 (#1200)
// ---- the area entry and the trip window (pkp_coop_entry.cpp; modding-docs coop-v2/sync-overhaul RE-Q1-Q2-stage-entry.md) ----
// The trip act step (record): files every trip of a record (only caller 0xbb22c); u32 record + kTripActKind is the record's kind
// (0 offline move, 1 host move, 2 member move, 5 planned trip, ...). It sets GM+0x50 = 1, so the loader reads CMNDAT again.
constexpr uint64_t kTripAct = 0xbcde0;
constexpr uint64_t kTripActKind = 4;
// The stage play start (GM), loader state 0x13 (0x241f00, its one caller): game thread, once per stage entry on every process, after
// the loads and the join sync and before the first contents notice and tick.
constexpr uint64_t kPlayStart = 0xb4240;
// Loader state 0xc's step (GM; its one caller 0x2421c8): game thread, after the CMNDAT read and the join sync, before the stage
// start 0xb2920 (GmSetupSub, state 0xd); no character or world yet.
constexpr uint64_t kStageData = 0xb2874;
// Game state: u32, the entry's load kind (copied from the trip's +0x54 at 0x241968): 1 the own stage file, 2 a visitor (no STGDAT).
constexpr uint64_t kStateLoadKind = 0x24;
// ---- a player's leave and drop, a lost session (pkp_coop_drop.cpp; modding-docs coop-session/LEAVE-DOORS-RE.md, DISCONNECT-RE.md) ----
// The trip filers (main offsets of their entries): 0xbd45c(record, reason, member, flag) files a leave or a send-home, 0xbdc68(record)
// the host's Close the Connection; both file only while the record's u32 phase (game state + kTripRecord) is >= kTripRecordReady.
constexpr uint64_t kFileTrip = 0xbd45c, kCloseTrip = 0xbdc68;
constexpr uint64_t kTripRecord = 0x3bb600;
constexpr uint32_t kTripRecordReady = 5;
// Return addresses into the filers' callers: the pause menu's 0xbd45c call (state 0x10: reason 0 the host disbands, 4 a teammate
// leaves; doors refuse reason 2) and the kick handler 0x5483a0's (RequestRejectMember: reason 1, kind 8 home).
constexpr uint64_t kPauseFileReturn = 0xfba740, kKickFileReturn = 0x54841c;
constexpr uint32_t kTripDisband = 0, kTripLeave = 4;
// kStateAutosaveFlags: a save was asked for now (the autosave starts it at its next step).
constexpr uint32_t kAutosaveAskedNow = 0x4;
// The network manager NM = *(main + kNetManager); NM + kNetQualityTimer: f32 seconds a member's ping has been over 1499 (0x53ca60;
// at 20 s it self-disconnects, reason 0).
constexpr uint64_t kNetManager = 0x3561a20, kNetQualityTimer = 0xb3374;
// NM + kNetPending: u64 the reliable-send queue's count (0x53be50 self-disconnects at more than 511). The self-disconnect's own fields
// (0x5373b8 arms them): NM + kNetCutState u32 (0 armed, 1 leaving, 2 left, -1 idle) and kNetCutReason u32 (0..9); kNetStartFsm u32 the
// online start-up step (the arm needs >= 6); kNetOwnIndex u8 this player's member index (pkp_coop_cutoff.cpp).
constexpr uint64_t kNetPending = 0x28, kNetCutState = 0xb3360, kNetCutReason = 0xb3364, kNetStartFsm = 0xb334c, kNetOwnIndex = 0xb3381;
// NM + kNetHostIndex: u8 the session host's member index, 0..3 (> 3: no host; modding-docs coop/online/SESSION-RE.md 1).
constexpr uint64_t kNetHostIndex = 0xb3380;
// The same step's results: the level (u32; 0 good, 1 and 2 "unstable", 3 the warning before the game's self-disconnect), the signal bars (f32), the worst
// member's loss (10000 minus its received / sent ratio in 1/10000, i32) and ping (ms, i32).
constexpr uint64_t kNetQualityLevel = 0xb336c, kNetQualityBars = 0xb3370, kNetQualityLoss = 0xb3378, kNetQualityPing = 0xb337c;
// Error 3103: KTGL_ONLINE_E_SESSIONP2P_NETWORK_LOST, the result 0x547278 shows when the session's network is gone.
constexpr uint32_t kErrorSessionLost = 0x80401103;

// The party manager PG = *(main + kPartyManager): the creatures following the players. Its lists start at PG + kPartyLists, each
// kPartyListSize bytes (+0 the u16 actor ids, +8 u64 their count): lists 0..kPartySlotLists-1 the creatures each session player
// invited, by the player's session slot (on every process); list kPartyStoryList the story's followers of this process's own
// player (never sent); list kPartyOwnList every follower of this process's own player (0x373f58 returns it).
constexpr uint64_t kPartyManager = 0x35659f8, kPartyLists = 8, kPartyListSize = 0x28;
constexpr uint64_t kPartySlotLists = 4, kPartyStoryList = 9, kPartyOwnList = 10;
// The follow rows: one per character in the player's own save (save root + kFollowRows, index = the character's save index, the
// u32 at its party block +0xc; an index of kFollowRowCount or more reads row 0), byte kFollowRowStory the story's mark of a
// follower. A visiting game reads the host's rows in its mirror (kFollowRowsVisiting), Cloud Island its own copy.
constexpr uint64_t kFollowRows = 0x23c3d0, kFollowRowsVisiting = 0x16fefd8, kFollowRowSize = 0x10, kFollowRowStory = 0xa;
constexpr uint32_t kFollowRowCount = 0x41a;

}  // namespace nxrt::games::pkp::layout
