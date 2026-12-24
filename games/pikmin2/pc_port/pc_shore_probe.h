#ifndef PC_SHORE_PROBE_H
#define PC_SHORE_PROBE_H

/**
 * @file pc_shore_probe.h
 * @brief Mod "Blues Only In Water": does walking straight on reach water?
 *
 * The caller samples the ground of its own map. No game headers here, so the
 * rule has a host test.
 */

/// What the map has at one point of the way.
struct PcShoreSample {
	enum Kind { None, Ground, Water } kind;
	float top;    ///< Highest surface there.
	float bottom; ///< Lowest one. Differs from `top` under a roof or a bridge.
};

/// Distance between samples. Smaller than the thinnest wall that keeps Pikmin
/// out of water (the 4.5 unit rail along the Final Trial's fire path).
constexpr float PC_SHORE_PROBE_STEP = 4.0f;
/// How far ahead a walking Pikmin looks, and one that already waits. The second
/// is longer so that a push from a neighbour does not make it start and stop.
constexpr float PC_SHORE_REACH         = 60.0f;
constexpr float PC_SHORE_REACH_WAITING = 80.0f;

/**
 * @param startY     Height of the ground under the Pikmin.
 * @param distance   How far to look.
 * @param wallHeight Rise that stops it: its collision radius. The sphere rolls
 *                   over anything lower.
 * @param sample     PcShoreSample(float d), the map at distance d.
 */
template <typename Sampler>
bool pc_shore_ahead(float startY, float distance, float wallHeight, Sampler sample)
{
	float floorY = startY;
	for (float d = PC_SHORE_PROBE_STEP;; d += PC_SHORE_PROBE_STEP) {
		if (d > distance) {
			d = distance;
		}
		const PcShoreSample s = sample(d);
		if (s.kind == PcShoreSample::Water) {
			return true;
		}
		if (s.kind == PcShoreSample::Ground) {
			if (s.top - floorY <= wallHeight) {
				floorY = s.top;
			} else if (s.bottom - floorY <= wallHeight) {
				floorY = s.bottom; // it walks under the roof
			} else {
				return false; // the wall stops it before the water
			}
		}
		if (d >= distance) {
			return false;
		}
	}
}

#endif
