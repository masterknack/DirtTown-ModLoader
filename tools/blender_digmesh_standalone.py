"""Installable Blender add-on for importing/exporting Dirt Town DIGM v2."""
bl_info = {
    "name": "Dirt Town DIGM Mesh",
    "author": "Dirt Town ModLoader contributors",
    "version": (0, 2, 0),
    "blender": (3, 6, 0),
    "location": "File > Import-Export",
    "description": "Import and export static Dirt Town DIGM v2 models",
    "category": "Import-Export",
}

import json
import importlib.util
from pathlib import Path
import sys
import types

import bpy
from bpy_extras.io_utils import ImportHelper, ExportHelper
from bpy.props import StringProperty

def _load_converter():
    """Load the sibling module when present, or an extracted bundled copy."""
    sibling = Path(__file__).with_name("digmesh.py")
    if sibling.is_file():
        module_path = sibling
    else:
        bundled = globals().get("_DIGMESH_SOURCE")
        if not bundled:
            raise RuntimeError(
                "Converter code is missing. Install the single-file add-on "
                "blender_digmesh.py from the tools folder."
            )
        module = types.ModuleType("dirt_town_digmesh_converter_v2")
        module.__file__ = "<bundled DIGM converter v2>"
        sys.modules[module.__name__] = module
        exec(compile(bundled, module.__file__, "exec"), module.__dict__)
        return module
    module_name = "dirt_town_digmesh_converter_v2"
    sys.modules.pop(module_name, None)
    spec = importlib.util.spec_from_file_location(module_name, module_path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"Could not load DIGM converter from {module_path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[module_name] = module
    spec.loader.exec_module(module)
    return module


_DIGMESH_SOURCE = '"""Read and write the static, non-skinned subset of Dirt Town DIGM v2."""\nfrom __future__ import annotations\n\nimport argparse\nimport json\nimport math\nimport struct\nimport sys\nfrom dataclasses import dataclass\nfrom pathlib import Path\n\nMAGIC = b"DIGM"\nVERSION = 2\nHEADER_SIZE = 24\nPART_SIZE = 64\nPRIMITIVE_SIZE = 20\nVERTEX_SIZE = 28\nMAX_ITEMS = 10_000_000\n\n\nclass MeshError(ValueError):\n    pass\n\n\n@dataclass\nclass Part:\n    name: str\n    parent: int\n    matrix: tuple[float, ...]\n\n\n@dataclass\nclass Primitive:\n    part: int\n    slot: int\n    vertex_start: int\n    vertex_count: int\n    index_start: int\n    index_count: int\n\n\n@dataclass\nclass Mesh:\n    name: str\n    parts: list[Part]\n    primitives: list[Primitive]\n    positions: list[tuple[float, float, float]]\n    normals: list[tuple[float, float, float]]\n    colors: list[tuple[int, int, int, int]]\n    indices: list[int]\n\n\ndef _unpack(fmt: str, data: bytes, offset: int):\n    size = struct.calcsize(fmt)\n    if offset < 0 or offset + size > len(data):\n        raise MeshError("truncated DIGM data")\n    return struct.unpack_from(fmt, data, offset)\n\n\ndef _text(data: bytes, offset: int, size: int) -> str:\n    return data[offset:offset + size].split(b"\\0", 1)[0].decode("utf-8", "replace")\n\n\ndef read_mesh(path: Path) -> Mesh:\n    data = path.read_bytes()\n    if len(data) < HEADER_SIZE or data[:4] != MAGIC:\n        raise MeshError("not a DIGM mesh")\n    version, part_count, primitive_count, vertex_count, index_count = _unpack("<5I", data, 4)\n    if version != VERSION:\n        raise MeshError(f"unsupported DIGM version {version}")\n    if not part_count or max(part_count, primitive_count, vertex_count, index_count) > MAX_ITEMS:\n        raise MeshError("unreasonable DIGM item count")\n    parts_end = HEADER_SIZE + part_count * PART_SIZE\n    primitives_end = parts_end + primitive_count * PRIMITIVE_SIZE\n    if primitives_end > len(data):\n        raise MeshError("truncated parts or primitives")\n\n    parts = []\n    for i in range(part_count):\n        off = HEADER_SIZE + i * PART_SIZE\n        name = _text(data, off, 32) or f"part_{i:03d}"\n        parent = _unpack("<I", data, off + 32)[0]\n        parent = -1 if parent == 0xFFFFFFFF else parent\n        matrix = _unpack("<7f", data, off + 36)\n        if parent != -1 and (parent < 0 or parent >= i):\n            raise MeshError(f"part {i} parent is out of range or follows its child")\n        if not all(math.isfinite(v) for v in matrix):\n            raise MeshError(f"part {i} has a non-finite transform")\n        parts.append(Part(name, parent, matrix))\n\n    primitives = []\n    for i in range(primitive_count):\n        part, slot, index_start, index_count_part, vertex_start = _unpack(\n            "<5I", data, parts_end + i * PRIMITIVE_SIZE\n        )\n        if part >= part_count:\n            raise MeshError(f"primitive {i} part index out of range")\n        if vertex_start > vertex_count or index_start + index_count_part > index_count:\n            raise MeshError(f"primitive {i} range out of bounds")\n        primitives.append(Primitive(part, slot, vertex_start, 0, index_start, index_count_part))\n\n    vertex_bytes = vertex_count * VERTEX_SIZE\n    index_bytes = index_count * 4\n    # Textures, shader parameters and auxiliary buffers may be stored between\n    # the primitive table and the trailing vertex/index buffers.\n    payload_start = len(data) - vertex_bytes - index_bytes\n    if payload_start < primitives_end:\n        raise MeshError("truncated vertices or indices")\n    positions, normals, colors = [], [], []\n    cursor = payload_start\n    for i in range(vertex_count):\n        px, py, pz, nx, ny, nz = _unpack("<6f", data, cursor)\n        color = _unpack("<4B", data, cursor + 24)\n        cursor += VERTEX_SIZE\n        if not all(math.isfinite(v) for v in (px, py, pz, nx, ny, nz)):\n            raise MeshError(f"vertex {i} contains a non-finite value")\n        positions.append((px, py, pz))\n        normals.append((nx, ny, nz))\n        colors.append(color)\n    indices = list(_unpack(f"<{index_count}I", data, cursor)) if index_count else []\n    for primitive in primitives:\n        if primitive.index_start + primitive.index_count > index_count:\n            raise MeshError("primitive index range out of bounds")\n        if primitive.vertex_start + primitive.vertex_count > vertex_count:\n            raise MeshError("primitive vertex range out of bounds")\n        segment = indices[primitive.index_start:primitive.index_start + primitive.index_count]\n        if segment:\n            primitive.vertex_count = max(segment) + 1\n            if primitive.vertex_start + primitive.vertex_count > vertex_count:\n                raise MeshError("primitive references vertices outside the vertex buffer")\n        if primitive.index_count % 3:\n            raise MeshError("primitive index count is not a triangle list")\n    return Mesh(_text(data, 24, 32), parts, primitives, positions, normals, colors, indices)\n\n\ndef _identity() -> tuple[float, ...]:\n    return (0, 0, 0, 0, 0, 0, 1)\n\n\ndef _rgba(value) -> tuple[int, int, int, int]:\n    if value is None:\n        return (255, 255, 255, 255)\n    vals = tuple(value)\n    if len(vals) == 3:\n        vals += (1.0,)\n    return tuple(max(0, min(255, round(float(c) * 255))) for c in vals[:4])\n\n\ndef from_json(path: Path) -> Mesh:\n    """Read the JSON bridge format; coordinates are meters with Y up."""\n    doc = json.loads(path.read_text(encoding="utf-8"))\n    objects = doc.get("objects")\n    if not isinstance(objects, list) or not objects:\n        raise MeshError("JSON must contain a non-empty objects array")\n    parts, primitives = [], []\n    positions, normals, colors, indices = [], [], [], []\n    part_by_name = {}\n    for part_doc in doc.get("parts", []):\n        part_name = str(part_doc["name"])\n        if not part_name or len(part_name.encode("utf-8")) > 31:\n            raise MeshError(f"part name must be 1-31 UTF-8 bytes: {part_name!r}")\n        parent_name = part_doc.get("parent")\n        parent_index = part_by_name.get(parent_name, -1)\n        matrix = tuple(float(v) for v in (part_doc.get("matrix") or _identity()))\n        if len(matrix) != 7 or not all(math.isfinite(v) for v in matrix):\n            raise MeshError(f"{part_name} has invalid transform")\n        part_by_name[part_name] = len(parts)\n        parts.append(Part(part_name, parent_index, matrix))\n    for obj in objects:\n        name = str(obj.get("name", "part"))\n        if not name or len(name.encode("utf-8")) > 31:\n            raise MeshError(f"part name must be 1-31 UTF-8 bytes: {name!r}")\n        verts, faces = obj.get("vertices", []), obj.get("faces", [])\n        if not verts or not faces:\n            raise MeshError(f"{name} needs vertices and triangle faces")\n        part_name = str(obj.get("part", name))\n        if part_name not in part_by_name:\n            matrix = tuple(float(v) for v in (obj.get("matrix") or _identity()))\n            if len(matrix) != 7 or not all(math.isfinite(v) for v in matrix):\n                raise MeshError(f"{part_name} has invalid transform")\n            parent_name = obj.get("parent")\n            parent_index = part_by_name.get(parent_name, -1)\n            part_by_name[part_name] = len(parts)\n            parts.append(Part(part_name, parent_index, matrix))\n        part_index = part_by_name[part_name]\n        vstart, istart = len(positions), len(indices)\n        for vertex in verts:\n            if len(vertex) < 3:\n                raise MeshError(f"invalid vertex in {name}")\n            xyz = tuple(float(v) for v in vertex[:3])\n            if not all(math.isfinite(v) for v in xyz):\n                raise MeshError(f"non-finite vertex in {name}")\n            positions.append(xyz)\n            normals.append(tuple(float(v) for v in vertex[4:7]) if len(vertex) >= 7 else (0, 1, 0))\n            colors.append(_rgba(vertex[7:11] if len(vertex) >= 10 else None))\n        for face in faces:\n            if len(face) != 3:\n                raise MeshError(f"{name} has a non-triangle face; triangulate before export")\n            tri = [int(v) for v in face]\n            if any(v < 0 or v >= len(verts) for v in tri):\n                raise MeshError(f"face index out of range in {name}")\n            indices.extend(tri)\n        slot = int(obj.get("slot", 10))\n        primitives.append(Primitive(part_index, slot, vstart, len(verts),\n                                    istart, len(indices) - istart))\n    if len(parts) > 65535 or max(len(positions), len(indices)) > MAX_ITEMS:\n        raise MeshError("model exceeds supported limits")\n    return Mesh(str(doc.get("name", path.stem)), parts, primitives,\n                positions, normals, colors, indices)\n\n\ndef write_mesh(mesh: Mesh, path: Path) -> None:\n    if len(mesh.name.encode("utf-8")) > 31:\n        raise MeshError("model name exceeds 31 UTF-8 bytes")\n    out = bytearray(struct.pack("<4s5I", MAGIC, VERSION, len(mesh.parts),\n                                len(mesh.primitives), len(mesh.positions), len(mesh.indices)))\n    raw_model_name = mesh.name.encode("utf-8")\n    if len(raw_model_name) > 31:\n        raise MeshError("model name exceeds 31 UTF-8 bytes")\n    for part in mesh.parts:\n        raw = part.name.encode("utf-8")\n        if len(raw) > 31 or part.parent < -1 or part.parent >= len(mesh.parts):\n            raise MeshError(f"invalid part name or parent: {part.name}")\n        if len(part.matrix) != 7:\n            raise MeshError(f"invalid transform for {part.name}")\n        out.extend(raw + bytes(32 - len(raw)))\n        parent = 0xFFFFFFFF if part.parent == -1 else part.parent\n        out.extend(struct.pack("<I7f", parent, *part.matrix))\n    for prim in mesh.primitives:\n        out.extend(struct.pack("<5I", prim.part, prim.slot, prim.index_start,\n                               prim.index_count, prim.vertex_start))\n    for pos, normal, color in zip(mesh.positions, mesh.normals, mesh.colors):\n        out.extend(struct.pack("<6f4B", *pos, *normal, *color))\n    if any(v < 0 or v >= len(mesh.positions) for v in mesh.indices):\n        raise MeshError("index past the vertex count")\n    out.extend(struct.pack(f"<{len(mesh.indices)}I", *mesh.indices))\n    path.write_bytes(out)\n\n\ndef to_json(mesh: Mesh, path: Path) -> None:\n    objects = []\n    for prim in mesh.primitives:\n        part = mesh.parts[prim.part]\n        start, end = prim.vertex_start, prim.vertex_start + prim.vertex_count\n        local_ids = {old: new for new, old in enumerate(range(start, end))}\n        index_slice = mesh.indices[prim.index_start:prim.index_start + prim.index_count]\n        faces = []\n        for off in range(0, len(index_slice), 3):\n            face = index_slice[off:off + 3]\n            if len(face) == 3 and all(0 <= index < end - start for index in face):\n                faces.append(face)\n        verts = []\n        for idx in range(start, end):\n            verts.append([*mesh.positions[idx], 0, *mesh.normals[idx],\n                          *(c / 255.0 for c in mesh.colors[idx])])\n        objects.append({"name": f"{part.name}_slot{prim.slot}", "part": part.name,\n                        "vertices": verts, "faces": faces, "matrix": part.matrix,\n                        "slot": prim.slot})\n    path.write_text(json.dumps({"name": mesh.name, "objects": objects}, indent=2), encoding="utf-8")\n\n\ndef main(argv=None) -> int:\n    parser = argparse.ArgumentParser(description="Dirt Town static DIGM v2 converter")\n    sub = parser.add_subparsers(dest="command", required=True)\n    p = sub.add_parser("to-json", help="convert DIGM to Blender interchange JSON")\n    p.add_argument("source", type=Path); p.add_argument("destination", type=Path)\n    p = sub.add_parser("from-json", help="convert interchange JSON to DIGM")\n    p.add_argument("source", type=Path); p.add_argument("destination", type=Path)\n    p = sub.add_parser("verify", help="validate static DIGM v2 structure")\n    p.add_argument("source", type=Path)\n    args = parser.parse_args(argv)\n    try:\n        if args.command == "to-json":\n            to_json(read_mesh(args.source), args.destination)\n        elif args.command == "from-json":\n            write_mesh(from_json(args.source), args.destination)\n        else:\n            mesh = read_mesh(args.source)\n            print(f"DIGM v2 {mesh.name}: {len(mesh.parts)} parts, {len(mesh.positions)} vertices, "\n                  f"{len(mesh.indices) // 3} triangles")\n    except (OSError, json.JSONDecodeError, MeshError, struct.error) as exc:\n        print(f"error: {exc}", file=sys.stderr)\n        return 2\n    return 0\n\n\nif __name__ == "__main__":\n    raise SystemExit(main())\n'

digmesh = _load_converter()


def _write_scene_json(context, filepath):
    selected_meshes = [obj for obj in context.selected_objects if obj.type == "MESH"]
    imported_parent = next((obj.parent for obj in selected_meshes
                            if obj.parent and "digm_matrix" in obj.parent), None)
    model_collection = None
    if imported_parent:
        model_collection = next((collection for collection in imported_parent.users_collection), None)
        if model_collection is None:
            raise digmesh.MeshError("Imported model collection was not found")
        source_objects = list(model_collection.all_objects)
        meshes = [obj for obj in source_objects if obj.type == "MESH"
                  and obj.parent and "digm_matrix" in obj.parent]
        part_objects = sorted((obj for obj in source_objects if obj.type == "EMPTY"
                               and "digm_matrix" in obj),
                              key=lambda obj: obj.get("digm_part_index", 0))
        parts = [{"name": obj.name[:31],
                  "parent": obj.parent.name[:31] if obj.parent and "digm_matrix" in obj.parent else None,
                  "matrix": list(obj.get("digm_matrix", (0, 0, 0, 0, 0, 0, 1)))}
                 for obj in part_objects]
    else:
        meshes = selected_meshes
        parts = []
    objects = []
    depsgraph = context.evaluated_depsgraph_get()
    for obj in meshes:
        evaluated = obj.evaluated_get(depsgraph)
        mesh = evaluated.to_mesh()
        mesh.calc_loop_triangles()
        imported = bool(obj.parent and "digm_matrix" in obj.parent)
        transform = obj.matrix_basis if imported else obj.matrix_world
        verts = []
        color_attribute = mesh.color_attributes.get("DIGM_Color") if hasattr(mesh, "color_attributes") else None
        normal_attribute = mesh.attributes.get("DIGM_Normal") if hasattr(mesh, "attributes") else None
        for vertex in mesh.vertices:
            point = transform @ vertex.co
            source_normal = normal_attribute.data[vertex.index].vector if normal_attribute else vertex.normal
            normal = transform.to_3x3() @ source_normal
            if normal.length:
                normal.normalize()
            color = tuple(color_attribute.data[vertex.index].color) if color_attribute else (1.0, 1.0, 1.0, 1.0)
            if imported:
                verts.append([point.x, point.y, point.z, 0.0, normal.x, normal.y, normal.z, *color])
            else:
                verts.append([point.x, point.z, -point.y, 0.0, normal.x, normal.z, -normal.y, *color])
        faces = [list(tri.vertices) for tri in mesh.loop_triangles]
        part_name = obj.parent.name[:31] if imported else obj.name.split(".")[0][:31]
        slot = 10
        if "_slot" in obj.name:
            try:
                slot = int(obj.name.rsplit("_slot", 1)[1].split(".", 1)[0])
            except ValueError:
                pass
        objects.append({"name": obj.name[:31], "part": part_name,
                        "parent": None if imported else None,
                        "slot": slot, "vertices": verts, "faces": faces})
        evaluated.to_mesh_clear()
    if not objects:
        raise digmesh.MeshError("Select a mesh or an imported DIGM model")
    model_name = Path(filepath).stem.encode("utf-8")[:31].decode("utf-8", "ignore")
    Path(filepath).write_text(json.dumps({"name": model_name,
                                          "parts": parts, "objects": objects}), encoding="utf-8")


class IMPORT_OT_digmesh(bpy.types.Operator, ImportHelper):
    bl_idname = "import_scene.digmesh"
    bl_label = "Dirt Town DIGM (.mesh)"
    filename_ext = ".mesh"
    filter_glob: StringProperty(default="*.mesh", options={"HIDDEN"})

    def execute(self, context):
        try:
            mesh = digmesh.read_mesh(Path(self.filepath))
            collection = bpy.data.collections.new(mesh.name or "DIGM Model")
            context.scene.collection.children.link(collection)
            part_objects = []
            for part in mesh.parts:
                empty = bpy.data.objects.new(part.name, None)
                empty.empty_display_type = "PLAIN_AXES"
                empty["digm_matrix"] = list(part.matrix)
                empty["digm_part_index"] = len(part_objects)
                tx, ty, tz, qx, qy, qz, qw = part.matrix
                empty["digm_matrix"] = list(part.matrix)
                empty["digm_part_index"] = len(part_objects)
                empty.location = (tx, tz, -ty)
                empty.rotation_mode = "QUATERNION"
                empty.rotation_quaternion = (qw, qx, qz, -qy)
                collection.objects.link(empty)
                part_objects.append(empty)
            for part_index, part in enumerate(mesh.parts):
                if part.parent >= 0:
                    part_objects[part_index].parent = part_objects[part.parent]
            for prim in mesh.primitives:
                part = mesh.parts[prim.part]
                start, end = prim.vertex_start, prim.vertex_start + prim.vertex_count
                indices = mesh.indices[prim.index_start:prim.index_start + prim.index_count]
                faces = [[indices[i + j] for j in range(3)]
                         for i in range(0, len(indices), 3)
                         if i + 2 < len(indices)]
                faces = [[index for index in face] for face in faces
                         if all(index < prim.vertex_count for index in face)]
                data = bpy.data.meshes.new(f"{part.name}_slot{prim.slot}")
                data.from_pydata(mesh.positions[start:end], [], faces)
                data.update()
                colors = data.color_attributes.new(name="DIGM_Color", type="FLOAT_COLOR", domain="POINT")
                normals = data.attributes.new(name="DIGM_Normal", type="FLOAT_VECTOR", domain="POINT")
                for local_index, source_index in enumerate(range(start, end)):
                    colors.data[local_index].color = tuple(value / 255.0 for value in mesh.colors[source_index])
                    normals.data[local_index].vector = mesh.normals[source_index]
                obj = bpy.data.objects.new(f"{part.name}_slot{prim.slot}", data)
                collection.objects.link(obj)
                obj.parent = part_objects[prim.part]
            self.report({"INFO"}, f"Imported {len(mesh.positions)} vertices")
            return {"FINISHED"}
        except Exception as exc:
            self.report({"ERROR"}, str(exc))
            return {"CANCELLED"}


class EXPORT_OT_digmesh(bpy.types.Operator, ExportHelper):
    bl_idname = "export_scene.digmesh"
    bl_label = "Dirt Town DIGM (.mesh)"
    filename_ext = ".mesh"
    filter_glob: StringProperty(default="*.mesh", options={"HIDDEN"})

    def execute(self, context):
        try:
            bridge = Path(self.filepath).with_suffix(".digmesh-tmp.json")
            _write_scene_json(context, bridge)
            try:
                model = digmesh.from_json(bridge)
                digmesh.write_mesh(model, Path(self.filepath))
            finally:
                bridge.unlink(missing_ok=True)
            check = digmesh.read_mesh(Path(self.filepath))
            self.report({"INFO"}, f"Exported {len(check.positions)} vertices; validate in game")
            return {"FINISHED"}
        except Exception as exc:
            self.report({"ERROR"}, str(exc))
            return {"CANCELLED"}


def _import_menu(self, context):
    self.layout.operator(IMPORT_OT_digmesh.bl_idname, text="Dirt Town DIGM (.mesh)")


def _export_menu(self, context):
    self.layout.operator(EXPORT_OT_digmesh.bl_idname, text="Dirt Town DIGM (.mesh)")


CLASSES = (IMPORT_OT_digmesh, EXPORT_OT_digmesh)


def register():
    for cls in CLASSES:
        bpy.utils.register_class(cls)
    bpy.types.TOPBAR_MT_file_import.append(_import_menu)
    bpy.types.TOPBAR_MT_file_export.append(_export_menu)


def unregister():
    bpy.types.TOPBAR_MT_file_import.remove(_import_menu)
    bpy.types.TOPBAR_MT_file_export.remove(_export_menu)
    for cls in reversed(CLASSES):
        bpy.utils.unregister_class(cls)


if __name__ == "__main__":
    register()
