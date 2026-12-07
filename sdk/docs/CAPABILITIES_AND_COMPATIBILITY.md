# Capabilities, Editable Fields & Compatibility

<!-- sdk-meta-start -->
- **SDK / ModLoader Version:** `0.8.13`
- **Verified Steam Builds (App ID `5275590`):** `27140130`, `27184849`
<!-- sdk-meta-end -->

This is the single, evergreen capability and compatibility reference for the **DirtTown ModLoader SDK**. It is kept synchronized with the current ModLoader version automatically (`python scripts/sync_sdk.py --check`) rather than splitting into per-version guide files.

---

## 1. Capability & Editable-Fields Matrix

Always probe optional capabilities with `dt.has(capability)` before calling them. Every capability below is typed in [`../lua/dt.lua`](../lua/dt.lua). Unverified hooks fail closed cleanly (`dt.has(...) == false`) without blocking mod loading.

| Capability | Access | Scope / Persistence | Rollback on Unload | Verified Builds | Status |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `logging` | Write (log) | Session | N/A | All | Verified |
| `resource_patch`, `toml_patch`, `toml_doc` | Write (in-memory overlay) | Process / restart | Automatic on restart | All (Dynamic Overlay) | Verified |
| `storage`, `mod_config` | Read / Write (per-mod JSON + MODS Gear Config UI) | Persistent (`mod-data/<id>.json`) | Kept on disk | All | Verified |
| `frame_events`, `in_game_ui`, `hud_api`, `ui_widgets`, `site_minimap` | Render / UI (34+ widgets, frameless HUDs, circular textured minimaps, dynamic RGBA32 surfaces) | Session | Panels & toasts cleared | Demo, `27140130`, `27184849` | Verified |
| `tick_events`, `input_api` | Read / Callbacks | Session | Hooks & hotkeys removed | Demo, `27140130` (102), `27184849` (105) | Verified |
| `world_api`, `camera_api`, `map_api` | Read (`height_at`, markers) | Session | Mod markers cleared | Demo, `27140130`, `27184849` | Verified |
| `native_hud_api`, `native_hud_windows` | Read / Visibility / Pos / Extend / Replace | Session | Native HUD restored | Demo (subset), `27140130`, `27184849` (11 slots) | Verified |
| `weather_control` | Read / Write (`temp_c`, `rain_mm_h`, `snow_m_h`, flags) | Session | Native weather restored | `27140130`, `27184849` | Verified |
| `env_control` | Read / Write (`sun_hour`) | Session | Native sky restored | `27140130`, `27184849` | Verified |
| `game_features` | Read / Write (allowlisted flags only) | Session | Original flags restored | Demo, `27140130`, `27184849` | Verified |
| `game_session` | Read-only (`mode`, `local_mutations`, `role`) | Session | N/A | `27140130`, `27184849` | Verified |
| `player_api`, `vehicle_api`, `entity_api` | Read-only snapshots | Session | N/A | `27140130`, `27184849` | Verified |
| `vehicle_tuning` | Write (`range`) | Session (active seat) | Reverted on seat exit / unload | `27140130`, `27184849` | Verified |
| `vehicle_physics` | Write (`engine_torque`, `engine_max_rpm`, `gear_ratio_scale`) | Session (active seat) | Reverted on seat exit / unload | `27140130`, `27184849` | Verified |
| `vehicle_traction` | Write (`rimpull`, `engine_power`) | Session (active seat) | Reverted on seat exit / unload | `27140130`, `27184849` | Verified |
| `vehicle_top_speed` | Write (`top_speed`, 50–150% of stock) | Session (active seat) | Reverted on seat exit / unload | `27184849` (`27140130` fail-closed) | Verified |
| `player_teleport`, `vehicle_teleport` | Action (native clearance-checked relocate) | World state (saveable) | N/A (1-step undo in Trainer) | `27140130`, `27184849` | Verified |
| `player_fly` | Action (`dt.player.set_fly`, Fly / No Clip) | Session (on-foot local) | Restores Jolt body & snaps safe ground | `27184849` (`27140130` fail-closed) | Verified |
| `vehicle_seat` | Action (`dt.vehicle.enter(id, seat?, instant?)`, `dt.vehicle.exit()`, `seats`/`drivable`) | Session (local seat) | N/A | `27184849` (`27140130` fail-closed) | Verified |
| `vehicle_lifecycle`, `vehicle_placement`, `vehicle_spawn_catalog` | Action (`spawn`, `remove`, `spawn_options`) | World state (normal save ownership) | Session return controls | `27140130`, `27184849` | Verified |
| `economy_api` | Read (`balance`, `stats`) / Write (`add`, `spend`, `set_balance`) | World state (`stats` read-only) | N/A | `27140130`, `27184849` | Verified |
| `paint_shop_api` | Additive (up to 2 shared swatches at init) | Session | Truncated on unload | `27140130`, `27184849` | Verified |
| `vehicle_model_paint`, `vehicle_model_paint_profile` | Write (43 stock parts; optional profile save) | Session / Profile | Session clears on restart | `27140130`, `27184849` | Verified |

---

## 2. Explicitly Deferred / Unsupported Surfaces

These areas are intentionally outside the current stable SDK contract until binary verification and save/rollback safety proofs exist:

- **Multiplayer mutations (`dt.net.*`):** All gameplay write APIs require `dt.session().local_mutations == true`.
- **Vehicle hydraulics, brakes, repair, refuel, upright:** No uniform engine layout across stock models yet.
- **Save-affecting terrain sculpting, wetness writes, economy multipliers (`crew_pay`, `respawn_fee`):** Kept out to protect player saves.
- **Disk PNG/JPG GPU textures (`ImTextureID`):** Loading arbitrary image files directly onto D3D11/Vulkan textures is deferred; retained dynamic surfaces (`dt.ui.create_image` + `:blit_heightmap` + `ui.image`), `ui.canvas`, and `ui.pixel_image` cover dynamic maps, radars, and procedural images safely across all builds.

---

## 3. Additive Content Policy

1. **Supported today:**
   - **Paint-shop swatches (`dt.paint.add`):** Up to 2 extra shared swatches registered at init; removing the mod cleanly restores vanilla swatches.
   - **Delivery catalogue stock-class registration (`ship.toml` via `dt.on_toml`):** Registering existing stock classes omitted from the default catalogue (as shown in [`../examples/lua_trainer/`](../examples/lua_trainer/)).
2. **Deferred:** Adding brand-new vehicle/machine classes, attachments/tools, sites/maps, or arbitrary new asset files outside `data.pack` relies on static compiled registries and unverified save deserializers.

---

## 4. Versioned `mod.toml` `[compatibility]` Contract

Every mod manifest should declare its loader bounds, required capabilities, and (informational) tested game builds:

```toml
[mod]
id = "example-mod"
name = "Example Mod"
version = "1.0.0"
author = "YourName"
description = "Short description."
enabled = true
priority = 0

[compatibility]
# Optional semver loader bounds (checked cleanly; absent = legacy warning only)
min_loader_version = "0.8.12"
max_loader_version = "0.9.99"
# Capabilities matching dt.has(...) required for the mod's core purpose
required_capabilities = ["in_game_ui", "ui_widgets"]
# Informational only — never a hard launch blocker when hooks resolve cleanly
tested_game_builds = ["27140130", "27184849"]
```

Design guarantees:
- **Legacy compatibility:** Existing `mod.toml` files without `[compatibility]` continue to load without hard rejection.
- **Capability-first gating:** Always check `dt.has(...)` so mods degrade gracefully on future Steam patches if an optional hook temporarily fails closed.
- **Game-update portability:** Run `modloader_dt.exe --diagnose-build` on new Steam updates; external fail-closed compatibility profiles live under `modloader/compat/<sha256>.json`.
- **Missing resource targets:** In Dynamic Overlay and Archive Mode, a mod targeting a file missing from `data.pack` is skipped for that session while compatible mods still load; `--check-mods` remains strict.
