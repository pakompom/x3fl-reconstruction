#pragma once

#include "save/sector_state.hpp"
#include "sector/sector_world.hpp"

namespace x3fl::save {

// Overlay simulated fields on the existing save image. Renderer- or story-owned
// records without a live sector counterpart retain their loaded values.
void captureSectorWorld(sector::SectorWorld& world, SectorState& image);
// Called after B3D restores scene/instance IDs into the graph. The previous
// sector world is disposed before B3D loading, as in the original load sequence.
bool restoreSectorWorld(sector::SectorWorld& world, SectorState& image);

} // namespace x3fl::save
