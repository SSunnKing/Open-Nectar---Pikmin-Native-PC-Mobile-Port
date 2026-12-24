/**
 * @file pc_p2_custom_character_heap_test.cpp
 * @brief Custom character data must not live in a section heap.
 *
 * Pikmin 2's global operator new (JKRHeap.cpp) allocates from
 * JKRHeap::sCurrentHeap. The lists of installed characters, their packs and
 * the models bound to them last for the whole run, so they must not come from
 * there: the menu that draws the Captains screen frees its heap before the
 * level loads, and creating the captains would then walk maps in that memory.
 *
 * This test links the real heap and the real custom character code. It uses a
 * captain and a Pikmin the way the menu and the level do, with a heap current,
 * and expects every byte of that heap back. GX, J3D and the renderer are
 * stubs, so nothing reaches a screen.
 */

#include "pc_p2_captains.h"
#include "pc_p2_custom_characters.h"
#include "mods/pc_p2_pikmin_models.h"

#include "JSystem/J3D/J3DJoint.h"
#include "JSystem/J3D/J3DModel.h"
#include "JSystem/J3D/J3DSys.h"
#include "JSystem/JKernel/JKRHeap.h"
#include "JSystem/JUtility/JUTConsole.h"
#include "Dolphin/OS/OSAlloc.h"
#include "Dolphin/gx.h"
#include "gl/pc_gfx.h"
#include "settings/pc_settings.h"

#include "nectar_assets/nhm.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

static const char* const kBone = "bone";
static int sPartsDrawn         = 0;

// ── Stubs for what the heap and the drawing code reference ───────────────────

void JUTReportConsole(const char*) { }
void JUTReportConsole_f(const char*, ...) { }
void JUTWarningConsole(const char*) { }
void JUTWarningConsole_f(const char*, ...) { }
void OSPanic(const char* file, int line, const char*, ...)
{
	std::printf("OSPanic %s:%d\n", file, line);
	std::abort();
}
void* OSGetArenaHi(void) { return nullptr; }
void* OSGetArenaLo(void) { return nullptr; }
void OSSetArenaHi(void*) { }
void OSSetArenaLo(void*) { }
void* OSInitAlloc(void* arenaStart, void*, int) { return arenaStart; }
void OSInitMutex(OSMutex*) { }
void OSLockMutex(OSMutex*) { }
void OSUnlockMutex(OSMutex*) { }

extern "C" {
void pc_os_release_sync_range(const void*, const void*) { }
void pc_os_release_mutex_range(const void*, const void*) { }
void* pcSceneOverlapping(void*, unsigned) { return nullptr; }
int stbi_zlib_decode_noheader_buffer(char*, int, const char*, int) { return -1; }

const char* pc_settings_get_pikmin_model(int) { return "pom"; }

unsigned pc_gfx_frame_serial(void) { return 1; }
void pc_gfx_init_tex_obj_rgba(GXTexObj*, void*, u16, u16, GXTexWrapMode, GXTexWrapMode) { }
void pc_gfx_begin(GXPrimitive, GXVtxFmt, u16) { }
void pc_gfx_position(f32, f32, f32) { }
void pc_gfx_normal(f32, f32, f32) { }
void pc_gfx_texcoord(f32, f32) { }
void pc_gfx_end(void) { sPartsDrawn++; }

void GXClearVtxDesc() { }
void GXLoadNrmMtxImm(Mtx, u32) { }
void GXLoadPosMtxImm(Mtx, u32) { }
void GXLoadTexObj(GXTexObj*, GXTexMapID) { }
void GXSetAlphaCompare(GXCompare, u8, GXAlphaOp, GXCompare, u8) { }
void GXSetBlendMode(GXBlendMode, GXBlendFactor, GXBlendFactor, GXLogicOp) { }
void GXSetChanCtrl(GXChannelID, GXBool, GXColorSrc, GXColorSrc, u32, GXDiffuseFn, GXAttnFn) { }
void GXSetChanMatColor(GXChannelID, GXColor) { }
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
}

J3DSys::J3DSys() { }
J3DSys j3dSys;
u8* J3DShape::sOldVcdVatCmd;
void J3DDisplayListObj::callDL() const { }
const char* JUTNameTab::getName(u16) const { return kBone; }
void J3DMaterial::initialize() { }
void J3DMaterial::calc(const Mtx) { }
void J3DMaterial::calcDiffTexMtx(const Mtx) { }
void J3DMaterial::makeDisplayList() { }
void J3DMaterial::makeSharedDisplayList() { }
void J3DMaterial::load() { }
void J3DMaterial::loadSharedDL() { }
void J3DMaterial::patch() { }
void J3DMaterial::diff(u32) { }
void J3DMaterial::reset() { }
void J3DMaterial::change() { }

// ── Test ─────────────────────────────────────────────────────────────────────
namespace {

int sFailures = 0;

void check(bool condition, const char* what)
{
	if (!condition) {
		std::printf("FAIL: %s\n", what);
		++sFailures;
	}
}

// A folder of Load/: one bone, one triangle and a 1x1 texture.
void install(const fs::path& dir, const std::string& target, const std::string& skeleton)
{
	fs::create_directories(dir);
	std::ofstream(dir / "character.json")
	    << "{\"format\":2,\"name\":\"Test\",\"target\":\"" + target + "\",\"skeleton\":\"" + skeleton + "\"}";

	const u32 header[] = { 3, 1, 1, nectar::kNhmModelRetarget }; // version, bones, parts, flags
	const u32 part[]   = { 3, 1, 1, 4, 0 };                      // vertices, width, height, texture bytes, flags
	const std::string bind(16 * sizeof(float), '\0'), vertices(3 * sizeof(nectar::NhmVertex), '\0'), texture(4, '\0');
	std::ofstream nhm(dir / "model.nhm", std::ios::binary);
	nhm << "NHM1";
	nhm.write(reinterpret_cast<const char*>(header), sizeof(header));
	nhm << char(std::strlen(kBone)) << kBone << bind;
	nhm.write(reinterpret_cast<const char*>(part), sizeof(part));
	nhm << vertices << texture;
}

template <typename T> T* zeroed()
{
	return static_cast<T*>(std::memset(JKRHeap::alloc(sizeof(T), 0x10, nullptr), 0, sizeof(T)));
}

// The first packet of a model with one joint. Only the fields that the code
// under test reads are filled in.
J3DMatPacket* loadModel()
{
	static J3DMaterial sMaterial;
	J3DModel* model                         = zeroed<J3DModel>();
	model->mModelData                       = zeroed<J3DModelData>();
	model->mModelData->mJointTree.mJointCnt = 1;
	model->mModelData->mJointTree.mRootNode = zeroed<J3DJoint>();
	model->mModelData->mJointTree.mNametab  = zeroed<JUTNameTab>();
	model->mMtxBuffer                       = zeroed<J3DMtxBuffer>();
	model->mMtxBuffer->mWorldMatrices       = zeroed<Mtx>();
	J3DMatPacket* packet                    = zeroed<J3DMatPacket>();
	packet->mMaterial                       = &sMaterial;
	packet->mDisplayList                    = zeroed<J3DDisplayListObj>();
	packet->mShapePacket                    = zeroed<J3DShapePacket>();
	packet->mShapePacket->mModel            = model;
	return packet;
}

} // namespace

int main()
{
	const fs::path previous = fs::current_path();
	const fs::path game     = fs::temp_directory_path() / "p2_custom_character_heap_test";
	std::error_code ec;
	fs::remove_all(game, ec);
	install(game / "Load/Characters/nox", "captain", "olimar");
	install(game / "Load/Pikmin/pom", "pikmin_all", "pikmin");
	fs::current_path(game);

	// A heap without a parent makes itself the current one.
	const u32 kHeapSize = 1u << 20;
	void* memory        = std::malloc(kHeapSize);
	JKRExpHeap* heap    = new (memory) JKRExpHeap((u8*)memory + 0x100, kHeapSize - 0x100, nullptr, false);
	JKRHeap::sRootHeap  = heap;

	J3DMatPacket* captain = loadModel();
	J3DMatPacket* pikmin  = loadModel();
	const u32 before      = heap->getTotalFreeSize();

	// Opening the Captains screen, then NaviMgr::setupNavi.
	pc_p2_custom_characters_scan();
	pc_p2_custom_bind_model(captain->mShapePacket->mModel, pc_p2_custom_character_model(PC_P2_CHAR_CUSTOM_FIRST));
	pc_p2_custom_draw_packet(captain);

	// PikiMgr::loadBmd, then a Pikmin and its leaf.
	unsigned char rgb[3];
	J3DModel* pikminModel = pikmin->mShapePacket->mModel;
	pc_p2_custom_bind_model_data(pikminModel->mModelData, pc_p2_pikmin_model_path(1, rgb), rgb);
	check(pc_p2_custom_joint_mtx(pikminModel, 0) != nullptr, "the leaf finds its joint in the pack");
	pc_p2_custom_draw_packet(pikmin);
	check(sPartsDrawn == 2, "both packs are drawn");

	const u32 kept        = before - heap->getTotalFreeSize();
	JKRHeap::sCurrentHeap = nullptr;
	if (kept) std::printf("  %u bytes are still in use\n", unsigned(kept));
	check(kept == 0, "nothing is kept in the section heap");

	fs::current_path(previous);
	fs::remove_all(game, ec);
	if (sFailures) return 1;
	std::printf("p2_custom_character_heap_test: OK\n");
	return 0;
}
