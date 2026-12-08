#pragma once
// The journeys of one route and time, kept between the screens that show them, and what to ask the planner next. Free of
// LVGL and of the screen, so tests/test_cache.cpp runs it on the computer against a planner of its own.
//
// The first answer (the journey from now, or from the time chosen) comes from elsewhere: the tile's data for the
// editor's route, the plugin's own ask for the screen's. Everything after or before it lives here, an answer per ask
// ("a slot"), each kept with the time it was asked for so it can be asked again for the same journey. Nothing is thrown
// away when a screen opens or closes, or when the first answer changes: a slot goes only when all its journeys have
// left, and all of them when the route or the time changes.
//
// What to ask (next), one ask at a time and only while someone looks (the plugin's part):
//   1. journeys that are missing for the tile (three after the first);
//   2. journeys that leave within half an hour, when their answer is two minutes old (delays, cancellations);
//   3. journeys that are missing for the list (five after the first, five more a tap on Later), or before the first
//      (Earlier), or for a time to arrive (before it, and the first one after it);
//   4. journeys that leave within two hours, when their answer is ten minutes old.
// A journey further away is asked once. An ask that fails waits half a minute before the next.
#include <algorithm>
#include <memory>
#include <cstdint>
#include <string>
#include <vector>
#include "steps.h"

namespace esphome::journey_planner {

struct Journey {
  Legs legs;
  uint32_t departs() const { return legs.empty() ? 0 : legs.front().at; }
  uint32_t arrives() const { return legs.empty() ? 0 : legs.back().end; }
};
using Journeys = BigVec<Journey>;

// The journeys as made once for a route, shared and never changed: a tile and its cards keep the same set instead of
// a copy each, and a set a card still holds stays while the plugin makes the next one (or forgets the route).
using Snapshot = std::shared_ptr<const Journeys>;
inline Snapshot snapshot(Journeys &&js) { return std::allocate_shared<Journeys>(BigAlloc<Journeys>(), std::move(js)); }
inline const Snapshot &no_journeys() {
  static const Snapshot none = snapshot(Journeys());
  return none;
}

// The legs of one answer back into journeys. A journey's legs follow each other in time; the next journey starts where
// a leg leaves before the one before it, or from the same stop as the journey's first leg.
inline Journeys journeys_of(const Legs &legs) {
  Journeys out;
  for (const Leg &leg : legs) {
    const bool fresh = out.empty() || out.back().legs.empty() || leg.at < out.back().legs.back().at ||
                       leg.from == out.back().legs.front().from;
    if (fresh) out.emplace_back();
    out.back().legs.push_back(leg);
  }
  std::stable_sort(out.begin(), out.end(), [](const Journey &a, const Journey &b) { return a.departs() < b.departs(); });
  return out;
}

// Journeys sorted by when they leave, without one that came twice.
inline void sort_journeys(Journeys &all) {
  std::stable_sort(all.begin(), all.end(), [](const Journey &a, const Journey &b) { return a.departs() < b.departs(); });
  all.erase(std::unique(all.begin(), all.end(),
                        [](const Journey &a, const Journey &b) {
                          return a.departs() == b.departs() && a.arrives() == b.arrives();
                        }),
            all.end());
}

// How old an answer may be before it is asked again, by how far away its first journey leaves; 0 for never.
inline uint32_t refresh_ms(uint32_t departs, uint32_t now) {
  if (departs <= now + 30 * 60) return 2 * 60 * 1000;
  if (departs <= now + 2 * 3600) return 10 * 60 * 1000;
  return 0;
}

// One ask of the planner: the journeys that leave from `time` on (LEAVE, fetch "trips_later") or that arrive by it
// (ARRIVE, fetch "trips_by").
struct Ask {
  enum Kind : uint8_t { LEAVE, ARRIVE } kind = LEAVE;
  uint32_t time = 0;
  bool operator==(const Ask &o) const { return kind == o.kind && time == o.time; }
};

class JourneyCache {
 public:
  // What the screens want, set by them: journeys after the first (the tile 3, the list 5 and 5 more a tap on Later),
  // and before it (Earlier). For a time to arrive, `arrive_by` is that time.
  int later = 3, before = 0;
  uint32_t arrive_by = 0;
  // For a time to arrive, while the list is open: how many journeys it wants after the last one in time (they arrive
  // later, but a person may take one anyway).
  int after_arrive = 0;

  // The route and time the journeys are for ("from|to|when|mode"); another one starts afresh.
  // Counts every change of what the journeys are made of (a new answer, a slot gone): the plugin makes them anew only
  // when it moved on.
  uint32_t changes() const { return changes_; }

  void hold(const std::string &key) {
    if (key == key_) return;
    changes_++;
    key_ = key;
    slots_.clear();
    flying_ = 0;
    failed_ms_ = 0;
    before = 0;
    late_asks_ = 0;
  }

  // All journeys: those of the first answer and of every slot, sorted, the ones that left more than half a minute ago
  // left out. For a time to arrive: those that arrive by then, and the first one after it when it is at most ten
  // minutes late.
  // `every`: also every journey that arrives late (the list); without it only the first late one, as the tile shows.
  Journeys journeys(const Legs &first, uint32_t now, bool every = false) const {
    Journeys all = base_of(first);
    for (const Slot &s : slots_)
      for (const Journey &j : s.journeys) all.push_back(j);
    if (now)
      all.erase(std::remove_if(all.begin(), all.end(), [&](const Journey &j) { return j.departs() + 30 < now; }),
                all.end());
    if (arrive_by && !every) {
      uint32_t first_late = 0;
      for (const Journey &j : all)
        if (j.arrives() > arrive_by && (!first_late || j.arrives() < first_late)) first_late = j.arrives();
      all.erase(std::remove_if(all.begin(), all.end(),
                               [&](const Journey &j) {
                                 return j.arrives() > arrive_by &&
                                        (j.arrives() != first_late || j.arrives() > arrive_by + 600);
                               }),
                all.end());
    }
    sort_journeys(all);
    return all;
  }

  // The next ask, or false for none now. `first`: the first answer's legs (empty while it has not come, then nothing
  // is asked here). `now`: seconds since 1970; `now_ms`: the clock of the asks.
  bool next(const Legs &first, uint32_t now, uint32_t now_ms, Ask *ask) {
    if (flying_ && now_ms - flying_ms_ < 20000) return false;  // one at a time; an answer 20 s late is lost
    flying_ = 0;
    if (failed_ms_ && now_ms - failed_ms_ < 30000) return false;
    const Journeys &base = base_of(first);
    if (base.empty() || !now) return false;
    drop_gone(now, now_ms);
    // A slot that holds only journeys of the first answer stays (it says its time was asked) but is not refreshed
    // (stale): the first answer is kept fresh elsewhere. Throwing it away would ask its time again and again.

    // What is there, and where it ends: pointers to the journeys (this runs often; a copy of each journey with its
    // steps and texts each time scattered the memory).
    BigVec<const Journey *> all;
    size_t total = base.size();
    for (const Slot &s : slots_) total += s.journeys.size();
    all.reserve(total);
    uint32_t first_dep = 0;
    auto take = [&](const Journey &j) {
      if (j.departs() + 30 < now) return;
      all.push_back(&j);
      first_dep = first_dep ? std::min(first_dep, j.departs()) : j.departs();
    };
    for (const Journey &j : base) take(j);
    for (const Slot &s : slots_)
      for (const Journey &j : s.journeys) take(j);
    // Sorted, a journey that came twice once (as sort_journeys does).
    std::stable_sort(all.begin(), all.end(),
                     [](const Journey *a, const Journey *b) { return a->departs() < b->departs(); });
    all.erase(std::unique(all.begin(), all.end(),
                          [](const Journey *a, const Journey *b) {
                            return a->departs() == b->departs() && a->arrives() == b->arrives();
                          }),
              all.end());
    uint32_t last_dep = 0, first_arr = 0, base_dep = 0, base_arr = 0;
    for (const Journey *jp : all) {
      const Journey &j = *jp;
      last_dep = std::max(last_dep, j.departs());
      first_arr = first_arr ? std::min(first_arr, j.arrives()) : j.arrives();
    }
    for (const Journey &j : base) {
      base_dep = base_dep ? std::min(base_dep, j.departs()) : j.departs();
      base_arr = base_arr ? std::min(base_arr, j.arrives()) : j.arrives();
    }

    // Missing after: for a time to leave, journeys after the first; for one to arrive, journeys after the last one in
    // time until one arrives after it (at most three asks).
    int after = 0, in_time = 0, late = 0;
    uint32_t in_time_dep = 0;
    for (const Journey *jp : all) {
      const Journey &j = *jp;
      if (j.departs() > base_dep) after++;
      if (arrive_by && j.arrives() <= arrive_by) {
        in_time++;
        in_time_dep = std::max(in_time_dep, j.departs());
      }
      if (arrive_by && j.arrives() > arrive_by) late++;
    }
    // The next time to ask from: a minute after the last journey; when that was asked already and brought nothing new
    // (the planner gave a journey that was there), ten minutes after the latest time asked. Never more than three
    // hours past the last journey (the planner has none there).
    uint32_t latest_leave = 0, earliest_arrive = 0;
    for (const Slot &s : slots_) {
      if (s.ask.kind == Ask::LEAVE) latest_leave = std::max(latest_leave, s.ask.time);
      else earliest_arrive = earliest_arrive ? std::min(earliest_arrive, s.ask.time) : s.ask.time;
    }
    // Never from before now: with every journey gone (a first answer that is old) the next ask starts at now, not at 0
    // (the planner refuses a time outside its timetable).
    Ask next_leave{Ask::LEAVE, std::max(last_dep, now) + 60};
    // Jump only past an answer that brought a journey there already; an empty one says there is nothing more.
    if (const Slot *s = find(next_leave); s && !s->journeys.empty()) next_leave.time = latest_leave + 600;
    const bool leave_open = next_leave.time <= last_dep + 3 * 3600 && !known(next_leave);
    auto missing_after = [&](int want) -> bool { return !arrive_by && after < want && leave_open; };
    auto ask_after = [&]() { return next_leave; };

    // Missing before: for a time to arrive, journeys before the first that still leave after now; Earlier the same.
    int before_base = 0;
    for (const Journey *jp : all)
      if (jp->departs() < base_dep) before_base++;
    const int want_before = arrive_by ? later + before : before;
    Ask earlier{Ask::ARRIVE, first_arr > 60 ? first_arr - 60 : 0};
    if (const Slot *s = find(earlier); s && !s->journeys.empty() && earliest_arrive > now + 600)
      earlier.time = earliest_arrive - 600;
    // Before the earliest there is, while that one still leaves later than now (one before it could too).
    const bool can_earlier =
        first_arr > 60 && !all.empty() && first_dep > now && earlier.time > now && !known(earlier);
    auto missing_before = [&](int want) { return before_base < want && can_earlier; };

    // For a time to arrive: the first journey after the last one in time, asked until one arrives late.
    const Ask late_ask{Ask::LEAVE, in_time_dep + 60};
    const bool missing_late = arrive_by && in_time_dep && !late && late_asks_ < 3 && !known(late_ask);

    // 1. What the tile shows.
    if (missing_after(std::min(later, 3))) return go(ask_after(), now_ms, ask);
    if (arrive_by && missing_before(std::min(want_before, 3))) return go(earlier, now_ms, ask);
    if (missing_late) {
      late_asks_++;
      return go(late_ask, now_ms, ask);
    }
    // 2. Journeys soon, whose answer is old.
    if (Slot *s = stale(now, now_ms, 30 * 60, base)) return go(s->ask, now_ms, ask);
    // 3. What the list wants.
    if (missing_after(later)) return go(ask_after(), now_ms, ask);
    if (arrive_by && in_time_dep && after_arrive > 0) {
      int later_than = 0;
      for (const Journey *jp : all)
        if (jp->departs() > in_time_dep) later_than++;
      const Ask more{Ask::LEAVE, last_dep + 60};
      if (later_than < after_arrive && !known(more)) return go(more, now_ms, ask);
    }
    if (missing_before(want_before)) return go(earlier, now_ms, ask);
    // 4. Journeys within two hours, whose answer is old.
    if (Slot *s = stale(now, now_ms, 2 * 3600, base)) return go(s->ask, now_ms, ask);
    return false;
  }

  // The ask went out with this id (0: it could not, as a failed answer).
  void sent(uint32_t id, uint32_t now_ms) {
    flying_ = id;
    flying_ms_ = now_ms;
    if (!id) failed_ms_ = now_ms;
  }
  uint32_t flying() const { return flying_; }

  // An answer: true when it was this cache's. Its journeys take the place of those its ask had before. A failed one
  // keeps its place empty, so its time is not asked again for ten minutes (drop_gone), and the next ask waits half a
  // minute.
  bool answered(uint32_t id, bool ok, const Legs &legs, uint32_t now_ms) {
    if (!id || id != flying_) return false;
    flying_ = 0;
    changes_++;
    if (!ok) {
      failed_ms_ = now_ms;
      if (!find(flying_ask_)) slots_.push_back({flying_ask_, {}, now_ms});
      return true;
    }
    failed_ms_ = 0;
    Slot *s = find(flying_ask_);
    if (!s) {
      slots_.push_back({flying_ask_, {}, 0});
      s = &slots_.back();
    }
    s->journeys = journeys_of(legs);
    s->fetched_ms = now_ms;
    return true;
  }

  size_t slots() const { return slots_.size(); }

 private:
  struct Slot {
    Ask ask;
    Journeys journeys;  // none: the planner has nothing from (or by) that time
    uint32_t fetched_ms = 0;
  };

  bool go(const Ask &a, uint32_t now_ms, Ask *ask) {
    *ask = a;
    flying_ask_ = a;
    flying_ms_ = now_ms;
    return true;
  }
  Slot *find(const Ask &a) {
    for (Slot &s : slots_)
      if (s.ask == a) return &s;
    return nullptr;
  }
  // Asked before: what is missing is never asked twice; only a refresh asks again.
  bool known(const Ask &a) { return find(a) != nullptr; }
  // The slot whose first journey leaves soonest within `within` seconds and whose answer is older than it may be.
  Slot *stale(uint32_t now, uint32_t now_ms, uint32_t within, const Journeys &base) {
    Slot *best = nullptr;
    for (Slot &s : slots_) {
      if (s.journeys.empty()) continue;
      bool all_base = true;  // the first answer's own journeys: refreshed with it
      for (const Journey &j : s.journeys) {
        bool in_base = false;
        for (const Journey &b : base)
          if (b.departs() == j.departs() && b.arrives() == j.arrives()) in_base = true;
        if (!in_base) all_base = false;
      }
      if (all_base) continue;
      const uint32_t dep = s.journeys.front().departs();
      const uint32_t every = refresh_ms(dep, now);
      if (!every || dep > now + within || now_ms - s.fetched_ms < every) continue;
      if (!best || dep < best->journeys.front().departs()) best = &s;
    }
    return best;
  }
  // A slot whose journeys have all left keeps its place empty, so its time is not asked again (the planner has
  // nothing there that can still be made); an empty slot goes after ten minutes.
  void drop_gone(uint32_t now, uint32_t now_ms) {
    for (Slot &s : slots_) {
      if (s.journeys.empty()) continue;
      bool all_gone = true;
      for (const Journey &j : s.journeys)
        if (j.departs() + 30 >= now) all_gone = false;
      if (all_gone) {
        changes_++;
        s.journeys.clear();
        s.fetched_ms = now_ms;
      }
    }
    slots_.erase(std::remove_if(slots_.begin(), slots_.end(),
                                [&](const Slot &s) { return s.journeys.empty() && now_ms - s.fetched_ms > 10 * 60 * 1000; }),
                 slots_.end());
  }

  std::string key_;
  uint32_t changes_ = 0;
  BigVec<Slot> slots_;
  // The journeys of the first answer, made once per answer (not on every look).
  mutable Journeys base_;
  mutable uint64_t base_stamp_ = ~0ull;
  const Journeys &base_of(const Legs &first) const {
    uint64_t st = first.size();
    if (!first.empty()) st = (st * 1000003u + first.front().at) * 1000003u + first.back().end;
    if (st != base_stamp_) {
      base_ = journeys_of(first);
      base_stamp_ = st;
    }
    return base_;
  }
  Ask flying_ask_;
  uint32_t flying_ = 0, flying_ms_ = 0, failed_ms_ = 0;
  int late_asks_ = 0;
};

}  // namespace esphome::journey_planner
