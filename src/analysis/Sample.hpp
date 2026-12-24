// One per-tick sample of the players. Lives in the analysis library so that both the analysis and the recording model can use it.
#pragma once
#include <memory>

#include "Ext.hpp"

namespace gdfwr {
struct Sample {
    float x1 = 0, y1 = 0, vy1 = 0, x2 = 0, y2 = 0, vy2 = 0;
    // v0.4.11: DIAGNOSTIC VALUES of player 1. They are never compared (sampleDiffers, the baseline gate and every analysis ignore them) and never written to a .gdfwr file.
    // They only go into the trace csv files and the trace report, so that a refused analysis shows what ELSE differs between the real playback and the silent replay at a tick
    // where the positions are still equal (the sprite's rotation, the size of the hit box, the vehicle).
    float rot1 = 0;           // the rotation of the player's node in degrees (CCNode::getRotation)
    float rw1 = 0, rh1 = 0;   // the width / height of the player's hit box as the game holds it (m_objectRect); 0 = not readable
    int mode1 = 0;            // vehicleCode(): 0 cube, 1 ship, 2 ufo, 3 ball, 4 wave, 5 robot, 6 spider, 7 swing; +8 upside down, +16 sideways
    // v0.4.12: the hidden state of the game at the same moment (analysis/Ext.hpp); null = not read. Shared and immutable, so copying a Sample stays cheap. Never compared by the gate.
    std::shared_ptr<const Ext> ext = nullptr;
};
}  // namespace gdfwr
