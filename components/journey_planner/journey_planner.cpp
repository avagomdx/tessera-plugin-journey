#include "journey_planner.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace esphome::journey_planner {

using tessera::Font;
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
  if (leg.mode == "BUS" || leg.mode == "COACH") return plugin->text("bus");
  if (leg.mode == "FERRY") return plugin->text("ferry");
  if (leg.mode == "TRAM") return plugin->text("tram");
  if (leg.mode == "SUBWAY" || leg.mode == "METRO") return plugin->text("metro");
  return plugin->text("train");
}

// "1h 12m" for a journey of an hour and twelve minutes ("1u 12m" in Dutch), "45 min" below an hour.
static std::string duration_text(const tessera::Plugin *plugin, uint32_t seconds) {
  const uint32_t minutes = (seconds + 30) / 60;
  if (minutes < 60) return tessera::format(plugin->text("minutes"), static_cast<long>(minutes));
  const std::string hours = tessera::fill(plugin->text("duration"), "h", std::to_string(minutes / 60));
  char mins[4];
  snprintf(mins, sizeof mins, "%02u", static_cast<unsigned>(minutes % 60));
  return tessera::fill(hours.c_str(), "m", mins);
}

// Icons of Tessera's set.
static constexpr uint32_t ICON_BUS = 0xF00E7, ICON_TRAIN = 0xF052C, ICON_ARROW = 0xF0054, ICON_CLOCK = 0xF0150,
                          ICON_NEXT = 0xF0142, ICON_WALK = 0xF0583, ICON_RUN = 0xF070E;

// The kinds of vehicle the tile tells apart, each with its icon and colour: a bus in amber, a train in blue, a tram or
// metro in purple, a ferry in a softer blue, and a walk in green. The colours are the same in light and dark.
enum class Vehicle : uint8_t { BUS, RAIL, CITY, FERRY, WALK };

static Vehicle vehicle_of(const std::string &mode) {
  if (mode == "WALK") return Vehicle::WALK;
  if (mode == "BUS" || mode == "COACH") return Vehicle::BUS;
  if (mode == "TRAM" || mode == "SUBWAY" || mode == "METRO" || mode == "FUNICULAR" || mode == "CABLE_CAR")
    return Vehicle::CITY;
  if (mode == "FERRY") return Vehicle::FERRY;
  return Vehicle::RAIL;
}
// A walk: the walking figure where the screen's icons have it, else the running one (Tessera's own set).
static uint32_t icon_of(Vehicle v) {
  if (v == Vehicle::WALK) return ui::covers(ui::icon(ICON_WALK), Font::ICON_SMALL) ? ICON_WALK : ICON_RUN;
  return v == Vehicle::BUS || v == Vehicle::FERRY ? ICON_BUS : ICON_TRAIN;
}
static theme::Role mark_of(Vehicle v) {
  switch (v) {
    case Vehicle::BUS: return theme::MARK_AMBER;
    case Vehicle::CITY: return theme::MARK_PURPLE;
    case Vehicle::FERRY: return theme::ENERGY_GRID;
    case Vehicle::WALK: return theme::MARK_GREEN;
    default: return theme::MARK_BLUE;
  }
}

// An arrow the font has, else a dash: a font without the sign draws an empty box.
static std::string arrow(Font font) { return ui::covers("→", font) ? " → " : " - "; }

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
  if (parts.size() == 4) screen_ = Route{{parts[0], parts[1]}, {parts[2], parts[3]}};
  version_++;
}

void JourneyPlanner::set_screen_route(const Route &route) {
  screen_ = route;
  legs_.clear();
  wait_ = "waiting";
  stale_ = false;
  asked_ms_ = 0;
  version_++;
  if (route_) {
    auto clean = [](std::string text) {
      std::replace(text.begin(), text.end(), '|', '/');
      return text.substr(0, 60);
    };
    const std::string value = route.valid() ? clean(route.from.id) + "|" + clean(route.from.name) + "|" +
                                                  clean(route.to.id) + "|" + clean(route.to.name)
                                            : std::string();
    route_->make_call().set_value(value).perform();
  }
  tessera::refresh();
}

void JourneyPlanner::ask_trips() {
  JsonDocument request;
  request["ask"] = "fetch:trips_for";
  request["data"]["from"] = screen_.from.id;
  request["data"]["to"] = screen_.to.id;
  trips_ask_ = tessera::send(this, request.as<JsonObjectConst>());
  asked_ms_ = millis();
  if (!trips_ask_) wait_ = "failed";
}

void JourneyPlanner::on_interval(uint32_t now_ms) {
  if (!loaded_) load();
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

// How many journeys the plugin asks for after the first one, one ask each.
static constexpr int LATER_JOURNEYS = 3;

const std::vector<std::vector<Leg>> &JourneyPlanner::later(const Route &route, uint32_t after) {
  static const std::vector<std::vector<Leg>> none;
  if (!route.valid() || !after) return none;
  const std::string key = route.from.id + "|" + route.to.id + "|" + std::to_string(after);
  const uint32_t now_ms = millis();
  if (key != later_key_ || !later_ms_ || now_ms - later_ms_ >= 120000) {
    if (key != later_key_) later_legs_.clear();
    later_key_ = key;
    later_route_ = route;
    later_ms_ = now_ms;
    later_round_ = 0;
    later_next_.clear();
    ask_later(after);
  }
  return later_legs_;
}

void JourneyPlanner::ask_later(uint32_t after) {
  JsonDocument request;
  request["ask"] = "fetch:trips_later";
  request["data"]["from"] = later_route_.from.id;
  request["data"]["to"] = later_route_.to.id;
  request["data"]["time"] = iso_time(after);
  later_ask_ = tessera::send(this, request.as<JsonObjectConst>());
  later_round_++;
}

void JourneyPlanner::search(const std::string &query) {
  JsonDocument request;
  request["ask"] = "fetch:stop_search";
  request["data"]["q"] = query;
  search_ask_ = tessera::send(this, request.as<JsonObjectConst>());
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
    // The next ask starts after the last journey that came leaves (not after its last change).
    uint32_t last = 0;
    for (const Journey &j : journeys_of(legs)) last = std::max(last, j.departs());
    if (later_round_ == 1 || !legs.empty()) later_legs_ = later_next_;
    if (!legs.empty() && later_round_ < LATER_JOURNEYS) ask_later(last + 60);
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
  uint32_t last = 0;
  for (const Journey &j : all) last = std::max(last, j.departs());
  if (last) {
    for (const std::vector<Leg> &answer : plugin->later(route, last + 60))
      for (Journey &j : journeys_of(answer)) all.push_back(std::move(j));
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
    const std::string change = plugin_->text("change_route");
    const int cw = ui::text_width(change, Font::BODY) + ui::px(2);
    ui::set_text(change_, change);
    lv_obj_set_size(change_, cw, head_h_);
    lv_obj_set_pos(change_, width_ - cw, 0);
    head_ = ui::label(c.parent, Font::BODY, theme::MUTED);
    lv_obj_set_size(head_, std::max(1, width_ - cw - ui::px(6)), head_h_);
    lv_obj_set_pos(head_, 0, 0);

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
    if (head.empty() || screen) head = route.valid() ? route.from.name + arrow(Font::BODY) + route.to.name : std::string();
    ui::set_text(head_, head);

    journeys_ = journeys_with_later(screen ? plugin_->screen_legs() : own_legs_, plugin_, route);
    const std::string &wait = screen ? plugin_->screen_wait() : own_wait_;
    const bool stale = screen ? plugin_->screen_stale() : own_stale_;
    // The journeys you can still make: not gone, and not leaving before you could walk to the stop.
    shown_.clear();
    for (const Journey &j : journeys_)
      if (now && j.departs() + 30 >= now + static_cast<uint32_t>(walk_) * 60) shown_.push_back(j.departs());
    const char *why = !route.valid() ? "choose" : !now ? "waiting"
                      : !wait.empty() && journeys_.empty() ? (wait == "failed" ? "failed" : wait == "too_large" ? "too_large" : "waiting")
                                                : shown_.empty() ? (stale ? "waiting" : "none") : nullptr;
    ui::set_text(note_, why ? plugin_->text(why) : (stale && shown_.size() < rows_.size() ? plugin_->text("old") : ""));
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
      tessera::open_card(plugin_->plugin_id(), "route", "", tile_, plugin_->text("route_title"));
      return;
    }
    int row = at.y >= 0 ? (at.y - (head_h_ + head_gap_)) / row_h_ : 0;
    if (row < 0 || row >= static_cast<int>(std::min(shown_.size(), rows_.size()))) row = 0;
    const Journey *j = find(shown_[row]);
    if (!j) return;
    plugin_->choose(tile_, j->departs());
    tessera::open_card(plugin_->plugin_id(), "trip", "", tile_,
                       tessera::clock_text(j->departs()) + arrow(Font::TITLE) + tessera::clock_text(j->arrives()));
  }

 private:
  static constexpr int MAX_ROWS = 4;
  static constexpr int MAX_CHIPS = 3;
  struct Chip {
    lv_obj_t *block{}, *icon{}, *text{};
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
    // Always how many minutes from now, also past an hour: the clock time is already at the left.
    if (at <= now + 59) return plugin_->text("now");
    const uint32_t minutes = (at - now) / 60;
    return tessera::format(plugin_->text("minutes"), static_cast<long>(minutes));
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
      shown(r.chips[k].text, false);
      if (k + 1 < MAX_CHIPS) shown(r.next[k], false);
    }
    if (!show) return;

    const int th = ui::line_height(times_);
    // Line one: the times, the delay, and the badge with how long until it leaves.
    const std::string until = until_text(j->departs(), now);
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

    int x = place(r.depart, tessera::clock_text(j->departs()), times_, 0, r.y);
    const Font af = icons_ ? Font::ICON_SMALL : times_;
    x = place(r.arrow, icons_ ? ui::icon(ICON_ARROW) : "-", af, x + ui::px(6), r.y + (th - ui::line_height(af)) / 2);
    x = place(r.arrive, tessera::clock_text(j->arrives()), times_, x + ui::px(6), r.y);
    const int late = late_ ? late_minutes(*j) : 0;
    place(r.late, late ? tessera::format(plugin_->text("late"), static_cast<long>(late)) : "", Font::BODY, x + ui::px(8),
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

    int cx = 0;
    const int count = std::min(static_cast<int>(j->legs.size()), MAX_CHIPS);
    for (int k = 0; k < count; k++) {
      const Leg &leg = j->legs[k];
      Chip &ch = r.chips[k];
      const Vehicle v = vehicle_of(leg.mode);
      const std::string icon = icons_ ? ui::icon(icon_of(v)) : "";
      const int iw = icons_ ? ui::text_width(icon, Font::ICON_SMALL) : 0;
      const std::string name = name_of(plugin_, leg);
      const int room = limit - cx - 2 * pad_ - iw - ui::px(4);
      if (room < ui::px(20)) {
        place(r.more, "+" + std::to_string(static_cast<int>(j->legs.size()) - k), Font::BODY, cx,
              y2 + (chip_h_ - ui::line_height(Font::BODY)) / 2);
        shown(r.more, true);
        break;
      }
      const int nw = std::min(ui::text_width(name, Font::BODY) + ui::px(2), room);
      const int w = pad_ + iw + (iw ? ui::px(4) : 0) + nw + pad_;
      shown(ch.block, true);
      shown(ch.icon, icons_);
      shown(ch.text, true);
      lv_obj_set_size(ch.block, w, chip_h_);
      lv_obj_set_pos(ch.block, cx, y2);
      lv_obj_set_style_radius(ch.block, chip_h_ / 2, 0);
      ui::set_color(ch.icon, mark_of(v));
      place(ch.icon, icon, Font::ICON_SMALL, cx + pad_, y2 + (chip_h_ - ui::line_height(Font::ICON_SMALL)) / 2);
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
      if (k == count - 1 && static_cast<int>(j->legs.size()) > count) {
        place(r.more, "+" + std::to_string(static_cast<int>(j->legs.size()) - count), Font::BODY, cx + ui::px(6),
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

// ---- The card "trip": the steps of one journey ----
//
// Per vehicle: when it leaves and from where (and its platform), the line and where it heads, and when it arrives and
// where; between two vehicles the time to change. More steps than fit: keys at the right go a page up and down
// (Tessera does not scroll).

class TripCard : public tessera::Card {
 public:
  explicit TripCard(JourneyPlanner *plugin) : plugin_(plugin) {}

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
  };
  struct Line {
    lv_obj_t *time{}, *text{}, *icon{}, *right{};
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
      steps_.push_back({0, plugin_->text("gone"), false});
    } else {
      // Per leg: where it starts (with its platform), the ride or the walk with how long it takes, and where it ends.
      // Where a leg starts at the stop the one before ended, without a wait, that stop is not said twice.
      for (size_t i = 0; i < found->legs.size(); i++) {
        const Leg &leg = found->legs[i];
        const bool walk = leg.mode == "WALK";
        const Leg *before = i ? &found->legs[i - 1] : nullptr;
        const bool joined = before && leg.at <= before->end + 59 && leg.track.empty();
        if (!joined) {
          std::string from = leg.from;
          if (!leg.track.empty()) from += "  " + tessera::fill(plugin_->text("track"), "track", leg.track);
          steps_.push_back({leg.at, from, false});
        }
        std::string ride = walk ? plugin_->text("walking") : name_of(plugin_, leg);
        if (walk && !leg.to.empty()) ride += arrow(BIG) + leg.to;
        else if (!leg.head.empty()) ride += arrow(BIG) + leg.head;
        if (!walk && leg.plan && leg.at >= leg.plan + 60)
          ride += "  " + tessera::format(plugin_->text("late"), static_cast<long>((leg.at - leg.plan) / 60));
        steps_.push_back({0, ride, true, static_cast<int>(vehicle_of(leg.mode)),
                          duration_text(plugin_, leg.end > leg.at ? leg.end - leg.at : 0)});
        steps_.push_back({leg.end, leg.to, false});
        if (i + 1 < found->legs.size()) {
          const uint32_t next = found->legs[i + 1].at;
          if (next >= leg.end + 60)
            steps_.push_back({0, tessera::fill(plugin_->text("wait"), "t", duration_text(plugin_, next - leg.end)), true});
        }
      }
    }
    page_ = std::min(page_, pages() - 1);
    paint();
  }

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
        ui::set_text(l.right, "");
        continue;
      }
      const Step &s = steps_[n];
      ui::set_text(l.time, s.at ? tessera::clock_text(s.at) : "");
      ui::set_color(l.time, theme::INK);
      // A ride: the icon of its vehicle in its colour, the line beside it.
      const bool ride = s.vehicle >= 0;
      ui::set_text(l.icon, ride && icons_ ? ui::icon(icon_of(static_cast<Vehicle>(s.vehicle))) : "");
      if (ride) ui::set_color(l.icon, mark_of(static_cast<Vehicle>(s.vehicle)));
      const int indent = ride && icons_ ? icon_w_ : (s.quiet ? icon_w_ : 0);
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

// ---- The card "route": change the route on the screen ----
//
// First the route: From and To (a tap on either searches), "Swap" for the way back, and "Default route" when the route
// was changed on the screen. Searching: what is typed on a keyboard of letters, the stops the planner finds for it
// (asked a second after the last key), and a tap on one takes it. Back goes from the search to the route, then closes.

class RouteCard : public tessera::Card {
 public:
  explicit RouteCard(JourneyPlanner *plugin) : plugin_(plugin) {}

  void open(const tessera::CardContext &c) override {
    tile_ = c.tile;
    w_ = c.width;
    h_ = c.height;
    draft_ = plugin_->route(tile_);
    gap_ = ui::px(8);

    // The route.
    overview_ = group(c.parent, w_, h_);
    const int sh = ui::line_height(Font::BODY), nh = ui::line_height(Font::TITLE);
    from_word_ = ui::label(overview_, Font::BODY, theme::MUTED);
    to_word_ = ui::label(overview_, Font::BODY, theme::MUTED);
    from_name_ = ui::label(overview_, Font::TITLE, theme::INK);
    to_name_ = ui::label(overview_, Font::TITLE, theme::INK);
    ui::set_text(from_word_, plugin_->text("from_word"));
    ui::set_text(to_word_, plugin_->text("to_word"));
    field_h_ = sh + nh + gap_;
    int y = 0;
    for (auto [word, name] : {std::pair{from_word_, from_name_}, std::pair{to_word_, to_name_}}) {
      lv_obj_set_size(word, w_, sh);
      lv_obj_set_pos(word, 0, y);
      lv_obj_set_size(name, w_, nh);
      lv_obj_set_pos(name, 0, y + sh);
      y += field_h_ + gap_;
    }
    keys_y_ = y + gap_;
    const int kh = std::max(ui::mm(9), ui::line_height(Font::BODY_LARGE) + ui::px(12));
    const int kw = (w_ - gap_) / 2;
    swap_ = make_key(overview_, 0, keys_y_, kw, kh, plugin_->text("swap"), theme::RAISED, theme::INK, &swap_label_);
    reset_ = make_key(overview_, kw + gap_, keys_y_, kw, kh, plugin_->text("default_route"), theme::RAISED, theme::INK,
                      &reset_label_);
    key_h_ = kh;
    note_ = ui::label(overview_, Font::BODY, theme::MUTED);
    lv_obj_set_size(note_, w_, sh);
    lv_obj_set_pos(note_, 0, keys_y_ + kh + gap_);

    // The search.
    search_ = group(c.parent, w_, h_);
    typed_label_ = ui::label(search_, Font::BODY_LARGE, theme::INK);
    lv_obj_set_size(typed_label_, w_, ui::line_height(Font::BODY_LARGE));
    lv_obj_set_pos(typed_label_, 0, 0);
    const int rh = ui::line_height(Font::BODY_LARGE) + ui::px(6);
    const int kbh = 4 * kh_small() + 3 * ui::px(4);
    results_y_ = ui::line_height(Font::BODY_LARGE) + ui::px(6);
    rows_ = std::max(1, std::min(MAX_RESULTS, (h_ - kbh - results_y_ - ui::px(6)) / rh));
    row_h_ = rh;
    for (int i = 0; i < rows_; i++) {
      results_[i] = ui::label(search_, Font::BODY_LARGE, theme::INK);
      lv_obj_set_size(results_[i], w_, ui::line_height(Font::BODY_LARGE));
      lv_obj_set_pos(results_[i], 0, results_y_ + i * rh);
    }
    make_keyboard(h_ - kbh);
    show_search(false);
    paint();
  }

  bool on_back() override {
    if (searching_) {
      show_search(false);
      paint();
      return true;
    }
    return false;
  }

  void on_tap() override {
    const auto at = tessera::tap_point();
    if (at.x < 0 || at.y < 0) return;
    if (!searching_) {
      if (at.y < field_h_) start_search(true);
      else if (at.y < 2 * field_h_ + gap_) start_search(false);
      else if (at.y >= keys_y_ && at.y < keys_y_ + key_h_) {
        if (at.x < w_ / 2) swap();
        else if (plugin_->changed()) {
          plugin_->forget_screen_route();
          draft_ = plugin_->route(tile_);
        }
      }
      paint();
      return;
    }
    // A stop found: take it.
    if (at.y >= results_y_ && at.y < results_y_ + rows_ * row_h_) {
      const size_t i = static_cast<size_t>((at.y - results_y_) / row_h_);
      if (i < plugin_->found().size() && !typed_.empty()) {
        (editing_from_ ? draft_.from : draft_.to) = plugin_->found()[i];
        if (draft_.valid()) plugin_->set_screen_route(draft_);
        show_search(false);
        paint();
      }
      return;
    }
    for (const Key &k : keys_) {
      if (at.x >= k.x && at.x < k.x + k.w && at.y >= k.y && at.y < k.y + k.h) {
        if (k.ch == '<') {
          if (!typed_.empty()) typed_.pop_back();
        } else if (typed_.size() < 30) {
          typed_ += k.ch;
        }
        typed_ms_ = millis();
        paint();
        return;
      }
    }
  }

  void on_tick(uint32_t) override {
    // A second after the last key, with two letters or more: ask the planner for the stops.
    if (searching_ && typed_ != asked_ && typed_.size() >= 2 && millis() - typed_ms_ >= 900) {
      asked_ = typed_;
      plugin_->search(typed_);
    }
    paint();
  }

  void on_theme() override { paint(); }

 private:
  static constexpr int MAX_RESULTS = 5;
  struct Key {
    int x = 0, y = 0, w = 0, h = 0;
    char ch = 0;
  };

  int kh_small() const { return std::max(ui::mm(7), ui::line_height(Font::BODY_LARGE) + ui::px(8)); }

  lv_obj_t *make_key(lv_obj_t *parent, int x, int y, int w, int h, const std::string &text, theme::Role fill,
                     theme::Role ink, lv_obj_t **label) {
    lv_obj_t *block = ui::block(parent, fill);
    lv_obj_set_pos(block, x, y);
    lv_obj_set_size(block, w, h);
    *label = ui::label(parent, Font::BODY_LARGE, ink);
    lv_obj_set_size(*label, w, ui::line_height(Font::BODY_LARGE));
    lv_obj_set_style_text_align(*label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(*label, x, y + (h - ui::line_height(Font::BODY_LARGE)) / 2);
    ui::set_text(*label, text);
    return block;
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
        std::string face = k.ch == '<' ? plugin_->text("key_back") : std::string(1, k.ch);
        if (k.ch == '<' && !ui::covers(face, Font::BODY_LARGE)) face = "<";  // a font without the sign
        make_key(search_, k.x, k.y, k.w, k.h, face, theme::RAISED, theme::INK, &label);
        keys_.push_back(k);
      }
    }
    const int sw = 6 * kw + 5 * g;
    Key space{(w_ - sw) / 2, top + 3 * (kh + g), sw, kh, ' '};
    make_key(search_, space.x, space.y, space.w, space.h, plugin_->text("space"), theme::RAISED, theme::INK, &label);
    keys_.push_back(space);
  }

  void start_search(bool from) {
    editing_from_ = from;
    typed_.clear();
    asked_.clear();
    show_search(true);
  }

  void swap() {
    std::swap(draft_.from, draft_.to);
    if (draft_.valid()) plugin_->set_screen_route(draft_);
  }

  void show_search(bool on) {
    searching_ = on;
    shown(search_, on);
    shown(overview_, !on);
  }

  void paint() {
    if (!overview_) return;
    if (!searching_) {
      ui::set_text(from_name_, draft_.from.name.empty() ? plugin_->text("tap_to_choose") : draft_.from.name);
      ui::set_text(to_name_, draft_.to.name.empty() ? plugin_->text("tap_to_choose") : draft_.to.name);
      shown(reset_, plugin_->changed());
      shown(reset_label_, plugin_->changed());
      ui::set_text(note_, plugin_->text(plugin_->changed() ? "screen_route" : "editor_route"));
      for (lv_obj_t *l : {from_name_, to_name_, swap_label_, reset_label_}) ui::set_color(l, theme::INK);
      for (lv_obj_t *l : {from_word_, to_word_, note_}) ui::set_color(l, theme::MUTED);
      return;
    }
    ui::set_text(typed_label_, std::string(plugin_->text(editing_from_ ? "from_word" : "to_word")) + ": " + typed_ + "_");
    ui::set_color(typed_label_, theme::INK);
    const auto &found = plugin_->found();
    const std::string &wait = plugin_->search_wait();
    for (int i = 0; i < rows_; i++) {
      std::string text;
      bool quiet = false;
      if (typed_.size() < 2) {
        if (i == 0) text = plugin_->text("type_more");
        quiet = true;
      } else if (typed_ != asked_ || wait == "waiting") {
        if (i == 0) text = plugin_->text("searching");
        quiet = true;
      } else if (wait == "failed") {
        if (i == 0) text = plugin_->text("search_failed");
        quiet = true;
      } else if (found.empty()) {
        if (i == 0) text = plugin_->text("none_found");
        quiet = true;
      } else if (static_cast<size_t>(i) < found.size()) {
        text = found[i].name;
      }
      ui::set_text(results_[i], text);
      ui::set_color(results_[i], quiet ? theme::MUTED : theme::ACCENT);
    }
  }

  JourneyPlanner *plugin_;
  int tile_ = -1, w_ = 0, h_ = 0, gap_ = 0, field_h_ = 0, keys_y_ = 0, key_h_ = 0, results_y_ = 0, rows_ = 1,
      row_h_ = 1;
  Route draft_;
  bool searching_ = false, editing_from_ = true;
  std::string typed_, asked_;
  uint32_t typed_ms_ = 0;
  std::vector<Key> keys_;
  lv_obj_t *overview_{}, *search_{}, *from_word_{}, *to_word_{}, *from_name_{}, *to_name_{}, *swap_{}, *reset_{},
      *swap_label_{}, *reset_label_{}, *note_{}, *typed_label_{};
  lv_obj_t *results_[MAX_RESULTS]{};
};

void JourneyPlanner::setup() {
  add_tile("journeys", [this]() { return new JourneysTile(this); });
  add_card("trip", [this]() { return new TripCard(this); });
  add_card("route", [this]() { return new RouteCard(this); }, true);
}

}  // namespace esphome::journey_planner
