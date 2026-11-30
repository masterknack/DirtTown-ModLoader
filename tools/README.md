# Dirt Town mesh tools (DIGM v2)

These files provide an experimental Blender bridge for new static models and
editing existing multi-part DIGM v2 models.
The game format is undocumented; verify every exported model in a disposable
mod before replacing a game asset. The importer reads DIGM v2 part hierarchies,
per-part primitives, local indices and packed static vertices. It has been
structurally checked against `tow_eye.mesh`, `flatrack.mesh`, `bale_trailer.mesh`
and `dozer.mesh`. Skinned models and other layouts with extra vertex streams
are not supported yet.

## Install the Blender add-on

1. In Blender, choose **Edit > Preferences > Add-ons > Install from Disk** and
   select `blender_digmesh_standalone.py`. This is a single-file add-on and
   includes the converter, so Blender does not need a separate `digmesh.py`.
2. Enable **Dirt Town DIGM Mesh**. The older `blender_digmesh.py` is intended
   for a development folder where `digmesh.py` sits beside it.
3. Use **File > Import > Dirt Town DIGM (.mesh)** or
   **File > Export > Dirt Town DIGM (.mesh)**.

For an existing model, import it, edit the mesh objects in its generated
collection, select any object from that collection, and export. The exporter
uses the whole imported collection, retaining part hierarchy, primitive slots,
vertex colors and normals. For a new model, select its mesh object and export;
Blender coordinates are converted from Z-up to the game's Y-up convention.

## Command line

The bridge JSON uses meters, Y-up coordinates, triangle faces, and one object per
part:

```powershell
python tools\digmesh.py from-json model.json model.mesh
python tools\digmesh.py verify model.mesh
```

`verify` checks the supported static format layout. It does not prove that the
game accepts material slots, collision, scale, or visual appearance. Use the
ModLoader to install the `.mesh` as an exact-path replacement, such as
`mods/MyModel/machines/tow_eye.mesh`, then test in-game. Keep the original file.

## Current limits

- No skeletal weights, skinning, collision, or animation clips.
- Multi-part imports preserve their node hierarchy and primitive material slot
  numbers; material images/shaders are not converted into Blender materials.
- Materials are exported as the game's default slot; texture/material authoring
  is not included.
- Run the game with a disposable mod to verify the final in-game appearance and
  motion. Structural validation alone cannot prove visual or gameplay behavior.
