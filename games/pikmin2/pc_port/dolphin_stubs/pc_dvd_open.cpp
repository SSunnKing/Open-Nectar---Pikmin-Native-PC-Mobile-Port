/**
 * @file pc_dvd_open.cpp
 * @brief See pc_dvd_open.h.
 */
#include "dolphin_stubs/pc_dvd_open.h"

#include <cstring>

extern "C" void pc_sched_sleep_ms(int ms); // p2_os_host.cpp: the other game threads go on

// Emptied by the next good open, so that a later panic does not blame an old
// failure.
static thread_local char sFailure[256];

FILE* pc_dvd_fopen(const char* path)
{
	FILE* file = pc_dvd_open_retry([path] { return fopen(path, "rb"); }, pc_sched_sleep_ms);
	if (file) {
		sFailure[0] = '\0';
	} else {
		const int error = errno;
		pc_dvd_note_failure(path, strerror(error));
		errno = error;
	}
	return file;
}

extern "C" void pc_dvd_note_failure(const char* path, const char* reason)
{
	// Added to the earlier ones: a map tries arc.szs and then arc.arc.
	const size_t used = strlen(sFailure);
	const int added   = snprintf(sFailure + used, sizeof(sFailure) - used, "%s%s (%s)", used ? ", " : "", path, reason);
	if (used + added >= sizeof(sFailure)) // no room: the newest one matters most
		snprintf(sFailure, sizeof(sFailure), "%s (%s)", path, reason);
}

extern "C" void pc_dvd_note_archive(const char* path, bool exists)
{
	const char* reason = "damaged, or no memory left for it";
	if (!exists) {
		// The original game asks for two archives in this folder when it loads a
		// level. The USA disc does not have it, and nothing uses the result.
		if (strstr(path, "user/Kando/gates/"))
			return;
		reason = "file not found";
	} else if (sFailure[0]) {
		return; // the open or the read failed, and gave its own reason
	}
	printf("[PC Port] Archive not loaded: %s (%s)\n", path, reason);
	pc_dvd_note_failure(path, reason);
}

extern "C" const char* pc_dvd_failure(void) { return sFailure; }
