# Basic Override Example

This example shows the minimal structure of a Dirt Town resource-override mod.

## Usage

1. Copy this folder into `<GameDir>/mods/ExampleOverride/`.
2. Copy any vanilla file you want to modify from an unpacked `data.pack` into the same relative path inside the mod folder, for example:
   - `mods/ExampleOverride/mod.toml`
   - `mods/ExampleOverride/machines/dozer.toml`
3. Preview and validate your mod from `<GameDir>`:
   ```powershell
   .\modloader_dt.exe --check-mods
   ```
4. Launch the game with `.\modloader_dt.exe`.

You can also generate a ready-to-edit mod directly from `data.pack`:

```powershell
.\modloader_dt.exe --create-mod ExampleOverride --resource machines/dozer.toml
```
