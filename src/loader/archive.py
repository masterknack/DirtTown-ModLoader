"""DIGP v1 archive codec, validation, packing, unpacking, and recovery."""
import hashlib
import json
import logging
import os
import shutil
import struct
import tempfile
import tomllib
import zipfile
import zlib
from contextlib import ExitStack
from pathlib import Path, PurePosixPath

from .config import (
    archive_fingerprint,
    digest,
    has_recovery_artifacts,
    mod_dir,
    recovery_paths,
    save_archive_baseline,
    validate_archive_path as validate,
)
from .monitor import matching_process_state

LOG = logging.getLogger('modloader')

KEY = bytes.fromhex('df022f76cac10a0a53bec444b6d5165d27bff9685ee55d3fecd6f75a13d27a8a')
TABLES = [bytes(i ^ k for i in range(256)) for k in KEY]
CHUNK_SIZE = 1024 * 1024


def encode(data, offset):
    out = bytearray(data)
    for j in range(32):
        out[j::32] = out[j::32].translate(TABLES[(offset + j - 4) % 32])
    return out


def decode(data, offset):
    return bytes(encode(data, offset))


def write_payload(source, destination, offset, compress, level=6):
    """Stream one payload through optional raw DEFLATE and DIGP's XOR layer."""
    compressor = zlib.compressobj(level, zlib.DEFLATED, -15) if compress else None
    plain_size = stored_size = 0

    def write_chunk(chunk):
        nonlocal stored_size
        if not chunk:
            return
        encrypted = encode(chunk, offset + stored_size)
        destination.write(encrypted)
        stored_size += len(encrypted)

    while True:
        chunk = source.read(CHUNK_SIZE)
        if not chunk:
            break
        plain_size += len(chunk)
        write_chunk(compressor.compress(chunk) if compressor else chunk)
    if compressor:
        write_chunk(compressor.flush())
    return plain_size, stored_size


def decoded_chunks(stream, pos, stored, chunk_size=CHUNK_SIZE):
    """Read and XOR-decode a payload without buffering the whole resource."""
    if chunk_size < 1 or pos < 0 or stored < 0:
        raise ValueError('Invalid payload range or chunk size')
    stream.seek(pos)
    consumed = 0
    while consumed < stored:
        size = min(chunk_size, stored - consumed)
        chunk = stream.read(size)
        if len(chunk) != size:
            raise ValueError('Truncated payload')
        yield decode(chunk, pos + consumed)
        consumed += size


def payload_chunks(stream, flag, pos, plain, stored, chunk_size=CHUNK_SIZE):
    """Yield validated decoded bytes, bounding decompression memory by chunk_size."""
    if flag not in (0, 1) or plain < 0 or stored < 0 or chunk_size < 1:
        raise ValueError('Invalid payload metadata')
    decompressor = zlib.decompressobj(-15) if flag else None
    produced = 0

    def emit(data):
        nonlocal produced
        produced += len(data)
        if produced > plain:
            raise ValueError('Size mismatch: decompressed payload exceeds declared size')
        if data:
            yield data

    for decoded in decoded_chunks(stream, pos, stored, chunk_size):
        if decompressor is None:
            yield from emit(decoded)
            continue

        pending = decoded
        while True:
            try:
                output = decompressor.decompress(pending, chunk_size)
            except zlib.error as exc:
                raise ValueError(f'Invalid DEFLATE payload: {exc}') from exc
            pending = decompressor.unconsumed_tail
            if decompressor.unused_data:
                raise ValueError('Invalid DEFLATE: trailing data')
            yield from emit(output)
            if pending:
                continue
            if len(output) == chunk_size:
                pending = b''
                continue
            break

    if decompressor is not None and (not decompressor.eof or decompressor.unused_data or decompressor.unconsumed_tail):
        raise ValueError('Invalid DEFLATE stream')
    if produced != plain:
        raise ValueError('Size mismatch: payload differs from declared size')


def entries(f):
    f.seek(0, 2)
    total = f.tell()
    f.seek(0)
    h = f.read(24)
    if len(h) != 24 or h[:4] != b'DIGP':
        raise ValueError('Invalid magic/header')
    ver, off, size = struct.unpack('<IQQ', decode(h[4:], 4))
    if ver != 1 or off < 24 or size < 4 or off + size > total:
        raise ValueError('Invalid index')
    f.seek(off)
    b = decode(f.read(size), off)
    count, = struct.unpack_from('<I', b)
    p = 4
    seen = set()
    for _ in range(count):
        n, = struct.unpack_from('<H', b, p)
        p += 2
        name = b[p:p + n].decode('utf-8')
        p += n
        flag, pos, plain, stored = struct.unpack_from('<BQQQ', b, p)
        p += 25
        validate(name)
        if name in seen:
            raise ValueError('Unsafe or duplicate path: ' + name)
        seen.add(name)
        if flag not in (0, 1) or pos < 24 or pos + stored > off or (flag == 0 and plain != stored):
            raise ValueError('Invalid entry: ' + name)
        yield name, flag, pos, plain, stored
    if p != len(b):
        raise ValueError('Index size mismatch')


def pack_directory(source, output, level=6, force=False, exclude=None):
    source, output = Path(source).resolve(), Path(output).resolve()
    excluded = {PurePosixPath(name).as_posix().casefold() for name in (exclude or ())}
    if source == output or (source.is_dir() and source in output.parents):
        raise ValueError('Output must be outside input directory and differ from input')
    if output.exists() and not force:
        raise FileExistsError(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    with ExitStack() as stack:
        if source.is_dir():
            items = []
            for path in source.rglob('*'):
                if not path.is_file() or path.is_symlink():
                    continue
                name = path.relative_to(source).as_posix()
                if name.casefold() not in excluded:
                    items.append((name, path))
            open_item = lambda p: p.open('rb')
        else:
            archive = stack.enter_context(zipfile.ZipFile(source))
            items = [(i.filename, i) for i in archive.infolist()
                     if not i.is_dir() and i.filename.casefold() not in excluded]
            open_item = archive.open
        items.sort(key=lambda x: x[0])
        seen = set()
        for name, _ in items:
            validate(name)
            folded = name.casefold()
            if folded in seen:
                raise ValueError('Duplicate or case-colliding path: ' + name)
            seen.add(folded)
        index = bytearray(struct.pack('<I', len(items)))
        tmp = None
        try:
            with tempfile.NamedTemporaryFile(mode='w+b', dir=output.parent, delete=False) as f:
                tmp = Path(f.name)
                f.write(b'DIGP' + bytes(20))
                for name, item in items:
                    f.write(bytes((-f.tell()) % 32))
                    pos = f.tell()
                    flag = int(Path(name).suffix.lower() not in ('.png', '.wav'))
                    with open_item(item) as data:
                        plain, stored = write_payload(data, f, pos, bool(flag), level)
                    b = validate(name)
                    index.extend(struct.pack('<H', len(b)) + b + struct.pack('<BQQQ', flag, pos, plain, stored))
                off = f.tell()
                f.write(encode(index, off))
                f.seek(4)
                f.write(encode(struct.pack('<IQQ', 1, off, len(index)), 4))
            if output.exists() and not force:
                raise FileExistsError(output)
            os.replace(tmp, output)
        finally:
            if tmp is not None and tmp.exists():
                tmp.unlink()
    LOG.info('Packed %d files into %s (%s bytes)', len(items), output, f'{output.stat().st_size:,}')


def ensure_game_stopped(root):
    exe = Path(root) / 'dirttown.exe'
    if not exe.is_file():
        return
    running, unknown = matching_process_state(exe)
    if running:
        raise RuntimeError(f'Dirt Town is already running from this folder (PID {", ".join(map(str, running))}); close it first')
    if unknown:
        raise RuntimeError(f'Cannot confirm whether Dirt Town is running (PID {", ".join(map(str, unknown))}); refusing to modify data.pack')


def build(root, output, overlay=None, profile=None):
    """Stream overrides into a new archive while preserving entry storage modes."""
    from .mods import mods as resolve_mods

    root = Path(root)
    original = root / 'data.pack'
    output = Path(output)
    if output.resolve() == original.resolve():
        raise ValueError('Refusing to overwrite original')
    with original.open('rb') as src:
        records = list(entries(src))
        if overlay is None:
            overlay = resolve_mods(root, {r[0] for r in records}, profile)
        src.seek(4)
        _, index_offset, _ = struct.unpack('<IQQ', decode(src.read(20), 4))
        output.parent.mkdir(parents=True, exist_ok=True)
        tmp = None
        try:
            with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as dst:
                tmp = Path(dst.name)
                src.seek(0)
                remaining = index_offset
                while remaining:
                    chunk = src.read(min(remaining, CHUNK_SIZE))
                    if not chunk:
                        raise ValueError('Truncated archive')
                    dst.write(chunk)
                    remaining -= len(chunk)
                index = bytearray(struct.pack('<I', len(records)))
                for name, flag, pos, plain, stored in records:
                    if name in overlay:
                        owner, path = overlay[name]
                        dst.write(bytes((-dst.tell()) % 32))
                        pos = dst.tell()
                        with path.open('rb') as data:
                            plain, stored = write_payload(data, dst, pos, bool(flag))
                        LOG.info('Override: %s (%s)', name, owner)
                    b = validate(name)
                    index.extend(struct.pack('<H', len(b)) + b + struct.pack('<BQQQ', flag, pos, plain, stored))
                off = dst.tell()
                dst.write(encode(index, off))
                dst.seek(4)
                dst.write(encode(struct.pack('<IQQ', 1, off, len(index)), 4))
            with tmp.open('rb') as check:
                list(entries(check))
            os.replace(tmp, output)
        finally:
            if tmp is not None:
                tmp.unlink(missing_ok=True)
    LOG.info('Built %s (%d overrides)', output, len(overlay))
    return overlay


def archive_resource_hashes(archive, wanted):
    """Hash decoded bytes of selected entries in the exact archive prepared for launch."""
    wanted = set(wanted)
    result = {}
    with Path(archive).open('rb') as stream:
        for name, flag, pos, plain, stored in entries(stream):
            if name not in wanted:
                continue
            digestor = hashlib.sha256()
            for chunk in payload_chunks(stream, flag, pos, plain, stored):
                digestor.update(chunk)
            result[name] = digestor.hexdigest()
    missing = wanted - result.keys()
    if missing:
        raise RuntimeError('Prepared archive is missing tracked override(s): ' + ', '.join(sorted(missing)))
    return result


def verify_activated_archive(archive, expected_archive_hash, expected_resources):
    """Verify the exact data.pack now installed at the game's resource path."""
    actual_archive_hash = digest(archive)
    if actual_archive_hash != expected_archive_hash:
        raise RuntimeError('Activated data.pack hash differs from the prepared archive; refusing to launch')
    actual_resources = archive_resource_hashes(archive, expected_resources)
    mismatched = sorted(
        name for name, expected in expected_resources.items()
        if actual_resources.get(name) != expected
    )
    if mismatched:
        raise RuntimeError('Activated data.pack has unexpected mod resource content: ' + ', '.join(mismatched))
    return actual_resources


def recover(root):
    current = recovery_paths(root)
    previous = recovery_paths(root, legacy=True)
    current_found = any(path.exists() or path.is_symlink() for path in current[1:])
    previous_found = any(path.exists() or path.is_symlink() for path in previous[1:])
    if current_found and previous_found:
        raise RuntimeError('Recovery files exist in both root and modloader/; inspect them before continuing')
    original, backup, staged, state = previous if previous_found else current
    for path in (backup, staged, state):
        if path.is_symlink():
            raise ValueError(f'Recovery file must not be a symlink: {path}')
    ensure_game_stopped(root)
    if not backup.exists():
        if state.exists():
            info = json.loads(state.read_text())
            if not original.exists() or digest(original) != info['original']:
                raise RuntimeError('Recovery state inconsistent; inspect archive manually')
            state.unlink()
        staged.unlink(missing_ok=True)
        return
    if not state.exists():
        raise RuntimeError('Backup exists without recovery state; inspect manually')
    info = json.loads(state.read_text())
    if digest(backup) != info['original']:
        raise RuntimeError('Backup hash mismatch; refusing restore')
    if original.exists() and digest(original) != info['staged']:
        raise RuntimeError('data.pack changed externally; refusing to overwrite; backup preserved')
    os.replace(backup, original)
    state.unlink()
    staged.unlink(missing_ok=True)
    LOG.info('Original data.pack restored and verified')


def archive_check(path, destination=None):
    with Path(path).open('rb') as f:
        records = list(entries(f))
        seen = set()
        for name, flag, pos, plain, stored in records:
            validate(name)
            folded = name.casefold()
            if folded in seen:
                raise ValueError(f'Unsafe Windows path: {name}')
            seen.add(folded)
            toml_data = bytearray() if name.lower().endswith('.toml') else None
            target = None
            if destination is not None:
                target = Path(destination) / name
                target.parent.mkdir(parents=True, exist_ok=True)
                target = target.open('xb')
            try:
                for chunk in payload_chunks(f, flag, pos, plain, stored):
                    if target is not None:
                        target.write(chunk)
                    if toml_data is not None:
                        toml_data.extend(chunk)
            finally:
                if target is not None:
                    target.close()
            if toml_data is not None:
                tomllib.loads(toml_data.decode('utf-8-sig'))
        LOG.info('Archive validated: %s (%d files)', path, len(records))


def accept_game_update(root):
    ensure_game_stopped(root)
    if has_recovery_artifacts(root):
        raise RuntimeError('Recover the previous session before accepting a data.pack change')
    archive_check(Path(root) / 'data.pack')
    current = archive_fingerprint(root)
    save_archive_baseline(root, current)
    LOG.info('Accepted current data.pack fingerprint as the new baseline (%s)', current['sha256'][:12])


def unpack(root):
    root = Path(root)
    dest = root / 'data'
    if dest.exists():
        raise FileExistsError('data already exists; rename it before unpacking')
    with tempfile.TemporaryDirectory(dir=mod_dir(root), prefix='.unpack-') as temp:
        stage = Path(temp) / 'data'
        stage.mkdir()
        archive_check(root / 'data.pack', stage)
        stage.rename(dest)
    LOG.info('Extracted to %s', dest)


def validate_data(root):
    source = Path(root) / 'data'
    if not source.is_dir() or source.is_symlink():
        raise ValueError('Missing or invalid data directory')
    count = 0
    for path in source.rglob('*'):
        if path.is_symlink():
            raise ValueError(f'Symlink: {path}')
        if path.is_file() and path != source / 'data.pack':
            validate(path.relative_to(source).as_posix())
            count += 1
            if path.suffix.lower() == '.toml':
                tomllib.loads(path.read_text(encoding='utf-8-sig'))
    if not count:
        raise ValueError('Empty data directory')
    LOG.info('Data directory validated: %d files', count)


def pack_game_data(root, no_backup=False):
    root = Path(root)
    ensure_game_stopped(root)
    source = root / 'data'
    output = root / 'data.pack'
    backup = root / 'data.old'
    validate_data(root)
    if output.is_symlink():
        raise ValueError('Refusing to replace a symlink at data.pack')
    if backup.is_symlink() and not no_backup:
        raise ValueError('Refusing to replace a symlink at data.old')
    if output.exists() and backup.exists() and not no_backup:
        raise FileExistsError(f'{backup} already exists; move it aside or use --no-backup')

    backup_created = False
    with tempfile.TemporaryDirectory(dir=mod_dir(root), prefix='.pack-') as temp:
        temp = Path(temp)
        candidate = temp / 'data.pack'
        pack_directory(source, candidate, exclude={'data.pack'})
        archive_check(candidate)
        ensure_game_stopped(root)
        staged_backup = None
        if output.exists() and not no_backup:
            staged_backup = temp / 'data.old'
            shutil.copy2(output, staged_backup)
            if digest(staged_backup) != digest(output):
                raise RuntimeError('Backup verification failed; original data.pack was preserved')
        ensure_game_stopped(root)
        if staged_backup is not None:
            os.replace(staged_backup, backup)
            backup_created = True
        try:
            ensure_game_stopped(root)
        except Exception:
            if backup_created and backup.exists():
                try:
                    if output.exists() and digest(backup) == digest(output):
                        backup.unlink()
                        backup_created = False
                except OSError as cleanup_error:
                    LOG.warning('Could not remove unused data.old copy after aborting pack: %s', cleanup_error)
            raise
        os.replace(candidate, output)
    LOG.info('Packed and validated: %s', output)
    try:
        current = archive_fingerprint(root)
        save_archive_baseline(root, current)
        LOG.info('Updated accepted data.pack fingerprint (%s)', current['sha256'][:12])
    except (OSError, RuntimeError, ValueError) as e:
        LOG.warning('Pack succeeded, but archive baseline could not be updated; run --accept-game-update: %s', e)
    if backup_created:
        LOG.info('Previous data.pack saved as %s', backup)
