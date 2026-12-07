#pragma once
#include "esphome/core/component.h"
#include "esphome/components/smart_display/plugin_api.h"
#include <cstdint>

namespace esphome::journey_planner {

// The plugin: one tile type ("journeys") with the next journeys between two stops, and a card ("trip") with the steps of
// the journey a finger tapped.
class JourneyPlanner : public Component, public tessera::Plugin {
 public:
  static constexpr int MAX_TILES = 64;

  void setup() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  // The journey a tap chose, by the tile's index in the layout: when it leaves. A card gets the tile's data, not which
  // row was tapped, and the rows move as journeys leave, so the card finds its journey again by this time.
  void choose(int tile, uint32_t departs) {
    if (tile >= 0 && tile < MAX_TILES) chosen_[tile] = departs;
  }
  uint32_t chosen(int tile) const { return tile >= 0 && tile < MAX_TILES ? chosen_[tile] : 0; }

 private:
  uint32_t chosen_[MAX_TILES] = {};
};

}  // namespace esphome::journey_planner
