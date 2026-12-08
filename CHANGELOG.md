# Changelog

## 0.18.0 - 2026-12-10
- The list and the steps in the tile's style. The list draws each journey with the very row the tile uses (one
  component, `JourneyRow`, for both): the times large, the minutes until it leaves in a badge (filled for the first),
  the vehicles as darker islands with their icon, how long it takes, hairlines between the journeys, on a panel of the
  tile's colour. The steps sit on the same panel; every ride, walk and wait has its icon in such an island, so a step
  and a stop are told apart at a glance. The time stays at the top right, the scroll bar at the right.
- New screenshots and store picture.
## 0.17.0 - 2026-12-10
- One queue for everything the plugin asks (`outbox.h`): the journeys, more journeys per route, a search and NS. It
  alone sends, urgent first and within the app's 20 asks a minute, and gives every answer back with the ask it
  answers; timeouts and failures in one place. A search typed on, or a route changed again, takes the place of the
  ask that still waits. Fixed size, no memory taken while it runs. Tested in `tests/test_outbox.cpp`.
- The journeys are made once per change and shared by the tile, the list and the steps instead of a copy each; the
  list points into them. Working out the next ask no longer copies every journey with its steps several times a
  second (that scattered the memory); the first answer's journeys are made once per answer.
## 0.16.2 - 2026-12-10
- Fixed: the screen could restart ("Abort") after swapping the route or paging down. The journeys, their steps and
  the stops found now live in the PSRAM beside the chip (megabytes) instead of the chip's own small memory, which
  Wi-Fi needs as well. At most two routes are kept (the one shown and the one before a swap), at most 15 journeys
  in the list, and at most 96 steps of one answer. When memory runs short nonetheless, the plugin keeps nothing new
  (no more journeys read, no other route kept) instead of the screen stopping.
## 0.16.1 - 2026-12-10
- On the tile and in the list the vehicles (and their "+2") take the room they need first; the train price shows only
  where room is left after them, and no longer runs through them. The steps always show it.

## 0.16.0 - 2026-12-10
- A scroll bar as a phone has one, the same in the list and the steps: a narrow rounded track with a key at each end (a
  chevron for a page; at the ends of the list a blue arrow for Earlier and Later) and a thumb that shows where the page
  is and how much there is. A tap on the track goes to the page there. In the steps only while there is more than a
  page.
- The journeys and the steps each on one rounded panel, with lines between them that leave its edges free, as a
  phone's list; the vehicle chips in a shade of their own on it.

## 0.15.1 - 2026-12-10
- Fewer copies in the chip's small memory: the journeys are made anew only when an answer, the first journey or the
  minute changed, and the tile copies them only then (it copied every journey every second, which could scatter the
  memory until the screen stopped with "Abort", most often after Later made the list long).

## 0.15.0 - 2026-12-10
- Searching a stop starts with the stations: each search also asks the planner for stations only, so "Amersfoort"
  gives Amersfoort Centraal, Vathorst and Schothorst first, then metro and tram stops, then the bus stops; up to twenty,
  each name once.
- The list of journeys: the time now stands at the top of the narrow column of keys, above the key up, so the journeys
  start at the top of the card; less room at their left.
- The steps: the same small chevrons in a narrow column as the list, only while there is more than a page; otherwise the
  steps take the whole width. The time stays at the top right.
- The journeys from now are asked with the time now ("trips_later"), so the plugin keeps to Tessera's eight fetches.

## 0.14.3 - 2026-12-10
- Fixed: the list of journeys and the steps stayed empty since 0.14.2 (their parts were made in a box that pointed at
  itself, not under the strip with the time).
- A card that has not heard its tile's data yet shows the first journey the tile had, and no longer tells the plugin
  there is none.

## 0.14.2 - 2026-12-10
- The list of journeys and the steps show the time now at the top right, in a narrow strip under the card's head
  (Tessera draws the head itself, and its title cannot change while a card is open); it moves on each minute.

## 0.14.1 - 2026-12-10
- The list's keys are small and in a narrow column of their own: a chevron for a page up or down, a blue arrow for
  Earlier and Later. Every journey is as wide, the first and the last too.
- The clock stands before the duration, the price before the clock on its own ("€ 16,20 train   🕒 1h 36m"), in the
  list and on a wide tile.

## 0.14.0 - 2026-12-10
- The steps as a route planner app lays them out: a walk is "Walk" with its minutes (the stop under it says where to);
  a transfer is a walk and a wait of their own, the wait with a grey clock, each with its minutes at the right; a
  stop's platform (or a bus's stop letter at a station) stands at the right of its line.

## 0.13.2 - 2026-12-10
- A stop where a bus arrives or leaves has the bus's icon, also at a station (the planner gives a station's bus stop
  the train's kinds first, so "Amersfoort, Centraal Station" looked like the train station). The end of a walk keeps
  the kind the planner says.
- A ride says where it heads in words, "82 towards Amersfoort CS", and a walk "Walk to Doorn, Centrum": with a dash
  the direction read as a stop.

## 0.13.1 - 2026-12-09
- The NS price as NS's own API definition has it: the v2 price answers with one price under "payload"
  (totalPriceInCents, travelClass, travelDiscount), asked for second class as travelClass=2.

## 0.13.0 - 2026-12-09
- NS prices from the v2 price: NS answers the v3 one with an error (HTTP 500) for the product Ns-App. A price NS
  answers with an error is not asked again until the screen starts again; after any failed NS ask the next waits ten
  minutes (it was half a minute, many asks an hour).
- Fixed: with every journey of the first answer gone, the plugin asked the planner for the journeys after the year
  1970, which it refuses (HTTP 400); it now asks from now. A failed ask is not repeated for ten minutes, and a time
  the planner would refuse is not asked at all.

## 0.12.1 - 2026-12-09
- The NS API key is taken without the spaces or line breaks pasted along with it.

## 0.12.0 - 2026-12-09
- Fixed: the list sometimes stayed short. When the planner answered with a journey that was already there, the plugin
  threw the answer away and asked the same again, over and over, which used up the minute's asks (also those of NS).
  Such an answer now stays, and the next ask goes further on. (tests/test_cache.cpp has a planner that does this.)
- The route card says how the connection with NS is: connected, checking, no key, or no connection (with what the app
  said). The plugin checks the key at once with one ask.
- Searching a stop: each stop found has the icon of what it is, as in the steps (a train for a station, a bus for a
  bus stop); up to twelve, a page at a time with keys at the right; a key beside what is typed hides the keyboard for
  more of them, and shows it again. The stops chosen last keep their icon too.

## 0.11.1 - 2026-12-09
- Under the steps of a journey with a train, a line says why it has no price yet: NS is being asked, NS does not answer
  (with what the app said: failed, refused, not_filled), NS does not know a station, or gives no price.
- A station's name goes to NS in the letters the app takes in an ask ("'s-Hertogenbosch" as "s-Hertogenbosch"), so
  the app no longer refuses it.

## 0.11.0 - 2026-12-09
- The NS API key is a tile option beside Show NS prices, no longer a field Tessera asks when the plugin is added: the
  plugin goes on a screen without one. The key is kept with the tile, so anyone who can open the editor can see it.

## 0.10.1 - 2026-12-09
- Tessera asks every input before it adds a plugin, so the NS API key cannot stay empty: without a key, type a dash
  (-). NS is asked only with Show NS prices on.

## 0.10.0 - 2026-12-08
- Train prices from NS, with the tile's new option Show NS prices and the plugin's NS API key (optional): the price of
  a journey's train parts (second class, one way, full fare) beside its duration in the list and on a wide tile, and
  under its steps. A journey with more than trains says "train". Station codes and prices are asked once and kept.

## 0.9.0 - 2026-12-08
- With a time to arrive the list (a tap on the tile) shows every journey: those that arrive in time, and the ones after
  them (five, and five more a tap on Later). The tile keeps the ones that arrive in time and one at most ten minutes
  late.
- The rows of the list use the whole width; only the first and the last leave room for the keys beside them.
- Change on the tile is a key: a pale blue pill, larger and easier to tap.

## 0.8.2 - 2026-12-08
- On a narrow tile the times and the minutes until a journey leaves no longer lie over each other: the arrival makes
  room first, then the badge.
- New screenshots of the list, the steps and the tile at different sizes.

## 0.8.1 - 2026-12-08
- In the list a journey lights up grey when tapped, as a key does, and its steps open a moment later. The journey
  tapped on the tile is no longer marked in pale blue.

## 0.8.0 - 2026-12-08
- The tile follows its size on the grid. The times are as large as they can be while three journeys fit (on a large
  tile the headline's size, up to six journeys, all asked for). A wide, low tile (a row of the grid) shows a line per
  journey with the vehicles beside the times when that fits more. A narrow tile (one cell wide) shows the vehicles as
  icons without their lines and leaves out the duration and the word Change (a tap on the head still changes the route).

## 0.7.1 - 2026-12-08
- The list of journeys fills its page: six journeys, each a sixth of the height and the whole width, in two lines as on
  the tile: the times large with the minutes until it leaves (within the hour) at the right, and under them the
  vehicles as chips with their lines and how long the journey takes.

## 0.7.0 - 2026-12-08
- The journeys are asked far less often, and never again for opening or closing the list or the steps. The plugin keeps
  the journeys of a route and time (up to three routes) and asks only for what is missing: three after the first for
  the tile, five for the list (six journeys), five more a tap on Later, three before a tap on Earlier. A journey
  leaving within half an hour is refreshed every two minutes, within two hours every ten, further away once; one that
  has left falls away without asking anything. Nothing is asked while no tile or card of the plugin is on the glass;
  coming back refreshes only what is old. (cache.h, tested in tests/test_cache.cpp.)
- The list opens with six journeys (was ten).
- A transfer with a walk and a wait says them on two lines: "Transfer: 2 min walk", then "Wait 4 min".

## 0.6.0 - 2026-12-08
- The list of journeys has Earlier and Later, as a route planner app has: on its first page the key at the top asks for
  three journeys before the first (while they can still be made), on its last page the key at the foot for five more.
- The tile's head names the stops without their town ("De Wijngaard → Utrecht Centraal"), so the route fits.
- A search for a stop starts with the stops chosen last on this screen (five, newest first): a tap takes one without
  typing.

## 0.5.1 - 2026-12-07
- Fixed: "The planner does not answer" after opening the list of journeys. Tessera's app answers at most 20 asks of a
  plugin a minute and refused the rest; the plugin now keeps under that itself (the route's journeys first, the ones
  after them as the minute leaves room), and the list goes on from where it was instead of asking every journey again.

## 0.5.0 - 2026-12-07
- A tap on a journey opens a list of up to ten journeys, one line each (when it leaves and arrives, its vehicles, how
  long it takes), the one tapped in pale blue; a tap there opens its steps, and Back goes to the list again. While the
  list is open the plugin asks the planner for more journeys.
- The tile's option Language: English, Nederlands, Deutsch, Français, Español or Italiano, or as the screen.
- A transfer says what it is made of: "Transfer: 2 min walk, 4 min wait".

## 0.4.6 - 2026-12-07
- "Now" in the time picker puts today and the time of this minute in the field and stays; "Done" takes it. Leaving at
  this minute is leaving now, so the tile follows the clock again.

## 0.4.5 - 2026-12-07
- The time picker works as a phone's time field: the time as four digits beside a key pad. Typing fills the digits from
  the left and the cursor moves on by itself (a 7 for the hour is 07); a tap on a digit puts the cursor there, and
  ⌫ takes it one back. Under the time −15 and +15, −30 and +30 minutes. A time today that has passed is taken as
  tomorrow's.

## 0.4.4 - 2026-12-07
- A tram and a metro are told apart from a train, and a ferry from a bus: each has its own icon (Material Design Icons
  tram, subway-variant, ferry) on a screen whose icons hold it. Tessera's icon set has only the bus and the train so
  far, so until it has the others a sign of a letter in the kind's colour stands in: a purple T for a tram, a purple M
  for a metro, a blue F (V in Dutch) for a ferry. A walk takes the walking figure once the set has it.

## 0.4.3 - 2026-12-07
- Every stop in the steps has the icon of what it is, in its colour: a train for a station, a bus for a bus stop, a
  tram or metro for theirs (as the planner says it), a pin where it does not say. The rides and walks stand one column
  further in, under their stop.

## 0.4.2 - 2026-12-07
- The steps are laid out as a route planner app does: where you leave and from which platform, the ride and how long it
  takes, where you arrive and on which platform (8, 8a; a bus's stop letter at a station). Between two rides one line
  "Transfer 6 min": a short walk to another platform or from the bus station to the trains is part of it. A stop is
  said once: the next line then only says the platform it leaves from.
- On the tile a walk is its icon alone, and the walks of a transfer are left out.
- The badge with the minutes until you leave only shows within the hour.
- Times without a leading zero: 7:05, not 07:05.
- With a time to arrive: the journeys that arrive closest before it, and one that arrives at most ten minutes after
  it; with none that close, only journeys that arrive in time.

## 0.4.1 - 2026-12-07
- On the route card the keys light up a shade when tapped (the keyboard, the swap key, the time picker's keys,
  Now and Done), as on a phone, and go back a moment later.

## 0.4.0 - 2026-12-07
- Plan for later: "Leave" on the route card opens a picker: Leave or Arrive at the top (two halves of one pill), the
  day (back and forward, up to two weeks), the time (an hour or a quarter back and on), "Now" and "Done". With Arrive
  the tile shows the journeys that arrive before that time, the last one closest to it. The tile's head then starts with that day and time
  in blue, and a journey on another day says which. Once the time has passed, the tile plans from now again.
- The route card is new: From and To in one panel with a round key to swap them, when to leave in a panel under it,
  and "Default route" at the foot.
- Walks are shown, like a ride, with a walking figure in green: on the tile as a chip with its minutes, and in the
  steps with where to and how long. A journey that starts at another stop than From now shows the walk to it.
- The badge always says how many minutes until you leave, also past an hour (the clock time is already at the left).
- The steps are larger, say how long each ride and walk takes at the right, and "Wait 16 min" between two legs instead
  of "Change: 16 min". A stop where one leg ends and the next starts at once is said once.
- A ferry is now a softer blue; green is the walk's.

## 0.3.5 - 2026-12-07
- The journeys fill the tile to its foot: the room left under the last one is shared out between them, with the line
  halfway between two journeys.

## 0.3.4 - 2026-12-07
- Fixed: two journeys could show as one (wrong times, too many vehicles, fewer rows). The journeys of each answer are
  now made apart and only then put in order; legs of different answers are never joined into one journey.

## 0.3.3 - 2026-12-07
- Three journeys on a 2x2 tile of a 4-inch screen: when fewer than three fit, the tile turns compact (less air between
  and inside the journeys, chips just as high as their icon; the times keep their size). Larger tiles keep the roomy
  look.

## 0.3.2 - 2026-12-07
- One journey per ask: the planner always sends every stop on the way, so the smallest ask keeps the answer far
  under the 64 KB Tessera takes (a journey of 15 stops is about 20 KB). The journeys after it come one ask at a time,
  up to four in all.
- When an answer is too large after all (a journey of some 90 stops or more), the tile says so.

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
