#pragma once

/**
 * @file pc_ground_push.h
 * @brief Ground push of a resting pellet above 30 Hz.
 *
 * DynCreature::simulate lifts a body out of the ground by depth * dt * 10 each
 * tick. Gravity pulls a resting body back by g * dt * dt per movement pass,
 * because the contact resets its speed. At the disc's 30 Hz the two balance and
 * the pellet lies still. A shorter tick shrinks the pull faster than the push,
 * so on uneven ground the pellet hopped every few ticks.
 */

/// Factor for the push. Depends only on the tick length. Exactly 1 at 30 Hz,
/// with room for the frame clock's wobble.
inline float pc_ground_push_scale(float dt)
{
	return dt > 0.0f && dt < 1.0f / 32.0f ? dt * 30.0f : 1.0f;
}
