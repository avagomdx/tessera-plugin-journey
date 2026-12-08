#pragma once
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/components/text/text.h"
#include "esphome/components/smart_display/plugin_api.h"
#include <cstdint>
#include <string>
#include <vector>
#include "steps.h"
#include "words.h"

namespace esphome::journey_planner {

// A stop as the planner names it: its id (for the planner) and its name (for people).
struct Stop {
  std::string id, name;
};

struct Route {
  Stop from, to;
  bool valid() const { return !from.id.empty() && !to.id.empty(); }
};

// A leg (steps.h): by vehicle or on foot, its mode (BUS, RAIL, WALK, ...), line, where it heads, the stop it leaves from
// and its platform, the stop it goes to and its platform there, and when it leaves (expected and planned) and arrives,
// in seconds since 1970.

// The legs of a planner's answer, from the items the app maps (tessera-plugin.yaml, fetches "trips" and "trips_for").
std::vector<Leg> legs_of(JsonArrayConst items);

// The plugin: a tile type ("journeys") with the next journeys between two stops, a card ("trip") with the steps of the
// journey a finger tapped, and a card ("route") to change the route on the screen.
//
// The route: the one chosen in the editor (the tile's options From and To), unless one was chosen on the screen. That
// one is the screen's, for every Journeys tile on it, kept in the text entity "Journey route" of plugin.yaml so it
// stays after a restart, until "Default route" on the screen. Its journeys the plugin asks for itself (the fetch
// "trips_for"), as the editor's route's come to the tile as its data.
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

  // How many journeys to ask for after the first: three for the tile, more while the list of journeys is open.
  // More than before goes on from where the last round stopped, without asking the ones there again.
  void want(int later);
  int wanted() const { return later_wanted_; }
  // The list's "Earlier": the journeys before the first, `count` of them (three more a tap; 0 when the list closes),
  // asked one at a time with "arrive by" the first one's arrival.
  void want_before(int count);
  int wanted_before() const { return before_wanted_; }
  const std::vector<std::vector<Leg>> &before(const Route &route, uint32_t arrival);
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

  // The journeys after `after` (seconds since 1970) for a route: a tile asks, the plugin asks the app at most every two
  // minutes for the same route, and at once for another route or time. The legs of each answer apart, so legs of
  // different answers never end up in one journey. Empty while none came.
  // With `earlier`: the journeys that arrive before `after` instead, for a time to arrive.
  const std::vector<std::vector<Leg>> &later(const Route &route, uint32_t after, bool earlier = false);
  // For a time to arrive: the journeys that leave after `after` (the one that arrives last before the time) while they
  // still arrive before it, and the first one after it: the planner's "arrive by" gives only those before. Asked one
  // at a time, as `later`.
  const std::vector<std::vector<Leg>> &just_after(const Route &route, uint32_t after);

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
  int language_ = -1, later_wanted_ = 3;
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
  // The journeys after the first ones ("trips_later"), asked one at a time: for which route and time, the legs that
  // came, the ones of the ask on its way (they take the place of the old ones when the first answer comes), and how
  // many asks this round made.
  void ask_later(uint32_t after);
  Route later_route_;
  bool later_earlier_ = false;
  std::string later_key_;
  std::vector<std::vector<Leg>> later_legs_, later_next_;
  uint32_t later_ask_ = 0, later_ms_ = 0;
  int later_round_ = 0;
  // Tessera's app answers at most 20 asks of a plugin a minute on a screen (FETCH_ASKS_PER_MINUTE) and refuses the
  // rest, so the plugin keeps under that itself: the journeys of the route first (urgent), the ones after them as the
  // minute leaves room. An ask that has to wait waits here (its moment, 0 for none) and goes in pump().
  bool spend(bool urgent);
  void pump();
  std::vector<uint32_t> asks_ms_;
  bool trips_due_ = false;
  uint32_t later_due_ = 0, after_due_ = 0, later_resume_ = 0, later_sent_ms_ = 0, after_sent_ms_ = 0;
  Route before_route_;
  std::string before_key_;
  std::vector<std::vector<Leg>> before_legs_;
  uint32_t before_ask_ = 0, before_due_ = 0, before_sent_ms_ = 0, before_resume_ = 0;
  int before_wanted_ = 0;
  void ask_after(uint32_t after);
  Route after_route_;
  std::string after_key_;
  std::vector<std::vector<Leg>> after_legs_, after_next_;
  uint32_t after_ask_ = 0, after_ms_ = 0;
  int after_round_ = 0;
  std::vector<Stop> found_;
  std::string search_wait_;
};

}  // namespace esphome::journey_planner
