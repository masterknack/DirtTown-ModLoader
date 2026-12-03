"""Release highlights and in-game native onboarding payload builder."""
import os

from .config import VERSION, read_config

RELEASE_HIGHLIGHTS = {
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
                'mode': None,
                'version': version,
                'bullets': [],
            }
        return {
            'telemetry_enabled': False,
            'mode': 'FIRST_RUN',
            'version': version,
            'bullets': get_release_highlights(version),
        }

    if last_seen != version:
        return {
            'telemetry_enabled': effective_telemetry,
            'mode': 'WHATS_NEW',
            'version': version,
            'bullets': get_release_highlights(version),
        }

    return {
        'telemetry_enabled': effective_telemetry,
        'mode': None,
        'version': version,
        'bullets': [],
    }
