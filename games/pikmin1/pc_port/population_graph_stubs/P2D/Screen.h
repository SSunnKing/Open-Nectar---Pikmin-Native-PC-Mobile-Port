#ifndef _P2D_SCREEN_H
#define _P2D_SCREEN_H

#include "types.h"

// Host stand-in for pc_population_graph_test: the graph's box in account2.blo.
class P2DPane {
public:
	int getPosH() { return 183; }
	int getPosV() { return 118; }
	int getWidth() { return 375; }
	int getHeight() { return 61; }
};

class P2DScreen {
public:
	P2DPane* search(u32, bool) { return &mGraphBox; }

private:
	P2DPane mGraphBox;
};

#endif
