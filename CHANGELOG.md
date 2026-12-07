# Changelog

Notable changes and fixes for each version are listed here. Changes under **Unreleased** will be moved into a version entry when the next release is published.

## [Unreleased]

### Added

- **Analog Canvas Gauge Primitives (`ui.canvas` v2):**
  - Extended `ui.canvas` (up to 512 commands per call) with smooth vector `"circle"`, `"ring"`, `"arc"` (clockwise degrees from 12 o'clock), `"tri"` (tapered needles/pointers), optional `"clear"` transparent/custom backing command, and `"left"`/`"center"`/`"right"` text alignment.
- **New `Vehicle Dashboard` Mod (`sdk/examples/lua_vehicle_dashboard/`):** Standalone 3-dial analog dashboard cluster featuring a smooth tachometer (RPM ×1000), speedometer with persistent per-vehicle odometer (`km`/`mi`) & engine hours (`mth`), configurable HUD scaling (`0.65x`–`2.00x`), and a circular fuel gauge with simulated burn rate, low-fuel warning, and configurable `Ctrl+R` refueling.
- **Native Vehicle Seat Switching (`vehicle_seat`):**
  - Added `dt.vehicle.enter(id, seat?, instant?)` and `dt.vehicle.exit()` using native driver entry (`Sim::enter_machine` / `Sim::exit_to_walker` for `seat = 0`) and passenger seats (`seat >= 1`) so players switch straight into full drivable control across **all** drivable machines detected via `Sim::can_enter_machine` (verified on Steam build `27184849`). By default (`instant = true`), `dt.vehicle.enter` also triggers Dirt Town's native camera reset flag (`Sim + 0x345E5`) so the camera snaps instantaneously without flying across the map.
  - Added `seats` and `drivable` fields on `dt.vehicle.list()` / `active()` / `get()` snapshots, and fixed `active` vehicle detection when the local walker is seated in another vehicle slot.
- **New `Quick Switch (Tab Vehicles)` Mod (`sdk/examples/lua_quick_switch/`):** Standalone mod letting players press `Tab` / `Shift+Tab` (rebindable via gear-icon settings) to cycle through live drivable vehicles on the map with a subtle bottom-center switch toast.
- **Circular Site Map HUD API (`site_minimap`):**
  - Added native live map texture capture from gameplay frame 1 (auto-building the ESC `site_map` texture cleanly on map entry without requiring opening ESC, plus reading `minimap` from `look_sync_detour`, even when the vanilla minimap is hidden via `dt.hud.set_visible("minimap", false)`), guarded by destructor & `SDL_ReleaseGPUTexture` invalidation hooks.
  - Added `frameless = true` option on HUD `dt.ui.panel(...)` overlays so circular or custom-shaped HUD mods can render with no rectangular warm-paper background or header bar.
  - Added `ui.map_circle(id, opts)`, `dt.map.textures()`, and `dt.map.markers()` with exact Sutherland-Hodgman map-bounds polygon clipping (zero UV edge stretching or lens distortion), configurable transparent/solid out-of-bounds background, outer 360° compass bezel (`N`/`E`/`S`/`W` + radial ticks + heading notch), optional `top_label` clock pill, player chevron, live vehicle dots, and mod waypoints.
- **Game fatal error forwarding in ModLoader:** Non-zero game exits now inspect recent `run.*.log` entries and surface the exact game `fatal:` line directly in ModLoader's console log and final session report.

### Fixed

- Fixed `vehicle_hud` native HUD slot missing on Steam build `27184849` by extending `kFullHudSeat27184849AobPattern` to the unique 94-byte prologue of `0x012C6240`, restoring all `11/11` native HUD slots (`dt.hud.list()` / `dt.hud.set_visible("vehicle_hud", ...)`) and fixing **Hide Vanilla Vehicle Card** in **Vehicle Dashboard**.
- Fixed `ui.selectable` hover/click hit-testing inside `ui.begin_scroll` regions and updated **Trainer** (`sdk/examples/lua_trainer/`) so its **Native Game HUD** slot list refreshes dynamically and reflects live `dt.hud.is_visible(...)` and global `hide_native_hud` state (with instant toggle back to visible).
- Fixed frame-1 auto-built `site_map` rendering black terrain by converting `theme_buf + 0x0c` (`ImU32`) to normalized float RGB `[r, g, b]` in `theme_buf + 0x00..0x08` before calling the native `site_map` rasterizer, matching the ESC callsite.
- Replaced solid filled backing discs in `ui.map_circle` with hollow triangle-strip annulus rings so `Transparent` and `Dark Translucent` out-of-bounds edges no longer bleed warm gold inside the minimap circle.
- Fixed D3D12 `DXGI_ERROR_DEVICE_HUNG` (`0x887A0006`) GPU crash after clicking **Leave site** by invalidating captured map textures inside `minimap_tex_destroy`, `site_map_tex_destroy`, and `SDL_ReleaseGPUTexture` hooks and verifying active map state + live GPU handle slots before `ui.map_circle` submits draw commands.
- **New `Circle Minimap` Mod (`sdk/examples/lua_circle_minimap/`):** Standalone player-ready mod replacing the rectangular minimap with a configurable circular minimap HUD overlay (`MODS` & `ESC -> MODS` gear icon settings with 6 anchors + manual `X/Y` offsets, compass ring, live game clock, and transparent/dark map edges).

## [0.8.12] - 2026-12-07

### Added

- **Steam build `27184849` support & Game-Build Compatibility Layer:** Ported Dynamic Overlay, the native **MODS** panel, pre-launch PE scanning, and all 37 SDK capabilities (including the 105-entry action table) to Steam public build `27184849` (App ID `5275590`) while preserving full support for build `27140130`. Added `--diagnose-build`, `scripts/port_game_build.py`, cross-version AOB/XREF anchor scanning, and fail-closed external `modloader/compat/<sha256>.json` profile support to streamline porting future Steam updates.
- **In-game ESC pause menu MODS & Per-Mod Settings (Gear Icon):** Added a native **MODS** button to the in-game **ESC** pause menu so players can inspect mods, tweak live settings, toggle Auto-Update/Telemetry, or save load-order changes without returning to the main menu. Added the declarative Mod Config SDK API (`mod_config`, `dt.config.register`/`define`/`get`/`set`/`all`/`reset`/`on_change` for `bool`, `int`, `float`, `string`, `choice`, `color`, and `keybind` persisted to `mod-data/<id>.json`) with a native vector gear **config** button on compatible mod cards.
- **Pre-launch Auto-Update & live MODS toggle:** Added automatic pre-launch ModLoader updates (applies verified release updates and relaunches cleanly before starting Dirt Town) and a live **Auto-Update** toggle (plus `stable`/`dev` channel selector in Expert mode) inside the **MODS** panel.
- **Complete native in-game UI widget library (`ui_widgets`, 33+ widgets):** Added framed `ui.begin_tab_view`/`end_tab_view` (with live badges), searchable `ui.combobox`, single-line/multiline `ui.text_box`, retained C++ RGBA32 dynamic images (`dt.ui.create_image` / `dt.ui.get_image` up to `128×128`, `:clear`, `:set_pixel`, `:fill_rect`, `:draw_line`, `:draw_circle`, hillshaded `:blit_heightmap`, and clickable `ui.image` with vector overlays), scrollable `ui.listbox`, `ui.multi_select`, auto-scrolling `ui.combo`, `ui.selectable`, `ui.segmented`, `ui.drag_number`, `ui.input_text`, `ui.keybind`, interactive `ui.table`, `ui.begin_card`/`end_card`, multi-column `ui.begin_columns`/`next_column`/`end_columns`, draggable `ui.slider`/`slider_int`, `ui.tabs`, `ui.presets`, `ui.row`, `ui.badge`, `ui.banner`, `ui.section`, `ui.begin_scroll`/`end_scroll`, `ui.color_swatch`, `ui.color_picker`, `ui.progress`, `ui.tooltip`/`is_hovered`, live `ui.plot_lines`/`plot_bars` charts, interactive 2D `ui.canvas`, procedural `ui.pixel_image`, and `dt.ui.screen_size()`.
- **New gameplay SDK APIs:**
  - **On-foot Fly / No Clip (`player_fly`):** `dt.player.fly()` and `dt.player.set_fly(enabled, opts)` (`2–120 m/s`, `Shift` boost, optional `noclip` Jolt body toggle vs. terrain floor clamp, automatic physics restore and safe ground snap on exit, vehicle entry, or unload).
  - **Vehicle & seated teleport (`vehicle_teleport`):** `dt.vehicle.teleport(id, dest)` plus automatic seated player-with-vehicle relocation in `dt.player.teleport` with native clearance checks.
  - **Live vehicle top-speed tuning (`vehicle_top_speed`):** `dt.vehicle.set(id, "top_speed", value)` (`50–150%` of `stock_top_speed`) on build `27184849` for supported wheel and traction drives via per-step instance-local shadow copies with automatic rollback on seat exit or unload.
  - **Read-only site economy stats (`economy_api`):** `dt.economy.stats()` exposing `balance`, `starting_balance`, `total_sales`, `recovery_paid`, and `net_change`.
- **Rebuilt Dirt Town Trainer `1.0.0`:** Completely rebuilt around the new UI and Mod Config APIs with a framed `TabView` and live status badges, an interactive hillshaded click-to-teleport **Dynamic Site Map** (`:blit_heightmap` + `ui.image`), one-step teleport undo and persistent site waypoint slots with notes, on-foot Fly / No Clip with custom keybind, seated vehicle teleport and "Bring vehicle here", interactive Vehicle Roster table, live speed sparkline and economy bar charts, live top-speed tuning (`50–150%`) and one-click bulk tuning restore, Bandvagn paint support, customizable compact telemetry HUD, and gear-icon settings in **MODS**.
- **Versioned `mod.toml` `[compatibility]` validation & SDK stabilization docs:** Added optional `min_loader_version`, `max_loader_version`, `required_capabilities`, and informational `tested_game_builds` manifest parsing with legacy-safe non-blocking warnings, plus the complete [0.8.12 SDK guide & capability matrix](sdk/docs/SDK_0_8_12.md).

### Changed

- **Seamless Steam game updates:** Validated `data.pack` archives with no pending recovery artifacts now automatically refresh the clean baseline with an `INFO` log message instead of showing nagging *"data.pack differs from accepted baseline"* warnings after official Steam updates.
- Reconciled SDK capability declarations (`sdk/lua/dt.lua`), tuning matrix, and documentation across builds `27140130` and `27184849`.

### Fixed

- Fixed Steam build `27184849` active site string offset and 2D machine relocation target, restoring live map identity, local session detection, player snapshots, economy, weather, model paint, vehicle tuning/delivery, and seated teleport on build `27184849`, with diagnostic warnings in `last.log` if site resolution fails.

## [0.8.11] - 2026-12-06

### Added

- Added the Dirt Town Trainer SDK example. Its local gameplay panel provides player and vehicle readouts, credit controls, weather and sun-time controls, supported vehicle tuning and delivery, model paint, and native HUD controls.
- Added on-foot teleportation to a saved marker, the initial on-foot position, or near a selected vehicle. Vehicle-adjacent requests check up to four candidate positions using the game's ground and collision rules.
- Added the native vehicle delivery catalogue, placement at map coordinates or 6 metres ahead, and return of vehicles created by the Trainer during the current map session. An optional restart setting registers four stock models omitted from the original catalogue.
- Added live tractive force and power tuning for supported drivetrains. The Trainer also saves model-wide settings for 16 machine configurations, applied when the game reads the model configuration after restarting ModLoader.
- Added independent temperature, rain and snow intensity controls, alongside sun-time presets and a slider. Each weather field can be released while retaining the other requested fields.
- Added direct painting for 43 stock parts across six models, with optional storage in the local player profile. The profile is shared across the player's worlds and a site's own color takes precedence on load.
- Added read-only session classification and optional host/client role reporting. Availability of local gameplay changes is shown in the Trainer.
- Added an SDK paint-part catalogue, a [vehicle tuning matrix](sdk/docs/VEHICLE_TUNING_MATRIX.md), and a [0.8.11 SDK guide](sdk/docs/SDK_0_8_11.md). Updated examples cover model painting, weather, and vehicle delivery.

### Fixed

- Fixed startup when a mod targets a resource missing from the current `data.pack`. Dynamic Overlay and Archive Mode report and skip the entire incompatible mod for that session. `--check-mods` remains strict. Archive Mode leaves the archive untouched when no replacements remain and aborts on an invalid archive.
- Fixed native player ownership for newly placed vehicles so supported local saves can restore them. The original multiplayer report remains unverified. [Issue #2](https://github.com/masterknack/DirtTown-ModLoader/issues/2)
- Fixed the Vehicle Delivery example keeping a stale return control after the game reports that a vehicle is unavailable or no longer owned by the mod.
- Fixed Trainer HUD restoration to release only the Trainer's own visibility rules. The game and other mods may still control their own rules.
- Restored individual weather fields when their final override is released and preserved unrelated active overrides.

### Trainer scope

Some planned Trainer features remain unfinished in 0.8.11. Physical wind control, repair, refuelling, in-place vehicle upright, Fly/No Clip, and general multiplayer mod actions await verified game contracts. Bandvagn was absent from the Trainer's Paint tab during testing. Bandvagn painting is deferred to the next version.

## [0.8.10] - 2026-12-05

### Added

- **Player and credits APIs:** Lua mods can read the local player as a walker or the machine currently occupied with `dt.player.current()`. The `dt.economy` API can read, add, spend, or set native credits during local gameplay ticks. Credit changes can persist through normal game saves.
- **Expanded native HUD controls:** added verified slots for the numbered tool belt and Debug dump panel, plus direct visibility controls for the tool belt, balance and debug panel in the World & HUD example. The API Tester can inspect tracked native windows, including the station board and pause menu, and select installed HUD slots to edit. Startup diagnostics identify installed slots and report hook failures by name.
- **Build-gated paint shop extension:** `dt.paint.add` can register up to two custom swatches beneath the game's native palette on Steam build `27140130`. The Workshop Teal SDK example demonstrates this native shop path in local gameplay. This build uses a fixed 24-color palette, so the example does not add a swatch on other builds or where the capability is unavailable.
- **Issue reporting from MODS:** players can prepare a public GitHub issue from the in-game MODS panel. Before submitting, the panel previews the diagnostic data that would be included; the player supplies the issue description and submits it to GitHub.
- **ModLoader updates:** players can check for updates manually or opt into automatic updates from GitHub Releases. Stable is the default update channel. The updater validates the downloaded asset digest and replaces only ModLoader after the game exits, with rollback if replacing either binary fails.

### Fixed

- Fixed the telemetry control when a launch option forces telemetry off. The MODS panel now shows the launch override through **Apply & Restart**, and dismissing **What's New** preserves the saved telemetry consent.
## [0.8.9] - 2026-12-05

### Added

- Ported Dynamic Overlay, ZIP and Lua mods, and the in-game MODS panel to the full Dirt Town Steam release (App ID `5275590`, build `27140130`). The port includes simulation ticks, cursor mode, terrain and camera queries, active map identity, minimap markers, and the native minimap and vehicle HUD slots.
- Added live vehicle and active-seat snapshots with speed and engine RPM. Supported vehicles also expose configured maximum speed and local drive range. The Realistic Vehicle HUD example adds a speedometer and tachometer.
- Added reversible drivetrain tuning for supported vehicles in local sessions. Mods can select a drive range and change engine torque, the RPM limit, and gear ratios used by the wheel-drive solver that feeds Jolt. The Drive Range example shows the effective settings and provides a reset.
- Added native vehicle delivery and placement ahead of the player or at map X/Z coordinates. The Vehicle Delivery example also returns mod-owned vehicles. `dt.entity.*` exposes the shared machine roster with IDs that expire on removal or map unload.
- Added native sampling for 102 game actions on the supported Steam build, including short trigger presses visible to both frame and tick callbacks.
- Added reversible game-feature toggles, weather overrides, and sky controls. On build `27140130` the allowlist includes native HUD visibility, the weather cycle, and precipitation. The map marker example uses the active vehicle position while seated.

### Fixed

- Track Release Health sessions when Sentry crash reporting is enabled.
- Preserve the `TomlDoc` lifetime fix for Lua handles retained after a resource callback.

## [0.8.8] - 2026-12-04

### Added

- **World, Camera, Map/Minimap & Native HUD Lua APIs (`world_api`, `camera_api`, `map_api`, `native_hud_api`):**
  - `dt.world.time()`, `dt.world.weather()`, and live terrain queries via `dt.world.height_at(x, z)` during simulation ticks.
  - `dt.camera.get()` returning `{ pos, dir, fov, yaw, pitch, roll, near, mode }`.
  - `dt.map.current()` returning `{ id, name, resource?, bounds?, loaded }` during active gameplay (`nil` in menus, loading screens, or unsupported builds), plus reserved lifecycle events `map_loaded`, `map_unloading`, and `map_unloaded` with isolated deep-copied context tables.
  - `dt.map.is_open()`, `dt.map.minimap_visible()`, `dt.map.bounds()`, and mod-owned map markers (`dt.map.set_marker`, `dt.map.remove_marker`, `dt.map.clear_markers`) projected onto both the minimap and full site map.
  - Native game HUD overrides via `dt.hud.list()`, `dt.hud.set_visible()`, `dt.hud.is_visible()`, `dt.hud.set_pos()` (accepting `x`/`y` and `offset_x`/`offset_y`), `dt.hud.extend()`, `dt.hud.replace()`, and `dt.hud.clear()` across 6 verified slots (`vehicle_hud`, `mission_note`, `minimap`, `stick_card`, `brief`, `site_map`).
- **Zero-copy native TOML patching (`toml_doc` capability):**
  - Added `dt.on_toml(pattern, function(doc, path) ... end)` and lazy `ctx.text` + `ctx.toml` / `ctx.size` on `dt.on_resource` (`doc:get / set / mul / add / size`) operating in C++ outside the 8 MiB Lua VM heap so multi-megabyte TOML files (including site configuration files of about 4 MiB) patch cleanly without raising global sandbox limits.
  - Added actionable OOM diagnostics (resource path, byte size, 8 MiB VM limit, and `dt.on_toml` / `ctx.toml` hint) and automatic GC recovery when legacy `ctx.text` callbacks hit the VM cap.
- **SDK docs & runnable example:** added `sdk/docs/WORLD_MAP_HUD.md`, `sdk/examples/lua_world_map_hud/`, updated `sdk/lua/dt.lua`, `sdk/docs/LUA_SCRIPTING.md`, and `sdk/DESIGN.md`.

### Fixed

- Allow dotted versioned mod/ZIP names (e.g. `FlowerHillMap-1.1.1`) in CLI `--enable-mod`, `--disable-mod`, `--set-order`, and `--create-profile` while still rejecting `..` and trailing dots.

## [0.8.7] - 2026-12-03

### Added

- **Redesigned native in-game MODS panel (`src/hook/ui_panel.cpp`):** warm-paper palette matching Dirt Town's Settings UI with high-contrast dark ink and a new **`[ ] Expert`** mode toggle:
  - **Default Player Mode:** clutter-free mod list with display names, author/description, clear status indicators (`Active`, `Off`, `Pending restart`, `Problem`), one-click `[x] enabled` / `[ ] disabled` switches, prominent `Apply & Restart`, profile selector (when profiles exist), `telemetry: on/off`, and a one-click `issues (inspect)` shortcut whenever errors occur.
  - **Expert Mode (`[x] Expert`):** reveals the **Diagnostics** tab, `Save` / `Reset` / `Mode: Dynamic|Archive` / `Enable All` / `Disable All` / `Debug: on|off` controls, priority ranks (`#1`, `Up`/`Down`), internal `[mod-id]` tags, expandable `Files / Scripts` lists, conflict details, and full warm-paper resource/Lua diagnostics.
- **Native in-game Welcome / What's New & Opt-In Telemetry modal (`src/hook/ui_panel.cpp`, `src/loader/onboarding.py`):** displays concise version highlights in Dirt Town's Main Menu and lets players opt into anonymous Sentry crash reporting (strictly off by default until confirmed; optional checkbox pre-checked and clearly labeled optional; live `telemetry: on / off` toggle synced immediately via `onboarding-choice.<PID>.tsv` with zero restart required).
- **Privacy-scrubbed, quota-friendly Sentry telemetry (`src/loader/telemetry.py`):** Release Health sessions (`auto_session_tracking=True`), `traces_sample_rate=0.0` (no transaction quota burn), zero-cost local breadcrumbs attached only on real crashes, capped deduplicated `[dt_hook]` error reporting (max 5/session; player Lua mod errors excluded), strict PII/hostname/path scrubbing (`data_collection={"user_info": False}`), opt-out via `--no-telemetry` / `DT_NO_TELEMETRY=1` / `crash_reporting = false`, and `DT_SENTRY_DSN` env override.
- **Direct `.zip` mod loading from `mods/`:** players can drop `MyMod.zip` straight into `mods/` without extracting; works seamlessly in both Archive Mode and Dynamic Overlay Mode (via verified staging under `modloader/.runtime/zip-mods/` and `@zip/` containment + SHA-256 checks in `dt_hook.dll`), with full support for `--check-mods`, `--enable-mod`/`--disable-mod`, `--set-order`, profiles, and the in-game **MODS** panel.
- **Data-driven preflight TOML validation (`src/loader/toml_validator.py`):** compares mod `.toml` overrides against their vanilla counterparts in `data.pack`, blocking syntax errors, non-finite floats (`NaN`/`Inf`), and type mismatches before launch, and warning with `did you mean ...?` typo suggestions for unknown keys in overrides and `mod.toml`.
- **Sandboxed per-mod persistent storage (`storage` capability):** `dt.storage.get`, `dt.storage.set`, `dt.storage.delete`, `dt.storage.clear`, and `dt.storage.save` writing isolated atomic JSON files under `modloader/mod-data/<mod_id>.json` (64 KiB cap, max depth 8, debounced 0.5s auto-save + clean shutdown flush).
- **Custom cross-mod Event Bus:** `dt.events.emit(name, payload)` and custom event subscriptions on `dt.events.on(name, fn)` with deep-copied JSON-safe payload isolation per listener, reserved lifecycle-event protection, and recursion depth cap (8).
- **Simple HUD API (`hud_api` capability) & Opt-in Mod Toolbar:** resolution-adaptive screen anchoring (`anchor = "top_left"|"top_center"|"top_right"|"bottom_left"|"bottom_center"|"bottom_right"`, `offset_x`, `offset_y`), native warm-paper toast notifications (`dt.notify(msg, kind, duration)` / `dt.ui.notify(...)`), and an opt-in bottom-center Mod Toolbar (hidden when empty) via `toolbar = true | "LABEL" | { label = "LABEL" }` or standalone `dt.ui.toolbar_button` / `dt.ui.remove_toolbar_button`.
- **Security & privacy documentation:** added [SECURITY.md](SECURITY.md) (vulnerability disclosure policy and security model) and documented privacy/telemetry and direct `.zip` mods in [README.md](README.md); updated `sdk/` guides, LuaLS stubs (`sdk/lua/dt.lua`), and `lua_ui_panel` example.

### Fixed

- Fixed `auto_cursor = true` panels that start open (`open = true`) not unlocking the mouse cursor immediately upon entering gameplay (`Loading -> Gameplay` / `GameEnter`).
- Fixed GitHub Actions CI (`ci-release.yml`) to install `requirements-build.txt` before running the Python test suite.

## [0.8.6] - 2026-12-03

### Added

- Added fail-closed fixed-timestep simulation tick hook (`tick_events` capability) on `Sim::step` (`0x00BA9A70`, cross-checked via gameplay callsite AOB + RIP-relative `g_sim_dt` decoding) and Lua 5.4 `dt.events.on_tick(fn)` receiving `(dt_seconds, tick)` strictly during live gameplay ticks, with a 250k instruction cap and 3-error automatic circuit breaker.
- Added fail-closed native input action hook (`input_api` capability) evaluating all 84 `ActionDesc` bindings (`bindings.toml`, `key_layouts.toml`, `pad_layouts.toml`) across keyboard, mouse, gamepad, and dual-stick/wheel inputs, exposing `dt.input.is_down(action)`, `dt.input.just_pressed(action)`, `dt.input.axis(action)`, and `dt.input.is_captured()` with automatic menu/ImGui muting and dual frame/tick rising-edge latching.
- Added fail-closed in-game UI cursor mode (**`Ctrl+F12`**) by hooking Dirt Town's `SDL_GetWindowFlags` focus check at the relative-mouse gate (`0x002702F3` / `0x002674E0`), allowing players to unlock the Windows mouse cursor and click/drag Lua UI panels directly during live gameplay without pausing via `Esc`, plus Lua API helpers `dt.ui.is_cursor_mode()` and `dt.ui.set_cursor_mode(bool)` (auto-resets on menu entry, window focus loss, `Esc`, or `Ctrl+F11` hide).
- Added per-panel toggle hotkeys (`hotkey = "F9"`, `"Ctrl+Shift+M"`, etc.), context scoping (`show_in = "gameplay" | "menu" | "loading" | "all"`, defaulting to `"gameplay"` so Main Menu and loading screens stay uncluttered), and optional `auto_cursor = true` in `dt.ui.panel(...)` options: pressing a panel's hotkey reopens panels previously closed with `X` during gameplay (and restores global UI visibility if hidden), while `auto_cursor = true` automatically unlocks the mouse cursor on open and locks it back when closed via hotkey or `X` (once no other `auto_cursor` panel remains open). Assigned hotkeys are also displayed in **MODS → Diagnostics**.
- Added game lifecycle events (`dt.events.on` for `loading_enter`, `loading_exit`, `menu_enter`, `game_enter`, `pause_enter`, `pause_exit`, `state_change`, `focus_lost`, `focus_gained`; `dt.events.state()`; `frame.state` / `frame.focused`), real-time and simulation-time timers/clocks (`dt.events.after`, `dt.events.every`, `dt.time.now`, `dt.time.sim`), standalone headless hotkeys (`dt.input.on_hotkey`, `dt.input.off_hotkey`), and mod-isolated handle unsubscription (`dt.events.off(id)`).
- Extended `src/loader/pe_scan.py` pre-launch AOB probing with `tick_events_supported`, `input_api_supported`, and `cursor_mode_supported` detection.
- Added `sdk/docs/TICK_AND_INPUT.md`, updated `sdk/docs/IN_GAME_UI.md` and `sdk/lua/dt.lua` LuaLS stubs, and added the `sdk/examples/lua_tick_input/` example mod.

### Fixed

- Fixed Lua UI panel rapid flickering and dropped mouse clicks at high framerates (>200 FPS): replaced the `delta < 0.001s` frame-skip guard in `imgui_render_detour` with exact `ImGuiContext::FrameCount` deduplication so real high-FPS frames are never skipped.
- Fixed spurious repeated `on_tick` rising edges (`dt.input.just_pressed`) when holding a key across frames or exiting a menu: removed redundant per-frame input clearing on `ui_is_imgui_capturing_input()` in `sim_input_on_frame_begin` and added a `!was_captured` transition guard in `script_host_update_input_state`.
- Throttled displayed telemetry text refresh in `sdk/examples/lua_ui_panel` to 5 Hz (0.2s) for readable numbers while keeping controls instantly responsive.

## [0.8.5] - 2026-12-03

### Added

- Added PE64 `.text` AOB byte-pattern scanning (fail-closed unless exactly 1 unique match) for `resource_open`, `ImGui::Render()`, and `ImGui::GetIO()`, plus PE64 Import Address Table (IAT) `malloc`/`free` resolution in `dt_hook.dll` (`src/hook/scanner.cpp`) and in the single-pass Python pre-launch probe (`src/loader/pe_scan.py`).
- Added an in-game Dear ImGui frame hook on `ImGui::Render()` so Lua mods can run once per rendered frame in both menus and gameplay.
- Added Lua 5.4 `dt.events.on_frame(fn)` (`frame_events` capability) and native-styled `dt.ui.panel(id, title, draw_fn, opts)` (`in_game_ui` capability) with `ui.header`, `ui.text`, `ui.button`, `ui.checkbox`, `ui.slider`, `ui.progress`, `ui.separator`, `ui.same_line`, `ui.spacer`, per-frame instruction limits (250k), and a 3-error automatic circuit breaker.
- Added **`Ctrl+F11`** hotkey, a **lua ui: on / off** toggle, per-panel reopen/toggle buttons, and live **Lua Errors** cards inside **MODS → Diagnostics**.
- Added live unified hook & Lua CLI log streaming (`modloader/.runtime/lua-log.<PID>.tsv`) so `dt.log`, `dt.warn`, `dt.error`, Lua runtime errors, vanilla `data.pack` Lua patches, and `dt_hook` warnings/errors appear in real time in the ModLoader console (`[lua:<mod_id>]`, `[lua]`, `[dt_hook]`) with per-mod rate limiting (32-message burst, 10/s refill, 512 KiB session cap), single-writer log files, and automatic preservation of `last.log` / `mod-report-latest.json` on warnings or errors.
- Added Windows Job Object process binding (`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`) and a `SetConsoleCtrlHandler` console-close guard so closing the ModLoader CLI window (`X`, `Ctrl+C`, logoff/shutdown, or process kill) automatically shuts down Dirt Town (`WM_CLOSE` with `TerminateProcess` fallback) and completes archive/runtime cleanup before exiting.
- Added build compatibility reporting (`verified-hash`, `aob-scan`, or `unsupported`) to `--status`.
- Added in-game UI guide (`sdk/docs/IN_GAME_UI.md`), updated LuaLS type stubs (`sdk/lua/dt.lua`), and added a runnable telemetry/UI panel example (`sdk/examples/lua_ui_panel/`).

### Changed

- Optimized the per-frame Lua render bridge (`src/hook/script_host.cpp`, `src/hook/ui_panel.cpp`): pre-allocated reusable `dt.mod`, `frame`, and `ui` Lua tables (zero per-frame table allocations), replaced hot-path mutex checks with lock-free atomics, and skipped `Ctrl+F11` polling when no Lua panels exist.
- Switched `frame.dt` measurement to high-resolution `QueryPerformanceCounter` while filtering secondary/offscreen ImGui contexts and duplicate sub-millisecond render passes for accurate in-gameplay FPS and timers.
- Tuned Lua panel layout and contrast for Dirt Town's light paper theme: fixed panel width clamping (respecting configured `width`), switched default/status text to high-contrast dark ink, matched the **Lua UI Panels** Diagnostics card to warm paper for legible button contrast, and added missing boundary `Dummy()` after `SetCursorScreenPos`.
- Ignored standard root-level documentation and license files (`README.md`, `README.txt`, `LICENSE`, `LICENSE.txt`, `LICENSE.md`, `CHANGELOG.md`) inside mod folders and `--install-mod` ZIP archives so SDK examples and community mod packages work without deleting their README/LICENSE files.

## [0.8.4] - 2026-12-02

### Added

- Embedded **Lua 5.4.7** statically inside `dt_hook.dll` (MIT license, zero extra runtime DLL dependencies) with a strict sandbox: blocks `io`, `os`, `package`, `debug`, `dofile`, `loadfile`, `load`, and binary bytecode chunks, enforces an 8 MiB VM memory cap and a 2,000,000-instruction per-call limit, and isolates per-mod errors.
- Added Lua resource patching (`mods/<ModName>/scripts/*.lua`) in Dynamic Overlay mode via `dt.on_resource(pattern, fn)` (exact paths and `*`/`?` wildcards) with deterministic load-order chaining (lowest priority runs first, `#1` runs last and wins).
- Added comment-preserving TOML patching helpers (`dt.toml.get`, `dt.toml.set`, `dt.toml.mul`, `dt.toml.add`) supporting scalars and flat arrays (colors/vectors), capability probing (`dt.has`), and mod-attributed logging (`dt.log`, `dt.warn`, `dt.error`).
- Added Python loader discovery, UTF-8/size validation, SHA-256 TOCTOU hashing, `--install-mod` ZIP support, `--check-mods` script counts, and manifest `SCRIPT` / `CATALOG_SCRIPT` rows (working both with the native menu and with `--no-native-menu`).
- Added modding guides (`sdk/docs/RESOURCE_MODS.md`, `sdk/docs/LUA_SCRIPTING.md`), SDK architecture specification (`sdk/DESIGN.md`), starter templates (`sdk/templates/mod.toml`, `sdk/templates/init.lua`), LuaLS type stubs (`sdk/lua/dt.lua`), and a working Lua TOML patch example (`sdk/examples/lua_patch/`), packaged across `DirtTown-ModLoader-SDK-vX.Y.Z.zip` (without examples) and `DirtTown-ModLoader-SDK-Examples-vX.Y.Z.zip` (with examples).

### Changed

- Displayed live Lua script counts and expandable script lists on mod cards in the in-game **Load Order** tab, plus live script and patch counts in **Diagnostics**.
- Included `LUA-LICENSE.txt` in Windows x64 release packages and updated `scripts/verify_release.py` to validate `release-win64`, `sdk`, and `sdk-examples` contents.

## [0.8.3] - 2026-12-02

### Added

- Added debug mode (`debug = false` by default in `modloader/config.toml`, `--debug` CLI flag, and a **debug: on / off** toggle in the in-game Diagnostics tab). Normal sessions write to a transient `modloader/last.log` and remove it on clean exit with no warnings or errors; enabling debug mode preserves rotated logs under `modloader/logs/` and automatically saves `modloader/reports/mod-report-latest.json`.
- Added unified build profiles in `scripts/build.ps1` (`-Profile dev`, `-Profile release-win64`, `-Profile sdk`, and `-Profile sdk-examples`), producing lean Windows x64 player packages (`DirtTown-ModLoader-vX.Y.Z-win64.zip`) plus separate Modding SDK archives without examples (`DirtTown-ModLoader-SDK-vX.Y.Z.zip`) and with examples (`DirtTown-ModLoader-SDK-Examples-vX.Y.Z.zip`).
- Added initial `sdk/` directory with mod manifest template (`sdk/templates/mod.toml`), documentation (`sdk/README.md`), and a minimal resource-override example (`sdk/examples/basic_override/`), plus internal hook scaffolding (`src/hook/script_host.hpp`) for upcoming Lua 5.4 scripting support.

### Changed

- Renamed the native x64 hook DLL from `dirt_town_mod_overlay.dll` to `dt_hook.dll`.
- Consolidated user configuration into `modloader/config.toml` (`[modloader]` table), automatically migrating legacy `modloader/load-order.toml` files on first launch or save.
- Moved all transient IPC and session files (`active-mods.tsv`, `hook-status.<PID>.tsv`, `resource-api.<PID>.tsv`, `pending-config.<PID>.tsv`, `session.json`) into a hidden `modloader/.runtime/` folder that is removed on clean exit, moved `game-archive.json` to hidden `modloader/.state.json`, and removed `modloader.lock` upon lock release.
- Refactored the codebase into modular Python (`src/loader/`) and C++20 (`src/hook/`) packages and organized tests under `tests/python/` and `tests/cpp/`.
- Polished in-game panel copy, footer sizing, singular/plural formatting, and English documentation.

## [0.8.2] - 2026-12-02

### Added

- Rebuilt the in-game native **MODS** panel with two sub-tabs: **Load Order** (enable/disable mods, **enable all** / **disable all**, move priority **up** / **down**, expandable per-mod **files** list, live active/overridden and conflict-winner previews, compact **profile** switcher button, and **mode: dynamic / archive** toggle) and **Diagnostics** (the live resource read, event, and parser-error view). Shows a **`mods*`** indicator on the main menu button while unsaved edits exist.
- Added central load-order configuration at `modloader/load-order.toml` (ordered highest priority first, overriding `enabled` and `priority` defaults from individual `mod.toml` files and persisting optional `overlay_mode` and `active_profile`).
- Added **Save** and **Apply & Restart** in the in-game **MODS** panel with native clean exit, session/PID-bound `pending-config.<PID>.tsv` handoff, automatic relaunch across archive and dynamic overlay modes, and automatic rollback of `modloader/load-order.toml` if relaunch validation fails.
- Added `--install-mod FILE.zip` to safely validate and extract mod ZIP packages into `mods/` and `--set-order MOD ...` to set priority order in `modloader/load-order.toml` from the command line.
- Added inactive-mod pre-validation (`CATALOG_ERROR`) so broken disabled mods (unknown resources, symlinks, or TOML syntax errors) are flagged in red in both the in-game **MODS** panel and `--check-mods` and cannot be accidentally enabled from the UI.
- Added optional `name`, `version`, `author`, and `description` metadata fields in `mod.toml` (`CATALOG_META`), displayed on mod cards in the in-game panel and in `--check-mods`.
- Added automatic Dynamic Overlay selection when the hook DLL and verified game build are present (with safe automatic fallback to Archive Mode and explicit `--archive-mode` / `--dynamic-overlay` CLI overrides).
- Added ANSI syntax-highlighted CLI console output with Windows Virtual Terminal support, `--no-color`, and `NO_COLOR` / `FORCE_COLOR` handling while keeping `modloader/logs/*.log` plain text.
- Extended `--mod-report` (`mod-report-latest.json`) with the session's full `load_order`, `conflicts`, `load_order_source`, and `profile`.
- Extended the session manifest to V6 (`DIRTTOWN_MODS_V6`) with full mod catalog, metadata, validation errors, and available profile declarations while keeping V3–V5 compatibility.

### Changed

- Reused the verified `data.pack` stamp across consecutive Dynamic Overlay restarts during **Apply & Restart**, skipping redundant full archive decompression when `data.pack` has not changed.
- Updated `--check-mods` to display `#1`, `#2`, ... priority ranks, configuration source (`modloader/load-order.toml` vs `mod.toml`), mod metadata, and validation warnings for inactive mods.
- Stopped tracking local `tools/` assets in the repository and updated release bundle checks accordingly.

## [0.8.1] - 2026-12-02

### Added

- Moved the in-game mod list into Dirt Town's native Dear ImGui **MODS** menu (styled like the game's Settings panel, removing the separate floating Win32 GDI badge and popup window). Enabled by default on the verified game build with fail-closed UI signature checks, safe fallback on unsupported builds, and `--no-native-menu` opt-out (`--native-menu` remains accepted).
- Added `--dynamic-overlay` to override exact manifest-listed resource paths directly from `mods/` at resource-open time using the game's allocator (`GameByteString` inline and heap forms) without modifying or repacking `data.pack`, with SHA-256 re-verification and automatic `FALLBACK/PACK_FALLBACK` to `data.pack` when a source changes or cannot be applied.
- Added a narrow parser diagnostic hook on the Universal CRT formatted-output path that captures `fatal:` messages naming an exact tracked mod resource and links them to that resource and owning mod.
- Added `--mod-report [PATH]` to combine archive verification, hook handshake, per-resource read counts, runtime events, parser diagnostics, and native-menu press counts into `modloader/reports/mod-report-latest.json` (plus an optional copy path); a final report is automatically saved after normal sessions.
- Added `--enable-mod NAME` and `--disable-mod NAME` to toggle mods in `mod.toml` while preserving other fields and comments.
- Added `--create-profile NAME --mods ...` to create named profiles directly from installed mod folders.
- Extended the session manifest to V4/V5 (`MODE`, dynamic source paths, `NATIVE_MENU`) and the local resource status API to V2/V3/V4 (`PARSER_HOOK`, `PARSER_ERROR`, `MODE`, bounded `EVENT` history with sequence/elapsed time/`EVENTS_DROPPED`, and `NATIVE_MENU` availability/press counts), while keeping Python readers compatible with V1–V3 status files and V3–V5 manifests.
- Added status filtering (`All`, `Errors`, `Not used`, `Read OK`) and native scrolling to the in-game **MODS** panel, displaying the latest matching runtime event on each resource row.

### Changed

- Removed the separate Win32 GDI overlay window and `GDI32.dll` dependency; `dirt_town_mod_overlay.dll` now statically links MinGW runtimes and imports only `bcrypt.dll`, `KERNEL32.dll`, `msvcrt.dll`, and `USER32.dll`.
- Reduced redundant `data.pack` SHA-256 hashing during archive launch and `--dynamic-overlay` startup by reusing the initial archive fingerprint with `stat()` stamp checks before Steam starts.
- Shared the DIGP XOR key and translation tables between `pack_digp.py` and `unpack_digp.py`, and cached `kernel32` `WinDLL` bindings in `monitor.py`.

### Fixed

- Fixed an in-process race where the DLL UI timer could read back `resource-api.<PID>.tsv` from disk and overwrite newer live in-memory resource counts; the native panel now snapshots live state directly from memory under `g_state_mutex`.
- Fixed atomic load/store ordering between `HOOK_CALLS` and `MOD_RESOURCE_CALLS` in the DLL status writer so `MOD_RESOURCE_CALLS` can never be published ahead of `HOOK_CALLS`.
- Fixed 32-bit PID parsing in the C++ status validator to accept Windows PIDs above `1,000,000`.
- Fixed 64-bit `HMODULE` truncation after `LoadLibraryW` injection in `hook_bridge.py` by confirming the loaded module handle via `EnumProcessModules`.
- Injected the source version into the C++ hook DLL at compile time (`-DMODLOADER_VERSION_RAW`) from `scripts/build-release.ps1` so handshake versions stay synchronized with `modloader.py` and `hook_bridge.py`.

### Tests and release checks

- Added Python regression tests to GitHub Actions before building or publishing releases (80 unit tests covering dynamic overlays, fallback/source mutation, native menu manifests/status, parser diagnostics, unified reports, 64-bit module injection, and release verification).
- Added a native C++ test harness (`tests/parser_capture_test.cpp`) executed during builds to test parser capture, `GameByteString` allocator transitions, live UI snapshots/filters, PID > 1,000,000 parsing, and V3/V4 status validation.
- Added `objdump` import verification in `scripts/build-release.ps1`, a `modloader_dt.exe --help` smoke check, and automated release ZIP / SHA-256 validation (`scripts/verify_release.py`).

### Licensing

- Added the MIT license (`LICENSE`) for original project files and included both `LICENSE` and `MINHOOK-LICENSE.txt` in release packages.

## [0.8.0] - 2026-11-30

### Added

- Added `--check-mods` to preview active mods, effective overrides, conflicts, and winners without building an archive.
- Added `--status` to report game-process, archive-fingerprint, session, and recovery status.
- Added `--runtime-status` to query the live, per-resource API while the game is running.
- Added hash-based `data.pack` change warnings and `--accept-game-update` to accept a validated archive as the new baseline.
- Added named mod profiles selected with `--profile` and listed with `--list-profiles`.
- Added `--create-mod` to scaffold a mod by copying a selected resource from `data.pack` and writing a default manifest.
- Added post-activation verification of the active `data.pack` hash and decoded hash of every winning override before Steam starts.
- Added an in-process hook on the game's shared DIGP resource-open function, with per-file `NOT_ACCESSED`, `READ_OK`, `READ_ERROR`, and mixed-attempt states.
- Added in-game tracking for every enabled mod selected by the current profile, including BetterDozer, BetterTruck, and mods with no winning replacements.
- Added a session-, PID-, archive-, and executable-bound `resource-api.<PID>.tsv` status API and per-mod aggregate outcomes.
- Added **Ctrl+F10** as a shortcut for opening and closing the in-game mod list.
- Added optional stable `id` values in `mod.toml`, session IDs, exact decoded-resource SHA-256 hashes, and PID-bound hook-ready acknowledgements.
- Added vendored MinHook 1.3.4 sources and license for the x64 resource hook.
- Corrected process-handle access rights used to read a game's exit code.

### Documentation

- Documented mod previews, status and recovery, archive change warnings, profiles, and starter mod creation.
- Reorganized the README around the description, features, requirements, installation, mod setup, recovery, and archive tools.
- Documented archive verification, live resource API results, executable compatibility checks, and the limits of read-level evidence.
- Added a release checklist and documented GitHub Actions builds and tag-based releases.

### Build and release

- Added a shared Windows build script for the executable and hook DLL.
- Added GitHub Actions syntax checks and automatic ZIP, checksum, and GitHub Release publishing from matching version tags.

### Notes

- The in-game overlay and live resource API require the included 64-bit hook DLL. If injection is unavailable, ModLoader still starts the game with the verified archive.
- The mod list is a native Windows overlay above the game window, not a control inserted into the game's own menus.
- The resource hook is enabled only for the known executable SHA-256 and fails closed on other builds.
- `READ_OK` confirms the game returned the resource stream; parser-level errors after that call and gameplay effects are outside this API's current coverage.
- The DLL attaches after process creation, so reads before injection and lazy reads not yet requested can remain `NOT_ACCESSED`.

## [0.7.2] - 2026-11-29

### Changed

- Documented that mods can replace any existing `data.pack` resource, including binary files, by keeping the exact archive path.
- Clarified that replacement bytes are copied as-is, the original compression mode is preserved, and mods cannot add archive entries.
- Updated the source version and build instructions to `0.7.2`.

### Notes

- Documentation and versioning release; runtime behavior did not change.

## [0.7.1]

### Fixed

- Kept the original archive and recovery state when a Steam launch request had begun but the loader could not safely confirm startup or shutdown.
- Created missing output directories while packing.

### Changed

- Increased the default Steam startup wait to 60 seconds.
- Waited briefly for game child processes to become visible after a launcher exits.

## [0.7.0]

### Fixed

- Refused to pack while the game was running or its state could not be confirmed, with another check immediately before replacing `data.pack`.
- Kept the modded archive in place when the monitor could not confirm that tracked game processes had exited.
- Required `enabled` in a mod manifest to be a TOML Boolean and checked TOML extensions without regard to letter case.

### Changed

- Packed directly from `data/`, avoiding a temporary ZIP and excluding `data/data.pack` from the input.
- Streamed archive validation and extraction to reduce memory use.
