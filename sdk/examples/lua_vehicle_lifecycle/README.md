# Vehicle Delivery

Copy this folder into `mods/`, or package its manifest and script in a mod ZIP.
Start local gameplay through Dynamic Overlay on full Steam build `27140130`.
Open **Delivery** from the mod toolbar and select **Dirt bike**, **Pick-up**, or
**Loader**. Choose **Deliver vehicle** for the
native delivery point, **Spawn in front** for a location 6 m ahead, or set **X**
and **Z** and click **Spawn at coordinates**. If the game is paused, resume
to let the simulation process the request. The panel shows the resulting
position and a **Send vehicle back** button. Leave the seat before returning it.
The example tracks its vehicle only for the current map session. That reference
expires when the map unloads, so the example cannot return a vehicle after a
reload. Newly placed vehicles receive a local player owner for the game's save
system. This applies to placements made with v0.8.11-dev6 or later.
Delivery and return require local gameplay. When session classification is
available, the panel explains when those actions are unavailable.

The mod reads shared roster snapshots through `dt.entity` and polls results
from `dt.vehicle.spawn` and `dt.vehicle.remove`.
