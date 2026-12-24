// A movie that is missing or damaged must end like any other: the game panics
// when THPPlayerOpen fails, and waits for ActivePlayer.mState == 3 to go on.
// Drives the real pc_thp.cpp with a fake clock. Pictures are only counted.

#include "types.h"
#include "Dolphin/gx.h"
#include "Dolphin/mtx.h"
#include "THP/THPPlayer.h"
#include "gl/pc_gfx.h"
#include "stb_image.h"

#include <SDL.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<u8>;

constexpr u32 kFrames = 30, kFirstFrame = 0x60, kFrameSize = 0x40;
constexpr int kNoPicture = -1, kPanics = -2, kNeverEnds = -3;

Uint32 sTicks = 1000;
int sFailures = 0;

void put32(Bytes& b, u32 at, u32 v)
{
	for (int i = 0; i < 4; i++) b[at + i] = u8(v >> (24 - 8 * i));
}

// One silent second at 30 fps. A picture is just the JPEG markers the player reads.
Bytes wholeMovie()
{
	Bytes b(kFirstFrame + kFrames * kFrameSize);
	std::memcpy(b.data(), "THP", 4);
	put32(b, 0x04, 0x11000);    // version
	put32(b, 0x10, 0x41F00000); // 30.0f
	put32(b, 0x14, kFrames);
	put32(b, 0x18, kFrameSize);
	put32(b, 0x20, 0x30); // component table: one, of type 0 (video), 16x16
	put32(b, 0x28, kFirstFrame);
	put32(b, 0x30, 1);
	put32(b, 0x44, 16);
	put32(b, 0x48, 16);
	for (u32 at = kFirstFrame; at < b.size(); at += kFrameSize) {
		put32(b, at, kFrameSize); // size of the next frame
		put32(b, at + 8, 6);      // size of this picture
		put32(b, at + 12, 0xFFD8FFDA);
		put32(b, at + 16, 0x00020000);
	}
	return b;
}

void write(const char* name, const Bytes& b)
{
	std::ofstream out(std::string("assets/thp/") + name, std::ios::binary);
	out.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
}

// Plays a movie like sysGCU/pikmin2THPPlayer.cpp. Returns the last picture shown.
// The Extras menu asks to play on every update, just before it looks for the end.
int play(const std::string& path, bool extrasMenu)
{
	THPPlayerInit(0);
	if (!THPPlayerOpen(path.c_str(), FALSE) || !THPPlayerPrepare(0, 0, 0) || !THPPlayerPlay()) return kPanics;
	int picture = kNoPicture;
	for (int draws = 0;; draws++) {
		if (extrasMenu) THPPlayerPlay();
		if (ActivePlayer.mState == 3) break;
		if (draws == 300) return kNeverEnds;
		picture = THPPlayerDrawCurrentFrame(nullptr, 0, 0, 16, 16);
		sTicks += 17;
	}
	THPPlayerStop();
	THPPlayerClose();
	THPPlayerQuit();
	return picture;
}

void check(const char* name, int expected)
{
	for (bool extrasMenu : { false, true }) {
		const int got = play(std::string("/thp/") + name, extrasMenu);
		if (got == expected) continue;
		std::printf("FAIL: %s%s: %d instead of %d (-2 panics, -3 never ends)\n", name, extrasMenu ? " in the Extras menu" : "", got,
		            expected);
		sFailures++;
	}
}

} // namespace

int main()
{
	namespace fs = std::filesystem;
	const auto stamp        = std::chrono::steady_clock::now().time_since_epoch().count();
	const fs::path root     = fs::temp_directory_path() / ("p2_thp_test_" + std::to_string(stamp));
	const fs::path previous = fs::current_path();
	fs::create_directories(root / "assets/thp");
	fs::current_path(root);

	const Bytes whole = wholeMovie();
	const auto tenth  = whole.begin() + kFirstFrame + 10 * kFrameSize;
	Bytes hole        = whole;
	std::fill(hole.begin() + (tenth - whole.begin()), hole.end() - 5 * kFrameSize, u8(0));
	write("whole.thp", whole);
	write("empty.thp", Bytes());
	write("zeros.thp", Bytes(whole.size()));
	write("header.thp", Bytes(whole.begin(), whole.begin() + kFirstFrame));
	write("cut.thp", Bytes(whole.begin(), tenth + 7));
	write("hole.thp", hole);

	check("whole.thp", kFrames - 1);
	check("missing.thp", kNoPicture);
	check("empty.thp", kNoPicture);
	check("zeros.thp", kNoPicture);
	check("header.thp", kNoPicture);
	check("cut.thp", 9);
	check("hole.thp", 9);
	check("whole.thp", kFrames - 1); // the others left nothing behind

	fs::current_path(previous);
	fs::remove_all(root);
	std::printf("p2_thp_test: %d failures\n", sFailures);
	return sFailures ? 1 : 0;
}

// ── What pc_thp.cpp calls outside itself ────────────────────────────────────
Uint32 SDL_GetTicks(void) { return sTicks; } // renamed for this target in CMakeLists.txt

stbi_uc* stbi_load_from_memory(stbi_uc const* data, int, int* w, int* h, int*, int)
{
	if (data[1] != 0xD8) return nullptr; // no start of image
	*w = *h = 1;
	return static_cast<stbi_uc*>(std::calloc(1, 4));
}
const char* stbi_failure_reason(void) { return "stub"; }
void stbi_image_free(void* pixels) { std::free(pixels); }

void GXBegin(GXPrimitive, GXVtxFmt, u16) { }
void GXClearVtxDesc() { }
void GXLoadPosMtxImm(Mtx, u32) { }
void GXLoadTexObj(GXTexObj*, GXTexMapID) { }
void GXSetAlphaCompare(GXCompare, u8, GXAlphaOp, GXCompare, u8) { }
void GXSetBlendMode(GXBlendMode, GXBlendFactor, GXBlendFactor, GXLogicOp) { }
void GXSetCullMode(GXCullMode) { }
void GXSetCurrentMtx(u32) { }
void GXSetNumChans(u8) { }
void GXSetNumIndStages(u8) { }
void GXSetNumTevStages(u8) { }
void GXSetNumTexGens(u8) { }
void GXSetTevDirect(GXTevStageID) { }
void GXSetTevOp(GXTevStageID, GXTevMode) { }
void GXSetTevOrder(GXTevStageID, GXTexCoordID, GXTexMapID, GXChannelID) { }
void GXSetTexCoordGen2(GXTexCoordID, GXTexGenType, GXTexGenSrc, u32, GXBool, u32) { }
void GXSetVtxAttrFmt(GXVtxFmt, GXAttr, GXCompCnt, GXCompType, u8) { }
void GXSetVtxDesc(GXAttr, GXAttrType) { }
void GXSetZMode(GXBool, GXCompare, GXBool) { }
void PSMTXIdentity(Mtx) { }
void pc_gfx_end(void) { }
void pc_gfx_init_tex_obj_rgba(GXTexObj*, void*, u16, u16, GXTexWrapMode, GXTexWrapMode) { }
void pc_gfx_position(f32, f32, f32) { }
void pc_gfx_set_post_suppressed(int) { }
void pc_gfx_texcoord(f32, f32) { }
