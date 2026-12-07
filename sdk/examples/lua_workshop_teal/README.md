# Workshop Teal

Registers a custom **Workshop Teal** paint swatch beneath Dirt Town's stock 24-color palette in the forward-station paint shop.

## What It Demonstrates

- Additive paint-shop registration via `dt.paint.add(name, r, g, b)` at script initialization.
- Clean automatic restoration of the vanilla palette when the mod is disabled.

## Requirements

- **Dynamic Overlay** mode (`paint_shop_api` capability; up to 2 shared custom swatches across active mods).

## Install & Run

1. Copy this folder (or zip it) into `Dirt Town/mods/`.
2. Launch via `modloader_dt.exe` and enable **Workshop Teal** in **MODS**.
3. Visit the forward-station paint shop in local gameplay to see the custom teal swatch below the stock palette.
