// A save imported by the launcher must come back from the card layer with the
// game identity the game compares it against, whatever region it came from.
#include "gci_save_import.h"

#include "Dolphin/card.h"
#include "Dolphin/dvd.h"
#include "pc_speedrun.h"
#include "randomizer/pc_randomizer.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace L = pikmin::launcher;

// The ID dvd_stubs.cpp reports in every Pikmin build, European included.
static DVDDiskID sDiskID = { { 'G', 'P', 'I', 'E' }, { '0', '1' }, 0, 1, 0, 0, { 0 } };
DVDDiskID* DVDGetCurrentDiskID() { return &sDiskID; }
bool pc_speedrun_active(void) { return false; }
const char* pc_speedrun_card_subdir(void) { return nullptr; }
int pc_speedrun_category(void) { return PC_SR_CAT_ALL_PARTS; }
bool pc_randomizer_menu_pending(void) { return false; }

namespace {

int failures = 0;

void check(bool ok, const std::string& what)
{
	if (ok) return;
	std::fprintf(stderr, "FAIL: %s\n", what.c_str());
	++failures;
}

// Imports a one-block .gci of `discId` into the card, the way the launcher does.
bool import(const fs::path& root, const fs::path& card0, const std::string& discId, const std::string& saveName, char fill)
{
	std::vector<char> gci(L::kGciHeaderSize + L::kCardBlockSize, fill);
	std::memset(gci.data(), 0, L::kGciHeaderSize);
	std::memcpy(gci.data(), discId.data(), 6);
	std::memcpy(gci.data() + 8, saveName.c_str(), saveName.size());
	gci[0x39] = 1; // big-endian block count
	const fs::path picked = root / (discId + ".gci");
	std::ofstream(picked, std::ios::binary).write(gci.data(), std::streamsize(gci.size()));

	L::PreparedSave save;
	std::string message;
	return L::prepareSaveImport(picked, discId, card0, save, message) == L::PrepareResult::Ready
	    && L::importPreparedSave(save, card0, true, message);
}

// Finds a file by name and by game identity, like MemoryCard::checkUseFile().
s32 findOwn(const char* saveName)
{
	const DVDDiskID* disk = DVDGetCurrentDiskID();
	for (s32 i = 0; i < CARD_MAX_FILE; i++) {
		CARDStat stat;
		if (CARDGetStatus(0, i, &stat) < 0) continue;
		if (std::memcmp(stat.gameName, disk->gameName, 4) != 0 || std::memcmp(stat.company, disk->company, 2) != 0) continue;
		if (std::strcmp(stat.fileName, saveName) == 0) return i;
	}
	return -1;
}

} // namespace

int main()
{
	const auto stamp    = std::chrono::steady_clock::now().time_since_epoch().count();
	const fs::path root = fs::temp_directory_path() / ("nectar-card-identity-" + std::to_string(stamp));
	const fs::path card0 = root / "card0";
	fs::create_directories(card0);
	// Read once per process, so it has to be set before the first card call.
#if defined(_WIN32)
	_putenv_s("NECTAR_SAVE_DIR", root.string().c_str());
#else
	setenv("NECTAR_SAVE_DIR", root.string().c_str(), 1);
#endif

	char fill = 'A';
	for (const char* discId : { "GPIE01", "GPIP01", "GPIJ01" }) {
		const std::string label = std::string(discId) + ": ";
		check(import(root, card0, discId, "Pikmin dataFile", ++fill), label + "imported");
		const s32 fileNo = findOwn("Pikmin dataFile");
		check(fileNo >= 0, label + "the game recognises the save");
		CARDFileInfo info;
		std::vector<char> data(L::kCardBlockSize);
		check(CARDFastOpen(0, fileNo, &info) == CARD_RESULT_READY
		          && CARDRead(&info, data.data(), s32(data.size()), 0) >= 0
		          && data == std::vector<char>(L::kCardBlockSize, fill),
		      label + "the game reads the imported data");
	}

	// Both games share the card folder: a Pikmin 2 save keeps its own identity.
	for (const char* discId : { "GPVE01", "GPVP01" }) {
		check(import(root, card0, discId, "Pikmin2_SaveData", ++fill), std::string(discId) + ": imported");
		check(findOwn("Pikmin2_SaveData") < 0, std::string(discId) + ": a Pikmin 2 save stays foreign");
	}

	std::error_code ignored;
	fs::remove_all(root, ignored);
	if (failures == 0) std::puts("card_identity_test: ok");
	return failures == 0 ? 0 : 1;
}
