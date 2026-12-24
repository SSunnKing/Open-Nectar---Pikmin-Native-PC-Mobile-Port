#ifndef _DEBUGLOG_H
#define _DEBUGLOG_H

// Host stand-in so ogGraph.cpp can be linked into pc_population_graph_test
// without the game's System console.
#define DEFINE_PRINT(name)
#define DEFINE_ERROR(line)
#define PRINT(...) ((void)0)

#endif
