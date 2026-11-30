"""Read and write the static, non-skinned subset of Dirt Town DIGM v2."""
from __future__ import annotations

import argparse
import json
import math
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

MAGIC = b"DIGM"
VERSION = 2
HEADER_SIZE = 24
PART_SIZE = 64
PRIMITIVE_SIZE = 20
VERTEX_SIZE = 28
MAX_ITEMS = 10_000_000


class MeshError(ValueError):
    pass


@dataclass
class Part:
    name: str
    parent: int
    matrix: tuple[float, ...]


@dataclass
class Primitive:
    part: int
    slot: int
    vertex_start: int
    vertex_count: int
    index_start: int
    index_count: int


@dataclass
class Mesh:
    name: str
    parts: list[Part]
    primitives: list[Primitive]
    positions: list[tuple[float, float, float]]
    normals: list[tuple[float, float, float]]
    colors: list[tuple[int, int, int, int]]
    indices: list[int]


def _unpack(fmt: str, data: bytes, offset: int):
    size = struct.calcsize(fmt)
    if offset < 0 or offset + size > len(data):
        raise MeshError("truncated DIGM data")
    return struct.unpack_from(fmt, data, offset)


def _text(data: bytes, offset: int, size: int) -> str:
    return data[offset:offset + size].split(b"\0", 1)[0].decode("utf-8", "replace")


def read_mesh(path: Path) -> Mesh:
    data = path.read_bytes()
    if len(data) < HEADER_SIZE or data[:4] != MAGIC:
        raise MeshError("not a DIGM mesh")
    version, part_count, primitive_count, vertex_count, index_count = _unpack("<5I", data, 4)
    if version != VERSION:
        raise MeshError(f"unsupported DIGM version {version}")
    if not part_count or max(part_count, primitive_count, vertex_count, index_count) > MAX_ITEMS:
        raise MeshError("unreasonable DIGM item count")
    parts_end = HEADER_SIZE + part_count * PART_SIZE
    primitives_end = parts_end + primitive_count * PRIMITIVE_SIZE
    if primitives_end > len(data):
        raise MeshError("truncated parts or primitives")

    parts = []
    for i in range(part_count):
        off = HEADER_SIZE + i * PART_SIZE
        name = _text(data, off, 32) or f"part_{i:03d}"
        parent = _unpack("<I", data, off + 32)[0]
        parent = -1 if parent == 0xFFFFFFFF else parent
        matrix = _unpack("<7f", data, off + 36)
        if parent != -1 and (parent < 0 or parent >= i):
            raise MeshError(f"part {i} parent is out of range or follows its child")
        if not all(math.isfinite(v) for v in matrix):
            raise MeshError(f"part {i} has a non-finite transform")
        parts.append(Part(name, parent, matrix))

    primitives = []
    for i in range(primitive_count):
        part, slot, index_start, index_count_part, vertex_start = _unpack(
            "<5I", data, parts_end + i * PRIMITIVE_SIZE
        )
        if part >= part_count:
            raise MeshError(f"primitive {i} part index out of range")
        if vertex_start > vertex_count or index_start + index_count_part > index_count:
            raise MeshError(f"primitive {i} range out of bounds")
        primitives.append(Primitive(part, slot, vertex_start, 0, index_start, index_count_part))

    vertex_bytes = vertex_count * VERTEX_SIZE
    index_bytes = index_count * 4
    # Textures, shader parameters and auxiliary buffers may be stored between
    # the primitive table and the trailing vertex/index buffers.
    payload_start = len(data) - vertex_bytes - index_bytes
    if payload_start < primitives_end:
        raise MeshError("truncated vertices or indices")
    positions, normals, colors = [], [], []
    cursor = payload_start
    for i in range(vertex_count):
        px, py, pz, nx, ny, nz = _unpack("<6f", data, cursor)
        color = _unpack("<4B", data, cursor + 24)
        cursor += VERTEX_SIZE
        if not all(math.isfinite(v) for v in (px, py, pz, nx, ny, nz)):
            raise MeshError(f"vertex {i} contains a non-finite value")
        positions.append((px, py, pz))
        normals.append((nx, ny, nz))
        colors.append(color)
    indices = list(_unpack(f"<{index_count}I", data, cursor)) if index_count else []
    for primitive in primitives:
        if primitive.index_start + primitive.index_count > index_count:
            raise MeshError("primitive index range out of bounds")
        if primitive.vertex_start + primitive.vertex_count > vertex_count:
            raise MeshError("primitive vertex range out of bounds")
        segment = indices[primitive.index_start:primitive.index_start + primitive.index_count]
        if segment:
            primitive.vertex_count = max(segment) + 1
            if primitive.vertex_start + primitive.vertex_count > vertex_count:
                raise MeshError("primitive references vertices outside the vertex buffer")
        if primitive.index_count % 3:
            raise MeshError("primitive index count is not a triangle list")
    return Mesh(_text(data, 24, 32), parts, primitives, positions, normals, colors, indices)


def _identity() -> tuple[float, ...]:
    return (0, 0, 0, 0, 0, 0, 1)


def _rgba(value) -> tuple[int, int, int, int]:
    if value is None:
        return (255, 255, 255, 255)
    vals = tuple(value)
    if len(vals) == 3:
        vals += (1.0,)
    return tuple(max(0, min(255, round(float(c) * 255))) for c in vals[:4])


def from_json(path: Path) -> Mesh:
    """Read the JSON bridge format; coordinates are meters with Y up."""
    doc = json.loads(path.read_text(encoding="utf-8"))
    objects = doc.get("objects")
    if not isinstance(objects, list) or not objects:
        raise MeshError("JSON must contain a non-empty objects array")
    parts, primitives = [], []
    positions, normals, colors, indices = [], [], [], []
    part_by_name = {}
    for part_doc in doc.get("parts", []):
        part_name = str(part_doc["name"])
        if not part_name or len(part_name.encode("utf-8")) > 31:
            raise MeshError(f"part name must be 1-31 UTF-8 bytes: {part_name!r}")
        parent_name = part_doc.get("parent")
        parent_index = part_by_name.get(parent_name, -1)
        matrix = tuple(float(v) for v in (part_doc.get("matrix") or _identity()))
        if len(matrix) != 7 or not all(math.isfinite(v) for v in matrix):
            raise MeshError(f"{part_name} has invalid transform")
        part_by_name[part_name] = len(parts)
        parts.append(Part(part_name, parent_index, matrix))
    for obj in objects:
        name = str(obj.get("name", "part"))
        if not name or len(name.encode("utf-8")) > 31:
            raise MeshError(f"part name must be 1-31 UTF-8 bytes: {name!r}")
        verts, faces = obj.get("vertices", []), obj.get("faces", [])
        if not verts or not faces:
            raise MeshError(f"{name} needs vertices and triangle faces")
        part_name = str(obj.get("part", name))
        if part_name not in part_by_name:
            matrix = tuple(float(v) for v in (obj.get("matrix") or _identity()))
            if len(matrix) != 7 or not all(math.isfinite(v) for v in matrix):
                raise MeshError(f"{part_name} has invalid transform")
            parent_name = obj.get("parent")
            parent_index = part_by_name.get(parent_name, -1)
            part_by_name[part_name] = len(parts)
            parts.append(Part(part_name, parent_index, matrix))
        part_index = part_by_name[part_name]
        vstart, istart = len(positions), len(indices)
        for vertex in verts:
            if len(vertex) < 3:
                raise MeshError(f"invalid vertex in {name}")
            xyz = tuple(float(v) for v in vertex[:3])
            if not all(math.isfinite(v) for v in xyz):
                raise MeshError(f"non-finite vertex in {name}")
            positions.append(xyz)
            normals.append(tuple(float(v) for v in vertex[4:7]) if len(vertex) >= 7 else (0, 1, 0))
            colors.append(_rgba(vertex[7:11] if len(vertex) >= 10 else None))
        for face in faces:
            if len(face) != 3:
                raise MeshError(f"{name} has a non-triangle face; triangulate before export")
            tri = [int(v) for v in face]
            if any(v < 0 or v >= len(verts) for v in tri):
                raise MeshError(f"face index out of range in {name}")
            indices.extend(tri)
        slot = int(obj.get("slot", 10))
        primitives.append(Primitive(part_index, slot, vstart, len(verts),
                                    istart, len(indices) - istart))
    if len(parts) > 65535 or max(len(positions), len(indices)) > MAX_ITEMS:
        raise MeshError("model exceeds supported limits")
    return Mesh(str(doc.get("name", path.stem)), parts, primitives,
                positions, normals, colors, indices)


def write_mesh(mesh: Mesh, path: Path) -> None:
    if len(mesh.name.encode("utf-8")) > 31:
        raise MeshError("model name exceeds 31 UTF-8 bytes")
    out = bytearray(struct.pack("<4s5I", MAGIC, VERSION, len(mesh.parts),
                                len(mesh.primitives), len(mesh.positions), len(mesh.indices)))
    raw_model_name = mesh.name.encode("utf-8")
    if len(raw_model_name) > 31:
        raise MeshError("model name exceeds 31 UTF-8 bytes")
    for part in mesh.parts:
        raw = part.name.encode("utf-8")
        if len(raw) > 31 or part.parent < -1 or part.parent >= len(mesh.parts):
            raise MeshError(f"invalid part name or parent: {part.name}")
        if len(part.matrix) != 7:
            raise MeshError(f"invalid transform for {part.name}")
        out.extend(raw + bytes(32 - len(raw)))
        parent = 0xFFFFFFFF if part.parent == -1 else part.parent
        out.extend(struct.pack("<I7f", parent, *part.matrix))
    for prim in mesh.primitives:
        out.extend(struct.pack("<5I", prim.part, prim.slot, prim.index_start,
                               prim.index_count, prim.vertex_start))
    for pos, normal, color in zip(mesh.positions, mesh.normals, mesh.colors):
        out.extend(struct.pack("<6f4B", *pos, *normal, *color))
    if any(v < 0 or v >= len(mesh.positions) for v in mesh.indices):
        raise MeshError("index past the vertex count")
    out.extend(struct.pack(f"<{len(mesh.indices)}I", *mesh.indices))
    path.write_bytes(out)


def to_json(mesh: Mesh, path: Path) -> None:
    objects = []
    for prim in mesh.primitives:
        part = mesh.parts[prim.part]
        start, end = prim.vertex_start, prim.vertex_start + prim.vertex_count
        local_ids = {old: new for new, old in enumerate(range(start, end))}
        index_slice = mesh.indices[prim.index_start:prim.index_start + prim.index_count]
        faces = []
        for off in range(0, len(index_slice), 3):
            face = index_slice[off:off + 3]
            if len(face) == 3 and all(0 <= index < end - start for index in face):
                faces.append(face)
        verts = []
        for idx in range(start, end):
            verts.append([*mesh.positions[idx], 0, *mesh.normals[idx],
                          *(c / 255.0 for c in mesh.colors[idx])])
        objects.append({"name": f"{part.name}_slot{prim.slot}", "part": part.name,
                        "vertices": verts, "faces": faces, "matrix": part.matrix,
                        "slot": prim.slot})
    path.write_text(json.dumps({"name": mesh.name, "objects": objects}, indent=2), encoding="utf-8")


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="Dirt Town static DIGM v2 converter")
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("to-json", help="convert DIGM to Blender interchange JSON")
    p.add_argument("source", type=Path); p.add_argument("destination", type=Path)
    p = sub.add_parser("from-json", help="convert interchange JSON to DIGM")
    p.add_argument("source", type=Path); p.add_argument("destination", type=Path)
    p = sub.add_parser("verify", help="validate static DIGM v2 structure")
    p.add_argument("source", type=Path)
    args = parser.parse_args(argv)
    try:
        if args.command == "to-json":
            to_json(read_mesh(args.source), args.destination)
        elif args.command == "from-json":
            write_mesh(from_json(args.source), args.destination)
        else:
            mesh = read_mesh(args.source)
            print(f"DIGM v2 {mesh.name}: {len(mesh.parts)} parts, {len(mesh.positions)} vertices, "
                  f"{len(mesh.indices) // 3} triangles")
    except (OSError, json.JSONDecodeError, MeshError, struct.error) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
