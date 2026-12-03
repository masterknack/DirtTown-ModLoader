"""Data-driven preflight TOML validation for DirtTown ModLoader."""
import difflib
import math
import tomllib

KNOWN_MANIFEST_MOD_KEYS = frozenset({
    'id',
    'enabled',
    'priority',
    'name',
    'version',
    'author',
    'description',
})


def _type_family(value):
    if type(value) is bool:
        return 'bool'
    if type(value) in (int, float):
        return 'number'
    if isinstance(value, str):
        return 'string'
    if isinstance(value, dict):
        return 'table'
    if isinstance(value, list):
        return 'array'
    return type(value).__name__


def _check_finite_recursive(value, path, errors):
    if type(value) is float and not math.isfinite(value):
        errors.append(f'Non-finite float ({value}) at {path or "<root>"}')
        return
    if isinstance(value, dict):
        for key, child in value.items():
            child_path = f'{path}.{key}' if path else str(key)
            _check_finite_recursive(child, child_path, errors)
    elif isinstance(value, list):
        for idx, child in enumerate(value):
            _check_finite_recursive(child, f'{path}[{idx}]', errors)


def validate_toml_finite_values(document):
    """Return error strings for any NaN or Inf float values in a parsed TOML document."""
    errors = []
    _check_finite_recursive(document, '', errors)
    return errors


def validate_mod_manifest_toml(document, mod_name):
    """Validate optional/unknown keys in mod.toml, returning (errors, warnings)."""
    errors = []
    warnings = []
    if not isinstance(document, dict):
        return [f'Invalid TOML root in {mod_name}/mod.toml'], warnings
    for top_key in document:
        if top_key != 'mod':
            warnings.append(f'{mod_name}/mod.toml: unexpected top-level key {top_key!r} (expected only [mod])')
    mod_table = document.get('mod')
    if isinstance(mod_table, dict):
        for key in mod_table:
            if key not in KNOWN_MANIFEST_MOD_KEYS:
                suggestion = difflib.get_close_matches(key, sorted(KNOWN_MANIFEST_MOD_KEYS), n=1, cutoff=0.6)
                hint = f'; did you mean {suggestion[0]!r}?' if suggestion else ''
                warnings.append(f'{mod_name}/mod.toml: unknown [mod] key {key!r}{hint}')
    return errors, warnings


def _compare_tables(rel_path, mod_table, vanilla_table, prefix, errors, warnings):
    vanilla_keys = list(vanilla_table.keys())
    for key, mod_val in mod_table.items():
        full_key = f'{prefix}.{key}' if prefix else str(key)
        if key not in vanilla_table:
            suggestion = difflib.get_close_matches(str(key), [str(k) for k in vanilla_keys], n=1, cutoff=0.6)
            hint = f'; did you mean {suggestion[0]!r}?' if suggestion else ''
            warnings.append(f'{rel_path}: unknown key {full_key!r} (not in vanilla){hint}')
            continue
        van_val = vanilla_table[key]
        mod_family = _type_family(mod_val)
        van_family = _type_family(van_val)
        if mod_family != van_family:
            errors.append(
                f'{rel_path}: type mismatch at {full_key!r} (expected {van_family}, got {mod_family})'
            )
            continue
        if mod_family == 'table':
            _compare_tables(rel_path, mod_val, van_val, full_key, errors, warnings)
        elif mod_family == 'array' and van_val:
            van_elem_families = {_type_family(item) for item in van_val}
            if len(van_elem_families) == 1:
                expected_elem = next(iter(van_elem_families))
                for idx, item in enumerate(mod_val):
                    got_elem = _type_family(item)
                    if got_elem != expected_elem:
                        errors.append(
                            f'{rel_path}: type mismatch at {full_key}[{idx}] '
                            f'(expected {expected_elem}, got {got_elem})'
                        )
                        break
                else:
                    if expected_elem == 'number' and len(van_val) in (2, 3, 4) and len(mod_val) != len(van_val):
                        warnings.append(
                            f'{rel_path}: array length mismatch at {full_key!r} '
                            f'(vanilla has {len(van_val)} numbers, mod has {len(mod_val)})'
                        )


def validate_resource_toml_against_vanilla(rel_path, mod_text, vanilla_text=None):
    """Validate a mod's .toml override for syntax, finite numbers, and vanilla schema compatibility.

    Returns (errors, warnings). Errors are fatal (block active mod / mark inactive mod invalid);
    warnings are non-blocking diagnostics (e.g., unknown keys / possible typos).
    """
    errors = []
    warnings = []
    try:
        mod_doc = tomllib.loads(mod_text)
    except tomllib.TOMLDecodeError as exc:
        return [f'Invalid TOML in {rel_path}: {exc}'], warnings

    errors.extend(f'{rel_path}: {msg}' for msg in validate_toml_finite_values(mod_doc))
    if errors or vanilla_text is None:
        return errors, warnings

    try:
        vanilla_doc = tomllib.loads(vanilla_text)
    except tomllib.TOMLDecodeError:
        return errors, warnings

    _compare_tables(rel_path, mod_doc, vanilla_doc, '', errors, warnings)
    return errors, warnings
