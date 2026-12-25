// Which models the players and NPCs wear: the vertex count of each view of a creature display's model, read
// from the client's archives on a thread of its own. See models.cpp.
#pragma once

#include <cstdint>
#include <vector>

// The counts, or null while the display is still being read (or could not be). Render thread only.
const std::vector<uint32_t>* CreatureModelViews(unsigned display);
