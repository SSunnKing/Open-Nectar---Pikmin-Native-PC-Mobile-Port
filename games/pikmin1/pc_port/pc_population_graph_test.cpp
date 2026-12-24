/**
 * @file pc_population_graph_test.cpp
 * @brief Day report graph: one line per Pikmin colour, in that colour. No disc or window.
 *
 * Runs the real ogGraph.cpp and records what it hands to the renderer. The
 * renderer draws a primitive when it is ended, with the state of that moment,
 * so a line that is left open gets the state of the next picture on the screen.
 */

#include "GameStat.h"
#include "P2D/Graph.h"
#include "P2D/Screen.h"
#include "PlayerState.h"
#include "zen/ogGraph.h"

#include <cstdio>
#include <vector>

GameStat::ColCounter GameStat::containerPikis;
GameStat::ColCounter GameStat::formationPikis;

// A full day after the tutorial, with every colour found.
bool PlayerState::isTutorial() { return false; }
bool PlayerState::displayPikiCount(int) { return true; }
int PlayerState::getStartHour() { return 7; }
int PlayerState::getEndHour() { return 19; }
int PlayerState::getPikiHourCount(int hour, int color) { return 30 * color + hour; }

static PlayerState gPlayerState;
PlayerState* playerState = &gPlayerState;

namespace {

struct Line {
	bool ended;
	std::vector<GXColor> points; // the colour of each vertex
};

std::vector<Line> gLines;
int gFailures = 0;

void check(bool ok, const char* what)
{
	if (!ok) {
		std::printf("FAIL: %s\n", what);
		gFailures++;
	}
}

} // namespace

void GXBegin(GXPrimitive, GXVtxFmt, u16) { gLines.push_back({ false, {} }); }
void pc_gfx_end() { gLines.back().ended = true; }
void pc_gfx_position(f32, f32, f32) { }
void pc_gfx_color(u8 r, u8 g, u8 b, u8 a) { gLines.back().points.push_back({ r, g, b, a }); }
void GXClearVtxDesc() { }
void GXSetAlphaUpdate(GXBool) { }
void GXSetVtxDesc(GXAttr, GXAttrType) { }
void GXSetVtxAttrFmt(GXVtxFmt, GXAttr, GXCompCnt, GXCompType, u8) { }
void GXSetArray(GXAttr, void*, u8) { }
void GXSetLineWidth(u8, GXTexOffset) { }

int main()
{
	const u8 fade           = 8; // the first step of the fade-in
	const GXColor colours[] = { { 0, 192, 255, fade }, { 255, 0, 0, fade }, { 255, 255, 0, fade } };

	P2DScreen report;
	zen::ogGraphMgr graph(&report);
	graph.draw(fade);

	check(gLines.size() == PikiColorCount, "blue, red and yellow each get a line");
	for (size_t i = 0; i < gLines.size() && i < PikiColorCount; i++) {
		const GXColor& want = colours[i];
		bool colour = true, alpha = true;
		for (const GXColor& got : gLines[i].points) {
			colour &= got.r == want.r && got.g == want.g && got.b == want.b;
			alpha &= got.a == want.a;
		}
		std::printf("line %d: %d points\n", int(i), int(gLines[i].points.size()));
		check(gLines[i].points.size() == 13, "a line has a point for every hour from 7 to 19");
		check(gLines[i].ended, "a line is ended before the next picture sets its own state");
		check(colour, "a line has the colour of its Pikmin");
		check(alpha, "the fade goes into the alpha of a line");
	}

	if (gFailures) {
		std::printf("pc_population_graph_test: %d check(s) failed\n", gFailures);
		return 1;
	}
	std::printf("pc_population_graph_test: ok\n");
	return 0;
}
