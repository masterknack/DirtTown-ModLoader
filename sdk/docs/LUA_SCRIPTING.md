# Lua 5.4 Scripting Guide (`v0.8.4+`)

Starting with **v0.8.4**, `dt_hook.dll` embeds a sandboxed **Lua 5.4.7** runtime. Lua scripts let you patch game TOML and text resources dynamically at load time instead of replacing entire files.

## 1. Why Use Lua Scripts?

| Approach | Full File Override | Lua Script Patch (`scripts/*.lua`) |
| :--- | :--- | :--- |
| **Best for** | Meshes (`.mesh`), textures (`.png`), audio (`.wav`), full rewrites | Parameter tuning, color swaps, multi-mod tweaks on shared `.toml` files |
| **Two mods editing `machines/dozer.toml`** | Conflict — only `#1` wins; lower mod's edits are discarded | Conflict-free — both patches chain in load order (`#N` → `#1`) |
| **Game updates changing unrelated fields** | Full file can go stale | Only the fields you touch are modified; all other fields stay vanilla |
| **Requires Dynamic Overlay?** | Works in Dynamic Overlay and Archive Mode | **Dynamic Overlay only** (requires `dt_hook.dll` on a supported build) |

You can also **combine both** in one mod: for example, replace `machines/dozer.mesh` via a file override and patch `machines/dozer.toml` via `scripts/init.lua`.

## 2. Folder Layout

Place one or more `.lua` files under `scripts/` inside your mod folder:

```text
mods/
  MyLuaMod/
    mod.toml
    scripts/
      init.lua
```

- All `.lua` files under `scripts/` (sorted lexicographically) are discovered automatically.
- Scripts must be valid UTF-8 text files (binary Lua bytecode chunks are rejected).
- Scripts are SHA-256 hashed before Steam starts and re-verified inside `dt_hook.dll`.

Copy [`../templates/mod.toml`](../templates/mod.toml) and [`../templates/init.lua`](../templates/init.lua) to start a new script mod quickly.

## 3. Execution Order & Chaining

1. When the game starts in Dynamic Overlay mode, ModLoader loads scripts from **lowest priority to highest priority** (`#N` first, `#1` last).
2. When the game opens a resource (either from `data.pack` or from a higher-priority file override in `mods/`), every matching `dt.on_resource` callback runs in that same order.
3. Each callback receives the latest `ctx.text` produced by previous callbacks and returns either:
   - a **new `string`** to update the resource, or
   - **`nil`** to leave the resource unchanged.
4. Because `#1` runs last, it always has final say if two scripts edit the exact same key.

## 4. Core Lua API Reference (`v0.8.4+`)

> For additional APIs introduced in later milestones, see [`IN_GAME_UI.md`](IN_GAME_UI.md) (`dt.ui.*`, `dt.events.on_frame`, anchored HUDs, `dt.notify()`, opt-in Mod Toolbar) and [`TICK_AND_INPUT.md`](TICK_AND_INPUT.md) (`dt.events.on_tick`, `dt.input.*`, lifecycle events, timers, Custom Event Bus `dt.events.emit`, and `dt.storage.*`).

### Metadata & Capabilities

- `dt.api_version` (`string`) — ModLoader script API version (e.g. `"0.8.7"`).
- `dt.overlay_mode` (`"DYNAMIC" | "ARCHIVE"`) — Active launch mode.
- `dt.mod` (`{ id: string, name: string }`) — Metadata of the currently executing mod.
- `dt.has(capability) -> boolean` — Probe optional SDK capabilities before calling them.
  - Available in `v0.8.8`: `"logging"`, `"resource_patch"`, `"toml_patch"`, `"toml_doc"`, `"storage"`, `"frame_events"`, `"in_game_ui"`, `"hud_api"`, `"tick_events"`, `"input_api"`, `"world_api"`, `"camera_api"`, `"map_api"`, `"native_hud_api"`.

### Logging

- `dt.log(message)` — Streams `[lua:<mod_id>] <message>` at `INFO` level live to the ModLoader CLI console and session log.
- `dt.warn(message)` — Streams at `WARN` level (and preserves `modloader/last.log` on exit).
- `dt.error(message)` — Streams at `ERROR` level (and preserves `modloader/last.log` on exit).

Per-mod log output is rate-limited (32-message burst, 10 messages/sec refill, 512 KiB session cap) so accidental logging inside `dt.events.on_frame` cannot flood the console or disk. Run `.\modloader_dt.exe --debug` to keep rotated logs in `modloader/logs/`.

### Resource Hooks

```lua
dt.on_resource(pattern, function(ctx)
    -- ctx.path     : normalized resource path (e.g. "machines/truck.toml")
    -- ctx.text     : resource contents loaded lazily into Lua memory on access
    -- ctx.size     : current byte size
    -- ctx.toml     : zero-copy native TOML document handle (works on >4 MiB files)
    -- ctx.mod_id   : your mod ID
    -- ctx.mod_name : your mod folder name
    return updated_text -- or mutate ctx.toml and return nil
end)
```

For large TOML files (such as `sites/flower_hill/flower_hill.toml`, ~4.3 MB), use **`dt.on_toml`** (or `ctx.toml` inside `dt.on_resource` without reading `ctx.text`). Both edit the TOML document natively in C++ outside the 8 MiB Lua VM heap:

```lua
if dt.has("toml_doc") then
    dt.on_toml("sites/flower_hill/flower_hill.toml", function(doc, path)
        doc:set("minimap", true)
    end)
end
```

`DtTomlDoc` methods: `doc:get(key)`, `doc:set(key, value)`, `doc:mul(key, factor)`, `doc:add(key, delta)`, and `doc:size()`. Mutating methods return `doc` for chaining (`doc:set("a", 1):mul("b", 1.5)`). The handle is valid only inside its callback.

`pattern` is case-insensitive and supports:
- Exact paths: `"machines/truck.toml"`
- Wildcards: `*` (any sequence of characters) and `?` (single character), e.g. `"machines/*.toml"`.

### Comment-Preserving TOML Helpers (`dt.toml`)

All `dt.toml.*` helpers preserve existing comments, blank lines, and unrelated keys. Keys can be top-level (`"mass"`) or dotted `[section].key` paths (`"drive.engine_torque"`, `"body.color"`):

| Function | Description | Example |
| :--- | :--- | :--- |
| `dt.toml.get(text, key)` | Returns scalar (`number`, `boolean`, `string`), flat array (`table`), or `nil` | `local s = dt.toml.get(ctx.text, "drive.max_speed")` |
| `dt.toml.set(text, key, value)` | Sets scalar or flat array (`{ 0.1, 0.7, 0.95 }`); inserts key/section if missing | `text = dt.toml.set(text, "body.color", { 0.14, 0.48, 0.90 })` |
| `dt.toml.mul(text, key, factor)` | Multiplies an existing numeric value; returns `text` unchanged if missing | `text = dt.toml.mul(text, "drive.engine_torque", 1.35)` |
| `dt.toml.add(text, key, delta)` | Adds `delta` to an existing numeric value; returns `text` unchanged if missing | `text = dt.toml.add(text, "drive.max_speed", 5)` |

## 5. Practical Recipes

### Recipe A: Tune a Single Vehicle & Repaint It

```lua
if not dt.has("toml_patch") then return end

dt.on_resource("machines/truck.toml", function(ctx)
    local text = ctx.text
    text = dt.toml.mul(text, "drive.engine_torque", 1.5)
    text = dt.toml.mul(text, "drive.max_speed", 1.25)
    text = dt.toml.set(text, "body.color", { 0.18, 0.85, 0.25 })
    dt.log("Tuned " .. ctx.path)
    return text
end)
```

### Recipe B: Wildcard Patch Across All Machines

```lua
if not dt.has("toml_patch") then return end

dt.on_resource("machines/*.toml", function(ctx)
    -- Skip walk/rig helper files that do not define fuel consumption
    local fuel = dt.toml.get(ctx.text, "drive.litres_per_hour")
    if type(fuel) ~= "number" then
        return nil
    end
    return dt.toml.mul(ctx.text, "drive.litres_per_hour", 0.5)
end)
```

## 6. Sandbox & Safety Limits

To protect players from broken or untrusted scripts:
- **Standard libraries available:** `base` (safe subset), `table`, `string`, `math`, `utf8`.
- **Blocked globals:** `io`, `os`, `package`, `debug`, `dofile`, `loadfile`, `load`, `collectgarbage`.
- **Bytecode blocked:** only UTF-8 source text is loaded (`"t"` mode).
- **VM memory cap:** 8 MiB total across the Lua VM.
- **CPU cap:** 2,000,000 Lua VM instructions per script load or callback call (infinite loops abort cleanly).
- **Error isolation:** if one mod throws a Lua error, its error is logged and counted in **MODS → Diagnostics**, while previous and subsequent mods continue running safely.

## 7. IDE Autocomplete (VS Code / LuaLS)

Add the `sdk/lua` folder to your Lua Language Server workspace library (for example in `.vscode/settings.json`):

```json
{
  "Lua.runtime.version": "Lua 5.4",
  "Lua.workspace.library": [
    "path/to/sdk/lua"
  ]
}
```

This enables full hover docs and autocompletion for `dt.*` and `dt.toml.*` via [`../lua/dt.lua`](../lua/dt.lua).
