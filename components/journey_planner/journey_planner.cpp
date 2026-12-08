#include "journey_planner.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace esphome::journey_planner {

using tessera::Font;

// A word of the plugin in the language the tile chose, or the screen's (JourneyPlanner::word).
static const char *T(const tessera::Plugin *plugin, const char *key) {
  return static_cast<const JourneyPlanner *>(plugin)->word(key);
}

const char *JourneyPlanner::word(const char *key) const {
  if (language_ >= 0)
    for (const Word &w : WORDS)
      if (strcmp(w.key, key) == 0) return w.text[language_];
  return text(key);
}
using tessera::Tone;
namespace ui = tessera::ui;

// ---- The data ----

std::vector<Leg> legs_of(JsonArrayConst items) {
  std::vector<Leg> out;
  for (JsonObjectConst item : items) {
    Leg leg;
    leg.mode = item["mode"] | "";
    leg.line = item["line"] | "";
    leg.head = item["head"] | "";
    leg.from = item["from"] | "";
    leg.track = item["track"] | "";
    leg.to = item["to"] | "";
    leg.end_track = item["end_track"] | "";
    leg.from_kind = item["from_kind"] | "";
    leg.to_kind = item["to_kind"] | "";
    leg.at = item["at"] | 0u;
    leg.plan = item["plan"] | 0u;
    leg.end = item["end"] | 0u;
    // A walk of less than a minute (along one platform, to the same stop) is no step.
    if (leg.mode == "WALK" && leg.end < leg.at + 60) continue;
    if (leg.at) out.push_back(std::move(leg));
  }
  return out;
}

struct Journey {
  std::vector<Leg> legs;
  uint32_t departs() const { return legs.empty() ? 0 : legs.front().at; }
  uint32_t arrives() const { return legs.empty() ? 0 : legs.back().end; }
  int transfers() const { return legs.empty() ? 0 : static_cast<int>(legs.size()) - 1; }
};

// The legs back into journeys. A journey's legs follow each other in time; the next journey starts where a leg leaves
// before the one before it, or from the same stop as the journey's first leg.
static std::vector<Journey> journeys_of(const std::vector<Leg> &legs) {
  std::vector<Journey> out;
  for (const Leg &leg : legs) {
    const bool fresh = out.empty() || out.back().legs.empty() || leg.at < out.back().legs.back().at ||
                       leg.from == out.back().legs.front().from;
    if (fresh) out.emplace_back();
    out.back().legs.push_back(leg);
  }
  std::stable_sort(out.begin(), out.end(), [](const Journey &a, const Journey &b) { return a.departs() < b.departs(); });
  return out;
}

static std::string duration_text(const tessera::Plugin *plugin, uint32_t seconds);

// What a leg is called: its line, or the kind of vehicle where the planner has no name for it ("?"); a walk is how
// long it takes ("6 min").
static std::string name_of(const tessera::Plugin *plugin, const Leg &leg) {
  if (leg.mode == "WALK") return duration_text(plugin, leg.end > leg.at ? leg.end - leg.at : 0);
  if (!leg.line.empty() && leg.line != "?") return leg.line;
  if (leg.mode == "BUS" || leg.mode == "COACH") return T(plugin, "bus");
  if (leg.mode == "FERRY") return T(plugin, "ferry");
  if (leg.mode == "TRAM") return T(plugin, "tram");
  if (leg.mode == "SUBWAY" || leg.mode == "METRO") return T(plugin, "metro");
  return T(plugin, "train");
}

// "1h 12m" for a journey of an hour and twelve minutes ("1u 12m" in Dutch), "45 min" below an hour.
static std::string duration_text(const tessera::Plugin *plugin, uint32_t seconds) {
  const uint32_t minutes = (seconds + 30) / 60;
  if (minutes < 60) return tessera::format(T(plugin, "minutes"), static_cast<long>(minutes));
  const std::string hours = tessera::fill(T(plugin, "duration"), "h", std::to_string(minutes / 60));
  char mins[4];
  snprintf(mins, sizeof mins, "%02u", static_cast<unsigned>(minutes % 60));
  return tessera::fill(hours.c_str(), "m", mins);
}

// Icons of Tessera's set.
static constexpr uint32_t ICON_BUS = 0xF00E7, ICON_TRAIN = 0xF052C, ICON_ARROW = 0xF0054, ICON_CLOCK = 0xF0150,
                          ICON_NEXT = 0xF0142, ICON_WALK = 0xF0583, ICON_RUN = 0xF070E, ICON_STOP = 0xF034E,
                          ICON_TRAM = 0xF052D, ICON_METRO = 0xF04DF, ICON_FERRY = 0xF0213;

// The kinds of vehicle the tile tells apart, each with its icon and colour: a bus in amber, a train in blue, a tram and a
// metro in purple, a ferry in a softer blue, and a walk in green. The colours are the same in light and dark.
enum class Vehicle : uint8_t { BUS, RAIL, TRAM, METRO, FERRY, WALK };

static Vehicle vehicle_of(const std::string &mode) {
  if (mode == "WALK") return Vehicle::WALK;
  if (mode == "BUS" || mode == "COACH") return Vehicle::BUS;
  if (mode == "TRAM" || mode == "FUNICULAR" || mode == "CABLE_CAR" || mode == "AERIAL_LIFT") return Vehicle::TRAM;
  if (mode == "SUBWAY" || mode == "METRO") return Vehicle::METRO;
  if (mode == "FERRY") return Vehicle::FERRY;
  return Vehicle::RAIL;
}

// The icon of a kind (Material Design Icons: tram, subway-variant, ferry, walk). Tessera's set has the bus and the train;
// a screen whose icons hold the others draws those, one whose icons do not draws a sign of a letter in its colour
// instead (sign_of), as a stop's sign has. A walk without its own icon takes the running figure, which the set has.
static bool has_icon(uint32_t codepoint) {
  return ui::covers(ui::icon(codepoint), Font::ICON_SMALL);
}
static uint32_t icon_of(Vehicle v) {
  switch (v) {
    case Vehicle::WALK: return has_icon(ICON_WALK) ? ICON_WALK : ICON_RUN;
    case Vehicle::BUS: return ICON_BUS;
    case Vehicle::TRAM: return ICON_TRAM;
    case Vehicle::METRO: return ICON_METRO;
    case Vehicle::FERRY: return ICON_FERRY;
    default: return ICON_TRAIN;
  }
}
// The icon to draw for a kind, or "" when the screen has none for it: then its letter sign.
static std::string glyph_of(Vehicle v) {
  const uint32_t codepoint = icon_of(v);
  return has_icon(codepoint) ? ui::icon(codepoint) : std::string();
}
// The letter of a kind's sign ("M" for a metro), from the translations: "" for a kind that always has its icon.
static std::string letter_of(const tessera::Plugin *plugin, Vehicle v) {
  switch (v) {
    case Vehicle::TRAM: return T(plugin, "tram_letter");
    case Vehicle::METRO: return T(plugin, "metro_letter");
    case Vehicle::FERRY: return T(plugin, "ferry_letter");
    default: return "";
  }
}

// A sign: a small square of a kind's colour with its letter in white, where a screen has no icon for the kind. It stands
// in the icon's box (x, y the box's top left, `box` its height), as high as the box's capital letters.
struct Sign {
  lv_obj_t *block{}, *letter{};
  void create(lv_obj_t *parent) {
    block = ui::block(parent, theme::MARK_PURPLE);
    letter = ui::label(parent, Font::BODY, theme::ON_ACCENT);
    lv_obj_set_style_text_align(letter, LV_TEXT_ALIGN_CENTER, 0);
    hide();
  }
  int side() const { return ui::line_height(Font::BODY) + ui::px(2); }
  void show(const std::string &text, theme::Role fill, int x, int y, int box) {
    const int a = side();
    lv_obj_set_size(block, a, a);
    lv_obj_set_pos(block, x, y + (box - a) / 2);
    lv_obj_set_style_radius(block, ui::px(5), 0);
    ui::set_fill(block, Tone::NORMAL, fill);
    ui::set_text(letter, text);
    ui::set_color(letter, theme::ON_ACCENT);
    lv_obj_set_size(letter, a, ui::line_height(Font::BODY));
    lv_obj_set_pos(letter, x, y + (box - ui::line_height(Font::BODY)) / 2);
    lv_obj_remove_flag(block, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(letter, LV_OBJ_FLAG_HIDDEN);
  }
  void hide() {
    if (!block) return;
    lv_obj_add_flag(block, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(letter, LV_OBJ_FLAG_HIDDEN);
  }
};
static theme::Role mark_of(Vehicle v) {
  switch (v) {
    case Vehicle::BUS: return theme::MARK_AMBER;
    case Vehicle::TRAM:
    case Vehicle::METRO: return theme::MARK_PURPLE;
    case Vehicle::FERRY: return theme::ENERGY_GRID;
    case Vehicle::WALK: return theme::MARK_GREEN;
    default: return theme::MARK_BLUE;
  }
}

// An arrow the font has, else a dash: a font without the sign draws an empty box.
static std::string arrow(Font font) { return ui::covers("→", font) ? " → " : " - "; }

// A time of day as the screen writes it, without a leading zero: "7:05", not "07:05".
static std::string clock_of(uint32_t epoch) {
  std::string text = tessera::clock_text(epoch);
  if (text.size() >= 4 && text[0] == '0' && text[1] >= '0' && text[1] <= '9') text.erase(0, 1);
  return text;
}

// "Tomorrow" and a day ("Tue 8 Dec") in the tile's language, else the screen's.
static std::string part_of(const char *list, int index) {
  std::string part;
  int at = 0;
  for (const char *c = list; *c; c++) {
    if (*c == '|') {
      if (at++ == index) return part;
      part.clear();
    } else {
      part += *c;
    }
  }
  return at == index ? part : std::string();
}
static std::string tomorrow_of(const tessera::Plugin *plugin) {
  const auto *p = static_cast<const JourneyPlanner *>(plugin);
  return p->own_language() ? std::string(p->word("tomorrow")) : tessera::days_text(1);
}
static std::string date_of(const tessera::Plugin *plugin, uint32_t epoch) {
  const auto *p = static_cast<const JourneyPlanner *>(plugin);
  if (!p->own_language()) return tessera::date_text(epoch);
  const tessera::LocalTime t = tessera::local_time(epoch);
  return part_of(p->word("weekdays"), t.weekday - 1) + " " + std::to_string(t.day) + " " +
         part_of(p->word("months"), t.month - 1);
}

// A chosen time to leave as words: "Today 18:30", "Tomorrow 07:15", "vr 11 dec 09:00".
static std::string when_text(const tessera::Plugin *plugin, uint32_t when) {
  const int32_t days = tessera::days_from_today(when);
  const std::string day = days == 0 ? T(plugin, "today") : days == 1 ? tomorrow_of(plugin) : date_of(plugin, when);
  return day + " " + clock_of(when);
}

// A stop's name without its town, for the tile's head where room is short: "Doorn, De Wijngaard" is "De Wijngaard"
// (the planner writes the town first, before a comma). A name without one stays whole.
static std::string short_stop(const std::string &name) {
  const size_t comma = name.rfind(", ");
  if (comma == std::string::npos || comma + 2 >= name.size()) return name;
  return name.substr(comma + 2);
}

// The list's title: "Next journeys", or the time chosen ("Leave Tomorrow 7:30").
static std::string list_title(const JourneyPlanner *plugin) {
  const uint32_t when = plugin->when();
  if (!when) return T(plugin, "list_title");
  return tessera::fill(T(plugin, plugin->arrive() ? "arrive_head" : "leave_head"), "when", when_text(plugin, when));
}

// How late the first vehicle leaves, a minute or more: "+3". A walk is never late.
static int late_minutes(const Journey &j) {
  for (const Leg &leg : j.legs) {
    if (leg.mode == "WALK") continue;
    if (!leg.plan || leg.at < leg.plan + 60) return 0;
    return static_cast<int>((leg.at - leg.plan) / 60);
  }
  return 0;
}

static void shown(lv_obj_t *obj, bool show) {
  if (show) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

// An empty box that holds a group of parts, so the group shows or hides as one. It takes no taps: they reach the card.
static lv_obj_t *group(lv_obj_t *parent, int width, int height) {
  lv_obj_t *box = lv_obj_create(parent);
  lv_obj_remove_style_all(box);
  lv_obj_set_size(box, width, height);
  lv_obj_set_pos(box, 0, 0);
  lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
  return box;
}

// A stop the person chose in the editor ({"value", "label"}); an empty one while none is chosen.
static Stop stop_of(JsonVariantConst pick) {
  Stop stop;
  if (pick.is<JsonObjectConst>()) {
    stop.id = pick["value"] | "";
    stop.name = pick["label"] | "";
  } else {
    stop.id = pick | "";
  }
  if (stop.name.empty()) stop.name = stop.id;
  return stop;
}

// ---- The plugin: the route chosen on the screen ----

// The text entity holds "from id|from name|to id|to name".
void JourneyPlanner::load() {
  loaded_ = true;
  // The recent stops: "id|name|id|name|...".
  if (recent_) {
    std::vector<std::string> parts;
    std::string part;
    for (char ch : recent_->state) {
      if (ch == '|') {
        parts.push_back(part);
        part.clear();
      } else {
        part += ch;
      }
    }
    parts.push_back(part);
    for (size_t i = 0; i + 1 < parts.size() && recent_stops_.size() < RECENT; i += 2)
      if (!parts[i].empty()) recent_stops_.push_back({parts[i], parts[i + 1]});
  }
  if (!route_) return;
  std::vector<std::string> parts;
  std::string part;
  for (char ch : route_->state) {
    if (ch == '|') {
      parts.push_back(part);
      part.clear();
    } else {
      part += ch;
    }
  }
  parts.push_back(part);
  if (parts.size() >= 4) screen_ = Route{{parts[0], parts[1]}, {parts[2], parts[3]}};
  if (parts.size() >= 5) when_ = static_cast<uint32_t>(strtoul(parts[4].c_str(), nullptr, 10));
  if (parts.size() >= 6) arrive_ = parts[5] == "a";
  version_++;
}

void JourneyPlanner::set_screen_route(const Route &route) {
  screen_ = route;
  legs_.clear();
  wait_ = "waiting";
  stale_ = false;
  asked_ms_ = 0;
  version_++;
  save();
  tessera::refresh();
}

void JourneyPlanner::remember_stop(const Stop &stop) {
  if (stop.id.empty()) return;
  recent_stops_.erase(std::remove_if(recent_stops_.begin(), recent_stops_.end(),
                                     [&](const Stop &s) { return s.id == stop.id; }),
                      recent_stops_.end());
  recent_stops_.insert(recent_stops_.begin(), stop);
  if (recent_stops_.size() > RECENT) recent_stops_.resize(RECENT);
  if (!recent_) return;
  // As many as fit the entity's 255 characters, newest first.
  auto clean = [](std::string text, size_t most) {
    std::replace(text.begin(), text.end(), '|', '/');
    return text.substr(0, most);
  };
  std::string value;
  for (const Stop &s : recent_stops_) {
    const std::string part = clean(s.id, 60) + "|" + clean(s.name, 40);
    if (value.size() + part.size() + 1 > 255) break;
    value += (value.empty() ? "" : "|") + part;
  }
  recent_->make_call().set_value(value).perform();
}

void JourneyPlanner::set_when(int tile, uint32_t when, bool arrive) {
  if (!screen_.valid()) screen_ = default_route(tile);
  if (!screen_.valid()) return;
  when_ = when;
  arrive_ = when && arrive;
  legs_.clear();
  wait_ = "waiting";
  stale_ = false;
  asked_ms_ = 0;
  version_++;
  save();
  tessera::refresh();
}

// The text entity: "from id|from name|to id|to name|when|d" (when: seconds since 1970, 0 for now; d to leave then, a to
// arrive by then).
void JourneyPlanner::save() {
  if (!route_) return;
  auto clean = [](std::string text) {
    std::replace(text.begin(), text.end(), '|', '/');
    return text.substr(0, 50);
  };
  const std::string value = screen_.valid() ? clean(screen_.from.id) + "|" + clean(screen_.from.name) + "|" +
                                                  clean(screen_.to.id) + "|" + clean(screen_.to.name) + "|" +
                                                  std::to_string(when_) + (arrive_ ? "|a" : "|d")
                                            : std::string();
  route_->make_call().set_value(value).perform();
}

static std::string iso_time(uint32_t epoch);

// The asks of the last minute; an urgent one may take the whole of ASK_LIMIT, the others leave room for it.
static constexpr size_t ASK_LIMIT = 16, ASK_LIMIT_LATER = 12;

bool JourneyPlanner::spend(bool urgent) {
  const uint32_t now_ms = millis();
  asks_ms_.erase(std::remove_if(asks_ms_.begin(), asks_ms_.end(), [&](uint32_t at) { return now_ms - at >= 60000; }),
                 asks_ms_.end());
  if (asks_ms_.size() >= (urgent ? ASK_LIMIT : ASK_LIMIT_LATER)) return false;
  asks_ms_.push_back(now_ms);
  return true;
}

void JourneyPlanner::ask_trips() {
  trips_due_ = true;
  asked_ms_ = millis();
  pump();
}

void JourneyPlanner::pump() {
  const uint32_t now_ms = millis();
  // An answer that never came (20 seconds): the round ends there; the next one tries again.
  if (later_ask_ && now_ms - later_sent_ms_ > 20000) later_ask_ = 0;
  if (after_ask_ && now_ms - after_sent_ms_ > 20000) after_ask_ = 0;
  if (trips_due_ && !screen_.valid()) trips_due_ = false;
  if (trips_due_ && spend(true)) {
    trips_due_ = false;
    JsonDocument request;
    // A time chosen: the journeys from then on ("trips_later" takes a time); else from now.
    request["ask"] = !when_ ? "fetch:trips_for" : arrive_ ? "fetch:trips_by" : "fetch:trips_later";
    request["data"]["from"] = screen_.from.id;
    request["data"]["to"] = screen_.to.id;
    if (when_) request["data"]["time"] = iso_time(when_);
    trips_ask_ = tessera::send(this, request.as<JsonObjectConst>());
    asked_ms_ = now_ms;
    if (!trips_ask_) wait_ = "failed";
  }
  if (later_due_ && !later_ask_ && spend(false)) {
    JsonDocument request;
    request["ask"] = later_earlier_ ? "fetch:trips_by" : "fetch:trips_later";
    request["data"]["from"] = later_route_.from.id;
    request["data"]["to"] = later_route_.to.id;
    request["data"]["time"] = iso_time(later_due_);
    later_due_ = 0;
    later_ask_ = tessera::send(this, request.as<JsonObjectConst>());
    later_sent_ms_ = now_ms;
    later_round_++;
  }
  if (before_ask_ && now_ms - before_sent_ms_ > 20000) before_ask_ = 0;
  if (before_due_ && !before_ask_ && spend(false)) {
    JsonDocument request;
    request["ask"] = "fetch:trips_by";
    request["data"]["from"] = before_route_.from.id;
    request["data"]["to"] = before_route_.to.id;
    request["data"]["time"] = iso_time(before_due_);
    before_due_ = 0;
    before_ask_ = tessera::send(this, request.as<JsonObjectConst>());
    before_sent_ms_ = now_ms;
  }
  if (after_due_ && !after_ask_ && spend(false)) {
    JsonDocument request;
    request["ask"] = "fetch:trips_later";
    request["data"]["from"] = after_route_.from.id;
    request["data"]["to"] = after_route_.to.id;
    request["data"]["time"] = iso_time(after_due_);
    after_due_ = 0;
    after_ask_ = tessera::send(this, request.as<JsonObjectConst>());
    after_sent_ms_ = now_ms;
    after_round_++;
  }
}

void JourneyPlanner::want_before(int count) {
  const bool more = count > before_wanted_;
  before_wanted_ = count;
  if (!count) {
    before_legs_.clear();
    before_key_.clear();
    before_due_ = 0;
    before_resume_ = 0;
    return;
  }
  // Go on from the earliest that came.
  if (more && before_resume_ && !before_ask_ && !before_due_) {
    before_due_ = before_resume_;
    before_resume_ = 0;
    pump();
  }
}

const std::vector<std::vector<Leg>> &JourneyPlanner::before(const Route &route, uint32_t arrival) {
  static const std::vector<std::vector<Leg>> none;
  if (!route.valid() || !arrival || !before_wanted_) return none;
  // Another first journey (the list moved on): start again before it.
  const std::string key = route.from.id + "|" + route.to.id + "|" + std::to_string(arrival);
  if (key != before_key_) {
    before_key_ = key;
    before_route_ = route;
    before_legs_.clear();
    before_ask_ = 0;
    before_resume_ = 0;
    before_due_ = arrival - 60;
    pump();
  }
  return before_legs_;
}

void JourneyPlanner::want(int later) {
  if (later == later_wanted_) return;
  const bool more = later > later_wanted_;
  later_wanted_ = later;
  // The last round stopped because it had enough: go on from there.
  if (more && later_resume_ && !later_ask_ && !later_due_) {
    later_due_ = later_resume_;
    later_resume_ = 0;
    pump();
  }
}

void JourneyPlanner::on_interval(uint32_t now_ms) {
  if (!loaded_) load();
  if (lit_ && now_ms - lit_ms_ >= 150) {
    Lit *what = lit_;
    lit_ = nullptr;
    what->unlight();
  }
  // A chosen time that has passed: from now on again.
  const uint32_t now = tessera::epoch();
  if (when_ && now && now > when_ + 60) {
    when_ = 0;
    arrive_ = false;
    asked_ms_ = 0;
    save();
    version_++;
  }
  pump();
  if (!screen_.valid() || now_ms - seen_ms_ > 5000) return;  // nobody sees the journeys: ask nothing
  const uint32_t every = wait_ == "failed" ? 30000 : 120000;
  if (!asked_ms_ || now_ms - asked_ms_ >= every) ask_trips();
}

// "2026-12-07T18:20:00Z": a moment as the planner takes it.
// Forward: used by the tile and the card, defined after the plugin's methods.
static std::vector<Journey> journeys_with_later(const std::vector<Leg> &first, JourneyPlanner *plugin,
                                                const Route &route);

static std::string iso_time(uint32_t epoch) {
  const time_t t = static_cast<time_t>(epoch);
  struct tm utc {};
  gmtime_r(&t, &utc);
  char text[24];
  strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%SZ", &utc);
  return text;
}


const std::vector<std::vector<Leg>> &JourneyPlanner::later(const Route &route, uint32_t after, bool earlier) {
  static const std::vector<std::vector<Leg>> none;
  if (!route.valid() || !after) return none;
  const std::string key = route.from.id + "|" + route.to.id + "|" + std::to_string(after) + (earlier ? "<" : ">");
  const uint32_t now_ms = millis();
  if (key != later_key_ || !later_ms_ || now_ms - later_ms_ >= 120000) {
    if (key != later_key_) later_legs_.clear();
    later_key_ = key;
    later_route_ = route;
    later_earlier_ = earlier;
    later_ms_ = now_ms;
    later_round_ = 0;
    later_next_.clear();
    later_resume_ = 0;
    later_ask_ = 0;  // an answer of the round before no longer counts
    ask_later(after);
  }
  return later_legs_;
}

void JourneyPlanner::ask_later(uint32_t after) {
  later_due_ = after;
  pump();
}

const std::vector<std::vector<Leg>> &JourneyPlanner::just_after(const Route &route, uint32_t after) {
  static const std::vector<std::vector<Leg>> none;
  if (!route.valid() || !after) return none;
  const std::string key = route.from.id + "|" + route.to.id + "|" + std::to_string(after) + "|" + std::to_string(when_);
  const uint32_t now_ms = millis();
  if (key != after_key_ || !after_ms_ || now_ms - after_ms_ >= 120000) {
    if (key != after_key_) after_legs_.clear();
    after_key_ = key;
    after_route_ = route;
    after_ms_ = now_ms;
    after_round_ = 0;
    after_next_.clear();
    after_ask_ = 0;
    ask_after(after);
  }
  return after_legs_;
}

void JourneyPlanner::ask_after(uint32_t after) {
  after_due_ = after;
  pump();
}

void JourneyPlanner::search(const std::string &query) {
  JsonDocument request;
  request["ask"] = "fetch:stop_search";
  request["data"]["q"] = query;
  search_ask_ = spend(true) ? tessera::send(this, request.as<JsonObjectConst>()) : 0;
  found_.clear();
  search_wait_ = search_ask_ ? "waiting" : "failed";
  version_++;
}

void JourneyPlanner::on_message(JsonObjectConst m) {
  const uint32_t re = m["re"] | 0u;
  const bool ok = m["ok"] | false;
  if (re && re == trips_ask_) {
    if (ok) {
      legs_ = legs_of(m["result"]["items"].as<JsonArrayConst>());
      stale_ = m["result"]["stale"] | false;
      wait_ = "";
    } else if (legs_.empty()) {
      wait_ = "failed";
    } else {
      stale_ = true;  // keep the journeys we had, and say they may be old
    }
  } else if (re && re == later_ask_) {
    // One journey came: keep it, and ask for the one after it until there are enough. A failed ask ends the round;
    // the next round (in two minutes) tries again.
    const std::vector<Leg> legs = ok ? legs_of(m["result"]["items"].as<JsonArrayConst>()) : std::vector<Leg>();
    if (!legs.empty()) later_next_.push_back(legs);
    // The next ask starts after the last journey that came leaves (not after its last change); for a time to arrive,
    // it ends before the first one that came arrives.
    uint32_t last = 0, first_end = 0;
    for (const Journey &j : journeys_of(legs)) {
      last = std::max(last, j.departs());
      first_end = first_end ? std::min(first_end, j.arrives()) : j.arrives();
    }
    // The new round takes the old one's place once it has as many journeys, or once it ends: the list does not shrink
    // while it fills again.
    later_ask_ = 0;
    const uint32_t next = later_earlier_ ? first_end - 60 : last + 60;
    const bool more = !legs.empty() && later_round_ < later_wanted_;
    if (!more || later_next_.size() >= later_legs_.size()) later_legs_ = later_next_;
    // Stopped with enough: where to go on when the list wants more (want).
    later_resume_ = !legs.empty() && !more ? next : 0;
    if (more) ask_later(next);
  } else if (re && re == after_ask_) {
    // The journeys after the last one that arrives in time: keep asking while they still arrive by the time chosen
    // (three asks at most); the first one after it ends the round.
    after_ask_ = 0;
    const std::vector<Leg> legs = ok ? legs_of(m["result"]["items"].as<JsonArrayConst>()) : std::vector<Leg>();
    if (!legs.empty()) after_next_.push_back(legs);
    uint32_t last = 0, latest_end = 0;
    for (const Journey &j : journeys_of(legs)) {
      last = std::max(last, j.departs());
      latest_end = std::max(latest_end, j.arrives());
    }
    if (after_round_ == 1 || !legs.empty()) after_legs_ = after_next_;
    if (!legs.empty() && latest_end <= when_ && after_round_ < 3) ask_after(last + 60);
  } else if (re && re == before_ask_) {
    // One journey before the earliest: keep it, and ask for the one before it until there are as many as wanted.
    before_ask_ = 0;
    const std::vector<Leg> legs = ok ? legs_of(m["result"]["items"].as<JsonArrayConst>()) : std::vector<Leg>();
    uint32_t first_end = 0;
    for (const Journey &j : journeys_of(legs)) first_end = first_end ? std::min(first_end, j.arrives()) : j.arrives();
    if (!legs.empty()) before_legs_.push_back(legs);
    const bool more = first_end > 60 && static_cast<int>(before_legs_.size()) < before_wanted_;
    before_resume_ = first_end > 60 && !more ? first_end - 60 : 0;
    if (more) {
      before_due_ = first_end - 60;
      pump();
    }
  } else if (re && re == search_ask_) {
    found_.clear();
    if (ok) {
      for (JsonObjectConst item : m["result"]["items"].as<JsonArrayConst>()) {
        Stop stop{item["id"] | "", item["name"] | ""};
        if (!stop.id.empty()) found_.push_back(stop);
      }
      search_wait_ = "";
    } else {
      search_wait_ = "failed";
    }
  } else {
    return;
  }
  version_++;
  tessera::refresh();
}

// The journeys of the first answer, then those of each answer after it (the plugin asks for them with the time after
// the last journey), each answer put into journeys on its own: a journey never takes legs of another answer. Sorted by
// when they leave, without one that came twice.
static std::vector<Journey> journeys_with_later(const std::vector<Leg> &first, JourneyPlanner *plugin,
                                                const Route &route) {
  std::vector<Journey> all = journeys_of(first);
  // For a time to arrive: the journeys before the first one; else the ones after the last.
  const bool earlier = plugin->changed() && plugin->arrive();
  uint32_t last = 0, first_end = 0;
  for (const Journey &j : all) {
    last = std::max(last, j.departs());
    first_end = first_end ? std::min(first_end, j.arrives()) : j.arrives();
  }
  const uint32_t moment = earlier ? (first_end > 60 ? first_end - 60 : 0) : (last ? last + 60 : 0);
  if (moment) {
    for (const std::vector<Leg> &answer : plugin->later(route, moment, earlier))
      for (Journey &j : journeys_of(answer)) all.push_back(std::move(j));
  }
  // For a time to arrive: also the journeys after the last one in time, and keep those that arrive by then, and the
  // first one after it when it arrives at most ten minutes late; the tile shows the last of them.
  if (earlier && plugin->when()) {
    const uint32_t when = plugin->when();
    uint32_t in_time = 0;
    for (const Journey &j : all)
      if (j.arrives() <= when) in_time = std::max(in_time, j.departs());
    if (in_time) {
      for (const std::vector<Leg> &answer : plugin->just_after(route, in_time + 60))
        for (Journey &j : journeys_of(answer)) all.push_back(std::move(j));
    }
    uint32_t first_late = 0;
    for (const Journey &j : all)
      if (j.arrives() > when && (!first_late || j.arrives() < first_late)) first_late = j.arrives();
    all.erase(std::remove_if(all.begin(), all.end(),
                             [&](const Journey &j) {
                               return j.arrives() > when && (j.arrives() != first_late || j.arrives() > when + 600);
                             }),
              all.end());
  }
  std::stable_sort(all.begin(), all.end(), [](const Journey &a, const Journey &b) { return a.departs() < b.departs(); });
  all.erase(std::unique(all.begin(), all.end(),
                        [](const Journey &a, const Journey &b) {
                          return a.departs() == b.departs() && a.arrives() == b.arrives();
                        }),
            all.end());
  return all;
}

// ---- The tile ----
//
// A head with the route and "Change" (a tap there opens the route card), then a block per journey, as many as fit:
//
//   17:47 ➜ 19:11  +2                              [ 16 min ]
//   [bus 82] › [train Intercity]                    (clock) 1h 24m
//
// The times large, how late it leaves in red, how long until it leaves in a badge (filled for the next one), the
// vehicles as chips with the icon of a bus or a train in their own colour, and how long the whole journey takes. A thin
// line between the journeys. A tap on one opens its steps.

class JourneysTile : public tessera::Tile {
 public:
  explicit JourneysTile(JourneyPlanner *plugin) : plugin_(plugin) {}

  void create(const tessera::TileContext &c) override {
    width_ = c.width;
    height_ = c.height;
    tile_ = c.tile;
    walk_ = c.options["walk"] | 0;
    late_ = c.options["late"] | true;
    plugin_->set_language(c.options["language"] | "auto");
    name_ = c.name ? c.name : "";
    plugin_->remember(tile_, Route{stop_of(c.options["from"]), stop_of(c.options["to"])});
    icons_ = ui::covers(ui::icon(ICON_BUS) + ui::icon(ICON_TRAIN) + ui::icon(ICON_ARROW), Font::ICON_SMALL);

    head_h_ = ui::line_height(Font::BODY);
    // Roomy: the times in TITLE, with air between the lines. When fewer than three journeys fit that way (a 2x2 tile on
    // a 4-inch screen), compact: the times a size smaller, less air and lower chips, so three fit.
    layout(false);
    if ((height_ - head_h_ - head_gap_ + 1) / row_h_ < 3) layout(true);

    change_ = ui::label(c.parent, Font::BODY, theme::ACCENT);
    lv_obj_set_style_text_align(change_, LV_TEXT_ALIGN_RIGHT, 0);
    const std::string change = T(plugin_, "change_route");
    const int cw = ui::text_width(change, Font::BODY) + ui::px(2);
    ui::set_text(change_, change);
    lv_obj_set_size(change_, cw, head_h_);
    lv_obj_set_pos(change_, width_ - cw, 0);
    head_ = ui::label(c.parent, Font::BODY, theme::MUTED);
    lv_obj_set_size(head_, std::max(1, width_ - cw - ui::px(6)), head_h_);
    lv_obj_set_pos(head_, 0, 0);
    lv_label_set_long_mode(head_, LV_LABEL_LONG_MODE_DOTS);

    const int top = head_h_ + head_gap_;
    const int count = std::max(1, std::min(MAX_ROWS, (height_ - top + 1) / row_h_));
    // The room left under the last journey is shared out: each journey gets an equal part, half above and half under
    // it, so the journeys fill the tile to its foot.
    const int extra = std::max(0, (height_ - top - count * row_h_) / count);
    row_h_ += extra;
    rows_.resize(count);
    for (int i = 0; i < count; i++) {
      Row &r = rows_[i];
      r.y = top + i * row_h_ + extra / 2;
      r.depart = ui::label(c.parent, times_, theme::INK);
      r.arrow = ui::label(c.parent, icons_ ? Font::ICON_SMALL : times_, theme::MUTED);
      ui::set_text(r.arrow, icons_ ? ui::icon(ICON_ARROW) : "-");
      r.arrive = ui::label(c.parent, times_, theme::INK);
      r.late = ui::label(c.parent, Font::BODY, theme::MUTED);
      r.badge = ui::block(c.parent, theme::ACCENT);
      r.badge_text = ui::label(c.parent, Font::BODY, theme::ON_ACCENT);
      lv_obj_set_style_text_align(r.badge_text, LV_TEXT_ALIGN_CENTER, 0);
      for (int k = 0; k < MAX_CHIPS; k++) {
        Chip &ch = r.chips[k];
        ch.block = ui::block(c.parent, theme::RAISED);
        ch.icon = ui::label(c.parent, Font::ICON_SMALL, theme::MARK_BLUE);
        ch.sign.create(c.parent);
        ch.text = ui::label(c.parent, Font::BODY, theme::INK);
        if (k + 1 < MAX_CHIPS) {
          r.next[k] = ui::label(c.parent, Font::ICON_SMALL, theme::SUBTLE);
          ui::set_text(r.next[k], icons_ ? ui::icon(ICON_NEXT) : ">");
        }
      }
      r.more = ui::label(c.parent, Font::BODY, theme::MUTED);
      r.clock = ui::label(c.parent, Font::ICON_SMALL, theme::MUTED);
      ui::set_text(r.clock, icons_ ? ui::icon(ICON_CLOCK) : "");
      r.duration = ui::label(c.parent, Font::BODY, theme::MUTED);
      r.line = ui::block(c.parent, theme::LINE);
      lv_obj_set_style_radius(r.line, 0, 0);
    }
    note_ = ui::label(c.parent, Font::BODY_LARGE, theme::MUTED);
    lv_obj_set_size(note_, width_, ui::line_height(Font::BODY_LARGE));
    lv_obj_set_pos(note_, 0, top);
  }

  void on_state(JsonObjectConst data) override {
    own_legs_ = legs_of(data["items"].as<JsonArrayConst>());
    own_stale_ = data["stale"] | false;
    own_wait_ = data["wait"] | "";
  }

  void on_tick(uint32_t now) override {
    plugin_->seen();
    const Route route = plugin_->route(tile_);
    const bool screen = plugin_->changed();
    std::string head = name_;
    if (head.empty() || screen)
      head = route.valid() ? short_stop(route.from.name) + arrow(Font::BODY) + short_stop(route.to.name) : std::string();
    // A time chosen on the screen: the head starts with it, in the screen's blue ("Tomorrow 07:30 · ...").
    const uint32_t when = plugin_->when();
    if (when)
      head = tessera::fill(T(plugin_, plugin_->arrive() ? "arrive_head" : "leave_head"), "when", when_text(plugin_, when)) +
             "  ·  " + head;
    ui::set_text(head_, head);
    ui::set_color(head_, when ? theme::ACCENT : theme::MUTED);

    journeys_ = journeys_with_later(screen ? plugin_->screen_legs() : own_legs_, plugin_, route);
    const std::string &wait = screen ? plugin_->screen_wait() : own_wait_;
    const bool stale = screen ? plugin_->screen_stale() : own_stale_;
    // The journeys you can still make: not gone, and not leaving before you could walk to the stop.
    shown_.clear();
    for (const Journey &j : journeys_)
      if (now && j.departs() + 30 >= now + static_cast<uint32_t>(walk_) * 60) shown_.push_back(j.departs());
    // A time to arrive: the last journeys, the ones that arrive closest to it.
    if (screen && plugin_->arrive() && shown_.size() > rows_.size())
      shown_.erase(shown_.begin(), shown_.end() - static_cast<long>(rows_.size()));
    const char *why = !route.valid() ? "choose" : !now ? "waiting"
                      : !wait.empty() && journeys_.empty() ? (wait == "failed" ? "failed" : wait == "too_large" ? "too_large" : "waiting")
                                                : shown_.empty() ? (stale ? "waiting" : "none") : nullptr;
    ui::set_text(note_, why ? T(plugin_, why) : (stale && shown_.size() < rows_.size() ? T(plugin_, "old") : ""));
    if (!why && stale && shown_.size() < rows_.size())
      lv_obj_set_pos(note_, 0, rows_[shown_.size()].y + gap_);
    else
      lv_obj_set_pos(note_, 0, head_h_ + head_gap_);
    for (size_t i = 0; i < rows_.size(); i++) {
      const Journey *j = i < shown_.size() && !why ? find(shown_[i]) : nullptr;
      paint_row(rows_[i], j, now, i == 0, i + 1 < std::min(rows_.size(), shown_.size()));
    }
  }

  void on_theme() override {
    ui::set_color(head_, theme::MUTED);
    ui::set_color(change_, theme::ACCENT);
    ui::set_color(note_, theme::MUTED);
    for (Row &r : rows_) {
      ui::set_color(r.depart, theme::INK);
      ui::set_color(r.arrive, theme::INK);
      ui::set_color(r.arrow, theme::MUTED);
      ui::set_color(r.clock, theme::MUTED);
      ui::set_color(r.duration, theme::MUTED);
      ui::set_color(r.more, theme::MUTED);
      ui::set_fill(r.line, Tone::NORMAL, theme::LINE);
      for (int k = 0; k < MAX_CHIPS; k++) {
        ui::set_fill(r.chips[k].block, Tone::NORMAL, theme::RAISED);
        ui::set_color(r.chips[k].text, theme::INK);
        if (k + 1 < MAX_CHIPS) ui::set_color(r.next[k], theme::SUBTLE);
      }
      r.first = !r.first;  // paint the badge again
    }
  }

  void on_tap() override {
    const auto at = tessera::tap_point();
    // The head, or a tile without journeys: change the route.
    if ((at.y >= 0 && at.y < head_h_ + head_gap_) || shown_.empty()) {
      tessera::open_card(plugin_->plugin_id(), "route", "", tile_, T(plugin_, "route_title"));
      return;
    }
    int row = at.y >= 0 ? (at.y - (head_h_ + head_gap_)) / row_h_ : 0;
    if (row < 0 || row >= static_cast<int>(std::min(shown_.size(), rows_.size()))) row = 0;
    const Journey *j = find(shown_[row]);
    if (!j) return;
    plugin_->choose(tile_, j->departs());
    tessera::open_card(plugin_->plugin_id(), "list", "", tile_, list_title(plugin_));
  }

 private:
  static constexpr int MAX_ROWS = 4;
  static constexpr int MAX_CHIPS = 3;
  struct Chip {
    lv_obj_t *block{}, *icon{}, *text{};
    Sign sign;
  };
  struct Row {
    int y = 0;
    bool first = false;
    lv_obj_t *depart{}, *arrow{}, *arrive{}, *late{}, *badge{}, *badge_text{}, *more{}, *clock{}, *duration{}, *line{};
    lv_obj_t *next[MAX_CHIPS - 1]{};
    Chip chips[MAX_CHIPS];
  };

  const Journey *find(uint32_t departs) const {
    for (const Journey &j : journeys_)
      if (j.departs() == departs) return &j;
    return nullptr;
  }

  // Roomy, or compact: less air between and inside the journeys, and chips just as high as their icon. The times stay
  // in TITLE (18 px on a 4-inch screen; BODY_LARGE is larger, 21 px). On a 4-inch screen a 2x2 tile has about 230 px:
  // roomy journeys take about 71 px (two fit), compact ones about 57 (three fit).
  void layout(bool compact) {
    times_ = Font::TITLE;
    gap_ = ui::px(compact ? 3 : (ui::large() ? 7 : 4));
    pad_ = ui::px(compact ? 6 : (ui::large() ? 7 : 5));
    line_gap_ = ui::px(compact ? 1 : 4);
    chip_h_ = std::max(ui::line_height(Font::ICON_SMALL), ui::line_height(Font::BODY)) + ui::px(compact ? 0 : 4);
    row_h_ = ui::line_height(times_) + line_gap_ + chip_h_ + 2 * gap_ + 1;
    head_gap_ = compact ? ui::px(2) : gap_;
  }

  // "16 min", "now", or the time of day an hour or more away.
  std::string until_text(uint32_t at, uint32_t now) const {
    // How many minutes until it leaves, within the hour; further away no badge (the time is at the left).
    if (at <= now + 59) return T(plugin_, "now");
    const uint32_t minutes = (at - now) / 60;
    if (minutes > 60) return "";
    return tessera::format(T(plugin_, "minutes"), static_cast<long>(minutes));
  }

  // A label at (x, y), as wide as its text; returns its right edge.
  static int place(lv_obj_t *label, const std::string &text, Font font, int x, int y, int max_w = 0) {
    ui::set_text(label, text);
    int w = text.empty() ? 1 : ui::text_width(text, font) + ui::px(2);
    if (max_w > 0) w = std::min(w, max_w);
    lv_obj_set_size(label, std::max(1, w), ui::line_height(font));
    lv_obj_set_pos(label, x, y);
    return x + (text.empty() ? 0 : w);
  }

  void paint_row(Row &r, const Journey *j, uint32_t now, bool first, bool line_under) {
    const bool show = j != nullptr;
    for (lv_obj_t *o : {r.depart, r.arrow, r.arrive, r.late, r.badge, r.badge_text, r.more, r.clock, r.duration})
      shown(o, show);
    shown(r.line, show && line_under);
    for (int k = 0; k < MAX_CHIPS; k++) {
      shown(r.chips[k].block, false);
      shown(r.chips[k].icon, false);
      r.chips[k].sign.hide();
      shown(r.chips[k].text, false);
      if (k + 1 < MAX_CHIPS) shown(r.next[k], false);
    }
    if (!show) return;

    const int th = ui::line_height(times_);
    // Line one: the times, the delay, and the badge with how long until it leaves.
    const std::string until = until_text(j->departs(), now);
    shown(r.badge, !until.empty());
    shown(r.badge_text, !until.empty());
    const int bw = ui::text_width(until, Font::BODY) + 2 * pad_;
    const int bh = ui::line_height(Font::BODY) + ui::px(4);
    lv_obj_set_size(r.badge, bw, bh);
    lv_obj_set_pos(r.badge, width_ - bw, r.y + (th - bh) / 2);
    lv_obj_set_style_radius(r.badge, bh / 2, 0);
    if (r.first != first || !painted_) {
      ui::set_fill(r.badge, Tone::NORMAL, first ? theme::ACCENT : theme::RAISED);
      ui::set_color(r.badge_text, first ? theme::ON_ACCENT : theme::INK);
      r.first = first;
    }
    ui::set_text(r.badge_text, until);
    lv_obj_set_size(r.badge_text, bw, ui::line_height(Font::BODY));
    lv_obj_set_pos(r.badge_text, width_ - bw, r.y + (th - bh) / 2 + ui::px(2));

    int x = place(r.depart, clock_of(j->departs()), times_, 0, r.y);
    const Font af = icons_ ? Font::ICON_SMALL : times_;
    x = place(r.arrow, icons_ ? ui::icon(ICON_ARROW) : "-", af, x + ui::px(6), r.y + (th - ui::line_height(af)) / 2);
    x = place(r.arrive, clock_of(j->arrives()), times_, x + ui::px(6), r.y);
    const int late = late_ ? late_minutes(*j) : 0;
    place(r.late, late ? tessera::format(T(plugin_, "late"), static_cast<long>(late)) : "", Font::BODY, x + ui::px(8),
          r.y + th - ui::line_height(Font::BODY));
    ui::set_tone(r.late, late ? Tone::ALERT : Tone::NORMAL, theme::MUTED);

    // Line two: the vehicles as chips, and how long the journey takes at the right.
    const int y2 = r.y + th + line_gap_;
    const std::string dur = duration_text(plugin_, j->arrives() - j->departs());
    const int dw = ui::text_width(dur, Font::BODY) + ui::px(2);
    const int cw = icons_ ? ui::text_width(ui::icon(ICON_CLOCK), Font::ICON_SMALL) : 0;
    const int dx = width_ - dw;
    place(r.duration, dur, Font::BODY, dx, y2 + (chip_h_ - ui::line_height(Font::BODY)) / 2);
    place(r.clock, icons_ ? ui::icon(ICON_CLOCK) : "", Font::ICON_SMALL, dx - cw - ui::px(4),
          y2 + (chip_h_ - ui::line_height(Font::ICON_SMALL)) / 2);
    const int limit = dx - cw - ui::px(12);

    // The chips: every ride, and a walk as its icon alone; the walks of a transfer are left out (steps.h).
    std::vector<const Leg *> chips;
    for (size_t i = 0; i < j->legs.size(); i++)
      if (!transfer_walk(j->legs, i)) chips.push_back(&j->legs[i]);
    const int total = static_cast<int>(chips.size());
    int cx = 0;
    const int count = std::min(total, MAX_CHIPS);
    for (int k = 0; k < count; k++) {
      const Leg &leg = *chips[k];
      Chip &ch = r.chips[k];
      const Vehicle v = vehicle_of(leg.mode);
      // Its icon, or the sign of its letter where the screen has no icon for it.
      const std::string icon = icons_ ? glyph_of(v) : "";
      const std::string letter = icons_ && icon.empty() ? letter_of(plugin_, v) : "";
      const int iw = !icon.empty() ? ui::text_width(icon, Font::ICON_SMALL) : !letter.empty() ? ch.sign.side() : 0;
      const bool foot = leg.walk() && icons_;
      const std::string name = foot ? std::string() : name_of(plugin_, leg);
      const int room = limit - cx - 2 * pad_ - iw - ui::px(4);
      if (room < (foot ? 0 : ui::px(20))) {
        place(r.more, "+" + std::to_string(total - k), Font::BODY, cx,
              y2 + (chip_h_ - ui::line_height(Font::BODY)) / 2);
        shown(r.more, true);
        break;
      }
      const int nw = foot ? 0 : std::min(ui::text_width(name, Font::BODY) + ui::px(2), room);
      const int w = foot ? pad_ + iw + pad_ : pad_ + iw + (iw ? ui::px(4) : 0) + nw + pad_;
      shown(ch.block, true);
      shown(ch.icon, !icon.empty());
      shown(ch.text, !foot);
      lv_obj_set_size(ch.block, w, chip_h_);
      lv_obj_set_pos(ch.block, cx, y2);
      lv_obj_set_style_radius(ch.block, chip_h_ / 2, 0);
      ui::set_color(ch.icon, mark_of(v));
      place(ch.icon, icon, Font::ICON_SMALL, cx + pad_, y2 + (chip_h_ - ui::line_height(Font::ICON_SMALL)) / 2);
      if (!letter.empty()) ch.sign.show(letter, mark_of(v), cx + pad_, y2, chip_h_);
      else ch.sign.hide();
      place(ch.text, name, Font::BODY, cx + pad_ + iw + (iw ? ui::px(4) : 0), y2 + (chip_h_ - ui::line_height(Font::BODY)) / 2,
            nw);
      cx += w;
      if (k + 1 < count) {
        const int nx = ui::text_width(icons_ ? ui::icon(ICON_NEXT) : ">", Font::ICON_SMALL);
        place(r.next[k], icons_ ? ui::icon(ICON_NEXT) : ">", Font::ICON_SMALL, cx + ui::px(2),
              y2 + (chip_h_ - ui::line_height(Font::ICON_SMALL)) / 2);
        shown(r.next[k], true);
        cx += nx + ui::px(4);
      }
      if (k == count - 1 && total > count) {
        place(r.more, "+" + std::to_string(total - count), Font::BODY, cx + ui::px(6),
              y2 + (chip_h_ - ui::line_height(Font::BODY)) / 2);
      } else if (k == count - 1) {
        ui::set_text(r.more, "");
      }
    }
    // The thin line under the journey.
    lv_obj_set_size(r.line, width_, 1);
    // The line halfway between this journey's foot and the next one's top.
    const int content_h = th + line_gap_ + chip_h_;
    lv_obj_set_pos(r.line, 0, r.y + content_h + (row_h_ - content_h) / 2);
    painted_ = true;
  }

  JourneyPlanner *plugin_;
  int width_ = 0, height_ = 0, tile_ = -1, walk_ = 0, gap_ = 0, pad_ = 0, head_h_ = 0, chip_h_ = 0, row_h_ = 1,
      line_gap_ = 4, head_gap_ = 0;
  Font times_ = Font::TITLE;
  bool late_ = true, own_stale_ = false, icons_ = true, painted_ = false;
  std::string name_, own_wait_;
  std::vector<Leg> own_legs_;
  std::vector<Journey> journeys_;
  std::vector<uint32_t> shown_;
  std::vector<Row> rows_;
  lv_obj_t *head_{}, *change_{}, *note_{};
};

// ---- The card "list": more journeys ----
//
// The tile shows three or four journeys; a tap on one opens this list of up to ten, one line each: when it leaves and
// arrives, its vehicles (a walk as its icon), and how long it takes. The journey tapped on the tile is in pale blue.
// A tap on a journey opens its steps; Back from them comes here again. More than fit: keys at the right go a page up
// and down (Tessera does not scroll). While the list is open the plugin asks the planner for more journeys.

class ListCard : public tessera::Card {
 public:
  explicit ListCard(JourneyPlanner *plugin) : plugin_(plugin) {}
  ~ListCard() override {
    plugin_->want(3);
    plugin_->want_before(0);
  }

  void open(const tessera::CardContext &c) override {
    tile_ = c.tile;
    w_ = c.width;
    h_ = c.height;
    plugin_->want(MORE);
    plugin_->set_from_list(false);
    icons_ = ui::covers(ui::icon(ICON_BUS) + ui::icon(ICON_TRAIN), Font::ICON_SMALL);
    row_h_ = std::max(ui::line_height(Font::BODY_LARGE), ui::line_height(Font::ICON_SMALL)) + ui::px(14);
    key_ = std::max(ui::mm(9), row_h_);
    // The keys at the right: a page up and down, or Earlier and Later at the ends; as wide as the longer word.
    key_w_ = std::max(key_, std::max(ui::text_width(T(plugin_, "earlier"), Font::BODY),
                                     ui::text_width(T(plugin_, "later"), Font::BODY)) + ui::px(16));
    count_ = std::max(1, std::min(MAX_ROWS, h_ / row_h_));
    room_ = w_ - key_w_ - ui::px(8);
    times_w_ = ui::text_width("00:00" + arrow(Font::BODY_LARGE) + "00:00", Font::BODY_LARGE) + ui::px(10);
    for (int i = 0; i < count_; i++) {
      Row &r = rows_[i];
      const int y = i * row_h_;
      r.fill = ui::block(c.parent, theme::ACCENT_TINT);
      lv_obj_set_pos(r.fill, 0, y + ui::px(2));
      lv_obj_set_size(r.fill, room_, row_h_ - ui::px(4));
      lv_obj_set_style_radius(r.fill, ui::px(10), 0);
      r.times = ui::label(c.parent, Font::BODY_LARGE, theme::INK);
      lv_obj_set_pos(r.times, ui::px(8), y + (row_h_ - ui::line_height(Font::BODY_LARGE)) / 2);
      r.duration = ui::label(c.parent, Font::BODY, theme::MUTED);
      lv_obj_set_style_text_align(r.duration, LV_TEXT_ALIGN_RIGHT, 0);
      for (int k = 0; k < MAX_MARKS; k++) {
        r.icons[k] = ui::label(c.parent, Font::ICON_SMALL, theme::MARK_BLUE);
        r.names[k] = ui::label(c.parent, Font::BODY, theme::INK);
        r.signs[k].create(c.parent);
      }
      r.more = ui::label(c.parent, Font::BODY, theme::MUTED);
      r.line = ui::block(c.parent, theme::LINE);
      lv_obj_set_pos(r.line, ui::px(8), y + row_h_ - 1);
      lv_obj_set_size(r.line, room_ - ui::px(16), 1);
    }
    up_ = ui::block(c.parent, theme::RAISED);
    down_ = ui::block(c.parent, theme::RAISED);
    lv_obj_set_size(up_, key_w_, key_);
    lv_obj_set_size(down_, key_w_, key_);
    lv_obj_set_pos(up_, w_ - key_w_, 0);
    lv_obj_set_pos(down_, w_ - key_w_, h_ - key_);
    lv_obj_set_style_radius(up_, ui::px(12), 0);
    lv_obj_set_style_radius(down_, ui::px(12), 0);
    up_label_ = ui::label(c.parent, Font::TITLE, theme::INK);
    down_label_ = ui::label(c.parent, Font::TITLE, theme::INK);
    arrows_ = ui::covers("▲▼", Font::TITLE);
    for (lv_obj_t *label : {up_label_, down_label_}) lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    note_ = ui::label(c.parent, Font::BODY_LARGE, theme::MUTED);
    lv_obj_set_pos(note_, ui::px(8), (row_h_ - ui::line_height(Font::BODY_LARGE)) / 2);
    lv_obj_set_size(note_, room_ - ui::px(16), ui::line_height(Font::BODY_LARGE));
    build(true);
  }

  void on_state(JsonObjectConst data) override {
    own_legs_ = legs_of(data["items"].as<JsonArrayConst>());
    build(false);
  }

  void on_tick(uint32_t now) override {
    plugin_->seen();
    // Again when the journeys changed, and once a minute for the ones that left.
    if (plugin_->version() != version_ || now / 60 != minute_) build(false);
  }

  void on_tap() override {
    const auto at = tessera::tap_point();
    if (at.x >= w_ - key_w_) {
      if (at.y >= 0 && at.y < key_) {
        if (page_ > 0) page_--;
        else if (earlier()) plugin_->want_before(plugin_->wanted_before() + 3);  // three more before the first
      } else if (at.y >= h_ - key_) {
        if (page_ + 1 < pages()) page_++;
        else if (plugin_->wanted() < MOST) plugin_->want(std::min(MOST, plugin_->wanted() + 5));  // five more after
      }
      paint();
      return;
    }
    const int i = at.y / row_h_;
    const size_t n = static_cast<size_t>(page_ * count_ + i);
    if (at.y < 0 || i >= count_ || n >= shown_.size()) return;
    const Journey &j = shown_[n];
    plugin_->choose(tile_, j.departs());
    plugin_->set_from_list(true);
    tessera::open_card(plugin_->plugin_id(), "trip", "", tile_,
                       clock_of(j.departs()) + arrow(Font::TITLE) + clock_of(j.arrives()));
  }

  void on_theme() override { paint(); }

 private:
  static constexpr int MAX_ROWS = 10, MAX_MARKS = 3, MORE = 9, MOST = 19;

  // Earlier journeys can still be made: the first one leaves ten minutes or more from now.
  bool earlier() const {
    const uint32_t now = tessera::epoch();
    return !shown_.empty() && now && shown_.front().departs() > now + 600;
  }

  // A key at the right: a page up or down (an arrow), or a word at the end of the list (Earlier, Later); hidden for none.
  void key(lv_obj_t *block, lv_obj_t *label, int y, const char *arrow, const char *word) {
    const bool show = arrow || word;
    shown(block, show);
    shown(label, show);
    if (!show) return;
    const Font f = arrow ? Font::TITLE : Font::BODY;
    ui::set_font(label, f);
    ui::set_text(label, arrow ? arrow : word);
    ui::set_color(label, arrow ? theme::INK : theme::ACCENT);
    lv_obj_set_size(label, key_w_, ui::line_height(f));
    lv_obj_set_pos(label, w_ - key_w_, y + (key_ - ui::line_height(f)) / 2);
  }
  struct Row {
    lv_obj_t *fill{}, *times{}, *duration{}, *more{}, *line{};
    lv_obj_t *icons[MAX_MARKS] = {}, *names[MAX_MARKS] = {};
    Sign signs[MAX_MARKS];
  };

  void build(bool to_chosen) {
    version_ = plugin_->version();
    const uint32_t now = tessera::epoch();
    minute_ = now / 60;
    const Route route = plugin_->route(tile_);
    const std::vector<Leg> &first = plugin_->changed() ? plugin_->screen_legs() : own_legs_;
    std::vector<Journey> all = journeys_with_later(first, plugin_, route);
    // Earlier: the journeys that arrive before the first one of the planner's first answer.
    if (plugin_->wanted_before() > 0) {
      uint32_t first_end = 0;
      for (const Journey &j : journeys_of(first)) first_end = first_end ? std::min(first_end, j.arrives()) : j.arrives();
      for (const std::vector<Leg> &answer : plugin_->before(route, first_end))
        for (Journey &j : journeys_of(answer)) all.push_back(std::move(j));
      std::stable_sort(all.begin(), all.end(),
                       [](const Journey &a, const Journey &b) { return a.departs() < b.departs(); });
      all.erase(std::unique(all.begin(), all.end(),
                            [](const Journey &a, const Journey &b) {
                              return a.departs() == b.departs() && a.arrives() == b.arrives();
                            }),
                all.end());
    }
    shown_.clear();
    for (Journey &j : all)
      if (!now || j.departs() + 30 >= now) shown_.push_back(std::move(j));
    // Open at the page of the journey tapped on the tile.
    if (to_chosen) {
      const uint32_t chosen = plugin_->chosen(tile_);
      for (size_t n = 0; n < shown_.size(); n++)
        if (shown_[n].departs() == chosen) page_ = static_cast<int>(n) / count_;
    }
    page_ = std::min(page_, pages() - 1);
    paint();
  }

  int pages() const { return std::max(1, static_cast<int>((shown_.size() + count_ - 1) / count_)); }

  void paint() {
    if (!up_) return;
    const uint32_t chosen = plugin_->chosen(tile_);
    const std::string &wait = plugin_->changed() ? plugin_->screen_wait() : std::string();
    ui::set_text(note_, shown_.empty() ? T(plugin_, !wait.empty() ? (wait == "failed" ? "failed" : "waiting") : "none")
                                       : "");
    ui::set_color(note_, theme::MUTED);
    for (int i = 0; i < count_; i++) {
      Row &r = rows_[i];
      const size_t n = static_cast<size_t>(page_ * count_ + i);
      const Journey *j = n < shown_.size() ? &shown_[n] : nullptr;
      shown(r.fill, j && j->departs() == chosen);
      shown(r.line, j && n + 1 < shown_.size() && i + 1 < count_);
      for (lv_obj_t *o : {r.times, r.duration, r.more}) shown(o, j != nullptr);
      for (int k = 0; k < MAX_MARKS; k++) {
        shown(r.icons[k], false);
        shown(r.names[k], false);
        r.signs[k].hide();
      }
      if (!j) continue;
      const int y = i * row_h_;
      ui::set_text(r.times, clock_of(j->departs()) + arrow(Font::BODY_LARGE) + clock_of(j->arrives()));
      ui::set_color(r.times, theme::INK);
      lv_obj_set_size(r.times, times_w_, ui::line_height(Font::BODY_LARGE));
      const std::string dur = duration_text(plugin_, j->arrives() - j->departs());
      const int dw = ui::text_width(dur, Font::BODY) + ui::px(2);
      ui::set_text(r.duration, dur);
      ui::set_color(r.duration, theme::MUTED);
      lv_obj_set_size(r.duration, dw, ui::line_height(Font::BODY));
      lv_obj_set_pos(r.duration, room_ - ui::px(8) - dw, y + (row_h_ - ui::line_height(Font::BODY)) / 2);
      // The vehicles: an icon (or its letter sign) and the line; a walk its icon alone; a transfer's walk not at all.
      std::vector<const Leg *> marks;
      for (size_t l = 0; l < j->legs.size(); l++)
        if (!transfer_walk(j->legs, l)) marks.push_back(&j->legs[l]);
      int x = ui::px(8) + times_w_;
      const int limit = room_ - ui::px(16) - dw;
      int drawn = 0;
      for (int k = 0; k < MAX_MARKS && k < static_cast<int>(marks.size()); k++) {
        const Leg &leg = *marks[k];
        const Vehicle v = vehicle_of(leg.mode);
        const std::string icon = icons_ ? glyph_of(v) : "";
        const std::string letter = icons_ && icon.empty() ? letter_of(plugin_, v) : "";
        const int iw = !icon.empty() ? ui::text_width(icon, Font::ICON_SMALL) : !letter.empty() ? r.signs[k].side() : 0;
        const std::string name = leg.walk() && icons_ ? std::string() : name_of(plugin_, leg);
        const int nw = name.empty() ? 0 : std::min(ui::text_width(name, Font::BODY) + ui::px(2), ui::px(90));
        if (x + iw + nw + ui::px(6) > limit) break;
        if (!icon.empty()) {
          ui::set_text(r.icons[k], icon);
          ui::set_color(r.icons[k], mark_of(v));
          lv_obj_set_size(r.icons[k], iw + ui::px(2), ui::line_height(Font::ICON_SMALL));
          lv_obj_set_pos(r.icons[k], x, y + (row_h_ - ui::line_height(Font::ICON_SMALL)) / 2);
          shown(r.icons[k], true);
        } else if (!letter.empty()) {
          r.signs[k].show(letter, mark_of(v), x, y, row_h_);
        }
        x += iw + ui::px(4);
        if (nw) {
          ui::set_text(r.names[k], name);
          ui::set_color(r.names[k], theme::INK);
          lv_label_set_long_mode(r.names[k], LV_LABEL_LONG_MODE_DOTS);
          lv_obj_set_size(r.names[k], nw, ui::line_height(Font::BODY));
          lv_obj_set_pos(r.names[k], x, y + (row_h_ - ui::line_height(Font::BODY)) / 2);
          shown(r.names[k], true);
          x += nw;
        }
        x += ui::px(10);
        drawn++;
      }
      const int rest = static_cast<int>(marks.size()) - drawn;
      ui::set_text(r.more, rest > 0 ? "+" + std::to_string(rest) : "");
      ui::set_color(r.more, theme::MUTED);
      lv_obj_set_size(r.more, std::max(1, ui::text_width("+9", Font::BODY) + ui::px(4)), ui::line_height(Font::BODY));
      lv_obj_set_pos(r.more, x, y + (row_h_ - ui::line_height(Font::BODY)) / 2);
    }
    // Up a page, or Earlier on the first; down a page, or Later on the last.
    const bool up = page_ > 0, down = page_ + 1 < pages();
    key(up_, up_label_, 0, up ? (arrows_ ? "▲" : "^") : nullptr, !up && earlier() ? T(plugin_, "earlier") : nullptr);
    key(down_, down_label_, h_ - key_, down ? (arrows_ ? "▼" : "v") : nullptr,
        !down && plugin_->wanted() < MOST && !shown_.empty() ? T(plugin_, "later") : nullptr);
  }

  JourneyPlanner *plugin_;
  int tile_ = -1, w_ = 0, h_ = 0, row_h_ = 1, key_ = 0, key_w_ = 0, count_ = 1, page_ = 0, room_ = 1, times_w_ = 1;
  bool arrows_ = true;
  bool icons_ = true;
  uint32_t version_ = 0, minute_ = 0;
  std::vector<Leg> own_legs_;
  std::vector<Journey> shown_;
  Row rows_[MAX_ROWS];
  lv_obj_t *up_{}, *down_{}, *up_label_{}, *down_label_{}, *note_{};
};

// ---- The card "trip": the steps of one journey ----
//
// Per vehicle: when it leaves and from where (and its platform), the line and where it heads, and when it arrives and
// where; between two vehicles the time to change. More steps than fit: keys at the right go a page up and down
// (Tessera does not scroll).

class TripCard : public tessera::Card {
 public:
  explicit TripCard(JourneyPlanner *plugin) : plugin_(plugin) {}

  // Opened from the list: Back goes to the list again.
  bool on_back() override {
    if (!plugin_->from_list()) return false;
    plugin_->set_from_list(false);
    tessera::open_card(plugin_->plugin_id(), "list", "", tile_, list_title(plugin_));
    return true;
  }

  void open(const tessera::CardContext &c) override {
    tile_ = c.tile;
    width_ = c.width;
    height_ = c.height;
    // Large: times and words in BODY_LARGE, a line as high as an icon.
    line_h_ = std::max(ui::line_height(BIG), ui::line_height(Font::ICON_SMALL)) + ui::px(4);
    key_ = std::max(ui::mm(9), line_h_);
    count_ = std::max(1, std::min(MAX_LINES, height_ / line_h_));
    const int tw = ui::text_width("00:00", BIG) + ui::px(12);
    text_w_ = std::max(1, width_ - key_ - ui::px(8) - tw);
    for (int i = 0; i < count_; i++) {
      Line &l = lines_[i];
      const int y = i * line_h_ + (line_h_ - ui::line_height(BIG)) / 2;
      l.time = ui::label(c.parent, BIG, theme::INK);
      l.text = ui::label(c.parent, BIG, theme::INK);
      l.right = ui::label(c.parent, BIG, theme::MUTED);
      lv_obj_set_size(l.time, tw, ui::line_height(BIG));
      lv_obj_set_pos(l.time, 0, y);
      lv_obj_set_size(l.text, text_w_, ui::line_height(BIG));
      lv_obj_set_pos(l.text, tw, y);
      lv_label_set_long_mode(l.text, LV_LABEL_LONG_MODE_DOTS);
      lv_obj_set_style_text_align(l.right, LV_TEXT_ALIGN_RIGHT, 0);
      lv_obj_set_pos(l.right, 0, y);
      l.icon = ui::label(c.parent, Font::ICON_SMALL, theme::MARK_BLUE);
      l.sign.create(c.parent);
      lv_obj_set_size(l.icon, ui::line_height(Font::ICON_SMALL) + ui::px(4), ui::line_height(Font::ICON_SMALL));
      lv_obj_set_pos(l.icon, tw, i * line_h_ + (line_h_ - ui::line_height(Font::ICON_SMALL)) / 2);
    }
    text_x_ = tw;
    icon_w_ = ui::line_height(Font::ICON_SMALL) + ui::px(8);
    icons_ = ui::covers(ui::icon(ICON_BUS) + ui::icon(ICON_TRAIN), Font::ICON_SMALL);
    up_ = ui::block(c.parent, theme::RAISED);
    down_ = ui::block(c.parent, theme::RAISED);
    lv_obj_set_size(up_, key_, key_);
    lv_obj_set_size(down_, key_, key_);
    lv_obj_set_pos(up_, width_ - key_, 0);
    lv_obj_set_pos(down_, width_ - key_, height_ - key_);
    up_label_ = ui::label(c.parent, Font::TITLE, theme::INK);
    down_label_ = ui::label(c.parent, Font::TITLE, theme::INK);
    const bool arrows = ui::covers("▲▼", Font::TITLE);
    ui::set_text(up_label_, arrows ? "▲" : "^");
    ui::set_text(down_label_, arrows ? "▼" : "v");
    for (lv_obj_t *label : {up_label_, down_label_}) {
      lv_obj_set_size(label, key_, ui::line_height(Font::TITLE));
      lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_set_pos(up_label_, width_ - key_, (key_ - ui::line_height(Font::TITLE)) / 2);
    lv_obj_set_pos(down_label_, width_ - key_, height_ - key_ + (key_ - ui::line_height(Font::TITLE)) / 2);
    build();
  }

  void on_state(JsonObjectConst data) override {
    own_legs_ = legs_of(data["items"].as<JsonArrayConst>());
    build();
  }

  void on_tick(uint32_t) override {
    if (plugin_->version() != version_) build();
  }

  void on_tap() override {
    const auto at = tessera::tap_point();
    if (at.x < width_ - key_) return;
    if (at.y >= 0 && at.y < key_ && page_ > 0) page_--;
    else if (at.y >= height_ - key_ && page_ + 1 < pages()) page_++;
    paint();
  }

  void on_theme() override { paint(); }

 private:
  static constexpr int MAX_LINES = 16;
  static constexpr Font BIG = Font::BODY_LARGE;
  struct Step {
    uint32_t at;
    std::string text;
    bool quiet;        // a ride, a walk or a wait: without a time
    int vehicle = -1;  // a ride or a walk: its kind (Vehicle), shown as its icon in its colour
    std::string right;  // a ride or a walk: how long it takes, at the right
    std::string stop;   // a stop: what kind it is (BUS, RAIL, ...); "" for one of no known kind
  };
  struct Line {
    lv_obj_t *time{}, *text{}, *icon{}, *right{};
    Sign sign;
  };

  // The steps of the journey chosen on the tile, from the journeys the tile shows (its own, or the screen's route's).
  void build() {
    version_ = plugin_->version();
    steps_.clear();
    const uint32_t chosen = plugin_->chosen(tile_);
    const std::vector<Journey> all =
        journeys_with_later(plugin_->changed() ? plugin_->screen_legs() : own_legs_, plugin_, plugin_->route(tile_));
    const Journey *found = nullptr;
    for (const Journey &j : all)
      if (j.departs() == chosen) found = &j;
    // A journey whose time changed (it runs late now): the one that leaves closest after the time chosen.
    if (!found)
      for (const Journey &j : all)
        if (j.departs() >= chosen && (!found || j.departs() < found->departs())) found = &j;
    if (!found) {
      steps_.push_back({0, T(plugin_, "gone"), false});
    } else {
      // As a route planner app lays it out (steps.h): rides and real walks, one line per transfer, a stop said once.
      StepWords w;
      w.walk = T(plugin_, "walking");
      w.track = T(plugin_, "track");
      w.bay = T(plugin_, "bay");
      w.depart_track = T(plugin_, "depart_track");
      w.depart_bay = T(plugin_, "depart_bay");
      w.transfer_walk_wait = T(plugin_, "transfer_walk_wait");
      w.transfer_walk = T(plugin_, "transfer_walk");
      w.transfer_wait = T(plugin_, "transfer_wait");
      w.wait = T(plugin_, "wait");
      w.arrow = arrow(BIG);
      w.clock = [](uint32_t e) { return clock_of(e); };
      w.duration = [this](uint32_t seconds) { return duration_text(plugin_, seconds); };
      w.name = [this](const Leg &leg) {
        std::string name = name_of(plugin_, leg);
        if (leg.plan && leg.at >= leg.plan + 60)
          name += "  " + tessera::format(T(plugin_, "late"), static_cast<long>((leg.at - leg.plan) / 60));
        return name;
      };
      w.fill = [](const std::string &text, const char *name, const std::string &value) {
        return tessera::fill(text.c_str(), name, value);
      };
      for (const ::esphome::journey_planner::Step &st : steps_of(found->legs, w)) {
        const int kind = st.vehicle >= 0 ? static_cast<int>(vehicle_of(found->legs[st.vehicle].mode)) : -1;
        steps_.push_back({st.at, st.text, st.quiet, kind, st.right, st.stop});
      }
    }
    page_ = std::min(page_, pages() - 1);
    paint();
  }

  // The top of line `i` of the page.
  int page_line(int i) const { return i * line_h_; }

  int pages() const { return std::max(1, static_cast<int>((steps_.size() + count_ - 1) / count_)); }

  void paint() {
    if (!up_) return;
    for (int i = 0; i < count_; i++) {
      const size_t n = static_cast<size_t>(page_ * count_ + i);
      Line &l = lines_[i];
      if (n >= steps_.size()) {
        ui::set_text(l.time, "");
        ui::set_text(l.text, "");
        ui::set_text(l.icon, "");
        l.sign.hide();
        ui::set_text(l.right, "");
        continue;
      }
      const Step &s = steps_[n];
      ui::set_text(l.time, s.at ? clock_of(s.at) : "");
      ui::set_color(l.time, theme::INK);
      // Two columns of icons, as a route planner app has them. A stop: the icon of what it is (a train for a station,
      // a bus for a bus stop) in its colour, a pin where the planner does not say, and its name beside it. A ride or a
      // walk one column further in: the icon of its vehicle, the line beside it; a transfer or a wait beside that.
      const bool ride = s.vehicle >= 0, stop = !s.quiet && s.at;
      std::string icon, letter;
      theme::Role colour = theme::MUTED;
      if (icons_ && (ride || stop)) {
        if (stop && s.stop.empty()) {
          icon = ui::icon(ICON_STOP);  // a stop the planner says nothing of: a pin
        } else {
          const Vehicle v = ride ? static_cast<Vehicle>(s.vehicle) : vehicle_of(s.stop);
          icon = glyph_of(v);
          if (icon.empty()) letter = letter_of(plugin_, v);
          colour = mark_of(v);
        }
      }
      ui::set_text(l.icon, icon);
      ui::set_color(l.icon, colour);
      const int ix = text_x_ + (ride ? icon_w_ : 0);
      lv_obj_set_x(l.icon, ix);
      if (!letter.empty()) l.sign.show(letter, colour, ix, (page_line(i)) , line_h_);
      else l.sign.hide();
      const int indent = !icons_ ? (s.quiet ? icon_w_ : 0) : stop ? icon_w_ : 2 * icon_w_;
      // How long the ride or walk takes, at the right; the words beside it end before it.
      ui::set_text(l.right, s.right);
      ui::set_color(l.right, theme::MUTED);
      const int rw = s.right.empty() ? 0 : ui::text_width(s.right, BIG) + ui::px(2);
      lv_obj_set_size(l.right, std::max(1, rw), ui::line_height(BIG));
      lv_obj_set_x(l.right, text_x_ + text_w_ - rw);
      lv_obj_set_x(l.text, text_x_ + indent);
      lv_obj_set_width(l.text, std::max(1, text_w_ - indent - (rw ? rw + ui::px(8) : 0)));
      ui::set_text(l.text, s.text);
      ui::set_color(l.text, s.quiet && !ride ? theme::MUTED : theme::INK);
    }
    const bool up = page_ > 0, down = page_ + 1 < pages();
    shown(up_, up);
    shown(up_label_, up);
    shown(down_, down);
    shown(down_label_, down);
    ui::set_color(up_label_, theme::INK);
    ui::set_color(down_label_, theme::INK);
  }

  JourneyPlanner *plugin_;
  int tile_ = -1, width_ = 0, height_ = 0, line_h_ = 1, key_ = 0, count_ = 1, page_ = 0, text_x_ = 0, icon_w_ = 0,
      text_w_ = 1;
  bool icons_ = true;
  uint32_t version_ = 0;
  std::vector<Leg> own_legs_;
  std::vector<Step> steps_;
  Line lines_[MAX_LINES];
  lv_obj_t *up_{}, *down_{}, *up_label_{}, *down_label_{};
};

// ---- The card "route": change the route and when to leave, on the screen ----
//
// The route as one panel: From and To, each a tap away from a search, and a round key at the right to swap them for
// the way back. Under it a panel with when to leave: "Now", or a day and time chosen with the picker it opens. At the
// foot "Default route" when the route was changed on the screen. Searching: what is typed on a keyboard of letters,
// the stops the planner finds for it (asked a second after the last key), and a tap on one takes it. The picker: the
// day with keys back and forward, the time with keys of an hour and a quarter, "Now" and "Done". Back goes from the
// search or the picker to the route, then closes.

static constexpr uint32_t ICON_FROM = 0xF07D9, ICON_TO = 0xF034E, ICON_UP = 0xF005D, ICON_DOWN = 0xF0045,
                          ICON_LEFT = 0xF0141, ICON_PLUS = 0xF0415, ICON_MINUS = 0xF0374;

class RouteCard : public tessera::Card, public Lit {
 public:
  explicit RouteCard(JourneyPlanner *plugin) : plugin_(plugin) {}
  ~RouteCard() override { plugin_->forget(this); }

  void unlight() override {
    if (lit_block_) ui::set_fill(lit_block_, Tone::NORMAL, lit_fill_);
    lit_block_ = nullptr;
  }

  void open(const tessera::CardContext &c) override {
    tile_ = c.tile;
    w_ = c.width;
    h_ = c.height;
    draft_ = plugin_->route(tile_);
    gap_ = ui::px(10);
    pad_ = ui::px(12);
    icons_ = ui::covers(ui::icon(ICON_FROM) + ui::icon(ICON_TO) + ui::icon(ICON_CLOCK) + ui::icon(ICON_NEXT) +
                            ui::icon(ICON_UP) + ui::icon(ICON_DOWN) + ui::icon(ICON_LEFT),
                        Font::ICON_SMALL);
    key_h_ = std::max(ui::mm(9), ui::line_height(Font::BODY_LARGE) + ui::px(14));
    make_overview(c.parent);
    make_search(c.parent);
    make_picker(c.parent);
    show(View::ROUTE);
    paint();
  }

  bool on_back() override {
    if (view_ == View::ROUTE) return false;
    show(View::ROUTE);
    paint();
    return true;
  }

  void on_tap() override {
    const auto at = tessera::tap_point();
    if (at.x < 0 || at.y < 0) return;
    if (view_ == View::ROUTE) tap_route(at.x, at.y);
    else if (view_ == View::PICK) tap_picker(at.x, at.y);
    else tap_search(at.x, at.y);
    paint();
  }

  void on_tick(uint32_t) override {
    // A second after the last key, with two letters or more: ask the planner for the stops.
    if (view_ == View::SEARCH && typed_ != asked_ && typed_.size() >= 2 && millis() - typed_ms_ >= 900) {
      asked_ = typed_;
      plugin_->search(typed_);
    }
    paint();
  }

  void on_theme() override {
    for (const Panel &p : panels_) ui::set_fill(p.block, Tone::NORMAL, p.fill);
    for (lv_obj_t *l : divider_) ui::set_fill(l, Tone::NORMAL, theme::LINE);
    paint();
  }

 private:
  enum class View : uint8_t { ROUTE, SEARCH, PICK };
  static constexpr int MAX_RESULTS = 5;
  struct Key {
    int x = 0, y = 0, w = 0, h = 0;
    char ch = 0;
    lv_obj_t *block = nullptr;
    theme::Role fill = theme::RAISED;
    int act = -1;  // a key of the picker: what it does (Act)
  };

  // A tapped key, a shade lighter until the plugin's next interval.
  void light(lv_obj_t *block, theme::Role fill) {
    if (!block) return;
    unlight();
    const theme::Role lit = fill == theme::ACCENT ? theme::ACCENT_PRESSED
                            : fill == theme::TRACK ? theme::ACCENT_TINT
                                                   : theme::SETTING_KEY_PRESSED;
    ui::set_fill(block, Tone::NORMAL, lit);
    lit_block_ = block;
    lit_fill_ = fill;
    plugin_->lit(this, millis());
  }
  // A block and the role it is filled with, filled again when the look changes.
  struct Panel {
    lv_obj_t *block;
    theme::Role fill;
  };

  lv_obj_t *panel(lv_obj_t *parent, int x, int y, int w, int h, theme::Role fill, int radius) {
    lv_obj_t *block = ui::block(parent, fill);
    lv_obj_set_pos(block, x, y);
    lv_obj_set_size(block, w, h);
    lv_obj_set_style_radius(block, radius, 0);
    panels_.push_back({block, fill});
    return block;
  }

  // A label at (x, y) of a width, in a font and colour.
  static lv_obj_t *text_at(lv_obj_t *parent, Font font, theme::Role ink, int x, int y, int w,
                           lv_text_align_t align = LV_TEXT_ALIGN_LEFT) {
    lv_obj_t *label = ui::label(parent, font, ink);
    lv_obj_set_size(label, std::max(1, w), ui::line_height(font));
    lv_obj_set_pos(label, x, y);
    lv_obj_set_style_text_align(label, align, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    return label;
  }

  // A key: a rounded block with words or an icon in its middle.
  lv_obj_t *make_key(lv_obj_t *parent, int x, int y, int w, int h, const std::string &text, theme::Role fill,
                     theme::Role ink, lv_obj_t **label, Font font = Font::BODY_LARGE) {
    lv_obj_t *block = panel(parent, x, y, w, h, fill, std::min(h / 2, ui::px(14)));
    *label = text_at(parent, font, ink, x, y + (h - ui::line_height(font)) / 2, w, LV_TEXT_ALIGN_CENTER);
    ui::set_text(*label, text);
    return block;
  }

  // ---- The route ----

  void make_overview(lv_obj_t *parent) {
    overview_ = group(parent, w_, h_);
    const int sh = ui::line_height(Font::BODY), nh = ui::line_height(Font::TITLE), ih = ui::line_height(Font::ICON_SMALL);
    row_h_ = sh + nh + ui::px(16);
    const int radius = ui::px(16);
    const int iw = icons_ ? ih + ui::px(10) : 0;

    // From and To in one panel, a line between them, the swap key at the right.
    route_h_ = 2 * row_h_ + 1;
    panel(overview_, 0, 0, w_, route_h_, theme::RAISED, radius);
    swap_d_ = std::max(ui::mm(9), ih + ui::px(18));
    swap_x_ = w_ - pad_ - swap_d_;
    const int swap_y = (route_h_ - swap_d_) / 2;
    swap_block_ = panel(overview_, swap_x_, swap_y, swap_d_, swap_d_, theme::TRACK, LV_RADIUS_CIRCLE);
    swap_icon_ = text_at(overview_, icons_ ? Font::ICON_SMALL : Font::TITLE, theme::ACCENT, swap_x_,
                         swap_y + (swap_d_ - ui::line_height(icons_ ? Font::ICON_SMALL : Font::TITLE)) / 2, swap_d_,
                         LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(swap_icon_, LV_LABEL_LONG_MODE_CLIP);
    ui::set_text(swap_icon_, icons_ ? ui::icon(ICON_UP) + ui::icon(ICON_DOWN) : "<>");
    const int tx = pad_ + iw, tw = swap_x_ - ui::px(10) - tx;
    for (int i = 0; i < 2; i++) {
      const int y = i * (row_h_ + 1);
      lv_obj_t *icon = text_at(overview_, Font::ICON_SMALL, i ? theme::ACCENT : theme::MUTED, pad_, y + (row_h_ - ih) / 2, ih);
      ui::set_text(icon, icons_ ? ui::icon(i ? ICON_TO : ICON_FROM) : "");
      (i ? to_icon_ : from_icon_) = icon;
      lv_obj_t *word = text_at(overview_, Font::BODY, theme::MUTED, tx, y + (row_h_ - sh - nh) / 2, tw);
      ui::set_text(word, T(plugin_, i ? "to_word" : "from_word"));
      (i ? to_word_ : from_word_) = word;
      (i ? to_name_ : from_name_) = text_at(overview_, Font::TITLE, theme::INK, tx, y + (row_h_ - sh - nh) / 2 + sh, tw);
    }
    lv_obj_t *line = ui::block(overview_, theme::LINE);
    lv_obj_set_pos(line, tx, row_h_);
    lv_obj_set_size(line, std::max(1, swap_x_ - ui::px(10) - tx), 1);
    divider_.push_back(line);

    // When to leave.
    when_y_ = route_h_ + gap_;
    panel(overview_, 0, when_y_, w_, row_h_, theme::RAISED, radius);
    when_icon_ = text_at(overview_, Font::ICON_SMALL, theme::ACCENT, pad_, when_y_ + (row_h_ - ih) / 2, ih);
    ui::set_text(when_icon_, icons_ ? ui::icon(ICON_CLOCK) : "");
    const int cw = icons_ ? ih : 0;
    when_word_ = text_at(overview_, Font::BODY, theme::MUTED, tx, when_y_ + (row_h_ - sh - nh) / 2, w_ - tx - cw - pad_);
    ui::set_text(when_word_, T(plugin_, "when_word"));
    when_value_ = text_at(overview_, Font::TITLE, theme::INK, tx, when_y_ + (row_h_ - sh - nh) / 2 + sh,
                          w_ - tx - cw - pad_ - ui::px(6));
    when_next_ = text_at(overview_, Font::ICON_SMALL, theme::MUTED, w_ - pad_ - cw, when_y_ + (row_h_ - ih) / 2, cw);
    ui::set_text(when_next_, icons_ ? ui::icon(ICON_NEXT) : "");

    // The default route, and a word on whose route this is.
    reset_y_ = when_y_ + row_h_ + gap_;
    reset_ = make_key(overview_, 0, reset_y_, w_, key_h_, T(plugin_, "default_route"), theme::TRACK, theme::INK,
                      &reset_label_);
    note_ = text_at(overview_, Font::BODY, theme::MUTED, 0, reset_y_ + key_h_ + ui::px(8), w_, LV_TEXT_ALIGN_CENTER);
  }

  void tap_route(int x, int y) {
    if (y < route_h_) {
      if (x >= swap_x_ - ui::px(6)) {
        light(swap_block_, theme::TRACK);
        swap();
      }
      else start_search(y < row_h_);
    } else if (y >= when_y_ && y < when_y_ + row_h_) {
      open_picker();
    } else if (y >= reset_y_ && y < reset_y_ + key_h_ && plugin_->changed()) {
      plugin_->forget_screen_route();
      draft_ = plugin_->route(tile_);
    }
  }

  void swap() {
    std::swap(draft_.from, draft_.to);
    if (draft_.valid()) plugin_->set_screen_route(draft_);
  }

  // ---- The search ----

  int kh_small() const { return std::max(ui::mm(7), ui::line_height(Font::BODY_LARGE) + ui::px(8)); }

  void make_search(lv_obj_t *parent) {
    search_ = group(parent, w_, h_);
    typed_label_ = text_at(search_, Font::BODY_LARGE, theme::INK, 0, 0, w_);
    const int rh = ui::line_height(Font::BODY_LARGE) + ui::px(6);
    const int kbh = 4 * kh_small() + 3 * ui::px(4);
    results_y_ = ui::line_height(Font::BODY_LARGE) + ui::px(6);
    rows_ = std::max(1, std::min(MAX_RESULTS, (h_ - kbh - results_y_ - ui::px(6)) / rh));
    result_h_ = rh;
    for (int i = 0; i < rows_; i++) results_[i] = text_at(search_, Font::BODY_LARGE, theme::INK, 0, results_y_ + i * rh, w_);
    make_keyboard(h_ - kbh);
  }

  // Three rows of letters (the last with a key to take one back) and a space bar.
  void make_keyboard(int top) {
    static const char *const ROWS[] = {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM<"};
    const int g = ui::px(4), kh = kh_small();
    const int kw = (w_ - 9 * g) / 10;
    lv_obj_t *label = nullptr;
    for (int r = 0; r < 3; r++) {
      const int n = static_cast<int>(strlen(ROWS[r]));
      const int left = (w_ - n * kw - (n - 1) * g) / 2;
      for (int i = 0; i < n; i++) {
        Key k{left + i * (kw + g), top + r * (kh + g), kw, kh, ROWS[r][i]};
        std::string face = k.ch == '<' ? T(plugin_, "key_back") : std::string(1, k.ch);
        if (k.ch == '<' && !ui::covers(face, Font::BODY_LARGE)) face = "<";  // a font without the sign
        k.block = make_key(search_, k.x, k.y, k.w, k.h, face, theme::RAISED, theme::INK, &label);
        keys_.push_back(k);
      }
    }
    const int sw = 6 * kw + 5 * g;
    Key space{(w_ - sw) / 2, top + 3 * (kh + g), sw, kh, ' '};
    space.block =
        make_key(search_, space.x, space.y, space.w, space.h, T(plugin_, "space"), theme::RAISED, theme::INK, &label);
    keys_.push_back(space);
  }

  void start_search(bool from) {
    editing_from_ = from;
    typed_.clear();
    asked_.clear();
    show(View::SEARCH);
  }

  // What the search offers to tap: the stops found for what is typed, or before anything is typed the recent ones.
  const std::vector<Stop> &offer() const {
    static const std::vector<Stop> none;
    if (typed_.empty()) return plugin_->recent_stops();
    if (typed_.size() < 2 || typed_ != asked_ || plugin_->search_wait() != "") return none;
    return plugin_->found();
  }

  void tap_search(int x, int y) {
    // A stop found: take it.
    if (y >= results_y_ && y < results_y_ + rows_ * result_h_) {
      const size_t i = static_cast<size_t>((y - results_y_) / result_h_);
      const std::vector<Stop> &offered = offer();
      if (i < offered.size()) {
        plugin_->remember_stop(offered[i]);
        (editing_from_ ? draft_.from : draft_.to) = offered[i];
        if (draft_.valid()) plugin_->set_screen_route(draft_);
        show(View::ROUTE);
      }
      return;
    }
    for (const Key &k : keys_) {
      if (x >= k.x && x < k.x + k.w && y >= k.y && y < k.y + k.h) {
        light(k.block, k.fill);
        if (k.ch == '<') {
          if (!typed_.empty()) typed_.pop_back();
        } else if (typed_.size() < 30) {
          typed_ += k.ch;
        }
        typed_ms_ = millis();
        return;
      }
    }
  }

  // ---- The picker: when to leave or arrive ----
  //
  // As a phone's time field: the time as four digits, and a key pad beside it. Typing fills the digits from the left
  // and the cursor moves on by itself (a 7 for the hour is 07, a 7 for the tens of the minutes is 07); a tap on a digit
  // puts the cursor there, ⌫ takes it one back. Under the time keys of a quarter and a half hour back and on. Above it
  // Leave or Arrive and the day; at the foot Now and Done.

  enum Act : int8_t { SEG_LEAVE, SEG_ARRIVE, DAY_BACK, DAY_ON, BOX0, BOX1, BOX2, BOX3, DIGIT0, BACKSPACE = DIGIT0 + 10,
                      MINUS30, MINUS15, PLUS15, PLUS30, NOW, DONE };
  static constexpr int MAX_DAYS = 14;

  void make_picker(lv_obj_t *parent) {
    picker_ = group(parent, w_, h_);
    const int g = ui::px(8), gs = ui::px(6);
    const int ks = std::max(ui::mm(6), ui::line_height(Font::BODY_LARGE) + ui::px(10));
    lv_obj_t *label = nullptr;
    auto add = [&](int act, int x, int y, int w, int h, lv_obj_t *block, theme::Role fill) {
      Key k{x, y, w, h, 0, block, fill};
      k.act = act;
      pick_keys_.push_back(k);
    };

    // Leave or arrive: two halves of one pill, the chosen one filled in the screen's blue.
    const int inset = ui::px(4), half_w = w_ / 2;
    panel(picker_, 0, 0, w_, ks, theme::TRACK, ks / 2);
    seg_fill_ = panel(picker_, inset, inset, half_w - inset, ks - 2 * inset, theme::ACCENT, (ks - 2 * inset) / 2);
    const int sy = (ks - ui::line_height(Font::BODY_LARGE)) / 2;
    depart_label_ = text_at(picker_, Font::BODY_LARGE, theme::ON_ACCENT, 0, sy, half_w, LV_TEXT_ALIGN_CENTER);
    arrive_label_ = text_at(picker_, Font::BODY_LARGE, theme::INK, half_w, sy, w_ - half_w, LV_TEXT_ALIGN_CENTER);
    ui::set_text(depart_label_, T(plugin_, "when_word"));
    ui::set_text(arrive_label_, T(plugin_, "arrive_word"));
    add(SEG_LEAVE, 0, 0, half_w, ks, nullptr, theme::TRACK);
    add(SEG_ARRIVE, half_w, 0, w_ - half_w, ks, nullptr, theme::TRACK);

    // The day: ‹ day ›, on a panel.
    const int dy = ks + g, aw = ks + ui::px(10);
    panel(picker_, 0, dy, w_, ks, theme::RAISED, ks / 2);
    const Font af = icons_ ? Font::ICON_SMALL : Font::TITLE;
    day_back_ = text_at(picker_, af, theme::ACCENT, 0, dy + (ks - ui::line_height(af)) / 2, aw, LV_TEXT_ALIGN_CENTER);
    day_on_ = text_at(picker_, af, theme::ACCENT, w_ - aw, dy + (ks - ui::line_height(af)) / 2, aw, LV_TEXT_ALIGN_CENTER);
    ui::set_text(day_back_, icons_ ? ui::icon(ICON_LEFT) : "<");
    ui::set_text(day_on_, icons_ ? ui::icon(ICON_NEXT) : ">");
    day_label_ = text_at(picker_, Font::TITLE, theme::INK, aw, dy + (ks - ui::line_height(Font::TITLE)) / 2, w_ - 2 * aw,
                         LV_TEXT_ALIGN_CENTER);
    add(DAY_BACK, 0, dy, aw, ks, nullptr, theme::RAISED);
    add(DAY_ON, w_ - aw, dy, aw, ks, nullptr, theme::RAISED);

    // Now and Done at the foot.
    const int by = h_ - ks, half = (w_ - g) / 2;
    lv_obj_t *now = make_key(picker_, 0, by, half, ks, T(plugin_, "now_word"), theme::TRACK, theme::INK, &now_label_);
    add(NOW, 0, by, half, ks, now, theme::TRACK);
    lv_obj_t *done = make_key(picker_, half + g, by, w_ - half - g, ks, T(plugin_, "done"), theme::ACCENT,
                              theme::ON_ACCENT, &done_label_);
    add(DONE, half + g, by, w_ - half - g, ks, done, theme::ACCENT);

    // Between them: at the left the time and the keys of a quarter and a half hour, at the right the key pad.
    const int ay = dy + ks + g, ah = std::max(4 * ui::px(28), by - g - ay);
    const int left_w = (w_ - g) * 9 / 20, rx = left_w + g, right_w = w_ - rx;

    // The key pad: 1 to 9, then 0 and ⌫.
    const int nkw = (right_w - 2 * gs) / 3, nkh = (ah - 3 * gs) / 4;
    static const char PAD[] = "123456789 0<";
    for (int i = 0; i < 12; i++) {
      if (PAD[i] == ' ') continue;
      const int x = rx + (i % 3) * (nkw + gs), y = ay + (i / 3) * (nkh + gs);
      std::string face = PAD[i] == '<' ? T(plugin_, "key_back") : std::string(1, PAD[i]);
      if (PAD[i] == '<' && !ui::covers(face, Font::BODY_LARGE)) face = "<";
      lv_obj_t *key = make_key(picker_, x, y, nkw, nkh, face, theme::RAISED, theme::INK, &label);
      pad_labels_.push_back(label);
      add(PAD[i] == '<' ? BACKSPACE : DIGIT0 + (PAD[i] - '0'), x, y, nkw, nkh, key, theme::RAISED);
    }

    // The time: four digits in boxes, a colon between the hour and the minutes; the cursor's box in the screen's blue.
    const int box_h = std::min(ah / 2 - gs, ui::line_height(Font::HEADLINE) + ui::px(16));
    digit_font_ = Font::HEADLINE;
    const int colon_w = ui::text_width(":", Font::HEADLINE) + ui::px(6);
    const int box_w = (left_w - colon_w - 2 * ui::px(4)) / 4;
    if (ui::line_height(Font::HEADLINE) > box_h - ui::px(4) || ui::text_width("0", Font::HEADLINE) > box_w - ui::px(6))
      digit_font_ = Font::TITLE;
    int x = 0;
    for (int i = 0; i < 4; i++) {
      if (i == 2) {
        lv_obj_t *colon = text_at(picker_, digit_font_, theme::INK, x, ay + (box_h - ui::line_height(digit_font_)) / 2,
                                  colon_w, LV_TEXT_ALIGN_CENTER);
        ui::set_text(colon, ":");
        colon_ = colon;
        x += colon_w;
      }
      boxes_[i] = panel(picker_, x, ay, box_w, box_h, theme::RAISED, ui::px(10));
      digits_[i] = text_at(picker_, digit_font_, theme::INK, x, ay + (box_h - ui::line_height(digit_font_)) / 2, box_w,
                           LV_TEXT_ALIGN_CENTER);
      add(BOX0 + i, x, ay, box_w, box_h, nullptr, theme::RAISED);
      x += box_w + (i == 1 ? 0 : ui::px(4));
    }

    // −30 −15 / +15 +30 under the time.
    const int qy = ay + box_h + g, qh = (ay + ah - qy - gs) / 2, qw = (left_w - gs) / 2;
    const bool minus = ui::covers("−", Font::BODY_LARGE);
    const std::string m = minus ? "−" : "-";
    const std::string faces[4] = {m + "30", m + "15", "+15", "+30"};
    const int acts[4] = {MINUS30, MINUS15, PLUS15, PLUS30};
    // Back in the first column, on in the second; the quarters on the top row, the half hours under them.
    const int cols[4] = {0, 0, 1, 1}, rows[4] = {1, 0, 0, 1};
    for (int i = 0; i < 4; i++) {
      const int kx = cols[i] * (qw + gs), ky = qy + rows[i] * (qh + gs);
      lv_obj_t *key = make_key(picker_, kx, ky, qw, qh, faces[i], theme::TRACK, theme::INK, &label);
      pad_labels_.push_back(label);
      add(acts[i], kx, ky, qw, qh, key, theme::TRACK);
    }
  }

  // The first quarter of an hour from now, at least five minutes away.
  static uint32_t next_quarter(uint32_t now) { return ((now + 300 + 899) / 900) * 900; }

  // The moment the picker holds: the day `day_` days from today, at `mins_` minutes after its midnight.
  uint32_t picked() const {
    const uint32_t now = tessera::epoch();
    const tessera::LocalTime t = tessera::local_time(now);
    const uint32_t midnight = now - static_cast<uint32_t>(t.hour * 3600 + t.minute * 60 + t.second);
    return midnight + static_cast<uint32_t>(day_) * 86400u + static_cast<uint32_t>(mins_) * 60u;
  }
  void hold(uint32_t moment) {
    const int32_t days = tessera::days_from_today(moment);
    const tessera::LocalTime t = tessera::local_time(moment);
    day_ = std::max<int32_t>(0, std::min<int32_t>(MAX_DAYS, days));
    mins_ = t.hour * 60 + t.minute;
  }

  void open_picker() {
    const uint32_t now = tessera::epoch();
    if (!now) return;  // the clock is not set yet
    hold(plugin_->when() ? plugin_->when() : next_quarter(now));
    pick_arrive_ = plugin_->arrive();
    cursor_ = 0;
    show(View::PICK);
  }

  // A digit typed at the cursor, as a phone's time field takes it, and the cursor on to the next.
  void type(int digit) {
    if (cursor_ > 3) cursor_ = 0;  // all four typed: start again at the hour
    int d[4] = {mins_ / 600, (mins_ / 60) % 10, (mins_ % 60) / 10, mins_ % 10};
    switch (cursor_) {
      case 0:
        if (digit > 2) {  // 7 is 07: on to the minutes
          d[0] = 0;
          d[1] = digit;
          cursor_ = 2;
        } else {
          d[0] = digit;
          if (digit == 2 && d[1] > 3) d[1] = 3;
          cursor_ = 1;
        }
        break;
      case 1:
        if (d[0] == 2 && digit > 3) return;  // no 24:00 or later
        d[1] = digit;
        cursor_ = 2;
        break;
      case 2:
        if (digit > 5) {  // 7 is 07 minutes: done
          d[2] = 0;
          d[3] = digit;
          cursor_ = 4;
        } else {
          d[2] = digit;
          cursor_ = 3;
        }
        break;
      default:
        d[3] = digit;
        cursor_ = 4;
        break;
    }
    mins_ = (d[0] * 10 + d[1]) * 60 + d[2] * 10 + d[3];
  }

  // A quarter or a half hour back or on, over midnight into the day before or after; never before now.
  void step(int minutes) {
    mins_ += minutes;
    while (mins_ < 0) {
      mins_ += 1440;
      day_--;
    }
    while (mins_ >= 1440) {
      mins_ -= 1440;
      day_++;
    }
    const uint32_t now = tessera::epoch();
    if (day_ < 0 || picked() < now) hold(next_quarter(now));
    day_ = std::min(day_, MAX_DAYS);
    cursor_ = 4;
  }

  void tap_picker(int x, int y) {
    const Key *hit = nullptr;
    for (const Key &k : pick_keys_)
      if (x >= k.x && x < k.x + k.w && y >= k.y && y < k.y + k.h) hit = &k;
    if (!hit) return;
    light(hit->block, hit->fill);
    const int act = hit->act;
    if (act == SEG_LEAVE || act == SEG_ARRIVE) {
      pick_arrive_ = act == SEG_ARRIVE;
    } else if (act == DAY_BACK) {
      day_ = std::max(0, day_ - 1);
    } else if (act == DAY_ON) {
      day_ = std::min(MAX_DAYS, day_ + 1);
    } else if (act >= BOX0 && act <= BOX3) {
      cursor_ = act - BOX0;
    } else if (act >= DIGIT0 && act < DIGIT0 + 10) {
      type(act - DIGIT0);
    } else if (act == BACKSPACE) {
      cursor_ = std::max(0, std::min(cursor_, 4) - 1);
    } else if (act == MINUS30 || act == MINUS15 || act == PLUS15 || act == PLUS30) {
      step(act == MINUS30 ? -30 : act == MINUS15 ? -15 : act == PLUS15 ? 15 : 30);
    } else if (act == NOW) {
      // Now: today, the time of this minute, in the field; Done takes it.
      hold(tessera::epoch());
      cursor_ = 0;
    } else if (act == DONE) {
      // A time today that has passed is tomorrow's, as a phone's alarm takes it. Leaving at this minute is leaving now:
      // the tile then follows the clock again.
      uint32_t moment = picked();
      const uint32_t now = tessera::epoch();
      if (moment + 60 < now) moment += 86400;
      const bool now_minute = moment <= now + 59;
      plugin_->set_when(tile_, now_minute && !pick_arrive_ ? 0 : moment, pick_arrive_);
      draft_ = plugin_->route(tile_);
      show(View::ROUTE);
    }
  }

  // ---- Drawing ----

  void show(View view) {
    view_ = view;
    shown(overview_, view == View::ROUTE);
    shown(search_, view == View::SEARCH);
    shown(picker_, view == View::PICK);
  }

  void paint() {
    if (!overview_) return;
    if (view_ == View::ROUTE) {
      ui::set_text(from_name_, draft_.from.name.empty() ? T(plugin_, "tap_to_choose") : draft_.from.name);
      ui::set_text(to_name_, draft_.to.name.empty() ? T(plugin_, "tap_to_choose") : draft_.to.name);
      const uint32_t when = plugin_->when();
      ui::set_text(when_word_, T(plugin_, plugin_->arrive() ? "arrive_word" : "when_word"));
      ui::set_text(when_value_, when ? when_text(plugin_, when) : T(plugin_, "now_word"));
      shown(reset_, plugin_->changed());
      shown(reset_label_, plugin_->changed());
      ui::set_text(note_, T(plugin_, plugin_->changed() ? "screen_route" : "editor_route"));
      for (lv_obj_t *l : {from_name_, to_name_, when_value_, reset_label_}) ui::set_color(l, theme::INK);
      for (lv_obj_t *l : {from_word_, to_word_, when_word_, note_, from_icon_, when_next_}) ui::set_color(l, theme::MUTED);
      for (lv_obj_t *l : {to_icon_, when_icon_, swap_icon_}) ui::set_color(l, theme::ACCENT);
      return;
    }
    if (view_ == View::PICK) {
      const uint32_t moment = picked();
      const std::string day = day_ == 0 ? T(plugin_, "today") : day_ == 1 ? tomorrow_of(plugin_)
                                                                             : date_of(plugin_, moment);
      ui::set_text(day_label_, day);
      ui::set_color(day_label_, theme::INK);
      // The chosen half of leave/arrive.
      const int half_w = w_ / 2, inset = ui::px(4);
      lv_obj_set_x(seg_fill_, pick_arrive_ ? half_w : inset);
      lv_obj_set_width(seg_fill_, (pick_arrive_ ? w_ - half_w : half_w) - inset);
      ui::set_color(depart_label_, pick_arrive_ ? theme::INK : theme::ON_ACCENT);
      ui::set_color(arrive_label_, pick_arrive_ ? theme::ON_ACCENT : theme::INK);
      ui::set_color(day_back_, day_ > 0 ? theme::ACCENT : theme::SUBTLE);
      ui::set_color(day_on_, day_ < MAX_DAYS ? theme::ACCENT : theme::SUBTLE);
      // The four digits; the cursor's box in pale blue with its digit in blue.
      const int d[4] = {mins_ / 600, (mins_ / 60) % 10, (mins_ % 60) / 10, mins_ % 10};
      for (int i = 0; i < 4; i++) {
        ui::set_text(digits_[i], std::string(1, static_cast<char>('0' + d[i])));
        ui::set_fill(boxes_[i], Tone::NORMAL, i == cursor_ ? theme::ACCENT_TINT : theme::RAISED);
        ui::set_color(digits_[i], i == cursor_ ? theme::ACCENT : theme::INK);
      }
      ui::set_color(colon_, theme::INK);
      for (lv_obj_t *l : pad_labels_) ui::set_color(l, theme::INK);
      ui::set_color(now_label_, theme::INK);
      ui::set_color(done_label_, theme::ON_ACCENT);
      return;
    }
    ui::set_text(typed_label_, std::string(T(plugin_, editing_from_ ? "from_word" : "to_word")) + ": " + typed_ + "_");
    ui::set_color(typed_label_, theme::INK);
    const auto &found = plugin_->found();
    const std::string &wait = plugin_->search_wait();
    for (int i = 0; i < rows_; i++) {
      std::string text;
      bool quiet = false;
      if (typed_.empty() && !plugin_->recent_stops().empty()) {
        // Nothing typed yet: the stops chosen last, under a quiet word.
        const auto &recent = plugin_->recent_stops();
        if (static_cast<size_t>(i) < recent.size()) text = recent[i].name;
      } else if (typed_.size() < 2) {
        if (i == 0) text = T(plugin_, "type_more");
        quiet = true;
      } else if (typed_ != asked_ || wait == "waiting") {
        if (i == 0) text = T(plugin_, "searching");
        quiet = true;
      } else if (wait == "failed") {
        if (i == 0) text = T(plugin_, "search_failed");
        quiet = true;
      } else if (found.empty()) {
        if (i == 0) text = T(plugin_, "none_found");
        quiet = true;
      } else if (static_cast<size_t>(i) < found.size()) {
        text = found[i].name;
      }
      ui::set_text(results_[i], text);
      ui::set_color(results_[i], quiet ? theme::MUTED : theme::ACCENT);
    }
  }

  JourneyPlanner *plugin_;
  int tile_ = -1, w_ = 0, h_ = 0, gap_ = 0, pad_ = 0, key_h_ = 0, row_h_ = 1, route_h_ = 0, swap_x_ = 0, swap_d_ = 0,
      when_y_ = 0, reset_y_ = 0, results_y_ = 0, rows_ = 1, result_h_ = 1;
  View view_ = View::ROUTE;
  Route draft_;
  bool editing_from_ = true, icons_ = true;
  std::string typed_, asked_;
  uint32_t typed_ms_ = 0;
  int day_ = 0, mins_ = 0, cursor_ = 0;  // the picker: days from today, minutes after midnight, the digit typed next
  bool pick_arrive_ = false;
  Font digit_font_ = Font::HEADLINE;
  std::vector<Key> keys_;
  std::vector<Panel> panels_;
  std::vector<lv_obj_t *> divider_;
  std::vector<Key> pick_keys_;
  std::vector<lv_obj_t *> pad_labels_;
  lv_obj_t *boxes_[4] = {}, *digits_[4] = {}, *colon_{};
  lv_obj_t *overview_{}, *search_{}, *picker_{}, *from_icon_{}, *to_icon_{}, *from_word_{}, *to_word_{}, *from_name_{},
      *to_name_{}, *swap_icon_{}, *when_icon_{}, *when_word_{}, *when_value_{}, *when_next_{}, *reset_{},
      *reset_label_{}, *note_{}, *typed_label_{}, *day_back_{}, *day_on_{}, *day_label_{},
      *now_label_{}, *done_label_{}, *seg_fill_{}, *depart_label_{}, *arrive_label_{};
  lv_obj_t *swap_block_{}, *lit_block_{};
  theme::Role lit_fill_ = theme::RAISED;
  lv_obj_t *results_[MAX_RESULTS] = {};
};

void JourneyPlanner::setup() {
  add_tile("journeys", [this]() { return new JourneysTile(this); });
  add_card("list", [this]() { return new ListCard(this); });
  add_card("trip", [this]() { return new TripCard(this); });
  add_card("route", [this]() { return new RouteCard(this); }, true);
}

}  // namespace esphome::journey_planner
