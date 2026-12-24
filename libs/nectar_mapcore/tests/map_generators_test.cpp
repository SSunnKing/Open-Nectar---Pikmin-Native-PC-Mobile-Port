// Generadores del juego puestos en un mapa del editor: tienen que llegar al
// mapa compilado, con terreno propio y con un escenario como base. No necesita
// el disco: el .mod de los materiales se fabrica aquí.

#include "nectar_assets/gen.h"
#include "nectar_assets/mesh_mod.h"
#include "nectar_mapcore/compile.h"
#include "nectar_mapcore/map.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
	if (!ok) {
		std::fprintf(stderr, "FAIL: %s\n", what);
		failures++;
	}
}

std::string base64(const std::vector<std::uint8_t>& in)
{
	static const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string out;
	for (std::size_t i = 0; i < in.size(); i += 3) {
		const std::uint32_t n = (std::uint32_t(in[i]) << 16) | (i + 1 < in.size() ? std::uint32_t(in[i + 1]) << 8 : 0u)
		                      | (i + 2 < in.size() ? std::uint32_t(in[i + 2]) : 0u);
		out += k[(n >> 18) & 63];
		out += k[(n >> 12) & 63];
		out += i + 1 < in.size() ? k[(n >> 6) & 63] : '=';
		out += i + 2 < in.size() ? k[n & 63] : '=';
	}
	return out;
}

/// Generador mínimo de un objeto ("bomb"...), como en un .gen.
std::vector<std::uint8_t> itemGenerator(const std::string& name, std::uint8_t carryOver = 0)
{
	std::vector<std::uint8_t> b;
	auto text  = [&](const char* s) { for (int i = 0; i < 4; i++) b.push_back(std::uint8_t(s[i])); };
	auto zeros = [&](int n) { b.insert(b.end(), std::size_t(n), 0); };
	auto s32   = [&](std::int32_t v) { for (int s = 24; s >= 0; s -= 8) b.push_back(std::uint8_t(std::uint32_t(v) >> s)); };
	text("    "), text("0.0v"), zeros(4), zeros(3), b.push_back(carryOver); // nombre, versión, _70, carryOver
	zeros(32 + 12 + 12);                            // nota, posición, desplazamiento
	text("meti"), text("0.0v");                     // los id van al revés en el archivo
	s32(std::int32_t(name.size()));
	for (char c : name) b.push_back(std::uint8_t(c));
	s32(-1);
	text("tnip"), text("0.0v"), zeros(12), s32(-1);
	text("eno1"), text("0.0v"), s32(-1);
	return b;
}

} // namespace

int main()
{
	using namespace nectar;

	// Un .mod cualquiera con materiales de sobra para los índices del suelo,
	// las paredes y el agua.
	MeshModInput in;
	in.positions = { { 0, 0, 0 }, { 10, 0, 0 }, { 0, 0, 10 } };
	in.normals   = { { 0, 1, 0 } };
	in.uvs       = { { 0, 0 } };
	for (int i = 0; i < 40; i++) {
		MeshModMaterial m;
		m.texture.resize(8, 8);
		in.materials.push_back(m);
		in.tris.push_back({ { 0, 2, 1 }, { 0, 0, 0 }, { 0, 0, 0 }, i });
	}
	std::vector<std::uint8_t> mod;
	std::string error;
	check(writeMeshMod(in, mod, error), "the stand-in .mod is written");
	auto read = [&](const std::string& path, std::vector<std::uint8_t>& out) {
		if (path.size() > 4 && path.compare(path.size() - 4, 4, ".mod") == 0) {
			out = mod;
			return true;
		}
		const std::string ini = "new_map\n{\n\tmap_file courses/x.mod\n}\n";
		out.assign(ini.begin(), ini.end());
		return true;
	};

	for (int course = 0; course < 2; course++) {
		MapDoc doc    = defaultMapDoc();
		doc.symmetric = false;
		if (course) doc.course = "courses/practice/practice.mod";
		DocGen bomb, gate, plant;
		bomb.data  = base64(itemGenerator("bomb"));
		bomb.x     = 100;
		gate.data  = base64(itemGenerator("sluice hard", 1)); // GENCARRY_SaveGenerator
		plant.file = "plants";
		plant.data = base64(itemGenerator("weeds"));
		doc.gens   = { bomb, gate, plant };

		MapData map;
		check(expandMap(doc, map, error, false), "the map with generators expands");
		CompiledMap out;
		if (!compileMap(map, read, "courses/vsarena/arena.mod", out, error)) {
			std::fprintf(stderr, "compile: %s\n", error.c_str());
			check(false, "the map with generators compiles");
			continue;
		}
		GenFile gen;
		check(parseGen(out.genDefault.data(), out.genDefault.size(), gen, error) && gen.generators.size() == 1 && gen.generators[0].object.name == "bomb"
		          && gen.generators[0].pos.x == 100.0f,
		      course ? "a game level keeps its item generators" : "editor terrain keeps its item generators");
		check(parseGen(out.genInit.data(), out.genInit.size(), gen, error) && gen.generators.size() == 1 && gen.generators[0].object.name == "sluice hard",
		      "a generator that is saved between days goes to init.gen, and only there");
		check(parseGen(out.genPlants.data(), out.genPlants.size(), gen, error) && gen.generators.size() == 1,
		      course ? "a game level keeps its plant generators" : "editor terrain keeps its plant generators");
	}

	for (std::size_t kind = 0; kind < objectKinds().size(); kind++) {
		const bool gate = std::string(objectKinds()[kind].id).rfind("gate_", 0) == 0;
		check((gateLife(int(kind)) > 0.0f) == gate, "every breakable gate has health, and nothing else does");
	}
	check(gateLife(MAPOBJ_GateBomb) <= 120.0f, "one bomb rock opens a stone gate");

	if (failures) return 1;
	std::printf("map_generators_test: OK\n");
	return 0;
}
