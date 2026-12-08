// Runs steps_of on a planner's answer (a JSON file as Transitous sends it) and prints the steps, for each journey.
// g++ -std=c++17 -I components -I <ArduinoJson>/src tests/test_steps.cpp -o /tmp/test_steps && /tmp/test_steps plan.json
#include <ArduinoJson.h>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include "journey_planner/steps.h"

using namespace esphome::journey_planner;

static uint32_t epoch_of(const char *iso) {
  struct tm t {};
  strptime(iso, "%Y-%m-%dT%H:%M:%S", &t);
  return static_cast<uint32_t>(timegm(&t));
}

int main(int argc, char **argv) {
  std::ifstream in(argv[1]);
  std::stringstream text;
  text << in.rdbuf();
  JsonDocument doc;
  deserializeJson(doc, text.str());
  StepWords w;
  w.walk = "Lopen";
  w.walk_to = "Lopen naar {stop}";
  w.waiting = "Wachten";
  w.towards = "{line} richting {head}";
  w.track = "spoor {track}";
  w.bay = "halte {track}";
  w.depart_track = "Vertrekt van spoor {track}";
  w.depart_bay = "Vertrekt van halte {track}";
  w.transfer_walk_wait = "Overstap: {walk} lopen, {wait} wachten";
  w.transfer_walk = "Overstap: {walk} lopen";
  w.transfer_wait = "Overstap: {wait} wachten";
  w.wait = "Wacht {t}";
  w.arrow = " - ";
  w.clock = [](uint32_t e) {
    char b[8];
    snprintf(b, sizeof b, "%u:%02u", (e / 3600 + 1) % 24, (e / 60) % 60);
    return std::string(b);
  };
  w.duration = [](uint32_t s) { return std::to_string((s + 30) / 60) + " min"; };
  w.name = [](const Leg &l) { return l.line; };
  w.fill = [](const std::string &t, const char *name, const std::string &v) {
    std::string out = t, key = std::string("{") + name + "}";
    auto at = out.find(key);
    if (at != std::string::npos) out.replace(at, key.size(), v);
    return out;
  };
  for (JsonObject it : doc["itineraries"].as<JsonArray>()) {
    std::vector<Leg> legs;
    for (JsonObject l : it["legs"].as<JsonArray>()) {
      Leg leg;
      leg.mode = l["mode"] | "";
      leg.line = l["displayName"] | "";
      leg.head = l["headsign"] | "";
      leg.from = l["from"]["name"] | "";
      leg.track = l["from"]["track"] | "";
      leg.to = l["to"]["name"] | "";
      leg.end_track = l["to"]["track"] | "";
      leg.from_kind = l["from"]["modes"][0] | "";
      leg.to_kind = l["to"]["modes"][0] | "";
      leg.at = epoch_of(l["startTime"]);
      leg.end = epoch_of(l["endTime"]);
      legs.push_back(leg);
    }
    printf("---- tile chips:");
    for (size_t i = 0; i < legs.size(); i++)
      if (!transfer_walk(legs, i)) printf(" [%s]", legs[i].walk() ? "walk" : legs[i].line.c_str());
    printf("\n");
    printf("---- train parts (%s):", only_rail(legs) ? "only trains" : "with other vehicles");
    for (const auto &part : rail_parts(legs)) printf(" [%s -> %s]", part.first.c_str(), part.second.c_str());
    printf("\n");
    for (const Step &s : steps_of(legs, w))
      printf("%6s %-14s %s%s%s%s\n", s.at ? w.clock(s.at).c_str() : "", s.stop.empty() ? "" : ("[" + s.stop + "]").c_str(),
             s.quiet ? "    " : "", s.vehicle == WAIT_STEP ? "(clock) " : s.vehicle >= 0 ? (legs[s.vehicle].walk() ? "(walk) " : "(ride) ") : "", s.text.c_str(),
             s.right.empty() ? "" : ("   [" + s.right + "]").c_str());
  }
}
