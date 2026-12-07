# Vehicle Dashboard `1.0.0`

Authentic 3-dial analog instrument cluster HUD for **Dirt Town** rendered via `ui.canvas` vector primitives.

## Gauges

- **Left Dial — Tachometer (`RPM x1000`):** Smooth damped analog needle, progress arc, redline sector, and live digital RPM readout.
- **Center Dial — Speedometer & Trip Computer:** Adaptive scale (`40..120` km/h or mph based on vehicle top speed), progress arc, analog needle, and center LCD box showing **Speed**, **Odometer (`km`/`mi`)**, and **Engine Hours (`mth`)** saved per vehicle per map.
- **Right Dial — Circular Fuel Gauge (`E / 1/2 / F`):** Simulated diesel burn rate (`L/h` or `gal/h`) driven by engine idle + RPM/speed load, flashing **`LOW FUEL`** reserve alert below `15%`, and **`Ctrl+R`** refuel shortcut (customizable).

## Settings

Click the gear icon next to **Vehicle Dashboard** in **MODS** or **ESC -> MODS** to configure units (Metric/Imperial), HUD scale (`0.65x`–`2.00x`), corner/custom coordinates, opacity, tank capacity, consumption rate, refuel hotkey, or hiding the vanilla `vehicle_hud` card.
