# Changelog

## 0.3.1 - 2026-12-07
- Fixed: "No journeys found" on a route with long bus and train lines. Its answer grew over the 64 KB Tessera takes, so
  the tile kept journeys that had all left. It now asks for two journeys at a time, and the two after them separately.
- When the journeys the tile has have all left and new ones are not in yet, it says it is waiting for the planner.

## 0.3.0 - 2026-12-07
- A new look: per journey the times large with an arrow icon, how long until it leaves in a badge, the vehicles as
  chips with a bus or a train icon in their own colour (bus amber, train blue, tram and metro purple), and how long
  the whole journey takes. A thin line between the journeys.
- The steps show the icon of each bus and train too.
- No more empty boxes: arrows are icons, or a dash where the font has no arrow.

## 0.2.0 - 2026-12-07
- Change the route on the screen: tap the route at the top of the tile (or **Change**). Search a stop with the keyboard
  and tap it, or tap **Swap** for the way back.
- A route changed on the screen stays, also after a restart, until **Default route**; it is the same for every Journeys
  tile on that screen. The route in the editor is the default.

## 0.1.0 - 2026-12-07
- First version: the next journeys between two stops from Transitous, as many as fit, and their steps on a tap.
