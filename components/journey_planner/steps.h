#pragma once
// The steps of one journey as the trip card lists them, and which walks the tile shows, free of LVGL and of the
// screen, so tests/test_steps.cpp can run them on the computer with a planner's real answer.
//
// As a route planner app lays a journey out: per ride where it leaves (and from which platform), the line and where it
// heads with how long it rides, and where it arrives (and on which platform). Between two rides one line "Transfer
// 6 min": a short walk between them (to another platform, from the bus station to the trains) is part of the transfer,
// not a walk of its own. A real walk (to the first stop, from the last, or a longer one between two stops) is a step
// like a ride, with its minutes. A stop where one step ends and the next starts is said once: the next step's line
// then only says its platform, or is left out when it has none.
#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace esphome::journey_planner {

struct Leg {
  std::string mode, line, head, from, track, to, end_track;
  std::string from_kind, to_kind;  // what kind of stop each end is, as the planner says (BUS, RAIL, TRAM, ...)
  uint32_t at = 0, plan = 0, end = 0;
  bool walk() const { return mode == "WALK"; }
};

// A walk of at most this long between two rides is part of the transfer.
static constexpr uint32_t TRANSFER_WALK_S = 8 * 60;

// Whether leg `i` of a journey is a walk that belongs to a transfer: between two rides, and short.
inline bool transfer_walk(const std::vector<Leg> &legs, size_t i) {
  if (i == 0 || i + 1 >= legs.size() || !legs[i].walk()) return false;
  if (legs[i - 1].walk() || legs[i + 1].walk()) return false;
  return legs[i].end <= legs[i].at + TRANSFER_WALK_S;
}

// A train (NS prices only trains: not a metro, a tram or a bus).
inline bool rail_leg(const Leg &leg) { return leg.mode.find("RAIL") != std::string::npos; }

// The train parts of a journey, as NS prices them: from where the first train of a run of trains leaves to where the
// last arrives (the walks and waits of a change between two trains stay inside one part). A bus between two trains
// makes two parts.
inline std::vector<std::pair<std::string, std::string>> rail_parts(const std::vector<Leg> &legs) {
  std::vector<std::pair<std::string, std::string>> out;
  bool open = false;
  for (size_t i = 0; i < legs.size(); i++) {
    const Leg &leg = legs[i];
    if (rail_leg(leg)) {
      if (open) out.back().second = leg.to;
      else out.push_back({leg.from, leg.to});
      open = true;
    } else if (!transfer_walk(legs, i)) {
      open = false;
    }
  }
  return out;
}

// Whether every ride of a journey is a train (walks aside): its price is then the whole journey's.
inline bool only_rail(const std::vector<Leg> &legs) {
  for (const Leg &leg : legs)
    if (!leg.walk() && !rail_leg(leg)) return false;
  return true;
}

// The words and formats the steps need, from the plugin (its translations, the screen's clock).
struct StepWords {
  std::string walk;          // "Walk"
  std::string walk_to;       // "Walk to {stop}"
  std::string towards;       // "{line} towards {head}"
  std::string track;         // "platform {track}" (a train's)
  std::string bay;           // "stop {track}" (a bus's or a tram's letter or number at a station)
  std::string depart_track;  // "Departs from platform {track}"
  std::string depart_bay;    // "Departs from stop {track}"
  std::string transfer_walk_wait;  // "Transfer: {walk} walk, {wait} wait"
  std::string transfer_walk;       // "Transfer: {walk} walk"
  std::string transfer_wait;       // "Transfer: {wait} wait"
  std::string wait;          // "Wait {t}"
  std::string arrow;         // " - "
  std::function<std::string(uint32_t)> clock;               // a time of day
  std::function<std::string(uint32_t)> duration;            // seconds as "6 min" or "1h 05m"
  std::function<std::string(const Leg &)> name;             // a ride's line
  std::function<std::string(const std::string &, const char *, const std::string &)> fill;  // "{name}" in a text
};

struct Step {
  uint32_t at = 0;       // a time at the left; 0 for none
  std::string text;
  bool quiet = false;    // a ride, a walk, a transfer or a wait: without a time
  int vehicle = -1;      // a ride or a walk: its leg's index, shown as its icon in its colour
  std::string right;     // a ride or a walk: how long it takes, at the right
  std::string stop;      // a stop: what kind it is (BUS, RAIL, ...), for its icon; "" for a stop of no known kind
};

inline std::vector<Step> steps_of(const std::vector<Leg> &legs, const StepWords &w) {
  std::vector<Step> out;
  // The steps: every leg but the walks of a transfer.
  std::vector<size_t> parts;
  for (size_t i = 0; i < legs.size(); i++)
    if (!transfer_walk(legs, i)) parts.push_back(i);

  // A train's platform is a platform; a bus's at a station is a stop of its own (a letter, a number).
  auto rail = [](const Leg &leg) {
    return leg.mode.find("RAIL") != std::string::npos || leg.mode == "SUBWAY" || leg.mode == "METRO";
  };
  auto with_track = [&](const std::string &stop, const std::string &track, const Leg &leg) {
    return track.empty() ? stop : stop + "  " + w.fill(rail(leg) ? w.track : w.bay, "track", track);
  };

  // What kind a stop is: the vehicle that leaves or arrives there (a bus stop at a station is the bus's, though the
  // planner gives the station's kinds first); for the end of a walk what the planner says the stop is.
  auto kind_from = [](const Leg &leg) -> std::string { return leg.walk() ? leg.from_kind : leg.mode; };
  auto kind_to = [](const Leg &leg) -> std::string { return leg.walk() ? leg.to_kind : leg.mode; };

  for (size_t p = 0; p < parts.size(); p++) {
    const Leg &leg = legs[parts[p]];
    const Leg *before = p ? &legs[parts[p - 1]] : nullptr;
    // Where it leaves. After another step at the same stop: only the platform, or nothing; elsewhere the stop.
    if (!before) {
      out.push_back({leg.at, with_track(leg.from, leg.track, leg), false, -1, "", kind_from(leg)});
    } else if (leg.from == before->to) {
      if (!leg.track.empty() && leg.track != before->end_track)
        out.push_back({leg.at, w.fill(rail(leg) ? w.depart_track : w.depart_bay, "track", leg.track), false, -1, "",
                       kind_from(leg)});
      else if (leg.at >= before->end + 60)
        out.push_back({leg.at, leg.from, false, -1, "", kind_from(leg)});
    } else {
      out.push_back({leg.at, with_track(leg.from, leg.track, leg), false, -1, "", kind_from(leg)});
    }
    // The ride or the walk, and how long it takes.
    // "82 towards Amersfoort CS", "Walk to Doorn, Centrum": where it heads, said as such (a dash read as a stop).
    std::string ride = leg.walk() ? w.walk : w.name(leg);
    if (leg.walk()) {
      if (!leg.to.empty()) ride = w.fill(w.walk_to, "stop", leg.to);
    } else if (!leg.head.empty()) {
      ride = w.fill(w.towards, "line", ride);
      ride = w.fill(ride, "head", leg.head);
    }
    out.push_back({0, ride, true, static_cast<int>(parts[p]), w.duration(leg.end > leg.at ? leg.end - leg.at : 0)});
    // Where it arrives, with its platform.
    out.push_back({leg.end, with_track(leg.to, leg.end_track, leg), false, -1, "", kind_to(leg)});
    // Between this step and the next: a transfer between two rides (its walk and its wait together), else a wait.
    if (p + 1 < parts.size()) {
      const Leg &next = legs[parts[p + 1]];
      const uint32_t gap = next.at > leg.end ? next.at - leg.end : 0;
      const bool rides = !leg.walk() && !next.walk();
      // The walk of the transfer (the legs between the two rides), and the rest of the time between them is waiting.
      uint32_t walked = 0;
      for (size_t i = parts[p] + 1; i < parts[p + 1]; i++) walked += legs[i].end > legs[i].at ? legs[i].end - legs[i].at : 0;
      walked = std::min(walked, gap);
      const uint32_t waited = gap - walked;
      // A walk and a wait: two lines, the walk first ("Transfer: 2 min walk", then "Wait 4 min").
      if (rides && walked >= 60 && waited >= 60) {
        out.push_back({0, w.fill(w.transfer_walk, "walk", w.duration(walked)), true});
        out.push_back({0, w.fill(w.wait, "t", w.duration(waited)), true});
      } else if (rides && walked >= 60)
        out.push_back({0, w.fill(w.transfer_walk, "walk", w.duration(walked)), true});
      else if (rides && waited >= 60)
        out.push_back({0, w.fill(w.transfer_wait, "wait", w.duration(waited)), true});
      else if (gap >= 60)
        out.push_back({0, w.fill(w.wait, "t", w.duration(gap)), true});
    }
  }
  return out;
}

}  // namespace esphome::journey_planner
