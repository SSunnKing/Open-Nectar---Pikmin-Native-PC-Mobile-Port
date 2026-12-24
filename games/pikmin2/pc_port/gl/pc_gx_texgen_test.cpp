#include "pc_gx_texgen.h"

#include <cstdio>
#include <cstring>

namespace {
int failures;

void expect(bool ok, const char* message)
{
	if (!ok) {
		std::fprintf(stderr, "FAIL: %s\n", message);
		++failures;
	}
}

// What genTc decides for a position texgen: matrix index register + the
// index the vertex carries (-1 when the stream has none).
bool readsEyePos(unsigned mtxIdx, int vertexIdx)
{
	return gxTexgenReadsEyePos(pc_gx_pos_texgen_mode(mtxIdx), vertexIdx);
}
} // namespace

int main()
{
	// No per-vertex index: the register decides.
	expect(readsEyePos(0, -1), "register 0 is a position matrix");
	expect(readsEyePos(27, -1), "register 27 is a position matrix");
	expect(!readsEyePos(30, -1), "register 30 is TEXMTX0 (water, JPA)");
	expect(!readsEyePos(33, -1), "register 33 is TEXMTX1 (glass treasures)");
	expect(!readsEyePos(60, -1), "register 60 is the identity");

	// A per-vertex index wins over the register, as on the hardware.
	expect(readsEyePos(0, 0) && readsEyePos(0, 27), "the Waterwraith's body: TEX0MTXIDX == PNMTXIDX");
	expect(readsEyePos(30, 3), "vertex index below 30 over a texture register");
	expect(!readsEyePos(0, 30) && !readsEyePos(0, 57), "vertex index from 30 on over a position register");

	// Every other uTcMode value keeps its own source.
	for (int mode = 0; mode <= 17; ++mode) {
		if (mode == PC_GX_TEXGEN_POS) continue;
		for (int vertexIdx = -1; vertexIdx < 64; ++vertexIdx)
			expect(!gxTexgenReadsEyePos(mode, vertexIdx), "only position sources read the eye-space position");
	}

	// The shader gets plain GLSL: every macro expanded.
	expect(std::strstr(PC_GX_TEXGEN_READS_EYE_POS_GLSL, "PC_GX") == nullptr, "macros must be expanded in the GLSL text");
	expect(std::strncmp(PC_GX_TEXGEN_READS_EYE_POS_GLSL, "bool gxTexgenReadsEyePos(int mode, int vIdx)", 44) == 0,
	       "the GLSL text starts with the function");

	if (failures != 0) return 1;
	std::puts("GX position texgen: ok");
	return 0;
}
