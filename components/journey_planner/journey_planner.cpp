#include "journey_planner.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace esphome::journey_planner {

using tessera::Font;
using tessera::Tone;
namespace ui = tessera::ui;

// ---- The data ----
//
// The app sends the legs by vehicle of the next journeys, in order, without the walks (tessera-plugin.yaml, fetch
// "trips"): each with its mode (BUS, RAIL, ...), line, where it heads, the stop it leaves from and its platform, the stop
// it goes to, and when it leaves (expected and planned) and arrives, in seconds since 1970.

struct Leg {
  std::string mode, line, head, from, track, to;
  uint32_t at = 0, plan = 0, end = 0;
};

struct Journey {
  std::vector<Leg> legs;
  uint32_t departs() const { return legs.empty() ? 0 : legs.front().at; }
  uint32_t arrives() const { return legs.empty() ? 0 : legs.back().end; }
  int transfers() const { return legs.empty() ? 0 : static_cast<int>(legs.size()) - 1; }
};

// The legs back into journeys. A journey's legs follow each other in time; the next journey starts where a leg leaves
// before the one before it, or from the same stop as the journey's first leg.
static std::vector<Journey> journeys_of(JsonObjectConst data) {
  std::vector<Journey> out;
  for (JsonObjectConst item : data["items"].as<JsonArrayConst>()) {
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
    if (!leg.at) continue;
    const bool fresh = out.empty() || out.back().legs.empty() || leg.at < out.back().legs.back().at ||
                       leg.from == out.back().legs.front().from;
    if (fresh) out.emplace_back();
    out.back().legs.push_back(std::move(leg));
  }
  std::stable_sort(out.begin(), out.end(), [](const Journey &a, const Journey &b) { return a.departs() < b.departs(); });
  return out;
}

// What a leg is called: its line, or the kind of vehicle where the planner has no name for it ("?").
static std::string name_of(const tessera::Plugin *plugin, const Leg &leg) {
  if (!leg.line.empty() && leg.line != "?") return leg.line;
  if (leg.mode == "BUS" || leg.mode == "COACH") return plugin->text("bus");
  if (leg.mode == "FERRY") return plugin->text("ferry");
  if (leg.mode == "TRAM") return plugin->text("tram");
  if (leg.mode == "SUBWAY" || leg.mode == "METRO") return plugin->text("metro");
  return plugin->text("train");
}

// The lines of a journey in a row: "56 · Intercity".
static std::string lines_of(const tessera::Plugin *plugin, const Journey &j) {
  std::string out;
  for (const Leg &leg : j.legs) {
    if (!out.empty()) out += " · ";
    out += name_of(plugin, leg);
  }
  return out;
}

// "1:12" for a journey of an hour and twelve minutes, "45 min" below an hour.
static std::string duration_text(const tessera::Plugin *plugin, uint32_t seconds) {
  const uint32_t minutes = (seconds + 30) / 60;
  if (minutes < 60) return tessera::format(plugin->text("minutes"), static_cast<long>(minutes));
  char text[12];
  snprintf(text, sizeof text, "%u:%02u", static_cast<unsigned>(minutes / 60), static_cast<unsigned>(minutes % 60));
  return text;
}

// How late the first vehicle leaves, a minute or more: "+3".
static int late_minutes(const Journey &j) {
  if (j.legs.empty() || !j.legs.front().plan || j.legs.front().at < j.legs.front().plan + 60) return 0;
  return static_cast<int>((j.legs.front().at - j.legs.front().plan) / 60);
}

// ---- The tile ----
//
// A head with where from and where to, then a row per journey as many as fit: the time it leaves and arrives at the
// left, how long until it leaves at the right (the first one) or how long it takes, and under it the lines and the
// transfers. A tap on a row opens its steps.

class JourneysTile : public tessera::Tile {
 public:
  explicit JourneysTile(JourneyPlanner *plugin) : plugin_(plugin) {}

  void create(const tessera::TileContext &c) override {
    width_ = c.width;
    height_ = c.height;
    tile_ = c.tile;
    walk_ = c.options["walk"] | 0;
    late_ = c.options["late"] | true;
    from_ = label_of(c.options["from"]);
    to_ = label_of(c.options["to"]);
    chosen_both_ = !from_.empty() && !to_.empty();
    std::string name = c.name ? c.name : "";
    if (name.empty() && chosen_both_) name = from_ + " → " + to_;

    gap_ = ui::px(ui::large() ? 6 : 4);
    head_h_ = ui::line_height(Font::BODY);
    row_h_ = ui::line_height(Font::TITLE) + ui::line_height(Font::BODY) + gap_;
    head_ = ui::label(c.parent, Font::BODY, theme::MUTED);
    lv_obj_set_size(head_, width_, head_h_);
    lv_obj_set_pos(head_, 0, 0);
    ui::set_text(head_, name);
    const int top = head_h_ + gap_;
    const int count = std::max(1, std::min(MAX_ROWS, (height_ - top + gap_) / row_h_));
    rows_.resize(count);
    for (int i = 0; i < count; i++) {
      Row &r = rows_[i];
      r.y = top + i * row_h_;
      r.times = ui::label(c.parent, Font::TITLE, theme::INK);
      r.when = ui::label(c.parent, Font::TITLE, theme::ACCENT);
      lv_obj_set_style_text_align(r.when, LV_TEXT_ALIGN_RIGHT, 0);
      r.lines = ui::label(c.parent, Font::BODY, theme::MUTED);
      r.late = ui::label(c.parent, Font::BODY, theme::MUTED);
      lv_obj_set_style_text_align(r.late, LV_TEXT_ALIGN_RIGHT, 0);
    }
    note_ = ui::label(c.parent, Font::BODY_LARGE, theme::MUTED);
    lv_obj_set_size(note_, width_, ui::line_height(Font::BODY_LARGE));
    lv_obj_set_pos(note_, 0, top);
  }

  void on_state(JsonObjectConst data) override {
    journeys_ = journeys_of(data);
    stale_ = data["stale"] | false;
    wait_ = data["wait"] | "";
  }

  void on_tick(uint32_t now) override {
    // The journeys you can still make: not gone, and not leaving before you could walk to the stop.
    shown_.clear();
    for (const Journey &j : journeys_)
      if (now && j.departs() + 30 >= now + static_cast<uint32_t>(walk_) * 60) shown_.push_back(&j);
    const char *why = !chosen_both_ ? "choose" : !now ? "waiting" : !wait_.empty() ? (wait_ == "failed" ? "failed" : "waiting")
                                                   : shown_.empty() ? "none" : nullptr;
    ui::set_text(note_, why ? plugin_->text(why) : "");
    for (size_t i = 0; i < rows_.size(); i++) {
      Row &r = rows_[i];
      if (why || i >= shown_.size()) {
        paint_row(r, "", "", "", "", false);
        continue;
      }
      const Journey &j = *shown_[i];
      const std::string times = tessera::clock_text(j.departs()) + " → " + tessera::clock_text(j.arrives());
      const std::string when = i == 0 ? until_text(j.departs(), now) : duration_text(plugin_, j.arrives() - j.departs());
      std::string lines = lines_of(plugin_, j);
      if (j.transfers() > 0) lines += "  " + tessera::format(plugin_->text("transfers"), static_cast<long>(j.transfers()));
      const int late = late_ ? late_minutes(j) : 0;
      paint_row(r, times, when, lines, late ? tessera::format(plugin_->text("late"), static_cast<long>(late)) : "", late > 0);
    }
    if (stale_ && !why && rows_.size() > shown_.size()) {
      // A free row says the times may be old.
      ui::set_text(rows_.back().lines, plugin_->text("old"));
    }
  }

  void on_theme() override {
    for (Row &r : rows_) {
      ui::set_color(r.times, theme::INK);
      ui::set_color(r.when, theme::ACCENT);
      ui::set_color(r.lines, theme::MUTED);
    }
    ui::set_color(head_, theme::MUTED);
    ui::set_color(note_, theme::MUTED);
  }

  void on_tap() override {
    const auto at = tessera::tap_point();
    int row = 0;
    if (at.y >= 0) row = (at.y - (head_h_ + gap_)) / row_h_;
    if (row < 0 || row >= static_cast<int>(shown_.size())) row = 0;
    if (shown_.empty()) return;
    const Journey &j = *shown_[row];
    plugin_->choose(tile_, j.departs());
    tessera::open_card(plugin_->plugin_id(), "trip", "", tile_,
                       tessera::clock_text(j.departs()) + " → " + tessera::clock_text(j.arrives()));
  }

 private:
  static constexpr int MAX_ROWS = 6;
  struct Row {
    int y = 0;
    lv_obj_t *times{}, *when{}, *lines{}, *late{};
  };

  // The words of a stop the person chose ({"value", "label"}), "" while none is chosen.
  static std::string label_of(JsonVariantConst pick) {
    if (pick.is<JsonObjectConst>()) {
      std::string label = pick["label"] | "";
      return label.empty() ? std::string(pick["value"] | "") : label;
    }
    return std::string(pick | "");
  }

  // "in 7 min", "now", or the time of day an hour or more away.
  std::string until_text(uint32_t at, uint32_t now) const {
    if (at <= now + 59) return plugin_->text("now");
    const uint32_t minutes = (at - now) / 60;
    if (minutes >= 60) return tessera::clock_text(at);
    return tessera::format(plugin_->text("in_minutes"), static_cast<long>(minutes));
  }

  void paint_row(Row &r, const std::string &times, const std::string &when, const std::string &lines,
                 const std::string &late, bool is_late) {
    const int th = ui::line_height(Font::TITLE), bh = ui::line_height(Font::BODY);
    const int when_w = when.empty() ? 0 : ui::text_width(when, Font::TITLE) + ui::px(2);
    ui::set_text(r.when, when);
    lv_obj_set_size(r.when, std::max(1, when_w), th);
    lv_obj_set_pos(r.when, width_ - when_w, r.y);
    ui::set_text(r.times, times);
    lv_obj_set_size(r.times, std::max(1, width_ - when_w - (when_w ? ui::px(6) : 0)), th);
    lv_obj_set_pos(r.times, 0, r.y);
    const int late_w = late.empty() ? 0 : ui::text_width(late, Font::BODY) + ui::px(2);
    ui::set_text(r.late, late);
    ui::set_tone(r.late, is_late ? Tone::ALERT : Tone::NORMAL, theme::MUTED);
    lv_obj_set_size(r.late, std::max(1, late_w), bh);
    lv_obj_set_pos(r.late, width_ - late_w, r.y + th);
    ui::set_text(r.lines, lines);
    lv_obj_set_size(r.lines, std::max(1, width_ - late_w - (late_w ? ui::px(6) : 0)), bh);
    lv_obj_set_pos(r.lines, 0, r.y + th);
  }

  JourneyPlanner *plugin_;
  int width_ = 0, height_ = 0, tile_ = -1, walk_ = 0, gap_ = 0, head_h_ = 0, row_h_ = 1;
  bool late_ = true, stale_ = false, chosen_both_ = false;
  std::string from_, to_, wait_;
  std::vector<Journey> journeys_;
  std::vector<const Journey *> shown_;
  std::vector<Row> rows_;
  lv_obj_t *head_{}, *note_{};
};

// ---- The card: the steps of one journey ----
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
    line_h_ = std::max(ui::line_height(Font::TITLE), ui::line_height(Font::BODY)) + ui::px(4);
    key_ = std::max(ui::mm(9), line_h_);
    const int text_w = width_ - key_ - ui::px(8);
    count_ = std::max(1, std::min(MAX_LINES, height_ / line_h_));
    for (int i = 0; i < count_; i++) {
      Line &l = lines_[i];
      l.time = ui::label(c.parent, Font::TITLE, theme::INK);
      l.text = ui::label(c.parent, Font::BODY, theme::INK);
      const int tw = ui::text_width("00:00", Font::TITLE) + ui::px(10);
      lv_obj_set_size(l.time, tw, ui::line_height(Font::TITLE));
      lv_obj_set_pos(l.time, 0, i * line_h_);
      lv_obj_set_size(l.text, std::max(1, text_w - tw), ui::line_height(Font::BODY));
      lv_obj_set_pos(l.text, tw, i * line_h_ + (ui::line_height(Font::TITLE) - ui::line_height(Font::BODY)) / 2);
      l.tw = tw;
    }
    // The page keys, at the right: up at the top, down at the bottom.
    up_ = ui::block(c.parent, theme::RAISED);
    down_ = ui::block(c.parent, theme::RAISED);
    lv_obj_set_size(up_, key_, key_);
    lv_obj_set_size(down_, key_, key_);
    lv_obj_set_pos(up_, width_ - key_, 0);
    lv_obj_set_pos(down_, width_ - key_, height_ - key_);
    up_label_ = ui::label(c.parent, Font::TITLE, theme::INK);
    down_label_ = ui::label(c.parent, Font::TITLE, theme::INK);
    ui::set_text(up_label_, "▲");
    ui::set_text(down_label_, "▼");
    if (!ui::covers("▲▼", Font::TITLE)) {
      ui::set_text(up_label_, "^");
      ui::set_text(down_label_, "v");
    }
    for (lv_obj_t *label : {up_label_, down_label_}) {
      lv_obj_set_size(label, key_, ui::line_height(Font::TITLE));
      lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_set_pos(up_label_, width_ - key_, (key_ - ui::line_height(Font::TITLE)) / 2);
    lv_obj_set_pos(down_label_, width_ - key_, height_ - key_ + (key_ - ui::line_height(Font::TITLE)) / 2);
  }

  void on_state(JsonObjectConst data) override {
    steps_.clear();
    const uint32_t chosen = plugin_->chosen(tile_);
    const Journey *found = nullptr;
    const std::vector<Journey> all = journeys_of(data);
    for (const Journey &j : all)
      if (j.departs() == chosen) found = &j;
    // A journey whose time changed (it runs late now): the one that leaves closest to the time chosen.
    if (!found)
      for (const Journey &j : all)
        if (j.departs() >= chosen && (!found || j.departs() < found->departs())) found = &j;
    if (!found) {
      steps_.push_back({0, plugin_->text("gone"), false});
    } else {
      for (size_t i = 0; i < found->legs.size(); i++) {
        const Leg &leg = found->legs[i];
        std::string from = leg.from;
        if (!leg.track.empty()) from += "  " + tessera::fill(plugin_->text("track"), "track", leg.track);
        steps_.push_back({leg.at, from, false});
        std::string ride = name_of(plugin_, leg);
        if (!leg.head.empty()) ride += " → " + leg.head;
        if (leg.plan && leg.at >= leg.plan + 60)
          ride += "  " + tessera::format(plugin_->text("late"), static_cast<long>((leg.at - leg.plan) / 60));
        steps_.push_back({0, "   " + ride, true});
        steps_.push_back({leg.end, leg.to, false});
        if (i + 1 < found->legs.size()) {
          const uint32_t next = found->legs[i + 1].at;
          const long change = next > leg.end ? static_cast<long>((next - leg.end) / 60) : 0;
          steps_.push_back({0, "   " + tessera::format(plugin_->text("change"), change), true});
        }
      }
    }
    page_ = std::min(page_, pages() - 1);
    paint();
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
  struct Step {
    uint32_t at;
    std::string text;
    bool quiet;  // a ride or a change: smaller, muted, without a time
  };
  struct Line {
    lv_obj_t *time{}, *text{};
    int tw = 0;
  };

  int pages() const { return std::max(1, static_cast<int>((steps_.size() + count_ - 1) / count_)); }

  void paint() {
    for (int i = 0; i < count_; i++) {
      const size_t n = static_cast<size_t>(page_ * count_ + i);
      Line &l = lines_[i];
      if (n >= steps_.size()) {
        ui::set_text(l.time, "");
        ui::set_text(l.text, "");
        continue;
      }
      const Step &s = steps_[n];
      ui::set_text(l.time, s.at ? tessera::clock_text(s.at) : "");
      ui::set_color(l.time, theme::INK);
      ui::set_text(l.text, s.text);
      ui::set_color(l.text, s.quiet ? theme::MUTED : theme::INK);
    }
    const bool more = pages() > 1;
    shown(up_, more && page_ > 0);
    shown(up_label_, more && page_ > 0);
    shown(down_, more && page_ + 1 < pages());
    shown(down_label_, more && page_ + 1 < pages());
    ui::set_color(up_label_, theme::INK);
    ui::set_color(down_label_, theme::INK);
  }

  static void shown(lv_obj_t *obj, bool show) {
    if (show) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
  }

  JourneyPlanner *plugin_;
  int tile_ = -1, width_ = 0, height_ = 0, line_h_ = 1, key_ = 0, count_ = 1, page_ = 0;
  std::vector<Step> steps_;
  Line lines_[MAX_LINES];
  lv_obj_t *up_{}, *down_{}, *up_label_{}, *down_label_{};
};

void JourneyPlanner::setup() {
  add_tile("journeys", [this]() { return new JourneysTile(this); });
  add_card("trip", [this]() { return new TripCard(this); });
}

}  // namespace esphome::journey_planner
