/**
 * @file pc_dvd_open_test.cpp
 * @brief Archives that are missing, damaged or held by another program.
 *
 * Entering a cave stops with "no textARc !" when one room archive does not
 * load. This runs the real JKRArchive::mount on small files: a file that is
 * held for a moment has to load, and the text for the crash report has to name
 * the file and the reason for every other case.
 */

#include "dolphin_stubs/pc_dvd_open.h"

#include "Dolphin/dvd.h"
#include "Dolphin/os.h"
#include "JSystem/JKernel/JKRAram.h"
#include "JSystem/JKernel/JKRArchive.h"
#include "JSystem/JKernel/JKRDecomp.h"
#include "JSystem/JKernel/JKRFileFinder.h"
#include "JSystem/JKernel/JKRHeap.h"
#include "JSystem/JUtility/JUTConsole.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#ifdef _WIN32
#include <share.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

int sFailures = 0;

void check(bool condition, const char* what)
{
	if (!condition) {
		std::printf("FAIL: %s\n", what);
		++sFailures;
	}
}

// ── A file that another program holds ────────────────────────────────────────
#ifdef _WIN32
FILE* sHeld;
bool hold(const char* path) { return (sHeld = _fsopen(path, "rb", _SH_DENYRW)) != nullptr; }
void release(const char*) { std::fclose(sHeld); }
#else
void release(const char* path) { chmod(path, 0644); }
bool hold(const char* path)
{
	chmod(path, 0);
	if (access(path, R_OK) != 0) return true;
	release(path); // root reads it anyway
	return false;
}
#endif

const char* sHeldPath = nullptr;
int sReleaseAtWait    = 0; // 0: never
int sWaits            = 0;
int sWaitedMs         = 0;

} // namespace

extern "C" void pc_sched_sleep_ms(int ms)
{
	sWaitedMs += ms;
	if (++sWaits == sReleaseAtWait) release(sHeldPath);
}

// ── The disc functions of p2_os_host.cpp that a mount uses, for one file ─────
namespace {
char sPath[256];
FILE* sFile;
} // namespace

extern "C" {
s32 DVDConvertPathToEntrynum(char* path)
{
	std::snprintf(sPath, sizeof(sPath), "dvd_open_test/%s", path);
	std::error_code ec;
	return std::filesystem::is_regular_file(sPath, ec) ? 7 : -1;
}
BOOL DVDFastOpen(s32, DVDFileInfo* info)
{
	sFile = pc_dvd_fopen(sPath);
	if (!sFile) return FALSE;
	std::fseek(sFile, 0, SEEK_END);
	info->length = (u32)std::ftell(sFile);
	return TRUE;
}
s32 DVDReadPrio(DVDFileInfo*, void* buffer, s32 length, s32 offset, s32)
{
	std::memset(buffer, 0, length);
	std::fseek(sFile, offset, SEEK_SET);
	(void)!std::fread(buffer, 1, length, sFile);
	return length;
}
BOOL DVDClose(DVDFileInfo*) { return std::fclose(sFile) == 0; }

// ── Not reached, or nothing to do in one thread ──────────────────────────────
BOOL DVDOpen(char*, DVDFileInfo*) { return FALSE; }
BOOL DVDReadAsyncPrio(DVDFileInfo*, void*, s32, s32, DVDCallback, s32) { return FALSE; }
s32 DVDGetCommandBlockStatus(const DVDCommandBlock*) { return 0; }
void DCInvalidateRange(void*, u32) { }
void DCStoreRangeNoSync(void*, u32) { }
void VIWaitForRetrace(void) { }
BOOL OSDisableInterrupts(void) { return FALSE; }
BOOL OSRestoreInterrupts(BOOL) { return FALSE; }
OSThread* OSGetCurrentThread(void) { return nullptr; }
void OSInitMessageQueue(OSMessageQueue*, OSMessage*, s32) { }
BOOL OSReceiveMessage(OSMessageQueue*, OSMessage*, s32) { return FALSE; }
BOOL OSSendMessage(OSMessageQueue*, OSMessage, s32) { return FALSE; }
void OSInitMutex(OSMutex*) { }
void OSLockMutex(OSMutex*) { }
void OSUnlockMutex(OSMutex*) { }
void* OSGetArenaHi(void) { return nullptr; }
void* OSGetArenaLo(void) { return nullptr; }
void OSSetArenaHi(void*) { }
void OSSetArenaLo(void*) { }
void* OSInitAlloc(void* arenaStart, void*, int) { return arenaStart; }
void OSPanic(const char* file, int line, const char* message, ...)
{
	std::printf("OSPanic %s:%d: %s\n", file, line, message);
	std::abort();
}
void pc_sched_host_begin(void) { }
void pc_sched_host_end(void) { }
void pc_os_release_sync_range(const void*, const void*) { }
void pc_os_release_mutex_range(const void*, const void*) { }
void* pcSceneOverlapping(void*, unsigned) { return nullptr; }
}
OSMutex decompMutex;
void JUTReportConsole(const char*) { }
void JUTReportConsole_f(const char*, ...) { }
void JUTWarningConsole(const char*) { }
void JUTWarningConsole_f(const char*, ...) { }

JKRCompression JKRDecomp::checkCompressed(u8*) { return COMPRESSION_None; }
bool JKRDecomp::orderSync(u8*, u8*, u32, u32) { return false; }
JKRArcFinder::JKRArcFinder(JKRArchive*, s32, s32) { }
bool JKRArcFinder::findNextFile() { return false; }
JKRArchive::JKRArchive() { }

// The port turns the other archive kinds into JKRMemArchive.
#define UNUSED_ARCHIVE(T)                                                       \
	T::T(s32 entryNum, EMountDirection)                                         \
	    : JKRArchive(entryNum, EMM_Unk0)                                        \
	{                                                                           \
		std::abort();                                                           \
	}                                                                           \
	T::~T() { }                                                                 \
	u32 T::getExpandedResSize(const void*) const { return 0; }                  \
	void* T::fetchResource(SDIFileEntry*, u32*) { return nullptr; }             \
	void* T::fetchResource(void*, u32, SDIFileEntry*, u32*) { return nullptr; }
UNUSED_ARCHIVE(JKRAramArchive)
UNUSED_ARCHIVE(JKRCompArchive)
UNUSED_ARCHIVE(JKRDvdArchive)
void JKRCompArchive::removeResourceAll() { }
bool JKRCompArchive::removeResource(void*) { return false; }

// ── Test ─────────────────────────────────────────────────────────────────────
namespace {

// The smallest archive: a header, one empty folder and its name.
const char kArchive[0x61] = "RARC\0\0\0\x60\0\0\0\x20\0\0\0\x40"
                            "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0"
                            "\0\0\0\x01\0\0\0\x20\0\0\0\0\0\0\0\x30"
                            "\0\0\0\x10\0\0\0\x30\0\0\0\0\0\0\0\0"
                            "ROOT\0\0\0\0\0\0\0\0\0\0\0\0"
                            "room\0\0\0\0\0\0\0\0\0\0\0\0";

void write_file(const char* path, const char* data, size_t size)
{
	FILE* file = std::fopen(path, "wb");
	check(file && std::fwrite(data, 1, size, file) == size && std::fclose(file) == 0, "the test file is written");
}

bool mounts(const char* path, JKRHeap* heap)
{
	sWaits = sWaitedMs  = 0;
	JKRArchive* archive = JKRMountArchive(path, JKRArchive::EMM_Mem, heap, JKRArchive::EMD_Tail);
	if (archive) archive->unmount();
	return archive != nullptr;
}

void check_failure(const char* expected, const char* what)
{
	if (std::strcmp(pc_dvd_failure(), expected) != 0) std::printf("  the report would say \"%s\"\n", pc_dvd_failure());
	check(std::strcmp(pc_dvd_failure(), expected) == 0, what);
}

void test_retry()
{
	int calls = 0, waited = 0;
	auto wait = [&](int ms) { waited += ms; };
	// Fails `times` times with `error`, then opens.
	auto open = [&](int times, int error) {
		return [&calls, times, error]() -> FILE* {
			errno = error;
			return ++calls <= times ? nullptr : stdout;
		};
	};

	check(pc_dvd_open_retry(open(2, EACCES), wait) == stdout && calls == 3 && waited == 150, "opens at the third try");
	calls = waited = 0;
	check(pc_dvd_open_retry(open(99, EBUSY), wait) == nullptr && calls == 5 && waited == 500 && errno == EBUSY,
	      "gives up after half a second");
	calls = waited = 0;
	check(pc_dvd_open_retry(open(99, ENOENT), wait) == nullptr && calls == 1 && waited == 0, "never waits for a missing file");
}

void test_mount(JKRHeap* heap)
{
	const char zeros[sizeof(kArchive)] = {};
	std::filesystem::create_directory("dvd_open_test");
	write_file("dvd_open_test/room.szs", kArchive, 0x60);
	write_file("dvd_open_test/zeros.szs", zeros, 0x60);

	check(mounts("room.szs", heap), "a good archive loads");
	check_failure("", "nothing to report after a good archive");
	check(!mounts("user/Kando/gates/gate-arc.szs", heap), "the disc has no such archive");
	check_failure("", "an archive that the disc never had is not reported");

	check(!mounts("gone.szs", heap) && sWaits == 0, "a missing archive fails at once");
	check_failure("gone.szs (file not found)", "a missing archive is named");
	check(!mounts("gone.arc", heap), "the second name is missing too");
	check_failure("gone.szs (file not found), gone.arc (file not found)", "both names are kept");

	check(!mounts("zeros.szs", heap), "a damaged archive does not load");
	check_failure("zeros.szs (damaged, or no memory left for it)", "a damaged archive is named, without the older ones");

	// A long list gives way to the newest failure.
	for (int i = 0; i < 20; ++i) pc_dvd_note_failure("a/long/list/of/files.szs", "file not found");
	pc_dvd_note_failure("newest.szs", "file not found");
	check(std::strstr(pc_dvd_failure(), "newest.szs (file not found)") != nullptr, "the newest failure is never cut off");

	sHeldPath = "dvd_open_test/room.szs";
	if (!hold(sHeldPath)) {
		std::printf("SKIP: this user can open every file\n");
		return;
	}
	sReleaseAtWait = 2;
	check(mounts("room.szs", heap) && sWaits == 2, "an archive that is held for a moment loads");
	check_failure("", "nothing to report after it loaded");

	check(hold(sHeldPath), "the file is held again");
	sReleaseAtWait = 0;
	check(!mounts("room.szs", heap) && sWaitedMs == 500, "an archive that stays held fails after half a second");
	check_failure("dvd_open_test/room.szs (Permission denied)", "an archive that stays held is named");
	release(sHeldPath);
}

} // namespace

int main()
{
	// Root heap over host memory, as JKRExpHeap::createRoot does over the arena.
	const u32 size       = 1u << 20;
	void* arena          = std::malloc(size);
	JKRExpHeap* heap     = new (arena) JKRExpHeap((u8*)arena + 0x400, size - 0x400, nullptr, false);
	JKRHeap::sRootHeap   = heap;
	JKRHeap::sSystemHeap = heap;

	test_retry();
	test_mount(heap);

	if (sFailures == 0) std::printf("pc_dvd_open_test: all checks passed\n");
	return sFailures == 0 ? 0 : 1;
}
