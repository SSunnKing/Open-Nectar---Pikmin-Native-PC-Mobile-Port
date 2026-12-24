/**
 * @file pc_cine_cut_hold_test.cpp
 * @brief Locks the camera hold at cutscene cuts with made-up keys (no disc).
 */

#include "pc_cine_cut_hold.h"

#include <cstdio>

namespace {

int sFailures = 0;

void check(float actual, float expected, const char* what)
{
	if (actual != expected) {
		std::printf("FAIL: %s (got %f, expected %f)\n", what, actual, expected);
		++sFailures;
	}
}

} // namespace

int main()
{
	// A shot that ends on frame 279 and closes with a loop key on frame 280.
	const float loop[] = { 0.0f, 10.0f, 0.0f, 200.0f, 90.0f, 0.0f, 279.0f, 90.0f, 0.0f, 280.0f, 10.0f, 0.0f };
	check(pc_cine_hold_at_cut(loop, 4, 3, 279.5f), 279.0f, "a tick before the loop key stays on the last pose");
	check(pc_cine_hold_at_cut(loop, 4, 3, 279.99f), 279.0f, "so does a tick just before the loop key");
	check(pc_cine_hold_at_cut(loop, 4, 3, 100.5f), 100.5f, "a moving camera stays smooth between frames");
	check(pc_cine_hold_at_cut(loop, 4, 3, 278.5f), 278.5f, "the frame before the last pose is not held");
	check(pc_cine_hold_at_cut(loop, 4, 3, 279.0f), 279.0f, "the last pose itself is unchanged");
	check(pc_cine_hold_at_cut(loop, 4, 3, 280.0f), 280.0f, "the loop key itself is unchanged");
	check(pc_cine_hold_at_cut(loop, 4, 3, 281.5f), 281.5f, "past the last key is unchanged");

	// A cut inside a shot, with the key time rounded as some files store it.
	const float cut[] = { 0.0f, 5.0f, 0.0f, 498.999969f, 5.0f, 0.0f, 500.0f, 700.0f, 0.0f, 600.0f, 720.0f, 0.0f };
	check(pc_cine_hold_at_cut(cut, 4, 3, 499.5f), 498.999969f, "a cut holds the shot before it");
	check(pc_cine_hold_at_cut(cut, 4, 3, 500.5f), 500.5f, "the shot after the cut moves on");

	// The same loop key in the four-float layout (separate in and out tangents).
	const float wide[] = { 0.0f, 10.0f, 0.0f, 0.0f, 279.0f, 90.0f, 0.0f, 0.0f, 280.0f, 10.0f, 0.0f, 0.0f };
	check(pc_cine_hold_at_cut(wide, 3, 4, 279.5f), 279.0f, "four-float keys hold the same way");
	check(pc_cine_hold_at_cut(wide, 3, 4, 140.5f), 140.5f, "four-float keys stay smooth elsewhere");

	const float still[] = { 10.0f, 3.0f, 0.0f, 11.0f, 3.0f, 0.0f };
	check(pc_cine_hold_at_cut(still, 2, 3, 10.5f), 10.5f, "equal values are not a cut");
	check(pc_cine_hold_at_cut(still, 1, 3, 10.5f), 10.5f, "one key is unchanged");
	check(pc_cine_hold_at_cut(nullptr, 0, 3, 10.5f), 10.5f, "no keys is unchanged");

	if (sFailures == 0) {
		std::printf("pc_cine_cut_hold_test: all checks passed\n");
		return 0;
	}
	std::printf("pc_cine_cut_hold_test: %d failure(s)\n", sFailures);
	return 1;
}
