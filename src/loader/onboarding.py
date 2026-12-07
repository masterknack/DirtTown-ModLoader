"""Release highlights and in-game native onboarding payload builder."""
import os

from .config import VERSION, read_config

RELEASE_HIGHLIGHTS = {
    '0.8.12': [
        'Full Steam build 27184849 support: Dynamic Overlay, native MODS, and gameplay/vehicle/paint/HUD hooks now support both builds 27140130 and 27184849.',
        'Richer native in-game UI API (ui_widgets): draggable sliders, tabs, dropdown combos, presets, color picker, badges, banners, and scrollable lists.',
        'Live vehicle top-speed tuning (50-150%) and upgraded Dirt Town Trainer with new UI controls, session stats, teleport undo, waypoints, compact HUD, and Bandvagn colors.',
    ],
    '0.8.11': [
        'The SDK Examples include Dirt Town Trainer, with local player, credit, weather, vehicle and HUD controls.',
        'The Trainer provides supported vehicle delivery, tuning and paint controls. Availability depends on the game build and session.',
        'Mods with replacement paths missing from data.pack are skipped for the session, while compatible mods continue loading.',
    ],
    '0.8.11-dev2': [
        'The SDK Examples now include Dirt Town Trainer. Install it to inspect the player, manage credits, and adjust weather and the native HUD, and deliver or tune vehicles in local gameplay.',
    ],
    '0.8.10': [
        'Mods can read the local player, manage credits and control more native HUD elements.',
        'Workshop Teal adds a custom swatch to the forward station paint shop on the supported Steam build.',
        'Report an issue from MODS, or opt in to updates from GitHub Releases.',
    ],
    '0.8.9': [
        'Full Steam build 27140130 supports ZIP mods, Dynamic Overlay, Lua mods, and the in-game MODS panel.',
        'Try the speedometer and tachometer in the SDK Examples. Supported vehicles also expose live engine and transmission tuning.',
        'Mods can deliver vehicles, spawn them ahead of you or at map coordinates, and return vehicles they added.',
        'Mods can read the current map and temporarily control supported game features, weather, and the sky during a session.',
    ],
    '0.8.8': [
        'World, Camera & Map SDK: mods can now read live world time, weather, terrain height, camera pose, active map identity (dt.map.current), and react to map_loaded / map_unloaded events.',
        'Map & Minimap markers + Native HUD control: mods can place projected markers on both the minimap and site map, and hide, reposition, extend, or replace native HUD widgets.',
        'Zero-copy large TOML patching (dt.on_toml / ctx.toml): patch multi-megabyte site files like Flower Hill (~4.3 MB) cleanly inside the 8 MiB Lua sandbox.',
        'CLI now supports dotted versioned mod/ZIP names (e.g. FlowerHillMap-1.1.1) across --enable-mod, --disable-mod, --set-order, and profiles.',
    ],
    '0.8.7': [
        'Redesigned in-game MODS panel: warm Dirt Town styling, clean player view by default, and an optional Expert toggle for advanced tools and diagnostics.',
        'Direct .zip mods: drop MyMod.zip straight into mods/ without unpacking.',
        'Smarter in-game UI: screen-edge HUD anchors, toast notifications, opt-in Mod Toolbar, and automatic mouse unlock when panels open on game load.',
        'Persistent mod settings (dt.storage) & preflight TOML validation: mods remember settings across restarts and broken overrides are caught before launch.',
    ],
}


def get_release_highlights(version=VERSION):
    """Return concise player-friendly highlights for the given ModLoader version."""
    base = str(version or '').split('-', 1)[0]
    if version in RELEASE_HIGHLIGHTS:
        return list(RELEASE_HIGHLIGHTS[version])
    if base in RELEASE_HIGHLIGHTS:
        return list(RELEASE_HIGHLIGHTS[base])
    return [
        f'Updated to DirtTown ModLoader v{version}.',
        'See CHANGELOG.md for the complete list of changes.',
    ]


def _is_env_no_telemetry():
    raw = os.environ.get('DT_NO_TELEMETRY', '').strip().lower()
    return raw in {'1', 'true', 'yes', 'on'}


def compute_onboarding_payload(root, *, no_telemetry=False, version=VERSION):
    """Compute the native in-game onboarding state passed via active-mods.tsv.

    Telemetry stays OFF by default until the player confirms their choice in-game
    (or explicitly sets crash_reporting = true in modloader/config.toml).
    """
    cfg = None
    try:
        cfg = read_config(root)
    except (OSError, ValueError):
        cfg = None

    saved_consent = cfg.get('crash_reporting') if cfg is not None else None
    last_seen = cfg.get('last_seen_version') if cfg is not None else None
    env_or_cli_off = bool(no_telemetry) or _is_env_no_telemetry()
    effective_telemetry = (saved_consent is True) and not env_or_cli_off

    if saved_consent is None:
        if env_or_cli_off:
            return {
                'telemetry_enabled': False,
                'telemetry_blocked': True,
                'mode': None,
                'version': version,
                'bullets': [],
            }
        return {
            'telemetry_enabled': False,
            'telemetry_blocked': False,
            'mode': 'FIRST_RUN',
            'version': version,
            'bullets': get_release_highlights(version),
        }

    if last_seen != version:
        return {
            'telemetry_enabled': effective_telemetry,
            'telemetry_blocked': env_or_cli_off,
            'mode': 'WHATS_NEW',
            'version': version,
            'bullets': get_release_highlights(version),
        }

    return {
        'telemetry_enabled': effective_telemetry,
        'telemetry_blocked': env_or_cli_off,
        'mode': None,
        'version': version,
        'bullets': [],
    }
