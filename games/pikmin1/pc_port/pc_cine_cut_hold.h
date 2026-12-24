#ifndef PC_CINE_CUT_HOLD_H
#define PC_CINE_CUT_HOLD_H

/**
 * @file pc_cine_cut_hold.h
 * @brief Keeps a cutscene camera on one side of a cut between whole frames.
 *
 * The GameCube only sampled cutscenes at whole 30 Hz frames, so two camera keys
 * one frame apart are a hard cut, or the loop key that closes a shot by jumping
 * back to its first pose. Nothing between them was ever shown. The port's clock
 * follows real time and can land in between, where blending the two keys gives a
 * view that belongs to neither shot.
 */

/// Longest gap that counts as one frame. Some keys are stored as 498.999969.
constexpr float kPcCineOneFrame = 1.01f;

/**
 * @param keys `count` records of `stride` floats, each { time, value, ... }.
 * @return The earlier key's time while `frame` is strictly between two different
 *         values one frame apart, otherwise `frame`.
 */
inline float pc_cine_hold_at_cut(const float* keys, int count, int stride, float frame)
{
	for (int i = 0; i + 1 < count; i++) {
		const float* from = keys + i * stride;
		const float* to   = from + stride;
		if (from[0] < frame && frame < to[0]) {
			return to[0] - from[0] < kPcCineOneFrame && from[1] != to[1] ? from[0] : frame;
		}
	}
	return frame;
}

#endif
