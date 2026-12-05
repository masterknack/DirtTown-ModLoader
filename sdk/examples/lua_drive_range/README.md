# Drive Range

Install the example as a mod folder or ZIP. On Dirt Town Steam build `27140130`, enter a vehicle and select **Range** in the Mod Toolbar. The numbered buttons select the local drive range. **Use game setting** returns control to the game's range selector.

When a supported vehicle exposes `dt.vehicle.active().physics`, the panel also offers **Torque +20%**, **RPM limit +10%**, and **Gear ratios +10%**. The values shown come from the most recent simulation step. **Reset physics** restores the vehicle's configured values. Close the panel before driving if it captures input.

The loader discards overrides when you leave the vehicle, change maps, or unload the Lua host.
