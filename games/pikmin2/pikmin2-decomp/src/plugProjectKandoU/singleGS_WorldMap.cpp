#include "Game/GameSystem.h"
#ifdef PIKI_PC_PORT
#include "JSystem/J2D/J2DPicture.h"
#include "JSystem/JKernel/JKRArchive.h"
#include "og/newScreen/ogUtil.h"
extern "C" void pc_gfx_p2_2d_widen_noclip(int on);
extern f32 gPcHudWideK;
extern f32 gPcHudWideW;
extern f32 gPcHudWideH;

// Pantallas anchas: el marco y la foto del mapa solo existen en el 4:3, asi
// que los laterales llevan la tela de fondo de "Mas cosas" (back_pattern00 de
// omake.szs, teñida con los colores TEV de su material mat_Pbg_v y repetida
// a la misma escala: 10x8 losetas en 720x639). La textura se copia al heap
// del mapa y el archivo se desmonta en seguida.
static J2DPicture* sPcSidesPic = nullptr;

static void pcSidesLoad()
{
	sPcSidesPic = nullptr;
	char buf[PATH_MAX];
	og::newScreen::makeLanguageResName(buf, "omake.szs");
	JKRArchive* arc = JKRMountArchive(buf, JKRArchive::EMM_Mem, nullptr, JKRArchive::EMD_Head);
	if (!arc) return;
	void* res = arc->getResource("timg/back_pattern00.bti");
	const u32 size = res ? arc->getResSize(res) : 0;
	u8* copy = size ? new (32) u8[size] : nullptr;
	if (copy) memcpy(copy, res, size);
	arc->unmount();
	if (!copy) return;
	sPcSidesPic = new J2DPicture(reinterpret_cast<ResTIMG*>(copy));
	// Colores del material al 30 %: en "Mas cosas" la vineta oscurece el borde.
	sPcSidesPic->setBlack(JUtility::TColor(7, 38, 45, 255));
	sPcSidesPic->setWhite(JUtility::TColor(0, 9, 32, 255));
}

// Vineta: cada lateral en dos mitades (arriba/abajo) para que el punto mas
// claro quede en el centro del borde del 4:3 y se apague hacia el borde de
// la pantalla y hacia las esquinas. Los colores de esquina modulan la tela.
static void pcSidesDrawSide(f32 x0, f32 x1, f32 h, bool outerLeft)
{
	const JGeometry::TBox2f tile(0.0f, 0.0f, 72.0f, 80.0f);
	JUtility::TColor edge(0, 0, 0, 255);           // borde de pantalla, arriba/abajo
	JUtility::TColor edgeMid(90, 90, 90, 255);     // borde de pantalla, centro
	JUtility::TColor inner(90, 90, 90, 255);       // borde del 4:3, arriba/abajo
	JUtility::TColor innerMid(255, 255, 255, 255); // borde del 4:3, centro
	const f32 hm = 0.5f * h;
	// Esquinas: 0 arriba-izq, 1 arriba-der, 2 abajo-izq, 3 abajo-der.
	if (outerLeft) {
		sPcSidesPic->setCornerColorRef(edge, inner, edgeMid, innerMid);
		sPcSidesPic->drawOut(JGeometry::TBox2f(x0, 0.0f, x1, hm), tile);
		sPcSidesPic->setCornerColorRef(edgeMid, innerMid, edge, inner);
	} else {
		sPcSidesPic->setCornerColorRef(inner, edge, innerMid, edgeMid);
		sPcSidesPic->drawOut(JGeometry::TBox2f(x0, 0.0f, x1, hm), tile);
		sPcSidesPic->setCornerColorRef(innerMid, edgeMid, inner, edge);
	}
	sPcSidesPic->drawOut(JGeometry::TBox2f(x0, hm, x1, h), tile);
}

static void pcSidesDraw()
{
	if (!sPcSidesPic || gPcHudWideK <= 1.0f) return;
	const f32 w = gPcHudWideW, h = gPcHudWideH, half = 0.5f * w * gPcHudWideK;
	const f32 l = 0.5f * w - half, r = 0.5f * w + half;
	pc_gfx_p2_2d_widen_noclip(1);
	GXSetScissor(0, 0, (u32)w, (u32)h);
	GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
	GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	pcSidesDrawSide(l, 0.0f, h, true);
	pcSidesDrawSide(w, r, h, false);
	pc_gfx_p2_2d_widen_noclip(0);
}
extern "C" void pc_gfx_set_post_allowed(int allowed);
#endif
#include "Game/MoviePlayer.h"
#include "Game/Navi.h"
#include "Game/gamePlayData.h"
#include "Screen/Game2DMgr.h"
#include "Game/SingleGame.h"
#include "kh/khWorldMap.h"
#include "PSSystem/PSGame.h"
#include "PSGame/PikScene.h"
#include "TParticle2dMgr.h"
#include "JSystem/J2D/J2DPrint.h"
#include "nans.h"

static const u32 padding[]    = { 0, 0, 0 };
static const char className[] = "SingleGS_Game";

static int sParentHeapFreeSize;
static int sParentHeapFreeSize_Last;

namespace Game {
namespace SingleGame {

/**
 * @note Address: 0x8021B94C
 * @note Size: 0xE4
 */
SelectState::SelectState()
    : State(SGS_Select)
{
	mController       = new Controller(JUTGamePad::PORT_0);
	mDvdLoadCallback  = new Delegate<SelectState>(this, &SelectState::dvdload);
	mPreviousCourseID = -1;
}

/**
 * @note Address: 0x8021BA30
 * @note Size: 0x98
 */
void SelectState::init(SingleGameSection*, StateArg*)
{
	moviePlayer->reset();
	mState      = SELECTSTATE_Init;
	mParentHeap = nullptr;
	mWMapHeap   = nullptr;
	Screen::gGame2DMgr->mScreenMgr->reset();
	sParentHeapFreeSize_Last = sParentHeapFreeSize;
	sParentHeapFreeSize      = JKRHeap::sCurrentHeap->getFreeSize();
	JKRHeap::sCurrentHeap->getFreeSize();
	JKRHeap::sCurrentHeap->getTotalFreeSize();
	playData->mDeadNaviID.typeView = 0;
	naviMgr->clearDeadCount();
	mNewLevelOpen = false;
}

/**
 * @note Address: 0x8021BAC8
 * @note Size: 0x260
 */
void SelectState::initNext(SingleGameSection* section)
{
	sys->setFrameRate(1);
#ifdef PIKI_PC_PORT
	pc_gfx_set_post_allowed(0); // bloom/SSAO dejaban en negro esta pantalla 2D
#endif
	mState = SELECTSTATE_Load;

	mParentHeap = JKRHeap::sCurrentHeap;
	mParentHeap->getFreeSize();
	sParentHeapFreeSize = mParentHeap->getFreeSize();
	mParentHeap->getFreeSize();
	mParentHeap->getTotalFreeSize();
	mWMapHeap = JKRExpHeap::create(mParentHeap->getFreeSize(), mParentHeap, true);
	mWMapHeap->becomeCurrentHeap();
#ifdef PIKI_PC_PORT
	pcSidesLoad();
#endif

	if (playData->courseOpen(2) && (playData->isStoryFlag(STORY_DebtPaid)) && !playData->courseOpen(3)) {
		playData->openCourse(3);
	}
	if (playData->courseOpen(1)) {
		playData->setDemoFlag(DEMO_First_Globe_Day_End);
		playData->setDemoFlag(DEMO_First_Cave_Return);
	}

	bool anyFirstTimes = false;
	for (int i = 0; i < MAX_LEVELS; i++) {
		if (playData->courseFirstTime(i)) {
			anyFirstTimes = true;
		}
	}
	mNewLevelOpen = anyFirstTimes;

	mWorldMap = new kh::Screen::WorldMap;
	WorldMap::InitArg arg;

	arg.mCurrentDay = gameSystem->mTimeMgr->mDayCount + 1;
	arg.mStages     = stageList;
	arg.mHeap       = mWMapHeap;
	arg.mController = mController;

	if (mPreviousCourseID == -1) {
		arg.mInitialCourseIndex = playData->getCurrentCourseIndex();
	} else {
		arg.mInitialCourseIndex = mPreviousCourseID;
	}

	arg.mHasNewPiklopediaEntries    = playData->mTekiStatMgr.whatsNew();
	arg.mHasNewTreasureHoardEntries = playData->hasPelletZukanWhatsNew();
	arg.mDoNewEntriesEfx            = section->mIsGameStarted;
	section->mIsGameStarted         = true;
	static_cast<Game::WorldMap::Base*>(mWorldMap)->init(arg);

	section->mDisplayWiper = section->mWipeInFader;
	section->mWipeInFader->start(1.0f);

	section->refreshHIO();
	mController->setButtonRepeat((Controller::ANALOG_LEFT | Controller::ANALOG_RIGHT), 30, 1);
	sys->dvdLoadUseCallBack(&section->mDvdThread, mDvdLoadCallback);
}

/**
 * @note Address: 0x8021BD2C
 * @note Size: 0x30C
 */
void SelectState::dvdload()
{
	PSGame::SceneInfo info;
	if (mNewLevelOpen) {
		info.mSceneType = PSGame::SceneInfo::WORLD_MAP_NEWLEVEL;
	} else {
		info.mSceneType = PSGame::SceneInfo::WORLD_MAP_NORMAL;
	}
	info.mCameras = 0;

	JUT_ASSERTLINE(394, PSSystem::getSceneMgr(), "PSGetSceneMgr null\n");

	static_cast<PSGame::PikSceneMgr*>(PSSystem::getSceneMgr())->newAndSetCurrentScene(info);
	static_cast<PSGame::PikSceneMgr*>(PSSystem::getSceneMgr())->doFirstLoad();
	static_cast<PSGame::PikSceneMgr*>(PSSystem::getSceneMgr())->doStartMainSeq();

	if (JKRGetCurrentHeap() != mWMapHeap) {
		JUT_PANICLINE(401, "MOC = Mouse on Cars!\n");
	}

	void* handle = JKRDvdRipper::loadToMainRAM("user/Ebisawa/effect/eff2d_world_map.jpc", nullptr, Switch_0, 0, 0,
	                                           JKRDvdRipper::ALLOC_DIR_TOP, 0, nullptr, nullptr);
	JUT_ASSERTLINE(410, handle, "WORLD_MAP_JPC");
	JPAResourceManager* jpamgr = new JPAResourceManager(handle, JKRGetCurrentHeap());
	JPAEmitterManager* jpaemit = new JPAEmitterManager(1000, 256, JKRGetCurrentHeap(), 8, 8);
	JUT_ASSERTLINE(416, particle2dMgr, "particle2dMgr null\n");
	particle2dMgr->setSceneEmitterAndResourceManager(jpaemit, jpamgr);

	if (JKRGetCurrentHeap() != mWMapHeap) {
		JUT_PANICLINE(420, "MOC = Mouse on Cars!\n");
	}

	JUT_ASSERTLINE(423, mWorldMap, "mWorldMap null\n");
	static_cast<Game::WorldMap::Base*>(mWorldMap)->loadResource();

	if (JKRGetCurrentHeap() != mWMapHeap) {
		JUT_PANICLINE(427, "MOC = Mouse on Cars!\n");
	}
}

/**
 * @note Address: 0x8021C03C
 * @note Size: 0x2AC
 */
void SelectState::exec(SingleGameSection* game)
{
	switch (mState) {
	case SELECTSTATE_Init: {
		initNext(game);
		break;
	}
	case SELECTSTATE_Load: {
		if (game->mDvdThread.mMode == DvdThreadCommand::CM_Completed)
			mState = SELECTSTATE_Draw;
		break;
	}
	default: {
		if (mWMapHeap) {
			game->BaseHIOSection::doUpdate();
			WorldMap::UpdateArg arg;
			arg.mCourseInfo = nullptr;
			arg.mStatus     = WorldMap::WMapUpdate_Null;
			static_cast<Game::WorldMap::Base*>(mWorldMap)->update(arg);

			switch (arg.mStatus) {
			case WorldMap::WMapUpdate_BeginGame: {
				mPreviousCourseID = -1;
				ZukanState* state = static_cast<ZukanState*>(game->mFsm->getState(SGS_Zukan));
				if (state) {
					state->_110 = -1;
					state->_114 = -1;
				}
				if (arg.mCourseInfo) {
					CourseInfo* info     = arg.mCourseInfo;
					game->mIsGameStarted = false;
					playData->setPelletZukanOutOfDateAll();
					playData->mTekiStatMgr.setOutOfDateAll();
					game->mDisplayWiper = game->mWipeInFader;
					game->mWipeInFader->start(4.0f);
					game->mCurrentCourseInfo = info;
					LoadArg larg(0, false, true, false);
					transit(game, SGS_Load, &larg);
				}
				break;
			}
			case WorldMap::WMapUpdate_UnusedZukan: {
				ZukanStateArg sarg;
				sarg.mZukanType = ZukanType_Enemy;
				sarg.mCourseID  = kh::Screen::WorldMap::COURSE_Tutorial;
				transit(game, SGS_Zukan, &sarg);
				break;
			}
			case WorldMap::WMapUpdate_GoToZukanEnemy: {
				ZukanStateArg sarg;
				sarg.mZukanType = ZukanType_Enemy;
				sarg.mCourseID  = kh::Screen::WorldMap::COURSE_Tutorial;
				if (arg.mCourseInfo) {
					sarg.mCourseID    = arg.mCourseInfo->mCourseIndex;
					mPreviousCourseID = sarg.mCourseID;
				} else {
					sarg.mCourseID = kh::Screen::WorldMap::COURSE_Yakushima;
				}
				transit(game, SGS_Zukan, &sarg);
				break;
			}
			case WorldMap::WMapUpdate_ReturnToTitle: {
				mPreviousCourseID = -1;
				ZukanState* state = static_cast<ZukanState*>(game->mFsm->getState(SGS_Zukan));
				if (state) {
					state->_110 = -1;
					state->_114 = -1;
				}
				game->mIsGameStarted = false;
				game->flow_goto_title();
				return;
			}
			case WorldMap::WMapUpdate_GoToZukanItem: {
				ZukanStateArg sarg2;
				sarg2.mZukanType = ZukanType_Item;
				sarg2.mCourseID  = kh::Screen::WorldMap::COURSE_Tutorial;
				if (arg.mCourseInfo) {
					sarg2.mCourseID   = arg.mCourseInfo->mCourseIndex;
					mPreviousCourseID = sarg2.mCourseID;
				} else {
					sarg2.mCourseID = kh::Screen::WorldMap::COURSE_Yakushima;
				}
				transit(game, SGS_Zukan, &sarg2);
				break;
			}
			}
			if (particle2dMgr) {
				particle2dMgr->update();
			}
		}
	}
	}
}

/**
 * @note Address: 0x8021C2EC
 * @note Size: 0x2D0
 */
void SelectState::draw(SingleGameSection* game, Graphics& gfx)
{
	if (mWMapHeap && mState == SELECTSTATE_Draw) {
		gfx.mOrthoGraph.setPort();

		gfx.mPerspGraph.setPort();
		static_cast<Game::WorldMap::Base*>(mWorldMap)->draw1st(gfx);

		gfx.mPerspGraph.setPort();
		particle2dMgr->draw(3, 0);

		gfx.mPerspGraph.setPort();
		static_cast<Game::WorldMap::Base*>(mWorldMap)->draw2nd(gfx);

		gfx.mPerspGraph.setPort();
		particle2dMgr->draw(2, 0);

		gfx.mPerspGraph.setPort();
		static_cast<Game::WorldMap::Base*>(mWorldMap)->draw3rd(gfx);

		gfx.mPerspGraph.setPort();
		particle2dMgr->draw(4, 0);

#ifdef PIKI_PC_PORT
		// Pantallas anchas: el marco y la foto del mapa solo existen en el
		// 4:3 (alargados se estiran en lineas): laterales con la tela de
		// "Mas cosas". Antes de draw4th: las preguntas entran por un lado de
		// la ventana y la tela las taparia.
		gfx.mPerspGraph.setPort();
		pcSidesDraw();
#endif

		gfx.mPerspGraph.setPort();
		static_cast<Game::WorldMap::Base*>(mWorldMap)->draw4th(gfx);

		gfx.mPerspGraph.setPort();
		particle2dMgr->draw(1, 0);

		gfx.mPerspGraph.setPort();
		particle2dMgr->draw(0, 0);

		if (sParentHeapFreeSize && sParentHeapFreeSize_Last && (sParentHeapFreeSize != sParentHeapFreeSize_Last)) {
			gfx.mOrthoGraph.setPort();
			J2DPrint print(JFWSystem::systemFont, 0.0f);
			print.initiate();
			print.mCharColor.set(JUtility::TColor(255, 19, 55, 255));
			print.mGradientColor.set(JUtility::TColor(0, 0, 0, 255));
			print.mGlyphWidth  = 16.0f;
			print.mGlyphHeight = 16.0f;
			print.print(60.0f, 120.0f, "* %d %d %d", sParentHeapFreeSize_Last - sParentHeapFreeSize, sParentHeapFreeSize_Last,
			            sParentHeapFreeSize);
		}
	}
}

/**
 * @note Address: 0x8021C5CC
 * @note Size: 0xF4
 */
void SelectState::cleanup(SingleGameSection* game)
{
	PSMGetSceneMgrCheck()->deleteCurrentScene();

	playData->doneWorldMapEffect();
	particle2dMgr->killAll();
	particle2dMgr->clearSceneEmitterAndResourceManager();
#ifdef PIKI_PC_PORT
	delete sPcSidesPic; // la textura copiada se va con el heap del mapa
	sPcSidesPic = nullptr;
#endif
	mWMapHeap->freeAll();
	mWMapHeap->destroy();
	mWMapHeap = nullptr;
	mParentHeap->becomeCurrentHeap();
	sys->setFrameRate(2);
#ifdef PIKI_PC_PORT
	pc_gfx_set_post_allowed(1); // de vuelta a la partida
#endif
	JUT_ASSERTLINE(732, sParentHeapFreeSize == (int)mParentHeap->getFreeSize(), "damek\n");
}

} // namespace SingleGame
} // namespace Game
