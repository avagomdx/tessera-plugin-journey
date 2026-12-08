// Runs the queue of asks (outbox.h) on the computer: order, newest wins, the minute's budget, timeouts, answers.
// g++ -std=c++17 -I components tests/test_outbox.cpp -o /tmp/test_outbox && /tmp/test_outbox
#include <cassert>
#include <cstdio>
#include <vector>

#include "journey_planner/outbox.h"

using namespace esphome::journey_planner;

static Out ask(uint8_t job, uint32_t owner, bool urgent = false) {
  Out o;
  o.job = job;
  o.owner = owner;
  o.urgent = urgent;
  o.set_ask("fetch:x");
  o.set("q", "Utrecht");
  return o;
}

int main() {
  uint32_t next_re = 100;
  std::vector<uint32_t> sent_jobs;
  std::vector<std::pair<uint8_t, bool>> lost;
  auto send = [&](const Out &o) -> uint32_t {
    sent_jobs.push_back(o.job);
    return next_re++;
  };
  auto on_lost = [&](const Out &o, bool sent) { lost.push_back({o.job, sent}); };

  // Urgent first, then in the order they came; a field comes back as it went in.
  {
    Outbox q;
    assert(q.put(ask(JOB_MORE, 1)));
    assert(q.put(ask(JOB_NS_STATION, 0)));
    assert(q.put(ask(JOB_TRIPS, 1, true)));
    assert(!strcmp(ask(JOB_TRIPS, 1).get("q"), "Utrecht"));
    q.flush(1000, send, on_lost);
    assert((sent_jobs == std::vector<uint32_t>{JOB_TRIPS, JOB_MORE, JOB_NS_STATION}));
    assert(q.flying() == 3 && q.waiting() == 0);
    Out o;
    assert(q.take(100, &o) && o.job == JOB_TRIPS && o.owner == 1);
    assert(!q.take(100, &o));  // once
    assert(!q.take(999, &o));  // not ours
  }
  // Newest wins: a search typed on replaces the one that still waits, not the one on its way.
  {
    Outbox q;
    sent_jobs.clear();
    q.put(ask(JOB_SEARCH, 1, true), true);
    q.flush(0, send, on_lost);
    q.put(ask(JOB_SEARCH, 2, true), true);
    q.put(ask(JOB_SEARCH, 3, true), true);
    assert(q.waiting() == 1 && q.flying() == 1);
    assert(q.has(JOB_SEARCH, 3) && !q.has(JOB_SEARCH, 2) && q.has(JOB_SEARCH, 1));
  }
  // The minute's budget: 12 for asks that can wait, 16 with the urgent; the rest waits for the next minute.
  {
    Outbox q;
    sent_jobs.clear();
    size_t n = 0;
    for (int round = 0; round < 3; round++) {
      for (uint32_t i = 0; i < 6; i++) q.put(ask(JOB_MORE, round * 10 + i));
      q.flush(5000, send, on_lost);
      Out o;
      while (n < sent_jobs.size()) q.take(100 + n++, &o);  // everything answered
    }
    // re numbers go on from earlier blocks; count what went out in this block.
    assert(sent_jobs.size() == Outbox::PER_MINUTE_LATER);
    assert(!q.room(false, 5000) && q.room(true, 5000));
    q.put(ask(JOB_TRIPS, 1, true));
    q.flush(5000, send, on_lost);
    assert(sent_jobs.back() == JOB_TRIPS);
    q.flush(70000, send, on_lost);  // a minute on: the rest goes
    assert(q.waiting() == 0);
  }
  // Full: it refuses instead of growing. No answer in time, or not sent: lost, with which of the two.
  {
    Outbox q;
    for (uint32_t i = 0; i < Outbox::SIZE; i++) assert(q.put(ask(JOB_MORE, i)));
    assert(!q.put(ask(JOB_MORE, 99)));
    Outbox r;
    lost.clear();
    r.put(ask(JOB_NS_PRICE, 0));
    r.flush(1000, send, on_lost);
    r.flush(1000 + Outbox::TIMEOUT_MS, send, on_lost);
    assert(lost.size() == 1 && lost[0].first == JOB_NS_PRICE && lost[0].second);
    r.put(ask(JOB_NS_STATION, 0));
    r.flush(30000, [](const Out &) -> uint32_t { return 0; }, on_lost);
    assert(lost.size() == 2 && lost[1].first == JOB_NS_STATION && !lost[1].second && r.waiting() == 0);
    // Dropped while waiting: never sent.
    r.put(ask(JOB_MORE, 7));
    r.drop_waiting([](const Out &o) { return o.owner == 7; });
    assert(r.waiting() == 0);
  }
  printf("outbox: all ok (%zu bytes for %zu asks)\n", sizeof(Out) * Outbox::SIZE, Outbox::SIZE);
  return 0;
}
