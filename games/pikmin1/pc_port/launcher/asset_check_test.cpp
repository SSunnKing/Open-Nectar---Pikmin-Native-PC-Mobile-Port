// assetsReady() (asset_check.h) sobre instalaciones falsas: completa, sin un
// paquete obligatorio, sin plants (issue #70 del fork) y una PAL, que no lo lleva.
// Pikmin 2: complete, missing files the game needs, and missing movies.

#include "asset_check.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

namespace {

void check(bool condition, const char* message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

void touch(const fs::path& path)
{
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << 'x';
}

void touchArchive(const fs::path& archives, const std::string& name)
{
    touch(archives / (name + ".arc"));
    touch(archives / (name + ".dir"));
}

// Lo que deja el instalador: marcador, parametros y los paquetes que abre
// GameSetupSection::preCacheShapes, mas los de idioma de cada region.
fs::path makeInstall(const fs::path& root, bool pal)
{
    fs::remove_all(root);
    const fs::path assets = root / "assets";
    touch(assets / ".pikmin-assets");
    touch(assets / "dataDir/parms/gamePrms.bin");
    const fs::path archives = assets / "dataDir/archives";
    for (const char* name : { "tekis", "bosses", "tekipara", "tekikey", "ufopartsbin", "bridges",
                              "gates", "bomb", "rope", "water", "fl_water", "pelletsbin",
                              "pikihead", "effshapes", "weeds", "goal" }) {
        touchArchive(archives, name);
    }
    if (pal) {
        fs::create_directories(assets / "dataDir/screen/ger_tex");
        for (const char* name : { "blo__eng", "blo__fre", "blo__ger", "blo__spa", "blo__ita" })
            touchArchive(archives, name);
    } else {
        touchArchive(archives, "blo_eng");
        touchArchive(archives, "plants");
    }
    return archives;
}

void write(const fs::path& path, const std::string& bytes)
{
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes;
}

const std::string kThp("THP\0data", 8);

fs::path makePikmin2(const fs::path& root)
{
    fs::remove_all(root);
    const fs::path assets = root / "assets";
    touch(assets / ".pikmin2-assets");
    touch(assets / "user/file");
    touch(assets / "AudioRes/Conductor.arc");
    touch(assets / "AudioRes/Seqs/file");
    touch(assets / "message/font_foreign.szs");
    for (const char* name : { "opening1", "opening2", "ending1", "ending2", "staffroll", "play1", "play2", "play3",
                              "play4", "play5", "play6", "crime" })
        write(assets / "thp" / (std::string(name) + ".thp"), kThp);
    return assets;
}

bool contains(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

void testPikmin2(const fs::path& root)
{
    using namespace pikmin::launcher;
    fs::path assets = makePikmin2(root);
    check(pikmin2AssetsReady(root), "complete Pikmin 2 is ready");
    check(missingPikmin2Movies(assets).empty(), "complete Pikmin 2 has every movie");
    check(pikmin2InstallNotice(root).empty(), "complete Pikmin 2 needs no notice");

    for (const char* lost : { "user", "AudioRes/Conductor.arc", "AudioRes/Seqs", "message/font_foreign.szs" }) {
        assets = makePikmin2(root);
        fs::remove_all(assets / lost);
        check(pikmin2Marked(root) && !pikmin2AssetsReady(root), "Pikmin 2 without a needed file is not ready");
        check(contains(pikmin2InstallNotice(root), "Install it again"), "the notice asks for the repair");
    }

    assets = makePikmin2(root);
    fs::remove(assets / ".pikmin2-assets");
    check(!pikmin2AssetsReady(root), "Pikmin 2 without its marker is not ready");
    check(pikmin2InstallNotice(root).empty(), "no notice when Pikmin 2 is not installed");

    // Absent, empty, and the right size but all zeros.
    assets = makePikmin2(root);
    fs::remove(assets / "thp/opening1.thp");
    check(pikmin2AssetsReady(root), "a missing movie does not break the install");
    check(missingPikmin2Movies(assets) == std::vector<std::string> { "opening1.thp" }, "only opening1.thp is missing");
    check(contains(pikmin2InstallNotice(root), "missing: opening1.thp. "), "the notice names the movie");
    write(assets / "thp/opening1.thp", "");
    check(missingPikmin2Movies(assets).size() == 1, "an empty movie counts as missing");
    write(assets / "thp/opening1.thp", std::string(48, '\0'));
    check(missingPikmin2Movies(assets).size() == 1, "a movie of zeros counts as missing");

    fs::remove_all(assets / "thp");
    check(missingPikmin2Movies(assets).size() == 12, "no thp folder: all 12 movies are missing");
    check(contains(pikmin2InstallNotice(root), "ending1.thp and 9 more. "), "a long list stays short");
    fs::remove_all(root);
}

} // namespace

int main()
{
    using pikmin::launcher::assetsReady;
    const fs::path root = fs::temp_directory_path() / "pikmin_asset_check_test";

    fs::path archives = makeInstall(root, false);
    check(assetsReady(root), "complete USA install is ready");

    fs::remove(archives / "tekis.arc");
    check(!assetsReady(root), "missing tekis.arc needs repair");

    archives = makeInstall(root, false);
    fs::remove(archives / "plants.arc");
    check(!assetsReady(root), "missing plants.arc needs repair");

    archives = makeInstall(root, false);
    fs::remove(archives / "plants.dir");
    check(!assetsReady(root), "missing plants.dir needs repair");

    archives = makeInstall(root, true);
    check(assetsReady(root), "PAL install without plants is ready");

    fs::remove(archives / "blo__ger.arc");
    check(!assetsReady(root), "missing PAL language archive needs repair");

    fs::remove_all(root);
    testPikmin2(root);
    std::cout << "asset_check_test: ok\n";
    return 0;
}
