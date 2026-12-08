// Runs JourneyCache against a planner of its own (a journey every 30 minutes, an hour long) and a clock of its own, and
// prints every ask: what the screens ask for, and that switching between them asks nothing.
// g++ -std=c++17 -I components tests/test_cache.cpp -o /tmp/test_cache && /tmp/test_cache
#include <cstdio>
#include "journey_planner/cache.h"

using namespace esphome::journey_planner;

static const uint32_t DAY = 1796688000;  // a day's midnight
static uint32_t at(int h, int m) { return DAY + h * 3600 + m * 60; }
static std::string hm(uint32_t t) {
  char b[16];
  snprintf(b, sizeof b, "%d:%02d", (t - DAY) / 3600, (t - DAY) / 60 % 60);
  return b;
}

// The planner: journeys at 6:21, 6:51, ... 22:51, each 61 minutes.
// A planner's quirk: asked from a time, it may give the journey that leaves up to two minutes before it (its walk
// starts earlier), the one the screens have already. A cache that throws such an answer away asks again and again.
static bool quirk = false;

static std::vector<Leg> plan(Ask a) {
  std::vector<Leg> out;
  uint32_t best = 0;
  for (uint32_t d = at(6, 21); d <= at(22, 51); d += 1800) {
    if (a.kind == Ask::LEAVE && d + (quirk ? 120 : 0) >= a.time) { best = d; break; }
    if (a.kind == Ask::ARRIVE && d + 3660 <= a.time) best = d;
  }
  if (best) {
    Leg l;
    l.mode = "BUS";
    l.from = "A";
    l.to = "B";
    l.at = best;
    l.end = best + 3660;
    out.push_back(l);
  }
  return out;
}

struct Run {
  JourneyCache c;
  uint32_t now = 0, ms = 0, id = 0;
  int asks = 0;
  bool seen = true;
  Ask pending;
  bool waiting = false;
  std::vector<Leg> first;
  // A quarter second of the plugin: an answer that is due, then maybe an ask.
  void tick() {
    ms += 250;
    if (ms % 1000 == 0) now++;
    if (waiting && ms % 1000 == 0) {  // answers come a second later
      waiting = false;
      c.answered(id, true, plan(pending), ms);
    }
    Ask a;
    if (seen && !waiting && c.next(first, now, ms, &a)) {
      c.sent(++id, ms);
      pending = a;
      waiting = true;
      asks++;
      printf("  %s ask %s %s\n", hm(now).c_str(), a.kind == Ask::LEAVE ? "leave from" : "arrive by", hm(a.time).c_str());
    }
  }
  void run(int seconds) {
    for (int i = 0; i < seconds * 4; i++) tick();
  }
  void show(const char *what) {
    printf("%s: %d asks so far; journeys:", what, asks);
    for (const Journey &j : c.journeys(first, now)) printf(" %s", hm(j.departs()).c_str());
    printf("\n");
  }
};

int main() {
  printf("== Leave now, 7:40\n");
  Run r;
  r.now = at(7, 40);
  r.c.hold("a|b|0|d");
  r.first = plan({Ask::LEAVE, r.now});
  r.run(30);
  r.show("tile, after 30 s");
  r.c.later = 5;
  r.run(30);
  r.show("list open (6), after 30 s");
  r.c.later = 3;
  r.run(10);
  r.show("back to the tile");
  r.c.later = 5;
  r.run(10);
  r.show("list again");
  r.c.later = 10;
  r.run(30);
  r.show("Later (+5)");
  r.c.later = 3;
  r.run(9 * 60);
  r.show("tile, 9 minutes on");
  r.seen = false;
  r.run(30 * 60);
  r.show("nobody looks, 30 minutes");
  r.seen = true;
  r.first = plan({Ask::LEAVE, r.now});
  r.run(60);
  r.show("back, a minute on");

  printf("\n== The planner's quirk: an answer that is the first journey again\n");
  quirk = true;
  Run q;
  q.now = at(7, 49);
  q.c.hold("q|q|0|d");
  q.first = plan({Ask::LEAVE, q.now});
  q.run(60);
  q.show("tile, a minute");
  q.c.later = 5;
  q.run(60);
  q.show("list, a minute");
  quirk = false;

  printf("\n== Arrive by 9:00, at 7:00\n");
  Run a;
  a.now = at(7, 0);
  a.c.hold("a|b|9:00|a");
  a.c.arrive_by = at(9, 0);
  a.first = plan({Ask::ARRIVE, at(9, 0)});
  a.run(30);
  a.show("tile");
  a.c.later = 5;
  a.c.after_arrive = 5;
  a.run(30);
  a.show("tile, list open");
  printf("list (every journey, also the late ones):");
  for (const Journey &j : a.c.journeys(a.first, a.now, true))
    printf(" %s>%s", hm(j.departs()).c_str(), hm(j.arrives()).c_str());
  printf("\n");

  printf("\n== Leave tomorrow 8:00 (far away), Earlier twice\n");
  Run t;
  t.now = at(7, 0);
  t.c.hold("a|b|8:00+1d|d");
  t.first = plan({Ask::LEAVE, at(11, 0)});
  t.run(30);
  t.c.later = 5;
  t.c.before = 3;
  t.run(30);
  t.show("list with Earlier");
  t.run(30 * 60);
  t.show("half an hour on (no refresh: far away)");
}
