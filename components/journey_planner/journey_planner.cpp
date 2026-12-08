#include "journey_planner.h"
#include <algorithm>
#include <cctype>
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

Legs legs_of(JsonArrayConst items) {
  Legs out;
  // At most this many steps of one answer (a few journeys of a few steps each), and none more when memory runs short.
  static constexpr size_t MOST_LEGS = 96;
  out.reserve(std::min<size_t>(items.size(), MOST_LEGS));
  for (JsonObjectConst item : items) {
    if (out.size() >= MOST_LEGS || memory_low()) break;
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

static std::string duration_text(const tessera::Plugin *plugin, uint32_t seconds);

// What a leg is called: its line, or the kind of vehicle where the planner has no name for it ("?"); a walk is how
// long it takes ("6 min").
static std::string name_of(const tessera::Plugin *plugin, const Leg &leg) {
  if (leg.mode == "WALK") return duration_text(plugin, leg.end > leg.at ? leg.end - leg.at : 0);
  if (!leg.line.empty() && leg.line != "?") return str(leg.line);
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
                          ICON_TRAM = 0xF052D, ICON_METRO = 0xF04DF, ICON_FERRY = 0xF0213,
                          ICON_CHEVRON_UP = 0xF0143, ICON_CHEVRON_DOWN = 0xF0140, ICON_UP = 0xF005D, ICON_DOWN = 0xF0045;

// The kinds of vehicle the tile tells apart, each with its icon and colour: a bus in amber, a train in blue, a tram and a
// metro in purple, a ferry in a softer blue, and a walk in green. The colours are the same in light and dark.
enum class Vehicle : uint8_t { BUS, RAIL, TRAM, METRO, FERRY, WALK };

static Vehicle vehicle_of(const char *mode_text) {
  const std::string mode(mode_text);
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
    // "2|id|name|kind|...": with each stop's kind; the older "id|name|..." without.
    const bool kinds = !parts.empty() && parts[0] == "2";
    const size_t step = kinds ? 3 : 2;
    for (size_t i = kinds ? 1 : 0; i + step - 1 < parts.size() && recent_stops_.size() < RECENT; i += step)
      if (!parts[i].empty()) recent_stops_.push_back({parts[i], parts[i + 1], kinds ? parts[i + 2] : ""});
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
  std::string value = "2";
  for (const Stop &s : recent_stops_) {
    const std::string part = clean(s.id, 50) + "|" + clean(s.name, 36) + "|" + clean(s.kind, 16);
    if (value.size() + part.size() + 1 > 255) break;
    value += "|" + part;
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

void JourneyPlanner::ask_trips() {
  trips_due_ = true;
  asked_ms_ = millis();
  pump();
}

void JourneyPlanner::pump() {
  const uint32_t now_ms = millis();
  if (trips_due_ && !screen_.valid()) trips_due_ = false;
  // Not before the screen knows the time: "now" would be 1970, which the planner refuses.
  const bool clock_set = when_ || tessera::epoch();
  if (trips_due_ && clock_set) {
    trips_due_ = false;
    // From the time chosen, or from now ("trips_later" with the time now: one fetch for both, Tessera takes eight).
    // A newer ask of the route takes the place of one that still waits; the answer of an older one is not used.
    Out o;
    o.job = JOB_TRIPS;
    o.urgent = true;
    o.owner = ++trips_gen_;
    o.set_ask(arrive_ ? "fetch:trips_by" : "fetch:trips_later");
    o.set("from", screen_.from.id);
    o.set("to", screen_.to.id);
    o.set("time", iso_time(when_ ? when_ : tessera::epoch()));
    if (!out_.put(o, true)) lost(o, false);
    asked_ms_ = now_ms;
  }
  // The journeys after and before the first, for the routes someone looked at in the last five seconds; one ask at a
  // time per route, and only as the minute leaves room.
  const uint32_t now = tessera::epoch();
  for (Held &h : held_) {
    // Someone looks (a tile or a card of the plugin in the last five seconds) at this route (asked for in the last two
    // minutes: a card asks for its journeys only when they change).
    if (now_ms - seen_ms_ > 5000 || now_ms - h.used_ms > 120000 || h.cache.flying() || out_.has(JOB_MORE, h.id) ||
        !out_.room(false, now_ms))
      continue;
    Ask ask;
    if (!h.cache.next(h.first, now, now_ms, &ask)) continue;
    // A time the planner would refuse (more than a day before now, or a year after): no ask, as if it failed.
    if (!now || ask.time + 86400 < now || ask.time > now + 366 * 86400) {
      h.cache.sent(0, now_ms);
      continue;
    }
    Out o;
    o.job = JOB_MORE;
    o.owner = h.id;
    o.set_ask(ask.kind == Ask::ARRIVE ? "fetch:trips_by" : "fetch:trips_later");
    o.set("from", h.route.from.id);
    o.set("to", h.route.to.id);
    o.set("time", iso_time(ask.time));
    if (!out_.put(o)) h.cache.sent(0, now_ms);
  }
  flush();
}

// Sends what the queue has and the minute leaves room for.
void JourneyPlanner::flush() {
  // Asks of a route no longer held are not sent.
  out_.drop_waiting([&](const Out &o) {
    return o.job == JOB_MORE && std::none_of(held_.begin(), held_.end(), [&](const Held &h) { return h.id == o.owner; });
  });
  out_.flush(
      millis(),
      [&](const Out &o) -> uint32_t {
        JsonDocument request;
        request["ask"] = o.ask;
        for (uint8_t i = 0; i < o.fields; i++) request["data"][o.key[i]] = o.value[i];
        const uint32_t re = tessera::send(this, request.as<JsonObjectConst>());
        if (re && o.job == JOB_MORE)
          for (Held &h : held_)
            if (h.id == o.owner) h.cache.sent(re, millis());
        return re;
      },
      [&](const Out &o, bool sent) { lost(o, sent); });
}

// An ask that could not be sent (sent false: the app took no more, or the queue was full), or that got no answer in
// time (sent true).
void JourneyPlanner::lost(const Out &o, bool sent) {
  const uint32_t now_ms = millis();
  switch (o.job) {
    case JOB_TRIPS:
      if (o.owner != trips_gen_) return;
      if (legs_.empty()) wait_ = "failed";
      else stale_ = true;  // keep the journeys we had, and say they may be old
      break;
    case JOB_MORE:
      // Not sent: the route waits a while before it asks again. No answer: the cache gives it up itself.
      if (!sent)
        for (Held &h : held_)
          if (h.id == o.owner) h.cache.sent(0, now_ms);
      return;
    case JOB_SEARCH:
      if (o.owner != search_gen_) return;
      search_wait_ = "failed";
      break;
    case JOB_SEARCH_RAIL:
      return;
    case JOB_NS_STATION:
    case JOB_NS_PRICE:
      // Asked again later; one that could not be sent after ten minutes.
      if (o.job == JOB_NS_STATION) ns_codes_[o.note] = "?";
      else ns_prices_[o.note] = WANTED;
      if (!sent) ns_failed_ms_ = now_ms;
      return;
  }
  version_++;
  tessera::refresh();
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
  if (now_ms - seen_ms_ <= 5000) pump_ns(now_ms);
  if (!screen_.valid() || now_ms - seen_ms_ > 5000) return;  // nobody sees the journeys: ask nothing
  // The first answer as often as its journey needs it (cache.h, refresh_ms): every two minutes within half an hour,
  // every ten within two hours, once an hour further away; half a minute after a failure.
  uint32_t every = 120000;
  if (wait_ == "failed") {
    every = 30000;
  } else if (!legs_.empty()) {
    uint32_t first = legs_.front().at;
    for (const Leg &leg : legs_) first = std::min(first, leg.at);
    const uint32_t r = refresh_ms(first, now);
    every = r ? r : 3600000;
  }
  if (!asked_ms_ || now_ms - asked_ms_ >= every) ask_trips();
}

// "2026-12-07T18:20:00Z": a moment as the planner takes it.
// Forward: used by the tile and the card, defined after the plugin's methods.
static Snapshot journeys_with_later(const Legs &first, JourneyPlanner *plugin,
                                                       const Route &route, bool every = false,
                                                       uint64_t *stamp = nullptr);

static std::string iso_time(uint32_t epoch) {
  const time_t t = static_cast<time_t>(epoch);
  struct tm utc {};
  gmtime_r(&t, &utc);
  char text[24];
  strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%SZ", &utc);
  return text;
}


// ---- NS prices ----

int JourneyPlanner::rail_price(const Journey &j) {
  if (!ns_on_) return PRICE_NONE;
  const auto parts = rail_parts(j.legs);
  if (parts.empty()) return PRICE_NONE;
  int total = 0;
  bool waiting = false;
  for (const auto &part : parts) {
    std::string codes[2];
    for (int e = 0; e < 2; e++) {
      const std::string &name = e ? part.second : part.first;
      auto it = ns_codes_.find(name);
      if (it == ns_codes_.end()) it = ns_codes_.emplace(name, "?").first;
      if (it->second == "-") return PRICE_NONE;
      codes[e] = it->second;
    }
    if (codes[0] == "?" || codes[0] == "~" || codes[1] == "?" || codes[1] == "~") {
      waiting = true;
      continue;
    }
    const std::string key = codes[0] + "|" + codes[1];
    auto it = ns_prices_.find(key);
    if (it == ns_prices_.end()) it = ns_prices_.emplace(key, WANTED).first;
    if (it->second == PRICE_NONE) return PRICE_NONE;
    if (it->second < 0) waiting = true;
    else total += it->second;
  }
  return waiting ? PRICE_WAIT : total;
}

std::string JourneyPlanner::price_text(const Journey &j) {
  const int cents = rail_price(j);
  if (cents < 0) return "";
  char euros[16];
  snprintf(euros, sizeof euros, "%d%s%02d", cents / 100, word("decimal_mark"), cents % 100);
  const std::string price = tessera::fill(word("price"), "p", euros);
  return only_rail(j.legs) ? price : tessera::fill(word("price_rail"), "price", price);
}

std::string JourneyPlanner::price_problem(const Journey &j) {
  if (!ns_on_ || rail_parts(j.legs).empty()) return "";
  const int cents = rail_price(j);
  if (cents >= 0) return "";
  if (!ns_error_.empty()) return tessera::fill(word("ns_failed"), "why", ns_error_.substr(0, 60));
  if (cents == PRICE_WAIT) return word("ns_asking");
  for (const auto &part : rail_parts(j.legs))
    for (const std::string &name : {part.first, part.second}) {
      auto it = ns_codes_.find(name);
      if (it != ns_codes_.end() && it->second == "-") return tessera::fill(word("ns_no_station"), "name", name);
    }
  return word("ns_no_price");
}

// The station whose code checks the key.
static const char *const NS_CHECK = "Utrecht Centraal";

std::string JourneyPlanner::ns_status() {
  if (!ns_wanted_) return "";
  if (!ns_on_) return word("ns_no_key");
  if (!ns_error_.empty()) return tessera::fill(word("ns_status_failed"), "why", ns_error_.substr(0, 40));
  auto it = ns_codes_.find(NS_CHECK);
  if (it == ns_codes_.end()) it = ns_codes_.emplace(NS_CHECK, "?").first;
  if (it->second == "?" || it->second == "~") return word("ns_checking");
  if (it->second == "-") return tessera::fill(word("ns_status_failed"), "why", "no station");
  return word("ns_connected");
}

// A text as the app takes it in an ask: letters, digits, the space and _ . : + - only, at most 64 ("'s-Hertogenbosch" is
// asked as "s-Hertogenbosch"); anything else (an accent, a comma) becomes a space.
static std::string askable(const std::string &text) {
  std::string out;
  for (unsigned char c : text) {
    const bool fine = isalnum(c) || c == ' ' || c == '_' || c == '.' || c == ':' || c == '+' || c == '-';
    if (fine) out += static_cast<char>(c);
    else if (c != '\'' && !out.empty() && out.back() != ' ') out += ' ';
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out.substr(0, 64);
}

// One NS ask at a time: a station's code first, then a price whose two codes are known.
void JourneyPlanner::pump_ns(uint32_t now_ms) {
  if (!ns_on_) return;
  if (!ns_codes_.count(NS_CHECK)) ns_codes_.emplace(NS_CHECK, "?");  // check the key at once
  if (out_.has_job(JOB_NS_STATION) || out_.has_job(JOB_NS_PRICE)) return;  // one at a time
  if (ns_failed_ms_ && now_ms - ns_failed_ms_ < 10 * 60 * 1000) return;  // after a failure: ten minutes
  if (!out_.room(false, now_ms)) return;
  Out o;
  bool any = false;
  for (auto &it : ns_codes_) {
    if (it.second != "?") continue;
    o.job = JOB_NS_STATION;
    o.set_ask("fetch:ns_station");
    o.set("q", askable(it.first));
    o.set_note(it.first);
    it.second = "~";
    any = true;
    break;
  }
  if (!any) {
    for (auto &it : ns_prices_) {
      if (it.second != WANTED) continue;
      const size_t bar = it.first.find('|');
      o.job = JOB_NS_PRICE;
      o.set_ask("fetch:ns_price");
      o.set("from", it.first.substr(0, bar));
      o.set("to", it.first.substr(bar + 1));
      o.set_note(it.first);
      it.second = PRICE_WAIT;
      any = true;
      break;
    }
  }
  if (!any) return;
  o.set("key", ns_key_);
  if (!out_.put(o)) lost(o, false);
  flush();
}

// Two asks a search: the stations (the planner's mode filter) and every stop; found() puts them together.
void JourneyPlanner::search(const std::string &query) {
  // A search typed on takes the place of one that still waits; the answers of an older one are not used.
  Out o;
  o.job = JOB_SEARCH;
  o.urgent = true;
  o.owner = ++search_gen_;
  o.set_ask("fetch:stop_search");
  o.set("q", query);
  const bool queued = out_.put(o, true);
  o.job = JOB_SEARCH_RAIL;
  o.set_ask("fetch:stop_search_rail");
  out_.put(o, true);
  found_.clear();
  found_all_.clear();
  found_rail_.clear();
  search_wait_ = queued ? "waiting" : "failed";
  version_++;
  flush();
}

// The stops found: the stations first (those of the station search, then those of the plain one), then metro and tram
// stops, then the rest (buses), each group in the planner's own order, a name only once.
void JourneyPlanner::merge_found() {
  auto rank = [](const Stop &stop) {
    if (stop.kind.find("RAIL") != std::string::npos || stop.kind == "LONG_DISTANCE") return 0;
    if (stop.kind == "SUBWAY" || stop.kind == "METRO" || stop.kind == "TRAM") return 1;
    return 2;
  };
  BigVec<Stop> all = found_rail_;
  BigVec<Stop> rest = found_all_;
  std::stable_sort(rest.begin(), rest.end(), [&](const Stop &a, const Stop &b) { return rank(a) < rank(b); });
  for (Stop &stop : rest) all.push_back(std::move(stop));
  found_.clear();
  for (Stop &stop : all) {
    bool twice = false;
    for (const Stop &f : found_)
      if (f.name == stop.name) twice = true;
    if (!twice && found_.size() < 20) found_.push_back(std::move(stop));
  }
}

void JourneyPlanner::on_message(JsonObjectConst m) {
  const uint32_t re = m["re"] | 0u;
  const bool ok = m["ok"] | false;
  // What the answer answers: the queue knows its ask.
  Out o;
  if (!out_.take(re, &o)) return;
  if (o.job == JOB_TRIPS) {
    if (o.owner != trips_gen_) return;  // a newer ask of the route is on its way
    if (ok) {
      legs_ = legs_of(m["result"]["items"].as<JsonArrayConst>());
      stale_ = m["result"]["stale"] | false;
      wait_ = "";
    } else if (legs_.empty()) {
      wait_ = "failed";
    } else {
      stale_ = true;  // keep the journeys we had, and say they may be old
    }
  } else if (o.job == JOB_MORE) {
    // An answer of the journeys after or before the first: it takes the place of what its ask had before.
    const Legs legs = ok ? legs_of(m["result"]["items"].as<JsonArrayConst>()) : Legs();
    for (Held &h : held_)
      if (h.id == o.owner) h.cache.answered(re, ok, legs, millis());
  } else if (o.job == JOB_NS_STATION || o.job == JOB_NS_PRICE) {
    const bool station = o.job == JOB_NS_STATION;
    const std::string asked = o.note;
    if (!ok) {
      // What the app said ("HTTP 401", "not filled in: key", ...), for the line under the steps.
      const char *why = m["error"] | "";
      ns_error_ = *why ? why : "?";
      // No key, NS not reachable, or a name NS does not take: ask again in half a minute at the earliest; the price
      // stays out meanwhile.
      // A station asked again in ten minutes; a price that failed (NS answers some with an error) stays out until the
      // screen starts again, so it is not asked over and over.
      ns_failed_ms_ = millis();
      if (station) ns_codes_[asked] = "?";
      else ns_prices_[asked] = PRICE_NONE;
      version_++;
      return;
    }
    ns_failed_ms_ = 0;
    ns_error_.clear();
    JsonArrayConst items = m["result"]["items"].as<JsonArrayConst>();
    if (station) {
      const char *code = items.size() ? (items[0]["code"] | "") : "";
      ns_codes_[asked] = *code ? code : "-";
    } else {
      // Second class, one way, without a discount; else the lowest second-class price there is.
      int full = -1, lowest = -1;
      for (JsonObjectConst p : items) {
        const int cents = p["cents"] | -1;
        const std::string cls = p["class"] | "";
        const std::string discount = p["discount"] | "";
        if (cents < 0 || (!cls.empty() && cls != "SECOND_CLASS" && cls != "SECOND")) continue;
        if (discount.empty() || discount == "NONE" || discount == "NO_DISCOUNT") full = full < 0 ? cents : full;
        lowest = lowest < 0 ? cents : std::min(lowest, cents);
      }
      ns_prices_[asked] = full >= 0 ? full : lowest >= 0 ? lowest : PRICE_NONE;
    }
  } else if (o.job == JOB_SEARCH || o.job == JOB_SEARCH_RAIL) {
    if (o.owner != search_gen_) return;  // the answer of a search typed on since
    const bool rail = o.job == JOB_SEARCH_RAIL;
    BigVec<Stop> &into = rail ? found_rail_ : found_all_;
    into.clear();
    if (ok) {
      for (JsonObjectConst item : m["result"]["items"].as<JsonArrayConst>()) {
        Stop stop{item["id"] | "", item["name"] | "", item["kind"] | ""};
        if (!stop.id.empty()) into.push_back(stop);
      }
    }
    // The plain search decides whether the search came or failed; the stations join it when they come.
    if (!rail) search_wait_ = ok ? "" : "failed";
    merge_found();
  } else {
    return;
  }
  version_++;
  tessera::refresh();
}

// The journeys of the first answer, then those of each answer after it (the plugin asks for them with the time after
// the last journey), each answer put into journeys on its own: a journey never takes legs of another answer. Sorted by
// when they leave, without one that came twice.
static Snapshot journeys_with_later(const Legs &first, JourneyPlanner *plugin,
                                                       const Route &route, bool every, uint64_t *stamp) {
  return plugin->journeys(first, route, every, stamp);
}

Snapshot JourneyPlanner::journeys(const Legs &first, const Route &route, bool every,
                                                     uint64_t *stamp) {
  if (!route.valid()) {
    // No route: the first answer's journeys, kept as well.
    static Snapshot plain = no_journeys();
    static uint64_t plain_stamp = ~0ull;
    const uint64_t st = (static_cast<uint64_t>(first.size()) << 40) ^ (first.empty() ? 0 : first.front().at);
    if (st != plain_stamp) {
      plain = snapshot(journeys_of(first));
      plain_stamp = st;
    }
    if (stamp) *stamp = st;
    return plain;
  }
  // The route and the time chosen on the screen (only for the screen's route): another of them is another set.
  const bool own = changed() && route.from.id == screen_.from.id && route.to.id == screen_.to.id;
  const std::string key = route.from.id + "|" + route.to.id + "|" + std::to_string(own ? when_ : 0) +
                          (own && arrive() ? "a" : "d");
  Held *h = nullptr;
  for (Held &x : held_)
    if (x.key == key) h = &x;
  if (!h) {
    // A third route takes the place of the one looked at longest ago (swapping a route makes another one); when
    // memory runs short only the new route is kept.
    if (memory_low()) held_.clear();
    if (held_.size() >= 2)
      held_.erase(std::min_element(held_.begin(), held_.end(),
                                   [](const Held &a, const Held &b) { return a.used_ms < b.used_ms; }));
    held_.push_back(Held{});
    h = &held_.back();
    h->id = ++held_ids_;
    h->key = key;
    h->route = route;
    h->cache.hold(key);
  }
  // A card that has not heard its tile's data yet asks with none: it gets the first answer the tile gave.
  if (!first.empty()) h->first = first;
  h->used_ms = millis();
  h->cache.later = std::max(later_wanted_, tile_wanted_);
  h->cache.before = own ? before_wanted_ : 0;
  h->cache.arrive_by = own && arrive() ? when_ : 0;
  h->cache.after_arrive = own && arrive() ? later_wanted_ : 0;
  // Made anew only when what they come from changed: the cache's answers, the first journey, what is asked for, or the
  // minute (journeys that left fall away).
  const uint32_t now = tessera::epoch();
  uint64_t st = h->cache.changes();
  st = st * 1000003u + h->first.size();
  st = st * 1000003u + (h->first.empty() ? 0 : h->first.front().at + h->first.back().end);
  st = st * 1000003u + now / 60;
  st = st * 1000003u + h->cache.arrive_by;
  const int k = every ? 1 : 0;
  if (st != h->made_stamp[k]) {
    h->made[k] = snapshot(h->cache.journeys(h->first, now, every));
    h->made_stamp[k] = st;
  }
  if (stamp) *stamp = st;
  return h->made[k];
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
    plugin_->set_ns(c.options["ns_prices"] | false, c.options["ns_key"] | "");
    name_ = c.name ? c.name : "";
    plugin_->remember(tile_, Route{stop_of(c.options["from"]), stop_of(c.options["to"])});
    icons_ = ui::covers(ui::icon(ICON_BUS) + ui::icon(ICON_TRAIN) + ui::icon(ICON_ARROW), Font::ICON_SMALL);

    show_change_ = width_ >= ui::px(200);
    head_h_ = show_change_ ? ui::line_height(Font::BODY_LARGE) + ui::px(12) : ui::line_height(Font::BODY);
    // The layout follows the tile's size on the grid, in pixels:
    // - narrow (one cell wide): the vehicles as icons without their lines, no duration, no word "Change" (a tap on the
    //   head still changes the route);
    // - the times as large as they can be while three journeys fit (a large tile: the headline's size, up to six
    //   journeys), else compact;
    // - wide and low (a row of the grid): a line per journey, the vehicles beside the times, when that fits more.
    names_ = width_ >= ui::px(250);
    show_dur_ = width_ >= ui::px(300);
    const int want = 3;
    auto fit = [&]() { return (height_ - head_h_ - head_gap_ + 1) / std::max(1, row_h_); };
    bool chosen = false;
    for (Font f : {Font::HEADLINE, Font::BODY_LARGE, Font::TITLE}) {
      layout(f, false, false);
      if (fit() >= want) {
        chosen = true;
        break;
      }
    }
    if (!chosen) {
      layout(Font::TITLE, true, false);
      const int two = fit();
      if (two < want && width_ >= ui::px(330)) {
        layout(Font::TITLE, true, true);
        if (fit() <= two) layout(Font::TITLE, true, false);
      }
    }

    // "Change" as a key: a pill of the screen's pale blue, as high as the head, so a finger finds it.
    const std::string change = show_change_ ? T(plugin_, "change_route") : "";
    const int cw = show_change_ ? ui::text_width(change, Font::BODY_LARGE) + ui::px(28) : 0;
    change_key_ = ui::block(c.parent, theme::ACCENT_TINT);
    lv_obj_set_size(change_key_, std::max(1, cw), head_h_);
    lv_obj_set_pos(change_key_, width_ - cw, 0);
    lv_obj_set_style_radius(change_key_, head_h_ / 2, 0);
    shown(change_key_, show_change_);
    change_ = ui::label(c.parent, Font::BODY_LARGE, theme::ACCENT);
    lv_obj_set_style_text_align(change_, LV_TEXT_ALIGN_CENTER, 0);
    ui::set_text(change_, change);
    lv_obj_set_size(change_, std::max(1, cw), ui::line_height(Font::BODY_LARGE));
    lv_obj_set_pos(change_, width_ - cw, (head_h_ - ui::line_height(Font::BODY_LARGE)) / 2);
    head_ = ui::label(c.parent, Font::BODY, theme::MUTED);
    lv_obj_set_size(head_, std::max(1, width_ - cw - ui::px(8)), ui::line_height(Font::BODY));
    lv_obj_set_pos(head_, 0, (head_h_ - ui::line_height(Font::BODY)) / 2);
    lv_label_set_long_mode(head_, LV_LABEL_LONG_MODE_DOTS);

    const int top = head_h_ + head_gap_;
    const int count = std::max(1, std::min(MAX_ROWS, (height_ - top + 1) / row_h_));
    // The room left under the last journey is shared out: each journey gets an equal part, half above and half under
    // it, so the journeys fill the tile to its foot.
    const int extra = std::max(0, (height_ - top - count * row_h_) / count);
    row_h_ += extra;
    rows_.resize(count);
    plugin_->want_tile(count - 1);  // journeys for every row (cache.h asks the first three before the rest)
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
      r.price = ui::label(c.parent, Font::BODY, theme::MUTED);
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

    // A copy only when they changed (journeys() keeps them; a copy a second scatters the chip's small memory).
    uint64_t stamp = 0;
    // The plugin's set itself, shared (no copy).
    journeys_ = journeys_with_later(screen ? plugin_->screen_legs() : own_legs_, plugin_, route, false, &stamp);
    journeys_stamp_ = stamp;
    const std::string &wait = screen ? plugin_->screen_wait() : own_wait_;
    const bool stale = screen ? plugin_->screen_stale() : own_stale_;
    // The journeys you can still make: not gone, and not leaving before you could walk to the stop.
    shown_.clear();
    for (const Journey &j : *journeys_)
      if (now && j.departs() + 30 >= now + static_cast<uint32_t>(walk_) * 60) shown_.push_back(j.departs());
    // A time to arrive: the last journeys, the ones that arrive closest to it.
    if (screen && plugin_->arrive() && shown_.size() > rows_.size())
      shown_.erase(shown_.begin(), shown_.end() - static_cast<long>(rows_.size()));
    const char *why = !route.valid() ? "choose" : !now ? "waiting"
                      : !wait.empty() && journeys_->empty() ? (wait == "failed" ? "failed" : wait == "too_large" ? "too_large" : "waiting")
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
    ui::set_fill(change_key_, Tone::NORMAL, theme::ACCENT_TINT);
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
  static constexpr int MAX_ROWS = 6;
  static constexpr int MAX_CHIPS = 3;
  struct Chip {
    lv_obj_t *block{}, *icon{}, *text{};
    Sign sign;
  };
  struct Row {
    int y = 0;
    bool first = false;
    lv_obj_t *depart{}, *arrow{}, *arrive{}, *late{}, *badge{}, *badge_text{}, *more{}, *clock{}, *duration{}, *price{},
        *line{};
    lv_obj_t *next[MAX_CHIPS - 1]{};
    Chip chips[MAX_CHIPS];
  };

  const Journey *find(uint32_t departs) const {
    for (const Journey &j : *journeys_)
      if (j.departs() == departs) return &j;
    return nullptr;
  }

  // Roomy, or compact: less air between and inside the journeys, and chips just as high as their icon. The times stay
  // in TITLE (18 px on a 4-inch screen; BODY_LARGE is larger, 21 px). On a 4-inch screen a 2x2 tile has about 230 px:
  // roomy journeys take about 71 px (two fit), compact ones about 57 (three fit).
  // The times in `times`, roomy or compact (less air, chips as high as their icon), on two lines (the vehicles under
  // the times) or one (`single`: beside them).
  void layout(Font times, bool compact, bool single) {
    times_ = times;
    single_ = single;
    gap_ = ui::px(compact ? 3 : (ui::large() ? 7 : 4));
    pad_ = ui::px(compact ? 6 : (ui::large() ? 7 : 5));
    line_gap_ = ui::px(compact ? 1 : 4);
    chip_h_ = std::max(ui::line_height(Font::ICON_SMALL), ui::line_height(Font::BODY)) + ui::px(compact ? 0 : 4);
    row_h_ = single ? std::max(ui::line_height(times_), chip_h_) + 2 * gap_ + 1
                    : ui::line_height(times_) + line_gap_ + chip_h_ + 2 * gap_ + 1;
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
    for (lv_obj_t *o : {r.depart, r.arrow, r.arrive, r.late, r.badge, r.badge_text, r.more, r.clock, r.duration, r.price})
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

    // On a narrow tile what does not fit beside the badge goes: first the arrival, then the badge.
    const std::string dep = clock_of(j->departs()), arr = clock_of(j->arrives());
    const Font af = icons_ ? Font::ICON_SMALL : times_;
    const int dep_w = ui::text_width(dep, times_);
    const int arr_w = ui::px(12) + ui::text_width(icons_ ? ui::icon(ICON_ARROW) : "-", af) + ui::text_width(arr, times_);
    const int badge_w = until.empty() ? 0 : bw + ui::px(8);
    const bool with_arrival = dep_w + arr_w + badge_w <= width_;
    const bool with_badge = !until.empty() && dep_w + (with_arrival ? arr_w : 0) + badge_w <= width_;
    shown(r.badge, with_badge);
    shown(r.badge_text, with_badge);
    shown(r.arrow, with_arrival);
    shown(r.arrive, with_arrival);
    int x = place(r.depart, dep, times_, 0, r.y);
    if (with_arrival) {
      x = place(r.arrow, icons_ ? ui::icon(ICON_ARROW) : "-", af, x + ui::px(6), r.y + (th - ui::line_height(af)) / 2);
      x = place(r.arrive, arr, times_, x + ui::px(6), r.y);
    }
    const int late = late_ ? late_minutes(*j) : 0;
    x = place(r.late, late ? tessera::format(T(plugin_, "late"), static_cast<long>(late)) : "", Font::BODY, x + ui::px(8),
              r.y + th - ui::line_height(Font::BODY));
    ui::set_tone(r.late, late ? Tone::ALERT : Tone::NORMAL, theme::MUTED);

    // The vehicles as chips: on a line of their own under the times, with how long the journey takes at the right; on a
    // tile of one line per journey beside the times, up to the badge.
    const int y2 = single_ ? r.y + (th - chip_h_) / 2 : r.y + th + line_gap_;
    const bool dur_shown = show_dur_ && !single_;
    // With the option NS prices, on a tile wide enough: the price before the duration.
    const std::string price = dur_shown && width_ >= ui::px(380) ? plugin_->price_text(*j) : "";
    const std::string dur = dur_shown ? duration_text(plugin_, j->arrives() - j->departs()) : "";
    const int dw = dur_shown ? ui::text_width(dur, Font::BODY) + ui::px(2) : 0;
    const int cw = icons_ && dur_shown ? ui::text_width(ui::icon(ICON_CLOCK), Font::ICON_SMALL) : 0;
    const int dx = width_ - dw;
    shown(r.duration, dur_shown);
    shown(r.clock, dur_shown && icons_);
    place(r.duration, dur, Font::BODY, dx, y2 + (chip_h_ - ui::line_height(Font::BODY)) / 2);
    place(r.clock, cw ? ui::icon(ICON_CLOCK) : "", Font::ICON_SMALL, dx - cw - ui::px(4),
          y2 + (chip_h_ - ui::line_height(Font::ICON_SMALL)) / 2);
    // The price before the clock, on its own.
    const int pw = price.empty() ? 0 : ui::text_width(price, Font::BODY) + ui::px(2);
    shown(r.price, pw > 0);
    place(r.price, price, Font::BODY, dx - cw - ui::px(14) - pw, y2 + (chip_h_ - ui::line_height(Font::BODY)) / 2);
    ui::set_color(r.price, theme::MUTED);
    // The vehicles take the room they need first; the price only where it is left (else it stays for the steps).
    const int limit = single_ ? width_ - (until.empty() ? 0 : bw + ui::px(10)) : dur_shown ? dx - cw - ui::px(12) : width_;

    // The chips: every ride, and a walk as its icon alone; the walks of a transfer are left out (steps.h).
    std::vector<const Leg *> chips;
    for (size_t i = 0; i < j->legs.size(); i++)
      if (!transfer_walk(j->legs, i)) chips.push_back(&j->legs[i]);
    const int total = static_cast<int>(chips.size());
    int cx = single_ ? x + ui::px(12) : 0;
    const int count = std::min(total, MAX_CHIPS);
    for (int k = 0; k < count; k++) {
      const Leg &leg = *chips[k];
      Chip &ch = r.chips[k];
      const Vehicle v = vehicle_of(leg.mode.c_str());
      // Its icon, or the sign of its letter where the screen has no icon for it.
      const std::string icon = icons_ ? glyph_of(v) : "";
      const std::string letter = icons_ && icon.empty() ? letter_of(plugin_, v) : "";
      const int iw = !icon.empty() ? ui::text_width(icon, Font::ICON_SMALL) : !letter.empty() ? ch.sign.side() : 0;
      // A walk is its icon alone; on a narrow tile every vehicle is.
      const bool foot = (leg.walk() || !names_) && icons_ && (!icon.empty() || !letter.empty());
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
    // Where the vehicles end ("+2" included): the price shows only if it fits after them.
    int chips_end = cx;
    const char *more = lv_label_get_text(r.more);
    if (more && *more && !lv_obj_has_flag(r.more, LV_OBJ_FLAG_HIDDEN))
      chips_end = std::max(chips_end, static_cast<int>(lv_obj_get_x(r.more)) + ui::text_width(more, Font::BODY));
    if (pw && chips_end + ui::px(10) > dx - cw - ui::px(14) - pw) shown(r.price, false);
    // The thin line under the journey.
    lv_obj_set_size(r.line, width_, 1);
    // The line halfway between this journey's foot and the next one's top.
    const int content_h = single_ ? std::max(th, chip_h_) : th + line_gap_ + chip_h_;
    lv_obj_set_pos(r.line, 0, r.y + content_h + (row_h_ - content_h) / 2);
    painted_ = true;
  }

  JourneyPlanner *plugin_;
  int width_ = 0, height_ = 0, tile_ = -1, walk_ = 0, gap_ = 0, pad_ = 0, head_h_ = 0, chip_h_ = 0, row_h_ = 1,
      line_gap_ = 4, head_gap_ = 0;
  Font times_ = Font::TITLE;
  bool late_ = true, own_stale_ = false, icons_ = true, painted_ = false, single_ = false, names_ = true,
       show_dur_ = true, show_change_ = true;
  std::string name_, own_wait_;
  Legs own_legs_;
  Snapshot journeys_ = no_journeys();
  uint64_t journeys_stamp_ = ~0ull;
  std::vector<uint32_t> shown_;
  std::vector<Row> rows_;
  lv_obj_t *head_{}, *change_{}, *change_key_{}, *note_{};
};

// The time now, at the right of a strip at the top of a card (Tessera draws the card's head itself, and its title cannot
// change while the card is open): a clock icon and the time, again at each new minute.
class CardClock {
 public:
  int create(lv_obj_t *parent, int width) {
    h_ = ui::line_height(Font::BODY) + ui::px(6);
    label_ = ui::label(parent, Font::BODY, theme::MUTED);
    lv_obj_set_size(label_, width, ui::line_height(Font::BODY));
    lv_obj_set_pos(label_, 0, ui::px(2));
    lv_obj_set_style_text_align(label_, LV_TEXT_ALIGN_RIGHT, 0);
    tick(tessera::epoch());
    return h_;
  }
  // In a place of the card's own (the list: above its keys), centred; returns where the space under it starts.
  int create_at(lv_obj_t *parent, int x, int y, int width) {
    h_ = 0;
    label_ = ui::label(parent, Font::BODY, theme::MUTED);
    lv_obj_set_size(label_, width, ui::line_height(Font::BODY));
    lv_obj_set_pos(label_, x, y + ui::px(2));
    lv_obj_set_style_text_align(label_, LV_TEXT_ALIGN_CENTER, 0);
    tick(tessera::epoch());
    return y + ui::line_height(Font::BODY) + ui::px(6);
  }
  int height() const { return h_; }
  void theme() {
    if (label_) ui::set_color(label_, theme::MUTED);
  }
  void tick(uint32_t now) {
    if (!label_ || !now || now / 60 == minute_) return;
    minute_ = now / 60;
    ui::set_text(label_, clock_of(now));
    ui::set_color(label_, theme::MUTED);
  }

 private:
  lv_obj_t *label_{};
  int h_ = 0;
  uint32_t minute_ = 0;
};

// A scroll bar as a phone has one, for the list and the steps (Tessera does not scroll): a narrow rounded track with a
// key at each end (a chevron for a page; at the ends of the list a blue arrow for Earlier and Later) and between them
// a thumb as long as a page's share, where the page is. A tap on an end goes a page (or Earlier, Later); a tap on the
// track goes to the page there.
class Rail {
 public:
  void create(lv_obj_t *parent, int x, int y, int w, int h) {
    x_ = x;
    y_ = y;
    w_ = w;
    h_ = h;
    end_ = std::min(h / 3, w + ui::px(14));
    track_ = ui::block(parent, theme::TRACK);
    lv_obj_set_pos(track_, x, y);
    lv_obj_set_size(track_, w, h);
    lv_obj_set_style_radius(track_, w / 2, 0);
    thumb_ = ui::block(parent, theme::SUBTLE);
    lv_obj_set_style_radius(thumb_, ui::px(4), 0);
    icons_ = ui::covers(ui::icon(ICON_CHEVRON_UP) + ui::icon(ICON_CHEVRON_DOWN) + ui::icon(ICON_UP) + ui::icon(ICON_DOWN),
                        Font::ICON_SMALL);
    const Font f = icons_ ? Font::ICON_SMALL : Font::TITLE;
    for (lv_obj_t **end : {&top_, &bottom_}) {
      *end = ui::label(parent, f, theme::INK);
      lv_obj_set_size(*end, w, ui::line_height(f));
      lv_obj_set_style_text_align(*end, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_set_pos(top_, x, y + (end_ - ui::line_height(f)) / 2);
    lv_obj_set_pos(bottom_, x, y + h - end_ + (end_ - ui::line_height(f)) / 2);
  }

  // `top`, `bottom`: the icon at each end (0 for none); `accent`: in the screen's blue (Earlier, Later).
  void set(bool visible, int page, int pages, uint32_t top, bool top_accent, uint32_t bottom, bool bottom_accent) {
    for (lv_obj_t *o : {track_, thumb_, top_, bottom_}) shown(o, visible);
    if (!visible) return;
    const int area_y = y_ + end_, area_h = std::max(1, h_ - 2 * end_);
    pages = std::max(1, pages);
    const int th = std::max(ui::px(18), area_h / pages);
    const int ty = area_y + (pages > 1 ? (area_h - th) * page / (pages - 1) : 0);
    const int tw = std::max(ui::px(4), w_ / 3);
    lv_obj_set_pos(thumb_, x_ + (w_ - tw) / 2, ty);
    lv_obj_set_size(thumb_, tw, th);
    end(top_, top, top_accent, "^");
    end(bottom_, bottom, bottom_accent, "v");
  }

  // A tap at height y: -1 the top end, 1 the bottom end, else 0 and `page` the page under the finger.
  int hit(int y, int pages, int *page) const {
    if (y < y_ + end_) return -1;
    if (y >= y_ + h_ - end_) return 1;
    const int area_h = std::max(1, h_ - 2 * end_);
    *page = std::max(0, std::min(pages - 1, (y - y_ - end_) * std::max(1, pages) / area_h));
    return 0;
  }
  bool contains(int x) const { return x >= x_ - ui::px(6); }

  void theme() {
    if (!track_) return;
    ui::set_fill(track_, Tone::NORMAL, theme::TRACK);
    ui::set_fill(thumb_, Tone::NORMAL, theme::SUBTLE);
  }

 private:
  void end(lv_obj_t *label, uint32_t icon, bool accent, const char *plain) {
    ui::set_text(label, !icon ? std::string() : icons_ ? ui::icon(icon) : std::string(plain));
    ui::set_color(label, accent ? theme::ACCENT : theme::INK);
  }

  lv_obj_t *track_{}, *thumb_{}, *top_{}, *bottom_{};
  int x_ = 0, y_ = 0, w_ = 1, h_ = 1, end_ = 1;
  bool icons_ = true;
};

// ---- The card "list": more journeys ----
//
// The tile shows three or four journeys; a tap on one opens this list of up to ten, one line each: when it leaves and
// arrives, its vehicles (a walk as its icon), and how long it takes. The journey tapped on the tile is in pale blue.
// A tap on a journey opens its steps; Back from them comes here again. More than fit: keys at the right go a page up
// and down (Tessera does not scroll). While the list is open the plugin asks the planner for more journeys.

class ListCard : public tessera::Card, public Lit {
 public:
  explicit ListCard(JourneyPlanner *plugin) : plugin_(plugin) {}
  ~ListCard() override {
    plugin_->forget(this);
    plugin_->want(0);
    plugin_->want_before(0);
  }

  void open(const tessera::CardContext &c) override {
    tile_ = c.tile;
    w_ = c.width;
    h_ = c.height;
    lv_obj_t *parent = c.parent;
    // The narrow column at the right: the time now at its top, under it a page up (or Earlier), at its foot a page down
    // (or Later). As wide as the time.
    key_w_ = std::max(ui::line_height(Font::ICON_SMALL) + ui::px(14), ui::text_width("00:00", Font::BODY) + ui::px(8));
    up_y_ = clock_.create_at(parent, w_ - key_w_, 0, key_w_);
    plugin_->want(MORE);
    plugin_->set_from_list(false);
    icons_ = ui::covers(ui::icon(ICON_BUS) + ui::icon(ICON_TRAIN), Font::ICON_SMALL);
    // Six journeys fill the page: each a sixth of its height, two lines as on the tile (the times large, with the
    // minutes until it leaves at the right; under them the vehicles as chips and how long it takes).
    count_ = std::max(1, std::min(PER_PAGE, h_ / (ui::line_height(Font::BODY_LARGE) + ui::line_height(Font::ICON_SMALL))));
    row_h_ = h_ / count_;
    key_ = std::max(ui::mm(9), std::min(row_h_, ui::mm(12)));
    // The keys at the right, in a narrow column every row leaves free: a page up and down (a chevron), or Earlier
    // and Later at the ends (an arrow in the screen's blue).
    room_ = w_ - key_w_ - ui::px(6);
    chip_h_ = ui::line_height(Font::ICON_SMALL);
    // The times as large as two lines leave room for.
    times_font_ = Font::BODY_LARGE;
    for (Font f : {Font::HEADLINE, Font::TITLE})
      if (ui::line_height(f) + chip_h_ + ui::px(10) <= row_h_ && ui::line_height(f) > ui::line_height(times_font_)) {
        times_font_ = f;
        break;
      }
    // The journeys on one rounded panel, as a phone's list: lines between them that leave its edges free.
    panel_ = ui::block(parent, theme::RAISED);
    lv_obj_set_pos(panel_, 0, 0);
    lv_obj_set_size(panel_, room_, h_);
    lv_obj_set_style_radius(panel_, ui::px(16), 0);
    for (int i = 0; i < count_; i++) {
      Row &r = rows_[i];
      const int y = i * row_h_;
      r.fill = ui::block(parent, theme::TRACK);
      lv_obj_set_pos(r.fill, 0, y + ui::px(2));
      lv_obj_set_size(r.fill, room_, row_h_ - ui::px(4));
      lv_obj_set_style_radius(r.fill, ui::px(12), 0);
      r.times = ui::label(parent, times_font_, theme::INK);
      r.badge = ui::block(parent, theme::RAISED);
      r.badge_text = ui::label(parent, Font::BODY, theme::INK);
      lv_obj_set_style_text_align(r.badge_text, LV_TEXT_ALIGN_CENTER, 0);
      r.clock = ui::label(parent, Font::ICON_SMALL, theme::MUTED);
      ui::set_text(r.clock, icons_ ? ui::icon(ICON_CLOCK) : "");
      r.price = ui::label(parent, Font::BODY, theme::MUTED);
      r.duration = ui::label(parent, Font::BODY, theme::MUTED);
      for (int k = 0; k < MAX_MARKS; k++) {
        r.chips[k] = ui::block(parent, theme::RAISED);
        r.icons[k] = ui::label(parent, Font::ICON_SMALL, theme::MARK_BLUE);
        r.names[k] = ui::label(parent, Font::BODY, theme::INK);
        lv_label_set_long_mode(r.names[k], LV_LABEL_LONG_MODE_DOTS);
        r.signs[k].create(parent);
        r.next[k] = ui::label(parent, Font::ICON_SMALL, theme::SUBTLE);
        ui::set_text(r.next[k], icons_ ? ui::icon(ICON_NEXT) : ">");
      }
      r.more = ui::label(parent, Font::BODY, theme::MUTED);
      r.line = ui::block(parent, theme::LINE);
      lv_obj_set_pos(r.line, ui::px(12), y + row_h_ - 1);
      lv_obj_set_size(r.line, room_ - ui::px(24), 1);
    }
    rail_.create(parent, w_ - key_w_ + ui::px(6), up_y_, key_w_ - ui::px(12), h_ - up_y_);
    note_ = ui::label(parent, Font::BODY_LARGE, theme::MUTED);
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
    clock_.tick(now);
    // Again when the journeys changed, and once a minute for the ones that left.
    if (plugin_->version() != version_ || now / 60 != minute_) build(false);
  }

  void on_tap() override {
    auto at = tessera::tap_point();
    if (at.x >= w_ - key_w_) {
      int page = page_;
      const int end = at.y >= up_y_ ? rail_.hit(at.y, pages(), &page) : 2;
      if (end == -1) {
        if (page_ > 0) page_--;
        else if (earlier()) plugin_->want_before(plugin_->wanted_before() + 3);  // three more before the first
      } else if (end == 1) {
        if (page_ + 1 < pages()) page_++;
        else if (plugin_->wanted() < MOST) plugin_->want(std::min(MOST, plugin_->wanted() + 5));  // five more after
      } else if (end == 0) {
        page_ = page;
      }
      paint();
      return;
    }
    const int i = at.y / row_h_;
    const size_t n = static_cast<size_t>(page_ * count_ + i);
    if (at.y < 0 || i >= count_ || n >= shown_.size()) return;
    const Journey &j = *shown_[n];
    // The row lights up grey, as a key does; its steps open when it goes back (unlight, the plugin's next interval).
    plugin_->choose(tile_, j.departs());
    if (pressed_ >= 0) shown(rows_[pressed_].fill, false);
    pressed_ = i;
    opening_title_ = clock_of(j.departs()) + arrow(Font::TITLE) + clock_of(j.arrives());
    shown(rows_[i].fill, true);
    plugin_->lit(this, millis());
  }

  void unlight() override {
    if (pressed_ < 0) return;
    shown(rows_[pressed_].fill, false);
    pressed_ = -1;
    plugin_->set_from_list(true);
    tessera::open_card(plugin_->plugin_id(), "trip", "", tile_, opening_title_);
  }

  void on_theme() override {
    clock_.theme();
    rail_.theme();
    ui::set_fill(panel_, Tone::NORMAL, theme::RAISED);
    paint();
  }

 private:
  static constexpr int MAX_ROWS = 6, PER_PAGE = 6, MAX_MARKS = 3, MORE = 5, MOST = 15;

  // Earlier journeys can still be made: the first one leaves ten minutes or more from now.
  bool earlier() const {
    const uint32_t now = tessera::epoch();
    return !shown_.empty() && now && shown_.front()->departs() > now + 600;
  }

  // A key at the right: a page up or down (an arrow), or a word at the end of the list (Earlier, Later); hidden for none.
  struct Row {
    lv_obj_t *fill{}, *times{}, *badge{}, *badge_text{}, *clock{}, *duration{}, *price{}, *more{}, *line{};
    lv_obj_t *chips[MAX_MARKS] = {}, *icons[MAX_MARKS] = {}, *names[MAX_MARKS] = {}, *next[MAX_MARKS] = {};
    Sign signs[MAX_MARKS];
  };

  void build(bool to_chosen) {
    version_ = plugin_->version();
    const uint32_t now = tessera::epoch();
    minute_ = now / 60;
    const Route route = plugin_->route(tile_);
    const Legs &first = plugin_->changed() ? plugin_->screen_legs() : own_legs_;
    // The plugin's set, shared; the rows point into it.
    all_ = journeys_with_later(first, plugin_, route, true);
    shown_.clear();
    for (const Journey &j : *all_)
      if (!now || j.departs() + 30 >= now) shown_.push_back(&j);
    // Open at the page of the journey tapped on the tile.
    if (to_chosen) {
      const uint32_t chosen = plugin_->chosen(tile_);
      for (size_t n = 0; n < shown_.size(); n++)
        if (shown_[n]->departs() == chosen) page_ = static_cast<int>(n) / count_;
    }
    page_ = std::min(page_, pages() - 1);
    paint();
  }

  int pages() const { return std::max(1, static_cast<int>((shown_.size() + count_ - 1) / count_)); }

  void paint() {
    if (!panel_) return;
    const std::string &wait = plugin_->changed() ? plugin_->screen_wait() : std::string();
    ui::set_text(note_, shown_.empty() ? T(plugin_, !wait.empty() ? (wait == "failed" ? "failed" : "waiting") : "none")
                                       : "");
    ui::set_color(note_, theme::MUTED);
    for (int i = 0; i < count_; i++) {
      Row &r = rows_[i];
      const size_t n = static_cast<size_t>(page_ * count_ + i);
      const Journey *j = n < shown_.size() ? shown_[n] : nullptr;
      shown(r.fill, i == pressed_);
      shown(r.line, j && n + 1 < shown_.size() && i + 1 < count_);
      for (lv_obj_t *o : {r.times, r.duration, r.more, r.clock}) shown(o, j != nullptr);
      for (int k = 0; k < MAX_MARKS; k++) {
        shown(r.chips[k], false);
        shown(r.icons[k], false);
        shown(r.names[k], false);
        shown(r.next[k], false);
        r.signs[k].hide();
      }
      if (!j) {
        shown(r.badge, false);
        shown(r.badge_text, false);
        continue;
      }
      // Every row as wide: the narrow column of keys at the right stays free.
      const int row_w = room_;
      lv_obj_set_width(r.fill, row_w);
      lv_obj_set_width(r.line, row_w - ui::px(24));
      const int pad = ui::px(12), right = row_w - pad;
      const int th = ui::line_height(times_font_);
      const int top = i * row_h_ + (row_h_ - th - ui::px(4) - chip_h_) / 2;
      const int y2 = top + th + ui::px(4);
      // Line one: the times, and the minutes until it leaves within the hour (blue for the first).
      ui::set_text(r.times, clock_of(j->departs()) + arrow(times_font_) + clock_of(j->arrives()));
      ui::set_color(r.times, theme::INK);
      lv_obj_set_size(r.times, ui::text_width(lv_label_get_text(r.times), times_font_) + ui::px(4), th);
      lv_obj_set_pos(r.times, pad, top);
      const uint32_t now = tessera::epoch();
      std::string until;
      if (now && j->departs() <= now + 59) until = T(plugin_, "now");
      else if (now && j->departs() <= now + 3600)
        until = tessera::format(T(plugin_, "minutes"), static_cast<long>((j->departs() - now) / 60));
      shown(r.badge, !until.empty());
      shown(r.badge_text, !until.empty());
      if (!until.empty()) {
        const int bh = ui::line_height(Font::BODY) + ui::px(4), bw = ui::text_width(until, Font::BODY) + ui::px(20);
        const bool first = n == 0;
        lv_obj_set_size(r.badge, bw, bh);
        lv_obj_set_pos(r.badge, right - bw, top + (th - bh) / 2);
        lv_obj_set_style_radius(r.badge, bh / 2, 0);
        ui::set_fill(r.badge, Tone::NORMAL, first ? theme::ACCENT : theme::TRACK);
        ui::set_text(r.badge_text, until);
        ui::set_color(r.badge_text, first ? theme::ON_ACCENT : theme::INK);
        lv_obj_set_size(r.badge_text, bw, ui::line_height(Font::BODY));
        lv_obj_set_pos(r.badge_text, right - bw, top + (th - bh) / 2 + ui::px(2));
      }
      // Line two: how long it takes at the right (after the NS price, with the option on), the vehicles as chips from
      // the left.
      // The clock with the duration at the right; the price before them, on its own ("€ 16,20 train").
      const std::string price = plugin_->price_text(*j);
      const std::string dur = duration_text(plugin_, j->arrives() - j->departs());
      const int dw = ui::text_width(dur, Font::BODY) + ui::px(2);
      const int cw = icons_ ? ui::text_width(ui::icon(ICON_CLOCK), Font::ICON_SMALL) : 0;
      ui::set_text(r.duration, dur);
      ui::set_color(r.duration, theme::MUTED);
      lv_obj_set_size(r.duration, dw, ui::line_height(Font::BODY));
      lv_obj_set_pos(r.duration, right - dw, y2 + (chip_h_ - ui::line_height(Font::BODY)) / 2);
      lv_obj_set_size(r.clock, cw + ui::px(2), chip_h_);
      lv_obj_set_pos(r.clock, right - dw - cw - ui::px(4), y2);
      ui::set_color(r.clock, theme::MUTED);
      const int pw = price.empty() ? 0 : ui::text_width(price, Font::BODY) + ui::px(2);
      shown(r.price, pw > 0);
      ui::set_text(r.price, price);
      ui::set_color(r.price, theme::MUTED);
      lv_obj_set_size(r.price, std::max(1, pw), ui::line_height(Font::BODY));
      lv_obj_set_pos(r.price, right - dw - cw - ui::px(14) - pw, y2 + (chip_h_ - ui::line_height(Font::BODY)) / 2);
      // The vehicles take the room they need first; the price only where it is left (else it stays for the steps).
      const int limit = right - dw - cw - ui::px(16);
      std::vector<const Leg *> marks;
      for (size_t l = 0; l < j->legs.size(); l++)
        if (!transfer_walk(j->legs, l)) marks.push_back(&j->legs[l]);
      int x = pad, drawn = 0;
      const int nx = icons_ ? ui::text_width(ui::icon(ICON_NEXT), Font::ICON_SMALL) + ui::px(4) : ui::px(12);
      for (int k = 0; k < MAX_MARKS && k < static_cast<int>(marks.size()); k++) {
        const Leg &leg = *marks[k];
        const Vehicle v = vehicle_of(leg.mode.c_str());
        const std::string icon = icons_ ? glyph_of(v) : "";
        const std::string letter = icons_ && icon.empty() ? letter_of(plugin_, v) : "";
        const int iw = !icon.empty() ? ui::text_width(icon, Font::ICON_SMALL) : !letter.empty() ? r.signs[k].side() : 0;
        const bool foot = leg.walk() && icons_;
        const std::string name = foot ? std::string() : name_of(plugin_, leg);
        const int cpad = ui::px(8);
        const int room = limit - x - 2 * cpad - iw - ui::px(4) - (k + 1 < static_cast<int>(marks.size()) ? nx : 0);
        if (room < (foot ? 0 : ui::px(24))) break;
        const int nw = foot ? 0 : std::min(ui::text_width(name, Font::BODY) + ui::px(2), room);
        const int w = foot ? cpad + iw + cpad : cpad + iw + (iw ? ui::px(4) : 0) + nw + cpad;
        lv_obj_set_size(r.chips[k], w, chip_h_);
        lv_obj_set_pos(r.chips[k], x, y2);
        lv_obj_set_style_radius(r.chips[k], chip_h_ / 2, 0);
        ui::set_fill(r.chips[k], Tone::NORMAL, theme::TRACK);  // on the panel: a shade of its own
        shown(r.chips[k], true);
        if (!icon.empty()) {
          ui::set_text(r.icons[k], icon);
          ui::set_color(r.icons[k], mark_of(v));
          lv_obj_set_size(r.icons[k], iw + ui::px(2), chip_h_);
          lv_obj_set_pos(r.icons[k], x + cpad, y2);
          shown(r.icons[k], true);
        } else if (!letter.empty()) {
          r.signs[k].show(letter, mark_of(v), x + cpad, y2, chip_h_);
        }
        if (nw) {
          ui::set_text(r.names[k], name);
          ui::set_color(r.names[k], theme::INK);
          lv_obj_set_size(r.names[k], nw, ui::line_height(Font::BODY));
          lv_obj_set_pos(r.names[k], x + cpad + iw + ui::px(4), y2 + (chip_h_ - ui::line_height(Font::BODY)) / 2);
          shown(r.names[k], true);
        }
        x += w;
        drawn++;
        if (k + 1 < static_cast<int>(marks.size()) && k + 1 < MAX_MARKS) {
          lv_obj_set_size(r.next[k], nx, chip_h_);
          lv_obj_set_pos(r.next[k], x + ui::px(2), y2);
          ui::set_color(r.next[k], theme::SUBTLE);
          shown(r.next[k], true);
          x += nx;
        }
      }
      const int rest = static_cast<int>(marks.size()) - drawn;
      ui::set_text(r.more, rest > 0 ? "+" + std::to_string(rest) : "");
      ui::set_color(r.more, theme::MUTED);
      lv_obj_set_size(r.more, std::max(1, ui::text_width("+9", Font::BODY) + ui::px(4)), ui::line_height(Font::BODY));
      lv_obj_set_pos(r.more, x + ui::px(4), y2 + (chip_h_ - ui::line_height(Font::BODY)) / 2);
      // Where the vehicles end ("+2" included): the price shows only if it fits after them.
      const int chips_end = x + (rest > 0 ? ui::px(4) + ui::text_width("+" + std::to_string(rest), Font::BODY) : 0);
      if (pw && chips_end + ui::px(10) > right - dw - cw - ui::px(14) - pw) shown(r.price, false);
    }
    // The scroll bar: up a page, or Earlier on the first; down a page, or Later on the last.
    const bool up = page_ > 0, down = page_ + 1 < pages();
    const bool later = !down && plugin_->wanted() < MOST && !shown_.empty();
    rail_.set(true, page_, pages(), up ? ICON_CHEVRON_UP : earlier() ? ICON_UP : 0, !up, down ? ICON_CHEVRON_DOWN : later ? ICON_DOWN : 0,
              !down);
  }

  JourneyPlanner *plugin_;
  int tile_ = -1, w_ = 0, h_ = 0, row_h_ = 1, key_ = 0, key_w_ = 0, count_ = 1, page_ = 0, room_ = 1, chip_h_ = 1;
  Font times_font_ = Font::BODY_LARGE;
  int pressed_ = -1;  // the row tapped, grey until its steps open
  int up_y_ = 0;      // where the key at the top starts: under the time
  CardClock clock_;
  std::string opening_title_;
  bool arrows_ = true;
  bool icons_ = true;
  uint32_t version_ = 0, minute_ = 0;
  Legs own_legs_;
  Snapshot all_ = no_journeys();
  BigVec<const Journey *> shown_;  // into all_
  Row rows_[MAX_ROWS];
  lv_obj_t *panel_{}, *note_{};
  Rail rail_;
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
    // A strip at the top with the time now at its right, ticking; the rest of the card under it.
    const int strip = clock_.create(c.parent, c.width);
    lv_obj_t *parent = group(c.parent, c.width, c.height - strip);
    lv_obj_set_y(parent, strip);
    height_ = c.height - strip;
    // Large: times and words in BODY_LARGE, a line as high as an icon.
    line_h_ = std::max(ui::line_height(BIG), ui::line_height(Font::ICON_SMALL)) + ui::px(4);
    key_ = std::max(ui::mm(9), line_h_);
    // The page keys as the list's: a narrow column at the right with a chevron, only while there is more than a page;
    // without them the steps take the whole width.
    key_w_ = ui::line_height(Font::ICON_SMALL) + ui::px(14);
    count_ = std::max(1, std::min(MAX_LINES, height_ / line_h_));
    // The steps on one rounded panel, as a phone's list, their text a little in from its edges.
    inset_ = ui::px(10);
    panel_ = ui::block(parent, theme::RAISED);
    lv_obj_set_pos(panel_, 0, 0);
    lv_obj_set_size(panel_, width_, height_);
    lv_obj_set_style_radius(panel_, ui::px(16), 0);
    const int tw = ui::text_width("00:00", BIG) + ui::px(12);
    text_w_ = std::max(1, width_ - tw - 2 * inset_);
    for (int i = 0; i < count_; i++) {
      Line &l = lines_[i];
      const int y = i * line_h_ + (line_h_ - ui::line_height(BIG)) / 2;
      l.time = ui::label(parent, BIG, theme::INK);
      l.text = ui::label(parent, BIG, theme::INK);
      l.right = ui::label(parent, BIG, theme::MUTED);
      lv_obj_set_size(l.time, tw, ui::line_height(BIG));
      lv_obj_set_pos(l.time, inset_, y);
      lv_obj_set_size(l.text, text_w_, ui::line_height(BIG));
      lv_obj_set_pos(l.text, inset_ + tw, y);
      lv_label_set_long_mode(l.text, LV_LABEL_LONG_MODE_DOTS);
      lv_obj_set_style_text_align(l.right, LV_TEXT_ALIGN_RIGHT, 0);
      lv_obj_set_pos(l.right, 0, y);
      l.icon = ui::label(parent, Font::ICON_SMALL, theme::MARK_BLUE);
      l.sign.create(parent);
      lv_obj_set_size(l.icon, ui::line_height(Font::ICON_SMALL) + ui::px(4), ui::line_height(Font::ICON_SMALL));
      lv_obj_set_pos(l.icon, inset_ + tw, i * line_h_ + (line_h_ - ui::line_height(Font::ICON_SMALL)) / 2);
    }
    text_x_ = inset_ + tw;
    icon_w_ = ui::line_height(Font::ICON_SMALL) + ui::px(8);
    icons_ = ui::covers(ui::icon(ICON_BUS) + ui::icon(ICON_TRAIN), Font::ICON_SMALL);
    rail_.create(parent, width_ - key_w_ + ui::px(6), 0, key_w_ - ui::px(12), height_);
    build();
  }

  void on_state(JsonObjectConst data) override {
    own_legs_ = legs_of(data["items"].as<JsonArrayConst>());
    build();
  }

  void on_tick(uint32_t now) override {
    plugin_->seen();
    clock_.tick(now);
    if (plugin_->version() != version_) build();
  }

  void on_tap() override {
    auto at = tessera::tap_point();
    at.y -= clock_.height();  // under the strip with the time
    if (pages() < 2 || at.x < width_ - key_w_) return;
    int page = page_;
    const int end = rail_.hit(at.y, pages(), &page);
    if (end == -1 && page_ > 0) page_--;
    else if (end == 1 && page_ + 1 < pages()) page_++;
    else if (end == 0) page_ = page;
    paint();
  }

  void on_theme() override {
    clock_.theme();
    rail_.theme();
    ui::set_fill(panel_, Tone::NORMAL, theme::RAISED);
    paint();
  }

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
    const Snapshot snap =
        journeys_with_later(plugin_->changed() ? plugin_->screen_legs() : own_legs_, plugin_, plugin_->route(tile_), true);
    const Journeys &all = *snap;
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
      w.walk_to = T(plugin_, "walk_to");
      w.waiting = T(plugin_, "waiting");
      w.towards = T(plugin_, "towards");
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
        const int kind = st.vehicle >= 0           ? static_cast<int>(vehicle_of(found->legs[st.vehicle].mode.c_str()))
                         : st.vehicle == WAIT_STEP ? WAIT_STEP
                                                   : -1;
        steps_.push_back({st.at, st.text, st.quiet, kind, st.right, st.stop});
      }
      // The NS price of its trains, under the last stop.
      const int cents = plugin_->rail_price(*found);
      const std::string problem = plugin_->price_problem(*found);
      if (!problem.empty()) steps_.push_back({0, problem, true});
      if (cents >= 0) {
        char euros[16];
        snprintf(euros, sizeof euros, "%d%s%02d", cents / 100, T(plugin_, "decimal_mark"), cents % 100);
        const std::string price = tessera::fill(T(plugin_, "price"), "p", euros);
        steps_.push_back({0, tessera::fill(T(plugin_, "price_line"), "price", price), true});
      }
    }
    page_ = std::min(page_, pages() - 1);
    paint();
  }

  // The top of line `i` of the page.
  int page_line(int i) const { return i * line_h_; }

  int pages() const { return std::max(1, static_cast<int>((steps_.size() + count_ - 1) / count_)); }

  void paint() {
    if (!panel_) return;
    // The whole width, but for the scroll bar when there is more than a page.
    const bool paged = pages() > 1;
    const int text_w = paged ? std::max(1, text_w_ - key_w_ - ui::px(2)) : text_w_;
    lv_obj_set_width(panel_, paged ? width_ - key_w_ - ui::px(2) : width_);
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
      // A wait stands where a ride does, with a grey clock.
      const bool wait = s.vehicle == WAIT_STEP;
      const bool ride = s.vehicle >= 0 || wait, stop = !s.quiet && s.at;
      std::string icon, letter;
      theme::Role colour = theme::MUTED;
      if (icons_ && (ride || stop)) {
        if (stop && s.stop.empty()) {
          icon = ui::icon(ICON_STOP);  // a stop the planner says nothing of: a pin
        } else if (wait) {
          icon = ui::icon(ICON_CLOCK);
        } else {
          const Vehicle v = ride ? static_cast<Vehicle>(s.vehicle) : vehicle_of(s.stop.c_str());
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
      lv_obj_set_x(l.right, text_x_ + text_w - rw);
      lv_obj_set_x(l.text, text_x_ + indent);
      lv_obj_set_width(l.text, std::max(1, text_w - indent - (rw ? rw + ui::px(8) : 0)));
      ui::set_text(l.text, s.text);
      ui::set_color(l.text, s.quiet && !ride ? theme::MUTED : theme::INK);
    }
    rail_.set(paged, page_, pages(), page_ > 0 ? ICON_CHEVRON_UP : 0, false,
              page_ + 1 < pages() ? ICON_CHEVRON_DOWN : 0, false);
  }

  JourneyPlanner *plugin_;
  int tile_ = -1, width_ = 0, height_ = 0, line_h_ = 1, key_ = 0, key_w_ = 0, count_ = 1, page_ = 0, text_x_ = 0,
      icon_w_ = 0, text_w_ = 1;
  bool icons_ = true;
  CardClock clock_;
  uint32_t version_ = 0;
  Legs own_legs_;
  BigVec<Step> steps_;
  Line lines_[MAX_LINES];
  lv_obj_t *panel_{};
  Rail rail_;
  int inset_ = 0;
};

// ---- The card "route": change the route and when to leave, on the screen ----
//
// The route as one panel: From and To, each a tap away from a search, and a round key at the right to swap them for
// the way back. Under it a panel with when to leave: "Now", or a day and time chosen with the picker it opens. At the
// foot "Default route" when the route was changed on the screen. Searching: what is typed on a keyboard of letters,
// the stops the planner finds for it (asked a second after the last key), and a tap on one takes it. The picker: the
// day with keys back and forward, the time with keys of an hour and a quarter, "Now" and "Done". Back goes from the
// search or the picker to the route, then closes.

static constexpr uint32_t ICON_FROM = 0xF07D9, ICON_TO = 0xF034E,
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
    plugin_->seen();  // someone looks: the journeys (and the NS check) may be asked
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
  static constexpr int MAX_RESULTS = 20;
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
    // How the connection with NS is (only with the tile's option Show NS prices).
    ns_note_ = text_at(overview_, Font::BODY, theme::MUTED, 0,
                       reset_y_ + key_h_ + ui::px(14) + ui::line_height(Font::BODY), w_, LV_TEXT_ALIGN_CENTER);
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

  // The search: what is typed at the top, with a key at the right to hide the keyboard (more results) or show it again;
  // under it the stops found, each with the icon of what it is (as in the steps), a page up and down at the right
  // when there are more than fit; the keyboard at the foot.
  void make_search(lv_obj_t *parent) {
    search_ = group(parent, w_, h_);
    const int th = ui::line_height(Font::BODY_LARGE) + ui::px(12);
    const std::string hide = T(plugin_, "hide_keys"), show_k = T(plugin_, "show_keys");
    kb_key_w_ = std::max(ui::text_width(hide, Font::BODY), ui::text_width(show_k, Font::BODY)) + ui::px(24);
    kb_key_ = panel(search_, w_ - kb_key_w_, 0, kb_key_w_, th, theme::ACCENT_TINT, th / 2);
    kb_label_ = text_at(search_, Font::BODY, theme::ACCENT, w_ - kb_key_w_, (th - ui::line_height(Font::BODY)) / 2,
                        kb_key_w_, LV_TEXT_ALIGN_CENTER);
    typed_label_ = text_at(search_, Font::BODY_LARGE, theme::INK, 0, (th - ui::line_height(Font::BODY_LARGE)) / 2,
                           w_ - kb_key_w_ - ui::px(8));
    result_h_ = std::max(ui::line_height(Font::BODY_LARGE), ui::line_height(Font::ICON_SMALL)) + ui::px(10);
    results_y_ = th + ui::px(6);
    kbh_ = 4 * kh_small() + 3 * ui::px(4);
    rows_kb_ = std::max(1, (h_ - kbh_ - results_y_ - ui::px(6)) / result_h_);
    rows_full_ = std::max(1, std::min(MAX_RESULTS, (h_ - results_y_) / result_h_));
    page_key_ = std::max(ui::mm(8), result_h_);
    const int ih = ui::line_height(Font::ICON_SMALL);
    for (int i = 0; i < rows_full_; i++) {
      const int y = results_y_ + i * result_h_;
      res_icons_[i] = text_at(search_, Font::ICON_SMALL, theme::MUTED, 0, y + (result_h_ - ih) / 2, ih + ui::px(4));
      lv_label_set_long_mode(res_icons_[i], LV_LABEL_LONG_MODE_CLIP);
      res_signs_[i].create(search_);
      results_[i] = text_at(search_, Font::BODY_LARGE, theme::INK, ih + ui::px(12),
                            y + (result_h_ - ui::line_height(Font::BODY_LARGE)) / 2, w_ - ih - ui::px(12));
    }
    res_up_ = panel(search_, w_ - page_key_, results_y_, page_key_, page_key_, theme::RAISED, ui::px(12));
    res_down_ = panel(search_, w_ - page_key_, results_y_, page_key_, page_key_, theme::RAISED, ui::px(12));
    const bool arrows = ui::covers("▲▼", Font::TITLE);
    res_up_label_ = text_at(search_, Font::TITLE, theme::INK, w_ - page_key_, 0, page_key_, LV_TEXT_ALIGN_CENTER);
    res_down_label_ = text_at(search_, Font::TITLE, theme::INK, w_ - page_key_, 0, page_key_, LV_TEXT_ALIGN_CENTER);
    ui::set_text(res_up_label_, arrows ? "▲" : "^");
    ui::set_text(res_down_label_, arrows ? "▼" : "v");
    keyboard_ = group(search_, w_, h_);
    make_keyboard(h_ - kbh_);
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
        k.block = make_key(keyboard_, k.x, k.y, k.w, k.h, face, theme::RAISED, theme::INK, &label);
        keys_.push_back(k);
      }
    }
    const int sw = 6 * kw + 5 * g;
    Key space{(w_ - sw) / 2, top + 3 * (kh + g), sw, kh, ' '};
    space.block =
        make_key(keyboard_, space.x, space.y, space.w, space.h, T(plugin_, "space"), theme::RAISED, theme::INK, &label);
    keys_.push_back(space);
  }

  void start_search(bool from) {
    editing_from_ = from;
    typed_.clear();
    asked_.clear();
    keys_shown_ = true;
    result_page_ = 0;
    show(View::SEARCH);
  }

  // What the search offers to tap: the stops found for what is typed, or before anything is typed the recent ones.
  const BigVec<Stop> &offer() const {
    static const BigVec<Stop> none;
    if (typed_.empty()) return plugin_->recent_stops();
    if (typed_.size() < 2 || typed_ != asked_ || plugin_->search_wait() != "") return none;
    return plugin_->found();
  }

  // How many results fit now (fewer with the keyboard), and how many pages they take.
  int result_rows() const { return keys_shown_ ? rows_kb_ : rows_full_; }
  int result_pages() const {
    const int n = static_cast<int>(offer().size());
    return std::max(1, (n + result_rows() - 1) / result_rows());
  }

  void tap_search(int x, int y) {
    const int th = results_y_ - ui::px(6);
    // The key that hides or shows the keyboard.
    if (y < th && x >= w_ - kb_key_w_) {
      light(kb_key_, theme::ACCENT_TINT);
      keys_shown_ = !keys_shown_;
      result_page_ = 0;
      return;
    }
    const int rows = result_rows();
    const bool paged = result_pages() > 1;
    // A page up or down.
    if (paged && x >= w_ - page_key_ && y >= results_y_ && y < results_y_ + rows * result_h_) {
      if (y < results_y_ + page_key_ && result_page_ > 0) {
        light(res_up_, theme::RAISED);
        result_page_--;
      } else if (y >= results_y_ + rows * result_h_ - page_key_ && result_page_ + 1 < result_pages()) {
        light(res_down_, theme::RAISED);
        result_page_++;
      }
      return;
    }
    // A stop found: take it.
    if (y >= results_y_ && y < results_y_ + rows * result_h_) {
      const size_t i = static_cast<size_t>(result_page_ * rows + (y - results_y_) / result_h_);
      const BigVec<Stop> &offered = offer();
      if (i < offered.size()) {
        plugin_->remember_stop(offered[i]);
        (editing_from_ ? draft_.from : draft_.to) = offered[i];
        if (draft_.valid()) plugin_->set_screen_route(draft_);
        show(View::ROUTE);
      }
      return;
    }
    if (!keys_shown_) return;
    for (const Key &k : keys_) {
      if (x >= k.x && x < k.x + k.w && y >= k.y && y < k.y + k.h) {
        light(k.block, k.fill);
        if (k.ch == '<') {
          if (!typed_.empty()) typed_.pop_back();
        } else if (typed_.size() < 30) {
          typed_ += k.ch;
        }
        typed_ms_ = millis();
        result_page_ = 0;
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
      const std::string ns = plugin_->ns_status();
      ui::set_text(ns_note_, ns);
      ui::set_color(ns_note_, ns == T(plugin_, "ns_connected") ? theme::ACCENT : theme::MUTED);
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
    shown(keyboard_, keys_shown_);
    ui::set_text(kb_label_, T(plugin_, keys_shown_ ? "hide_keys" : "show_keys"));
    ui::set_color(kb_label_, theme::ACCENT);
    // A word while there is nothing to choose; else the stops, a page at a time, each with its icon.
    const std::string &wait = plugin_->search_wait();
    std::string message;
    if (typed_.empty() && plugin_->recent_stops().empty()) message = T(plugin_, "type_more");
    else if (!typed_.empty() && typed_.size() < 2) message = T(plugin_, "type_more");
    else if (!typed_.empty() && (typed_ != asked_ || wait == "waiting")) message = T(plugin_, "searching");
    else if (!typed_.empty() && wait == "failed") message = T(plugin_, "search_failed");
    else if (!typed_.empty() && plugin_->found().empty()) message = T(plugin_, "none_found");
    const BigVec<Stop> &offered = message.empty() ? offer() : BigVec<Stop>();
    const int rows = result_rows();
    result_page_ = std::min(result_page_, result_pages() - 1);
    const bool paged = message.empty() && result_pages() > 1;
    const int text_w = w_ - ui::line_height(Font::ICON_SMALL) - ui::px(12) - (paged ? page_key_ + ui::px(8) : 0);
    for (int i = 0; i < rows_full_; i++) {
      const size_t n = static_cast<size_t>(result_page_ * rows + i);
      const bool row = i < rows;
      std::string text, icon, letter;
      theme::Role colour = theme::MUTED;
      if (row && !message.empty() && i == 0) {
        text = message;
      } else if (row && n < offered.size()) {
        text = offered[n].name;
        const std::string &kind = offered[n].kind;
        if (kind.empty()) {
          icon = ui::icon(ICON_STOP);
        } else {
          const Vehicle v = vehicle_of(kind.c_str());
          icon = glyph_of(v);
          if (icon.empty()) letter = letter_of(plugin_, v);
          colour = mark_of(v);
        }
      }
      ui::set_text(results_[i], text);
      ui::set_color(results_[i], message.empty() ? theme::INK : theme::MUTED);
      lv_obj_set_width(results_[i], std::max(1, text_w));
      ui::set_text(res_icons_[i], icons_ ? icon : "");
      ui::set_color(res_icons_[i], colour);
      if (icons_ && !letter.empty())
        res_signs_[i].show(letter, colour, 0, results_y_ + i * result_h_, result_h_);
      else
        res_signs_[i].hide();
    }
    // The page keys, at the top and the foot of the results.
    const bool up = paged && result_page_ > 0, down = paged && result_page_ + 1 < result_pages();
    const int top = results_y_, foot = results_y_ + rows * result_h_ - page_key_;
    lv_obj_set_y(res_up_, top);
    lv_obj_set_y(res_down_, foot);
    lv_obj_set_y(res_up_label_, top + (page_key_ - ui::line_height(Font::TITLE)) / 2);
    lv_obj_set_y(res_down_label_, foot + (page_key_ - ui::line_height(Font::TITLE)) / 2);
    shown(res_up_, up);
    shown(res_up_label_, up);
    shown(res_down_, down);
    shown(res_down_label_, down);
    ui::set_color(res_up_label_, theme::INK);
    ui::set_color(res_down_label_, theme::INK);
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
      *reset_label_{}, *note_{}, *ns_note_{}, *typed_label_{}, *day_back_{}, *day_on_{}, *day_label_{},
      *now_label_{}, *done_label_{}, *seg_fill_{}, *depart_label_{}, *arrive_label_{};
  lv_obj_t *swap_block_{}, *lit_block_{};
  theme::Role lit_fill_ = theme::RAISED;
  lv_obj_t *results_[MAX_RESULTS] = {}, *res_icons_[MAX_RESULTS] = {};
  Sign res_signs_[MAX_RESULTS];
  lv_obj_t *keyboard_{}, *kb_key_{}, *kb_label_{}, *res_up_{}, *res_down_{}, *res_up_label_{}, *res_down_label_{};
  bool keys_shown_ = true;
  int kb_key_w_ = 0, kbh_ = 0, rows_kb_ = 1, rows_full_ = 1, page_key_ = 1, result_page_ = 0;
};

void JourneyPlanner::setup() {
  add_tile("journeys", [this]() { return new JourneysTile(this); });
  add_card("list", [this]() { return new ListCard(this); });
  add_card("trip", [this]() { return new TripCard(this); });
  add_card("route", [this]() { return new RouteCard(this); }, true);
}

}  // namespace esphome::journey_planner
