#ifndef _PLAYERSTATE_H
#define _PLAYERSTATE_H

// Host stand-in for pc_population_graph_test: what ogGraph.cpp calls.
struct PlayerState {
	bool isTutorial();
	bool displayPikiCount(int color);
	int getStartHour();
	int getEndHour();
	int getPikiHourCount(int hour, int color);
};

extern PlayerState* playerState;

#endif
