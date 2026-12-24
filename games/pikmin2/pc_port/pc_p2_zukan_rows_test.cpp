// Boss check of the Piklopedia rows. No window, no game assets.
#include "pc_p2_zukan_rows.h"

#include <cstdio>

namespace {
int failures = 0;

void check(bool ok, const char* what)
{
	if (!ok) {
		std::printf("FAIL: %s\n", what);
		failures++;
	}
}
} // namespace

int main()
{
	unsigned char boss[81] = {};
	boss[69]               = 1;

	// Three creatures, then the word behind the list. A boss id stands in for that
	// word, so reading it gives a wrong answer here instead of a random address.
	const int ids[4] = { 3, 12, 50, 69 };
	check(!pc_p2_zukan_entry_is_boss(ids, 3, boss, 0), "a normal creature is not a boss");
	check(!pc_p2_zukan_entry_is_boss(ids, 3, boss, 3), "the entry behind a list of three is not read");
	check(pc_p2_zukan_entry_is_boss(ids, 4, boss, 3), "a boss at the end of the list is found");

	if (failures) return 1;
	std::printf("piklopedia rows ok\n");
	return 0;
}
