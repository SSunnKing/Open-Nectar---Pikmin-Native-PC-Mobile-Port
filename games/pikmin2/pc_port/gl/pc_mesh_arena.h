#pragma once

#include <cstdint>

// When the space of the resident mesh buffer may be reused after its meshes
// were dropped. Draws recorded earlier in the same frame (the shadow pass
// replays them, sometimes as late as the present) still read the old space,
// so it stays untouched until a later frame.
class PcMeshArenaRecycle {
public:
    void request(uint64_t frame)
    {
        mPending = true;
        mFrame   = frame;
    }

    // True once per request, in the first later frame that asks.
    bool take(uint64_t frame)
    {
        if (!mPending || frame == mFrame) return false;
        mPending = false;
        return true;
    }

private:
    bool mPending   = false;
    uint64_t mFrame = 0;
};
