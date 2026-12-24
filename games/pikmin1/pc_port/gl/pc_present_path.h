#pragma once

/**
 * @file pc_present_path.h
 * @brief How the finished frame reaches the window: copied, or drawn over it.
 *
 * GL refuses a scaled glBlitFramebuffer into a multisampled window
 * (GL_INVALID_OPERATION), and the window stays black while the game runs. The
 * port never asks for such a window, but a graphics driver that forces
 * antialiasing turns every window into one. A textured quad works in any
 * window, so it takes over when the copy cannot be used.
 */

#include <cstring>

struct PcPresentPath {
    bool draw       = false;          // the window cannot take the copy
    int accepted[4] = { 0, 0, 0, 0 }; // sizes of the last copy GL took
};

// Shows one frame through copy() or draw(). Returns the GL error that ruled the
// copy out, in the frame that found it, else 0. takeError() empties GL's error
// flags and returns the first one.
template <class Copy, class Draw, class TakeError>
unsigned pc_present_frame(PcPresentPath& path, int srcW, int srcH, int dstW, int dstH,
                          Copy copy, Draw draw, TakeError takeError)
{
    if (path.draw) {
        draw();
        return 0;
    }
    // Reading the error flag stalls threaded drivers, so only the first copy of
    // each size is checked. Nothing else GL's rule looks at changes in a run.
    const int sizes[4] = { srcW, srcH, dstW, dstH };
    if (std::memcmp(path.accepted, sizes, sizeof(sizes)) == 0) {
        copy();
        return 0;
    }
    takeError(); // an older error is not the copy's fault
    copy();
    const unsigned refused = takeError();
    if (refused == 0) {
        std::memcpy(path.accepted, sizes, sizeof(sizes));
        return 0;
    }
    path.draw = true;
    draw();
    return refused;
}
