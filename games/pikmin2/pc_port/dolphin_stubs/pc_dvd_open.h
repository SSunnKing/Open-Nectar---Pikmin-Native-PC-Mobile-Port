/**
 * @file pc_dvd_open.h
 * @brief Opens the game's files, and remembers the ones that did not load so
 *        that the crash report can name them.
 */
#pragma once

#include <cerrno>
#include <cstdio>

// A virus scanner, an indexer or a backup can hold a file for a moment, mostly
// on Windows, and the game stops when a room does not load. Five tries, half a
// second in all. Any other error, such as a missing file, is final.
template <typename Open, typename Wait>
FILE* pc_dvd_open_retry(Open open, Wait waitMs)
{
	for (int attempt = 1;; ++attempt) {
		FILE* file = open();
		if (file || (errno != EACCES && errno != EBUSY) || attempt == 5)
			return file;
		waitMs(50 * attempt);
	}
}

// fopen(path, "rb") with that patience. On failure errno holds the reason.
FILE* pc_dvd_fopen(const char* path);

extern "C" {
// Remembers a file that could not be opened or read.
void pc_dvd_note_failure(const char* path, const char* reason);
// Logs and remembers an archive that did not mount.
void pc_dvd_note_archive(const char* path, bool exists);
// "path (reason)" of what this thread could not load since the last file it
// opened, or "".
const char* pc_dvd_failure(void);
}
