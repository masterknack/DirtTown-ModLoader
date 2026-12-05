# Vehicle Delivery

Copy this folder into `mods/`, or package its manifest and script in a mod ZIP.
Start local gameplay through Dynamic Overlay on full Steam build `27140130`.
Open **Delivery** from the mod toolbar and select **Dirt bike**, **Pick-up**, or
**Loader**. Choose **Deliver vehicle** for the
native delivery point, **Spawn in front** for a location 6 m ahead, or set **X**
and **Z** and click **Spawn at coordinates**. If the game is paused, resume
to let the simulation process the request. The panel shows the resulting
position and a **Send vehicle back** button. Leave the seat before returning it.
The game handles saving according to its normal rules.

The mod reads shared roster snapshots through `dt.entity` and polls results
from `dt.vehicle.spawn` and `dt.vehicle.remove`.
