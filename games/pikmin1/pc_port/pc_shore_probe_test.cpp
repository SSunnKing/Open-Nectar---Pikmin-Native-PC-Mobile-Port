// Host test for pc_shore_probe.h. No disc, map or window.
#include "pc_shore_probe.h"

#include <cstdio>

static int sFailed = 0;
#define CHECK(cond)                                                \
	do {                                                           \
		if (!(cond)) {                                             \
			std::printf("FAILED line %d: %s\n", __LINE__, #cond); \
			sFailed++;                                             \
		}                                                          \
	} while (0)

static const float kRadius = 8.5f; // collision radius of a Pikmin in both games

static PcShoreSample ground(float y) { return { PcShoreSample::Ground, y, y }; }
static PcShoreSample water() { return { PcShoreSample::Water, -30.0f, -30.0f }; }

int main()
{
	// The Final Trial's fire path: floor 20, a rail 4.5 wide with its top at 30,
	// then the lake. Behind the rail there is nothing to wait for, wherever the
	// Pikmin stands on the path.
	for (float offset = 8.5f; offset <= 27.0f; offset += 0.25f) {
		auto firePath = [offset](float d) { return d < offset ? ground(20.0f) : d < offset + 4.5f ? ground(30.0f) : water(); };
		CHECK(!pc_shore_ahead(20.0f, PC_SHORE_REACH, kRadius, firePath));
		CHECK(!pc_shore_ahead(20.0f, PC_SHORE_REACH_WAITING, kRadius, firePath));
	}

	// Open shore 40 ahead: wait, unless it is sent to a place before the water.
	auto shore = [](float d) { return d < 40.0f ? ground(0.0f) : water(); };
	CHECK(pc_shore_ahead(0.0f, PC_SHORE_REACH, kRadius, shore));
	CHECK(!pc_shore_ahead(0.0f, 30.0f, kRadius, shore));

	// The end of the way is sampled too, also when it is nearer than one step.
	auto edge = [](float d) { return d < 30.0f ? ground(0.0f) : water(); };
	CHECK(pc_shore_ahead(0.0f, 30.0f, kRadius, edge));
	CHECK(pc_shore_ahead(0.0f, 0.0f, kRadius, [](float) { return water(); }));
	CHECK(!pc_shore_ahead(0.0f, 0.0f, kRadius, [](float) { return ground(0.0f); }));

	// A drop into water has no wall.
	auto cliff = [](float d) { return d < 20.0f ? ground(20.0f) : water(); };
	CHECK(pc_shore_ahead(20.0f, PC_SHORE_REACH, kRadius, cliff));

	// A step it can walk over (8) does not hide the water, one it cannot (9) does.
	auto step = [](float height) { return [height](float d) { return d < 20.0f ? ground(0.0f) : d < 40.0f ? ground(height) : water(); }; };
	CHECK(pc_shore_ahead(0.0f, PC_SHORE_REACH, kRadius, step(8.0f)));
	CHECK(!pc_shore_ahead(0.0f, PC_SHORE_REACH, kRadius, step(9.0f)));

	// A slope is not a wall.
	auto slope = [](float d) { return d < 50.0f ? ground(d) : water(); };
	CHECK(pc_shore_ahead(0.0f, PC_SHORE_REACH, kRadius, slope));

	// Neither is a roof: the Forest Navel has one over the floor by its water.
	auto roof = [](float d) -> PcShoreSample { return d < 40.0f ? PcShoreSample { PcShoreSample::Ground, 200.0f, 0.0f } : water(); };
	CHECK(pc_shore_ahead(0.0f, PC_SHORE_REACH, kRadius, roof));
	// On a bridge the floor below does not count.
	auto bridge = [](float d) -> PcShoreSample {
		return d < 20.0f ? PcShoreSample { PcShoreSample::Ground, 60.0f, 0.0f } : d < 40.0f ? ground(60.0f) : water();
	};
	CHECK(pc_shore_ahead(60.0f, PC_SHORE_REACH, kRadius, bridge));

	// Water at 70 starts no wait but keeps one.
	auto farShore = [](float d) { return d < 70.0f ? ground(0.0f) : water(); };
	CHECK(!pc_shore_ahead(0.0f, PC_SHORE_REACH, kRadius, farShore));
	CHECK(pc_shore_ahead(0.0f, PC_SHORE_REACH_WAITING, kRadius, farShore));

	// No ground found (map edge): not water, and not a wall.
	auto nothing = [](float) -> PcShoreSample { return { PcShoreSample::None, 0.0f, 0.0f }; };
	CHECK(!pc_shore_ahead(0.0f, PC_SHORE_REACH, kRadius, nothing));

	if (sFailed == 0) {
		std::printf("pc_shore_probe_test: ok\n");
	}
	return sFailed ? 1 : 0;
}
