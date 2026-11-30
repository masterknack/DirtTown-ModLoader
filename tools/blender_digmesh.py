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
