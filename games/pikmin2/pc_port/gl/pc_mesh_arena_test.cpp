#include "pc_mesh_arena.h"

#include <cstdio>

static int sFailures = 0;

static void check(bool ok, const char* what)
{
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++sFailures;
    }
}

int main()
{
    PcMeshArenaRecycle recycle;
    check(!recycle.take(1), "nothing was dropped yet");

    // Shadows recorded in frame 10 still read the space.
    recycle.request(10);
    check(!recycle.take(10), "space reused in the frame that dropped it");
    check(!recycle.take(10), "space reused by a second list of that frame");
    check(recycle.take(11), "space never came back");
    check(!recycle.take(11), "one drop emptied the buffer twice");

    // Leaving a level drops the meshes twice when the section ends too.
    recycle.request(20);
    recycle.request(21);
    check(!recycle.take(21), "a later drop must wait for its own frame");
    check(recycle.take(22), "space lost after two drops");
    check(!recycle.take(23), "two drops emptied the buffer twice");

    // Loading screens can present many frames before the next model draws.
    recycle.request(30);
    check(recycle.take(900), "space lost after a long load");

    if (sFailures == 0) std::printf("ok\n");
    return sFailures ? 1 : 0;
}
