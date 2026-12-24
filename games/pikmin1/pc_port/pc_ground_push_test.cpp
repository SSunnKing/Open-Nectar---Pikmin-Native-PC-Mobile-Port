/**
 * @file pc_ground_push_test.cpp
 * @brief Locks the depth a resting pellet settles at, without a map or a window.
 *
 * The push out of the ground and the two gravity passes must balance at the
 * same depth at every tick length. Otherwise the pellet hops on uneven ground.
 */

#include "pc_ground_push.h"

#include <cmath>
#include <cstdio>

namespace {

int sFailures = 0;

void check(bool condition, const char* what, float dt)
{
	if (!condition) {
		std::printf("FAIL: %s (dt %f)\n", what, dt);
		++sFailures;
	}
}

/// Runs the per-tick push and gravity pull of a resting body until they settle.
/// Returns the depth that the next push sees.
float restDepth(float dt)
{
	const float gravity = 550.0f;
	float depth         = 0.0f;
	for (int i = 0; i < 20000; i++) {
		depth -= depth * dt * 10.0f * pc_ground_push_scale(dt);
		depth += 2.0f * gravity * dt * dt;
	}
	return depth;
}

} // namespace

int main()
{
	const float disc = 1.0f / 30.0f;

	// The disc's tick, a slightly short one and a paused one keep the disc push.
	const float unscaled[] = { disc, 0.0325f, 1.0f / 32.0f, 0.0f };
	for (float dt : unscaled) {
		check(pc_ground_push_scale(dt) == 1.0f, "push must stay as on the disc", dt);
	}

	const float discDepth = restDepth(disc);
	const float rates[]   = { 36.0f, 40.0f, 60.0f, 120.0f, 144.0f, 240.0f };
	for (float rate : rates) {
		check(std::fabs(restDepth(1.0f / rate) - discDepth) < 0.01f, "rest depth must match 30 Hz", 1.0f / rate);
	}

	if (sFailures) {
		std::printf("%d failure(s)\n", sFailures);
		return 1;
	}
	std::printf("pc_ground_push_test: ok\n");
	return 0;
}
