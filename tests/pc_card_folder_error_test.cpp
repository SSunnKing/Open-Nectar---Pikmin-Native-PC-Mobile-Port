// The card files against a save folder the system refuses to examine. The card
// calls must answer CARD_RESULT_IOERROR, which the games turn into their own
// card message. An exception instead ends the process.
#include "Dolphin/card.h"
#include "Dolphin/dvd.h"
#include "randomizer/pc_randomizer.h"
#if !defined(PIKI_P2_HOST)
#include "pc_speedrun.h"
#endif

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

DVDDiskID* DVDGetCurrentDiskID()
{
	static DVDDiskID id {};
	return &id;
}
bool pc_randomizer_menu_pending(void) { return false; }
#if defined(PIKI_P2_HOST)
extern "C" s32 CARDRename(s32 channel, const char* oldName, const char* newName); // not in this game's header
bool pc_host_alloc_active() { return false; }
void pc_host_alloc_set(bool) { }
#else
bool pc_speedrun_active(void) { return false; }
const char* pc_speedrun_card_subdir(void) { return nullptr; }
int pc_speedrun_category(void) { return 0; }
#endif

namespace {

int failures = 0;

void expect(const char* what, s32 got, s32 want)
{
	if (got == want) return;
	std::fprintf(stderr, "FAIL: %s: got %d, want %d\n", what, int(got), int(want));
	++failures;
}

} // namespace

int main()
{
	const auto stamp   = std::chrono::steady_clock::now().time_since_epoch().count();
	const fs::path dir = fs::temp_directory_path() / ("nectar-card-error-" + std::to_string(stamp));
	const fs::path card = dir / "card0";
	fs::create_directories(card);
#if defined(_WIN32)
	_putenv_s("NECTAR_SAVE_DIR", dir.string().c_str());
#else
	setenv("NECTAR_SAVE_DIR", dir.string().c_str(), 1);
#endif

	// The save sequence of the games on a healthy folder.
	CARDFileInfo info {};
	char data[64] = "save";
	expect("create", CARDCreate(0, "~save", 0x2000, &info), CARD_RESULT_READY);
	expect("write", CARDWrite(&info, data, sizeof(data), 0), CARD_RESULT_READY);
	expect("create twice", CARDCreate(0, "~save", 0x2000, &info), CARD_RESULT_EXIST);
	expect("rename", CARDRename(0, "~save", "save"), CARD_RESULT_READY);
	expect("rename a missing file", CARDRename(0, "~save", "other"), CARD_RESULT_NOFILE);
	expect("open", CARDOpen(0, "save", &info), CARD_RESULT_READY);

#if !defined(_WIN32)
	// A link to itself cannot be examined, whoever runs the test.
	fs::create_symlink("~save", card / "~save");
	expect("create over an unreadable entry", CARDCreate(0, "~save", 0x2000, &info), CARD_RESULT_IOERROR);
	expect("rename an unreadable entry", CARDRename(0, "~save", "other"), CARD_RESULT_IOERROR);
	expect("rename onto an unreadable entry", CARDRename(0, "save", "~save"), CARD_RESULT_IOERROR);
	expect("open beside an unreadable entry", CARDOpen(0, "save", &info), CARD_RESULT_READY);
	fs::remove(card / "~save");

	// A folder without access rights. They do not stop the root user.
	fs::permissions(card, fs::perms::none);
	std::error_code refused;
	fs::exists(card / "save", refused);
	if (refused) {
		expect("open without access", CARDOpen(0, "save", &info), CARD_RESULT_NOFILE);
		expect("create without access", CARDCreate(0, "~save", 0x2000, &info), CARD_RESULT_IOERROR);
	}
	fs::permissions(card, fs::perms::owner_all);
	expect("open with access again", CARDOpen(0, "save", &info), CARD_RESULT_READY);
#endif

	std::error_code ignored;
	for (const char* name : { "save", ".meta_save" }) fs::remove(card / name, ignored);
	fs::remove(card, ignored);
	fs::remove(dir, ignored);
	if (failures == 0) std::puts("pc_card_folder_error_test: OK");
	return failures == 0 ? 0 : 1;
}
