#pragma once
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/components/text/text.h"
#include "esphome/components/smart_display/plugin_api.h"
#include <cstdint>
#include <string>
#include <map>
#include <vector>
#include "steps.h"
#include "cache.h"
#include "words.h"

namespace esphome::journey_planner {

// A stop as the planner names it: its id (for the planner) and its name (for people).
struct Stop {
  std::string id, name;
  std::string kind;  // what the planner says the stop is (BUS, REGIONAL_RAIL, TRAM, ...); "" when it does not say
};

struct Route {
  Stop from, to;
  bool valid() const { return !from.id.empty() && !to.id.empty(); }
};

// A leg (steps.h): by vehicle or on foot, its mode (BUS, RAIL, WALK, ...), line, where it heads, the stop it leaves from
// and its platform, the stop it goes to and its platform there, and when it leaves (expected and planned) and arrives,
// in seconds since 1970.

// The legs of a planner's answer, from the items the app maps (tessera-plugin.yaml, fetches "trips" and "trips_later").
std::vector<Leg> legs_of(JsonArrayConst items);

// The plugin: a tile type ("journeys") with the next journeys between two stops, a card ("trip") with the steps of the
// journey a finger tapped, and a card ("route") to change the route on the screen.
//
// The route: the one chosen in the editor (the tile's options From and To), unless one was chosen on the screen. That
// one is the screen's, for every Journeys tile on it, kept in the text entity "Journey route" of plugin.yaml so it
// stays after a restart, until "Default route" on the screen. Its journeys the plugin asks for itself (the fetch
// "trips_later", from now), as the editor's route's come to the tile as its data.
// Something with a key that lit up when it was tapped, to go back a moment later.
struct Lit {
  virtual ~Lit() = default;
  virtual void unlight() = 0;
};

class JourneyPlanner : public Component, public tessera::Plugin {
 public:
  // The words of the language the tile's option Language chose ("en", "nl", ...; "auto" or "" for the screen's own),
  // from words.h; else the screen's (plugin->text).
  void set_language(const std::string &code) {
    int index = -1;
    for (int i = 0; i < LANGUAGE_COUNT; i++)
      if (code == LANGUAGES[i]) index = i;
    if (index != language_) {
      language_ = index;
      version_++;
    }
  }
  bool own_language() const { return language_ >= 0; }

  // How many journeys the screens want after the first (the tile 3, the list 5, and 5 more a tap on Later), and before
  // it (Earlier, three a tap). The journeys already there stay; only what is missing is asked (cache.h).
  void want(int later) { later_wanted_ = later; }
  int wanted() const { return later_wanted_; }
  // NS prices (the tile's option, any tile that has it on): the price in cents of a journey's train parts, from NS,
  // asked once a station and a pair of stations and kept. PRICE_WAIT while it is being asked, PRICE_NONE for none (no
  // train, a station NS does not know, no key).
  static constexpr int PRICE_WAIT = -1, PRICE_NONE = -2;
  // A tile with Show NS prices on and its NS API key (the first such tile's key counts).
  void set_ns(bool on, const std::string &key) {
    if (!on) return;
    ns_wanted_ = true;
    // Only the key's letters and digits: a space or a line pasted along with it makes NS refuse it.
    std::string clean;
    for (char c : key)
      if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) clean += c;
    if (clean.empty()) return;
    ns_on_ = true;
    if (ns_key_.empty()) ns_key_ = clean;
  }
  bool ns_on() const { return ns_on_; }
  int rail_price(const Journey &j);
  // "€ 3,90", or "€ 3,90 train" when the journey has more than trains; "" while there is none.
  std::string price_text(const Journey &j);
  // Why a journey with a train has no price (for the steps): "" when it has one or has no train; else a line saying
  // NS is being asked, does not answer (and what the app said), or does not know a station or a price.
  std::string price_problem(const Journey &j);
  // How the connection with NS is, for the route card: "" without the option; else "connected", "checking", no key,
  // or not answering (and what the app said). The plugin checks the key with one ask (a station's code).
  std::string ns_status();

  // A tile tells how many journeys it has rows for (after the first); the largest one counts.
  void want_tile(int later) { tile_wanted_ = std::max(tile_wanted_, later); }
  void want_before(int count) { before_wanted_ = count; }
  int wanted_before() const { return before_wanted_; }
  // Every journey of a route: the first answer's (`first`) and those the plugin keeps for the route and time (cache.h),
  // sorted, without the ones that left. The screens call it every tick; it is also what tells the plugin which route
  // someone looks at.
  // `every`: for a time to arrive also every journey that arrives late (the list and the steps); the tile only the
  // first one, at most ten minutes late.
  // Made anew only when something they come from changed (an answer, the first journey, the minute), and kept: the
  // screens ask every second, and copying every journey each time scatters the chip's small memory. `stamp` (if
  // given) changes with them, so a screen copies them only then.
  const std::vector<Journey> &journeys(const std::vector<Leg> &first, const Route &route, bool every = false,
                                       uint64_t *stamp = nullptr);
  // The list opened the steps of a journey: Back from them goes to the list again.
  bool from_list() const { return from_list_; }
  void set_from_list(bool on) { from_list_ = on; }
  const char *word(const char *key) const;
  // A key lights up when it is tapped, as on a phone, and goes back at the next interval (a quarter of a second on).
  void lit(Lit *what, uint32_t now_ms) {
    lit_ = what;
    lit_ms_ = now_ms;
  }
  void forget(Lit *what) {
    if (lit_ == what) lit_ = nullptr;
  }
  static constexpr int MAX_TILES = 64;

  void setup() override;
  float get_setup_priority() const override { return setup_priority::DATA; }
  void set_route(text::Text *route) { route_ = route; }
  void set_recent(text::Text *recent) { recent_ = recent; }

  // The stops chosen last on the screen, newest first (at most RECENT), kept in the text entity "Journey recent stops".
  static constexpr size_t RECENT = 5;
  const std::vector<Stop> &recent_stops() const { return recent_stops_; }
  void remember_stop(const Stop &stop);
  void on_interval(uint32_t now_ms) override;
  void on_message(JsonObjectConst message) override;

  // The journey a tap chose, by the tile's index in the layout: when it leaves.
  void choose(int tile, uint32_t departs) {
    if (tile >= 0 && tile < MAX_TILES) chosen_[tile] = departs;
  }
  uint32_t chosen(int tile) const { return tile >= 0 && tile < MAX_TILES ? chosen_[tile] : 0; }

  // The editor's route of a tile, so the route card knows it.
  void remember(int tile, const Route &route) {
    if (tile >= 0 && tile < MAX_TILES) defaults_[tile] = route;
  }
  const Route &default_route(int tile) const {
    static const Route none;
    return tile >= 0 && tile < MAX_TILES ? defaults_[tile] : none;
  }

  // The route chosen on the screen; an empty one when there is none.
  const Route &screen_route() const { return screen_; }
  bool changed() const { return screen_.valid(); }
  Route route(int tile) const { return changed() ? screen_ : default_route(tile); }
  void set_screen_route(const Route &route);
  void forget_screen_route() {
    when_ = 0;
    arrive_ = false;
    set_screen_route(Route{});
  }

  // When to leave, chosen on the screen (seconds since 1970); 0 for now. Choosing a time makes the tile's route the
  // screen's, so the plugin asks for the journeys itself. Kept with the route, until the time has passed.
  uint32_t when() const { return when_; }
  // Whether that time is when to arrive (the journeys that arrive before it) rather than when to leave.
  bool arrive() const { return when_ && arrive_; }
  void set_when(int tile, uint32_t when, bool arrive = false);

  // The journeys of the screen's route, and whether they came: "" when they did, else "waiting" or "failed".
  const std::vector<Leg> &screen_legs() const { return legs_; }
  const std::string &screen_wait() const { return wait_; }
  bool screen_stale() const { return stale_; }
  uint32_t version() const { return version_; }

  // A tile says it is on the glass, so the plugin asks for the journeys only while someone can see them.
  void seen() { seen_ms_ = millis(); }

  // Stops whose name starts with what was typed on the screen: "" while the answer came, "waiting" or "failed".
  void search(const std::string &query);
  const std::vector<Stop> &found() const { return found_; }
  const std::string &search_wait() const { return search_wait_; }

 private:
  void load();
  void save();
  void ask_trips();

  text::Text *route_{}, *recent_{};
  std::vector<Stop> recent_stops_;
  int language_ = -1, later_wanted_ = 0, tile_wanted_ = 3;
  bool from_list_ = false;
  Lit *lit_ = nullptr;
  uint32_t lit_ms_ = 0;
  Route screen_;
  uint32_t when_ = 0;
  bool arrive_ = false;
  Route defaults_[MAX_TILES];
  uint32_t chosen_[MAX_TILES] = {};
  std::vector<Leg> legs_;
  std::string wait_ = "waiting";
  bool stale_ = false, loaded_ = false;
  uint32_t version_ = 0, seen_ms_ = 0, asked_ms_ = 0, trips_ask_ = 0, search_ask_ = 0;
  // Tessera's app answers at most 20 asks of a plugin a minute on a screen (FETCH_ASKS_PER_MINUTE) and refuses the
  // rest, so the plugin keeps under that itself: the journeys of the screen's route first (urgent), the others as the
  // minute leaves room.
  bool spend(bool urgent, bool look = false);
  void pump();
  std::vector<uint32_t> asks_ms_;
  bool trips_due_ = false;
  int before_wanted_ = 0;
  // The journeys kept per route and time (at most three routes: tiles of other routes on the same page), with the
  // first answer the screens gave last, and when they last looked.
  struct Held {
    std::string key;
    Route route;
    std::vector<Leg> first;
    JourneyCache cache;
    uint32_t used_ms = 0;
    std::vector<Journey> made[2];  // as the tile shows them, and every one (the list, the steps)
    uint64_t made_stamp[2] = {~0ull, ~0ull};
  };
  std::vector<Held> held_;
  // NS: station codes by name ("?" wanted, "~" being asked, "-" none) and prices by "code|code" (cents; PRICE_WAIT,
  // PRICE_NONE, or WANTED), one ask at a time, half a minute apart after one failed.
  static constexpr int WANTED = -3;
  bool ns_on_ = false, ns_wanted_ = false;
  std::string ns_key_;
  std::map<std::string, std::string> ns_codes_;
  std::map<std::string, int> ns_prices_;
  uint32_t ns_ask_ = 0, ns_sent_ms_ = 0, ns_failed_ms_ = 0;
  std::string ns_asked_;  // the name or the pair of the ask on its way
  std::string ns_error_;  // what the app said when the last NS ask failed; "" after one that worked
  bool ns_asked_station_ = false;
  void pump_ns(uint32_t now_ms);
  std::vector<Stop> found_, found_all_, found_rail_;
  uint32_t rail_ask_ = 0;
  void merge_found();
  std::string search_wait_;
};

}  // namespace esphome::journey_planner
