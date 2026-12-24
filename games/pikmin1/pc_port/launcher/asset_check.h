#pragma once

// Comprobacion de una instalacion extraida: el marcador, los parametros y los
// paquetes que el juego abre al arrancar. Sin ventana ni dialogos, para que
// asset_check_test la pruebe con carpetas falsas.

#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace pikmin::launcher {

inline bool assetsReady(const std::filesystem::path& dataRoot)
{
    namespace fs = std::filesystem;
    const fs::path assets = dataRoot / "assets";
    if (!fs::is_regular_file(assets / ".pikmin-assets")
        || !fs::is_directory(assets / "dataDir")
        || !fs::is_regular_file(assets / "dataDir/parms/gamePrms.bin")) {
        return false;
    }

    // El marcador por si solo no garantiza que una extraccion interrumpida o
    // una copia manual conserve los paquetes que el juego abre al arrancar.
    // Sin cualquiera de estos pares el ejecutable terminaba en ERROR dentro de
    // parseArchiveDirectory (issue #151); el launcher debe ofrecer reparar la
    // instalacion antes de iniciarlo.
    static const char* requiredArchives[] = {
        "tekis", "bosses", "tekipara", "tekikey", "ufopartsbin", "bridges",
        "gates", "bomb", "rope", "water", "fl_water", "pelletsbin",
        "pikihead", "effshapes", "weeds", "goal"
    };
    const fs::path archives = assets / "dataDir/archives";
    for (const char* name : requiredArchives) {
        if (!fs::is_regular_file(archives / (std::string(name) + ".arc"))
            || !fs::is_regular_file(archives / (std::string(name) + ".dir"))) {
            return false;
        }
    }

    // USA usa blo_eng; Europa lleva cinco paquetes con doble guion bajo.
    // Validarlos tambien evita que cambiar el idioma convierta una instalacion
    // parcialmente copiada en el mismo abort de archivo ausente.
    const bool pal = fs::is_directory(assets / "dataDir/screen/ger_tex");
    static const char* palLanguages[] = { "blo__eng", "blo__fre", "blo__ger", "blo__spa", "blo__ita" };
    const char* const* languages = pal ? palLanguages : nullptr;
    const size_t languageCount   = pal ? sizeof(palLanguages) / sizeof(palLanguages[0]) : 0;
    if (!pal) {
        if (!fs::is_regular_file(archives / "blo_eng.arc") || !fs::is_regular_file(archives / "blo_eng.dir")) return false;
        // gameSetup.cpp carga plants en todas las versiones salvo PAL
        // (arambundleList, #if defined(VERSION_GPIP01)).
        if (!fs::is_regular_file(archives / "plants.arc") || !fs::is_regular_file(archives / "plants.dir")) return false;
    }
    for (size_t i = 0; i < languageCount; i++) {
        const std::string name = languages[i];
        if (!fs::is_regular_file(archives / (name + ".arc")) || !fs::is_regular_file(archives / (name + ".dir"))) return false;
    }
    return true;
}

// Pikmin 2. The marker is the last thing the installer writes, so with it a
// folder is a finished install, even if files were lost afterwards.
inline bool pikmin2Marked(const std::filesystem::path& gameDirectory)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(gameDirectory / "assets/.pikmin2-assets", ec);
}

// What the game opens at boot and trimmed or damaged copies lack.
inline bool pikmin2FilesPresent(const std::filesystem::path& assets)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    return fs::is_directory(assets / "user", ec) && fs::is_regular_file(assets / "AudioRes/Conductor.arc", ec)
        && fs::is_directory(assets / "AudioRes/Seqs", ec) && fs::is_regular_file(assets / "message/font_foreign.szs", ec);
}

inline bool pikmin2AssetsReady(const std::filesystem::path& gameDirectory)
{
    return pikmin2Marked(gameDirectory) && pikmin2FilesPresent(gameDirectory / "assets");
}

// Installed once, but cannot start until it is installed again over itself.
inline bool pikmin2NeedsRepair(const std::filesystem::path& gameDirectory)
{
    return pikmin2Marked(gameDirectory) && !pikmin2FilesPresent(gameDirectory / "assets");
}

// Movies both regions play that are absent, empty or not a THP file. The game
// boots without them, so they do not make an install count as broken.
inline std::vector<std::string> missingPikmin2Movies(const std::filesystem::path& assets)
{
    std::vector<std::string> missing;
    for (const char* name : { "opening1", "opening2", "ending1", "ending2", "staffroll", "play1", "play2", "play3",
                              "play4", "play5", "play6", "crime" }) {
        const std::string file = std::string(name) + ".thp";
        std::ifstream in(assets / "thp" / file, std::ios::binary);
        char magic[4] = {};
        if (!in.read(magic, sizeof magic) || std::memcmp(magic, "THP\0", 4) != 0) missing.push_back(file);
    }
    return missing;
}

// What to tell the player about an installed Pikmin 2, or empty when it is
// complete or not installed. Short: the home screen notice holds two lines.
inline std::string pikmin2InstallNotice(const std::filesystem::path& gameDirectory)
{
    if (!pikmin2Marked(gameDirectory)) return {};
    if (pikmin2NeedsRepair(gameDirectory))
        return "Pikmin 2 is missing game files. Install it again to repair it. Your saves stay.";
    const std::vector<std::string> movies = missingPikmin2Movies(gameDirectory / "assets");
    if (movies.empty()) return {};
    std::string text = "Pikmin 2 movies missing: ";
    const size_t named = movies.size() > 4 ? 3 : movies.size();
    for (size_t i = 0; i < named; i++) text += (i ? ", " : "") + movies[i];
    if (named < movies.size()) text += " and " + std::to_string(movies.size() - named) + " more";
    return text + ". To restore them, delete pikmin2/assets and install again from a full disc image.";
}

} // namespace pikmin::launcher
