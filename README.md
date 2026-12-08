# Journey planner

Your next journeys by public transport from one stop to another, on a Tessera screen: when each leaves and arrives,
the lines and the transfers. A tap on a journey shows its steps: every bus and train, from where (and which platform),
where it heads, and how long you have to change.

The journeys come from [Transitous](https://transitous.org), a free and open route planner with the timetables (and,
where the operators share them, the live times) of the Netherlands and many other countries. It needs no account and
no key.

## What it looks like

On a 4-inch Guition screen (480 × 480), from Doorn, De Wijngaard to Arnhem, Museum Arnhem. These are illustrations:
Tessera draws the real tile with its own fonts and layout, so the details differ.

| The tile | More journeys (a tap on one) | The steps (a tap in the list) |
|---|---|---|
| <img src="docs/screenshots/journeys.png" width="260" alt="Three journeys: times, a walk, bus and train chips, minutes until they leave and how long they take"> | <img src="docs/screenshots/list.png" width="260" alt="The next journeys on a panel drawn as the tile: large times, the minutes until they leave, the vehicles as darker islands with their icons, and a scroll bar with Earlier and Later"> | <img src="docs/screenshots/steps.png" width="260" alt="The steps of a journey on a panel: each stop with its time, icon and platform; each ride, walk and wait with its icon in a darker island and how long it takes; the train price under them"> |
| **Route and time** (a tap on the route at the top) | **When to leave or arrive** | **Searching a stop** (recent stops first) |
| <img src="docs/screenshots/route.png" width="260" alt="Route card: From and To with a swap key, Arrive Tomorrow 9:00, Default route"> | <img src="docs/screenshots/time.png" width="260" alt="Time picker: Leave or Arrive, the day, the time as four digits beside a key pad, minus and plus 15 and 30"> | <img src="docs/screenshots/search.png" width="260" alt="A keyboard with the four stops chosen last above it"> |

## Set up

1. In the Tessera app: **Plugins → Add with a link**, and paste the link of this repository.
2. Add **Journey planner** to your screen. Tessera builds the screen's firmware again (a few minutes).
3. In **Layout**, add a **Journeys** tile.
4. Under **From**, type the stop or station you leave from (for example `Doorn De Wijngaard`) and pick it from the
   list. Do the same under **To** (for example `Arnhem Museum Arnhem`, the stop nearest to ArtEZ in Arnhem).
5. Optional: **Walk to the stop** (minutes), so journeys you can no longer make are left out, and **Show delays**.
6. **Save & send**.

The tile shows as many journeys as fit: up to three. Give the tile a name, or it says `From → To` at the top.

## Change the route on the screen

The route set in the editor is the default. On the screen:

1. Tap the route at the top of the tile, or **Change**.
2. Tap **From** or **To**, type a few letters on the keyboard, and tap the stop you want. A second after the last key
   the planner looks it up.
3. Or tap **Swap** for the way back.

A route changed on the screen stays, also after a restart, until you tap **Default route**. It is the screen's: every
Journeys tile on that screen shows it.

## How it works

- Each journey: when you leave and arrive, large, with how long until it leaves in a badge (filled for the next one).
  Under it the vehicles as chips, with a bus or a train icon in their own colour (bus amber, train blue, tram and
  metro purple), and how long the whole journey takes (`1h 24m`). A delay of a minute or more shows as `+3` in red.
- A tap on a row opens its steps. Longer journeys have keys at the right to go a page up and down.
- While a route changed on the screen is shown, the screen asks Transitous itself, every two minutes while you can
  see it.
- Tessera asks Transitous every two minutes while a tile shows the journeys; the screen counts down on its own clock in
  between.
- When Transitous does not answer, the tile keeps the last journeys it had and says they may be old.

## Inside (for those who build on it)

The component keeps three parts apart, each a header without LVGL that `tests/` runs on a computer:

- `outbox.h`: **one queue** for everything asked of the app (the journeys, more journeys per route, a search, NS
  stations and prices). Only it sends: urgent asks first, as the minute leaves room (the app answers 20 a minute),
  with one place for timeouts and answers. Twelve asks fit in one fixed block; a full queue refuses instead of growing.
- `cache.h`: which journeys there are per route and time, and which time to ask next.
- `steps.h`: the steps of one journey as the steps card lists them.

Memory: journeys, their steps and the stops found live in the PSRAM beside the chip, not in the chip's few hundred
kilobytes that Wi-Fi needs. A set of journeys is made once and **shared** read-only by the tile and its cards (no copy
per card); at most two routes are kept, 15 journeys in the list and 96 steps an answer. When memory runs short the
plugin keeps nothing new instead of the screen stopping.

## Any size

The tile takes any size from 1x1 to the whole page and lays itself out for it: the times as large as three journeys
allow (up to six journeys on a large tile), a line per journey on a wide and low tile, and icons without line names on
a narrow one (where the arrival makes room for the minutes until it leaves).

<img src="docs/screenshots/sizes.png" width="300" alt="Three tiles: a wide low one with a line per journey, a narrow one with icons only, and a 2x2 one">

## More journeys

A tap on a journey on the tile opens a list of up to ten, with the one you tapped in pale blue. Tap one there for its
steps; Back brings you to the list again.

## Language

The tile's option **Language** sets the language of the tile and its cards: English, Nederlands, Deutsch, Français,
Español or Italiano. **As the screen** follows the language the screen is built in. After a change to a translation,
run `python3 tools/build_words.py` and commit `components/journey_planner/words.h` with it.

## Train prices (NS)

The price of the train part of each journey: second class, one way, full fare, as NS gives it. Optional:

1. Make an account at apiportal.ns.nl and subscribe to the free product **Ns-App**; copy its primary key.
2. In the tile's options, turn on **Show NS prices** and fill in **NS API key**.

The key is kept with the tile, like its other options: anyone who can open the editor can see it, and the screen sends
it with each question for a price. That is fine for the free NS key; do not use a key you also use elsewhere.

The price then stands beside the duration in the list (and on a wide tile), and under the steps. A journey with a bus
or a tram as well says "train": NS prices only trains. Station codes and prices are asked once and kept.

## Planning for later

Tap **Change** on the tile. Under the route is **Leave: Now**; tap it to choose **Leave** or **Arrive**, a day and
a time. Type the time on the key pad (the cursor moves on by itself, as on a phone), or step it by a quarter or a
half hour. With Arrive the tile shows the journeys that get there before that time. The tile then shows
the journeys from that moment, with the day and time in blue at its top. **Now** in the picker, or **Default route**,
goes back to leaving now; so does the time once it has passed.

## Good to know

- **From** and **To** are stops or stations. For an address, pick the stop nearest to it; the walk at the end is not
  in the times.
- Walks are shown like a ride, in green: to the first stop when the planner starts from another one, or from the last.
  A short walk between two rides (to another platform, from the bus station to the trains) is part of the transfer.
- Tessera takes answers of at most 64 KB, and the planner always sends every stop on the way. So the plugin asks for one
  journey at a time (a journey of 15 stops is about 20 KB). Only a journey of some 90 stops or more is too large; the
  tile then says so.
- Transitous is run by volunteers. Sometimes a train is known only from its live data and has no name: the plugin then
  calls it "Train".
- The editor shows a sketch of the tile (the first line and when it leaves); the screen draws the real one.

## Privacy

Tessera (the app in Home Assistant, not the screen) asks `api.transitous.org` for the stops you search for in the
editor or on the screen's keyboard, and for the journeys between the two stops you chose. Transitous sees the address of your Home Assistant and
those stops, nothing else. No key, account or personal data is sent to Transitous.

With **Show NS prices** on, the app also asks NS (gateway.apiportal.ns.nl), with the tile's NS API key, for the code of each
station a train of your journeys stops at (by its name) and for the price between two stations. NS sees those
stations and your key, nothing else.
