#pragma once

// The Piklopedia draws bosses larger than other creatures, so each row asks
// whether the entry it starts with is one. `ids` lists the `count` creatures met
// so far. An entry behind the last one is not a boss, and is not read.
inline bool pc_p2_zukan_entry_is_boss(const int* ids, int count, const unsigned char* boss, int entry)
{
	return entry < count && boss[ids[entry]];
}
