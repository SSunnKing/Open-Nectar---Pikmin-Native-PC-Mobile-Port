/**
 * @file pc_effect_slots_test.cpp
 * @brief Effects that start while every effect slot is in use. No disc or window.
 *
 * EffectMgr::create returns null once its 512 generators are taken. The bubbles
 * of a Pikmin caught by Goolix and the ship's suction must then go without the
 * effect, and must still be able to start the next time.
 */

#include "Creature.h"
#include "EffectMgr.h"
#include "KEffect.h"
#include "MapMgr.h"
#include "NaviMgr.h"
#include "UtEffect.h"
#include "system.h"
#include "zen/Math.h"

#include <cstdio>
#include <cstdlib>

EffectMgr* effectMgr;
MapMgr* mapMgr;
NaviMgr* naviMgr;
System* gsys;

static int sAsked;
static zen::particleGenerator* sNext;

zen::particleGenerator* EffectMgr::create(EffectMgr::effTypeTable, immut Vector3f&, zen::CallBack1<zen::particleGenerator*>*,
                                          zen::CallBack2<zen::particleGenerator*, zen::particleMdl*>*)
{
	sAsked++;
	return sNext;
}

// The rest of uteffect.cpp links against these, and this test never calls them.
void zen::makeRotMatrix(immut Vector3f&, Matrix3f&) { std::abort(); }
void zen::particleManager::killGenerator(zen::particleGenerator*, bool) { std::abort(); }
void Quat::slerp(immut Quat&, f32, int) { std::abort(); }
void Quat::fromMat3f(immut Matrix3f&) { std::abort(); }
void Quat::genVectorX(Vector3f&) const { std::abort(); }
void Quat::genVectorY(Vector3f&) const { std::abort(); }
CollTriInfo* MapMgr::getCurrTri(f32, f32, bool) { std::abort(); }
Navi* NaviMgr::getNavi(int) { std::abort(); }
void System::halt(immut char*, int, immut char*) { std::abort(); }

static bool startsOnceASlotIsFree(const char* name, KEffect& effect, immut EffectParm& parm)
{
	alignas(16) static unsigned char generator[sizeof(zen::particleGenerator)];

	sAsked = 0;
	sNext  = nullptr;
	effect.emit(parm); // every slot in use: this used to write through the null generator
	const int full = sAsked;

	sNext = reinterpret_cast<zen::particleGenerator*>(generator);
	effect.emit(parm);
	const int retried = sAsked;
	effect.emit(parm);

	if (full == 1 && retried == 2 && sAsked == 2) return true;
	std::fprintf(stderr, "FAIL: %s asked for a slot %d, %d and %d times, expected 1, 2 and 2\n", name, full, retried, sAsked);
	return false;
}

int main()
{
	alignas(16) static unsigned char owner[sizeof(Creature)];

	SlimeEffect bubbles;
	UfoSuikomiEffect suction;
	bool ok = startsOnceASlotIsFree("Goolix's bubbles", bubbles, EffectParm(reinterpret_cast<Creature*>(owner)));
	std::puts("bubbles checked");
	std::fflush(stdout);
	ok = startsOnceASlotIsFree("the ship's suction", suction, EffectParm(Vector3f(0.0f, 0.0f, 0.0f), Vector3f(0.0f, 100.0f, 0.0f))) && ok;
	std::puts("suction checked");
	return ok ? 0 : 1;
}
