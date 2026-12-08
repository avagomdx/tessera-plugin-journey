#pragma once
// The one queue of everything the plugin asks the app: the journeys of the screen's route, the journeys after or
// before them per route, the stops of a search, and NS's stations and prices. Free of LVGL and of the app, so
// tests/test_outbox.cpp runs it on the computer.
//
// Every ask goes in with put() and out with flush(), which alone sends: the urgent first (what the screen waits for),
// then the oldest, only as the minute leaves room (the app answers at most 20 asks of a plugin a minute and refuses
// the rest). The answer comes back with take(), with the ask it belongs to, so the plugin knows what it answers
// without keeping an id per kind. An ask that gets no answer in TIMEOUT_MS, or that could not be sent, comes back
// through flush()'s `lost`.
//
// It holds a fixed number of asks in one block of PSRAM taken once: a queue that is full refuses (put() says false)
// instead of growing.
#include <cstdint>
#include <cstring>
#include <string>

#include "steps.h"  // BigVec

namespace esphome::journey_planner {

enum Job : uint8_t {
  JOB_TRIPS,        // the journeys of the screen's route (the first answer)
  JOB_MORE,         // journeys after or before them, for one held route (owner: the route's id)
  JOB_SEARCH,       // the stops of a search (owner: the search's number)
  JOB_SEARCH_RAIL,  // the stations of the same search
  JOB_NS_STATION,   // NS's code of a station (note: the station's name)
  JOB_NS_PRICE,     // NS's price between two codes (note: "code|code")
};

// One ask: what it is for, the app's ask ("fetch:trips_later") and its data, a field at a time.
struct Out {
  static constexpr size_t FIELDS = 4, KEY = 8, VALUE = 72;
  uint8_t job = JOB_TRIPS;
  bool urgent = false;
  uint32_t owner = 0;
  char ask[24] = {};
  uint8_t fields = 0;
  char key[FIELDS][KEY] = {};
  char value[FIELDS][VALUE] = {};
  char note[VALUE] = {};

  // The state in the queue (set by the queue).
  bool used = false;
  uint32_t re = 0;       // the app's number of the ask once sent; 0 while it waits
  uint32_t sent_ms = 0;  // when it was sent
  uint32_t seq = 0;      // the order it came in

  void set_ask(const char *a) { copy(ask, sizeof ask, a); }
  void set_note(const std::string &n) { copy(note, sizeof note, n.c_str()); }
  // A field of the data; a fifth is left out (no ask has more than four).
  void set(const char *k, const std::string &v) {
    if (fields >= FIELDS) return;
    copy(key[fields], KEY, k);
    copy(value[fields], VALUE, v.c_str());
    fields++;
  }
  const char *get(const char *k) const {
    for (uint8_t i = 0; i < fields; i++)
      if (!strcmp(key[i], k)) return value[i];
    return "";
  }

 private:
  static void copy(char *to, size_t room, const char *from) {
    strncpy(to, from ? from : "", room - 1);
    to[room - 1] = 0;
  }
};

class Outbox {
 public:
  static constexpr size_t SIZE = 12;
  // Asks a minute: an urgent one may take all of PER_MINUTE, the others leave room for it.
  static constexpr size_t PER_MINUTE = 16, PER_MINUTE_LATER = 12;
  static constexpr uint32_t TIMEOUT_MS = 20000;

  Outbox() : items_(SIZE) {}

  // Puts an ask in the queue. With `newest_wins` an ask of the same job that still waits makes room for this one (a
  // search typed on, the route changed again); else one of the same job and owner. False when the queue is full.
  bool put(const Out &o, bool newest_wins = false) {
    for (Out &x : items_)
      if (x.used && !x.re && x.job == o.job && (newest_wins || x.owner == o.owner)) x.used = false;
    for (Out &x : items_) {
      if (x.used) continue;
      x = o;
      x.used = true;
      x.re = 0;
      x.sent_ms = 0;
      x.seq = ++seq_;
      return true;
    }
    return false;
  }

  // Whether an ask of this job (and owner) waits or is on its way.
  bool has(uint8_t job, uint32_t owner) const {
    for (const Out &x : items_)
      if (x.used && x.job == job && x.owner == owner) return true;
    return false;
  }
  bool has_job(uint8_t job) const {
    for (const Out &x : items_)
      if (x.used && x.job == job) return true;
    return false;
  }

  // Whether the minute leaves room for one more ask.
  bool room(bool urgent, uint32_t now_ms) const { return in_minute(now_ms) < (urgent ? PER_MINUTE : PER_MINUTE_LATER); }

  // Takes out the waiting asks `drop` says are no longer wanted (a route no longer held).
  template <class Drop> void drop_waiting(Drop drop) {
    for (Out &x : items_)
      if (x.used && !x.re && drop(x)) x.used = false;
  }

  // Sends what the minute leaves room for: send(out) sends one and says its number (0: it could not be sent).
  // lost(out, sent) hears of an ask that was not sent (sent false) or that got no answer in time (sent true).
  template <class Send, class Lost> void flush(uint32_t now_ms, Send send, Lost lost) {
    for (Out &x : items_) {
      if (x.used && x.re && now_ms - x.sent_ms >= TIMEOUT_MS) {
        x.used = false;
        const Out gone = x;
        lost(gone, true);
      }
    }
    for (;;) {
      Out *best = nullptr;
      for (Out &x : items_) {
        if (!x.used || x.re) continue;
        if (!best || (x.urgent && !best->urgent) || (x.urgent == best->urgent && x.seq < best->seq)) best = &x;
      }
      if (!best || !room(best->urgent, now_ms)) return;
      count(now_ms);
      const uint32_t re = send(*best);
      if (!re) {
        best->used = false;
        const Out gone = *best;
        lost(gone, false);
        continue;
      }
      best->re = re;
      best->sent_ms = now_ms;
    }
  }

  // The answer to ask `re`: its ask, out of the queue. False for an answer the queue does not know (one that came
  // after it was given up, or another plugin's).
  bool take(uint32_t re, Out *out) {
    if (!re) return false;
    for (Out &x : items_) {
      if (x.used && x.re == re) {
        x.used = false;
        *out = x;
        return true;
      }
    }
    return false;
  }

  size_t waiting() const { return tally(false); }
  size_t flying() const { return tally(true); }

 private:
  BigVec<Out> items_;
  uint32_t seq_ = 0;
  // When the asks of the last minute went (0: free).
  uint32_t sent_[PER_MINUTE] = {};

  size_t in_minute(uint32_t now_ms) const {
    size_t n = 0;
    for (uint32_t at : sent_)
      if (at && now_ms - at < 60000) n++;
    return n;
  }
  // Into a place that is free or older than a minute (room() made sure there is one).
  void count(uint32_t now_ms) {
    for (uint32_t &at : sent_) {
      if (!at || now_ms - at >= 60000) {
        at = now_ms ? now_ms : 1;
        return;
      }
    }
  }
  size_t tally(bool sent) const {
    size_t n = 0;
    for (const Out &x : items_)
      if (x.used && (x.re != 0) == sent) n++;
    return n;
  }
};

}  // namespace esphome::journey_planner
