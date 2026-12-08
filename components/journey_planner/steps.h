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
#include <cstdlib>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#endif
#include <functional>
#include <string>
#include <vector>

namespace esphome::journey_planner {

// Memory for the journeys: the chip's own memory is small (Wi-Fi needs it, and a few hundred KB stay free), the
// PSRAM beside it holds megabytes. A plain std::vector or std::string never lands there, so the journeys' lists and
// texts take this allocator: PSRAM first, the chip's memory only where a board has none. Too many journeys in the
// chip's memory stopped the screen with "Abort" (swapping the route kept the journeys of both ways).
inline void *big_alloc(size_t bytes) {
#ifdef ESP_PLATFORM
  if (void *p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)) return p;
#endif
  return malloc(bytes);
}
inline void big_free(void *p) {
#ifdef ESP_PLATFORM
  heap_caps_free(p);
#else
  free(p);
#endif
}
// Whether memory runs short: little of the chip's own memory left, or of the PSRAM. Then nothing new is
// kept (no more journeys read, no other route held) rather than the screen stopping. Never on the computer.
inline bool memory_low() {
#ifdef ESP_PLATFORM
  // (Only the totals: walking the heap for its largest piece shifts the picture of the panel.)
  return heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 56 * 1024 ||
         heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < 256 * 1024;
#else
  return false;
#endif
}

template <class T> struct BigAlloc {
  using value_type = T;
  BigAlloc() = default;
  template <class U> BigAlloc(const BigAlloc<U> &) {}
  T *allocate(size_t n) {
    void *p = big_alloc(n * sizeof(T));
    if (!p) abort();
    return static_cast<T *>(p);
  }
  void deallocate(T *p, size_t) { big_free(p); }
  template <class U> bool operator==(const BigAlloc<U> &) const { return true; }
  template <class U> bool operator!=(const BigAlloc<U> &) const { return false; }
};
template <class T> using BigVec = std::vector<T, BigAlloc<T>>;
using BigText = std::basic_string<char, std::char_traits<char>, BigAlloc<char>>;

struct Leg {
  BigText mode, line, head, from, track, to, end_track;
  BigText from_kind, to_kind;  // what kind of stop each end is, as the planner says (BUS, RAIL, TRAM, ...)
  uint32_t at = 0, plan = 0, end = 0;
  bool walk() const { return mode == "WALK"; }
};
using Legs = BigVec<Leg>;

// A text of a leg as a plain text (for what is shown, which lives only while it is drawn).
inline std::string str(const BigText &t) { return std::string(t.data(), t.size()); }

// A walk of at most this long between two rides is part of the transfer.
static constexpr uint32_t TRANSFER_WALK_S = 8 * 60;

// Whether leg `i` of a journey is a walk that belongs to a transfer: between two rides, and short.
inline bool transfer_walk(const Legs &legs, size_t i) {
  if (i == 0 || i + 1 >= legs.size() || !legs[i].walk()) return false;
  if (legs[i - 1].walk() || legs[i + 1].walk()) return false;
  return legs[i].end <= legs[i].at + TRANSFER_WALK_S;
}

// A train (NS prices only trains: not a metro, a tram or a bus).
inline bool rail_leg(const Leg &leg) {
  return leg.mode.find("RAIL") != std::string::npos || leg.mode == "LONG_DISTANCE";
}

// The train parts of a journey, as NS prices them: from where the first train of a run of trains leaves to where the
// last arrives (the walks and waits of a change between two trains stay inside one part). A bus between two trains
// makes two parts.
inline std::vector<std::pair<std::string, std::string>> rail_parts(const Legs &legs) {
  std::vector<std::pair<std::string, std::string>> out;
  bool open = false;
  for (size_t i = 0; i < legs.size(); i++) {
    const Leg &leg = legs[i];
    if (rail_leg(leg)) {
      if (open) out.back().second = str(leg.to);
      else out.push_back({str(leg.from), str(leg.to)});
      open = true;
    } else if (!transfer_walk(legs, i)) {
      open = false;
    }
  }
  return out;
}

// Whether every ride of a journey is a train (walks aside): its price is then the whole journey's.
inline bool only_rail(const Legs &legs) {
  for (const Leg &leg : legs)
    if (!leg.walk() && !rail_leg(leg)) return false;
  return true;
}

// The words and formats the steps need, from the plugin (its translations, the screen's clock).
struct StepWords {
  std::string walk;          // "Walk"
  std::string walk_to;       // "Walk to {stop}" (no longer shown: the stop under it says where)
  std::string waiting;       // "Wait"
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

// A step that is waiting, shown with a grey clock as a ride is with its vehicle.
static constexpr int WAIT_STEP = -2;

inline std::vector<Step> steps_of(const Legs &legs, const StepWords &w) {
  std::vector<Step> out;
  // The steps: every leg but the walks of a transfer (they come as a walk of their own between the two rides).
  std::vector<size_t> parts;
  for (size_t i = 0; i < legs.size(); i++)
    if (!transfer_walk(legs, i)) parts.push_back(i);

  // A train's platform is a platform; a bus's at a station is a stop of its own (a letter, a number). Both stand at the
  // right of the stop's line.
  auto rail = [](const Leg &leg) {
    return leg.mode.find("RAIL") != std::string::npos || leg.mode == "SUBWAY" || leg.mode == "METRO";
  };
  auto track_of = [&](const BigText &track, const Leg &leg) {
    return track.empty() ? std::string() : w.fill(rail(leg) ? w.track : w.bay, "track", str(track));
  };
  auto duration_of = [&](uint32_t from, uint32_t to) { return w.duration(to > from ? to - from : 0); };

  // What kind a stop is: the vehicle that leaves or arrives there (a bus stop at a station is the bus's, though the
  // planner gives the station's kinds first); for the end of a walk what the planner says the stop is.
  auto kind_from = [](const Leg &leg) -> std::string { return str(leg.walk() ? leg.from_kind : leg.mode); };
  auto kind_to = [](const Leg &leg) -> std::string { return str(leg.walk() ? leg.to_kind : leg.mode); };

  for (size_t p = 0; p < parts.size(); p++) {
    const Leg &leg = legs[parts[p]];
    const Leg *before = p ? &legs[parts[p - 1]] : nullptr;
    // Where it leaves, with its platform at the right. After another step at the same stop: again only for another
    // platform, or after a wait; else not said twice.
    const bool same = before && leg.from == before->to;
    if (!same || (!leg.track.empty() && leg.track != before->end_track) || leg.at >= before->end + 60)
      out.push_back({leg.at, str(leg.from), false, -1, track_of(leg.track, leg), kind_from(leg)});
    // The ride ("82 towards Amersfoort CS") or the walk ("Walk"), and how long it takes at the right.
    std::string ride = leg.walk() ? w.walk : w.name(leg);
    if (!leg.walk() && !leg.head.empty()) {
      ride = w.fill(w.towards, "line", ride);
      ride = w.fill(ride, "head", str(leg.head));
    }
    out.push_back({0, ride, true, static_cast<int>(parts[p]), duration_of(leg.at, leg.end)});
    // Where it arrives, with its platform at the right.
    out.push_back({leg.end, str(leg.to), false, -1, track_of(leg.end_track, leg), kind_to(leg)});
    // Between this step and the next: the walk of a transfer as a walk ("Walk", 4 min), the rest of the time as a
    // wait ("Wait", 4 min), each a step of its own.
    if (p + 1 < parts.size()) {
      const Leg &next = legs[parts[p + 1]];
      const uint32_t gap = next.at > leg.end ? next.at - leg.end : 0;
      uint32_t walked = 0;
      int walk_leg = -1;
      for (size_t i = parts[p] + 1; i < parts[p + 1]; i++) {
        walked += legs[i].end > legs[i].at ? legs[i].end - legs[i].at : 0;
        if (walk_leg < 0) walk_leg = static_cast<int>(i);
      }
      walked = std::min(walked, gap);
      const uint32_t waited = gap - walked;
      if (walk_leg >= 0 && walked >= 60) out.push_back({0, w.walk, true, walk_leg, w.duration(walked)});
      if (waited >= 60) out.push_back({0, w.waiting, true, WAIT_STEP, w.duration(waited)});
    }
  }
  return out;
}

}  // namespace esphome::journey_planner
