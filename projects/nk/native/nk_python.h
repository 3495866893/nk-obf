#pragma once

namespace nk {

// Starts the one-time native bridge thread that loads and runs the embedded
// Python radar collector inside the game process.
void pythonBridgeStart();

}  // namespace nk
