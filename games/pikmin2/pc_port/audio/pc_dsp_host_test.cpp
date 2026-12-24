/**
 * @file pc_dsp_host_test.cpp
 * @brief Offline checks for the host software DSP.
 *
 * These verify the properties that can be established without listening:
 * unity pitch is transparent, pitch scales the read rate, volume ramps land on
 * their target, loops wrap to the engine's loop point and finished voices
 * report completion back through the voice parameter block.
 */

#include "pc_aram.h"
#include "pc_dsp_host.h"
#ifndef BEGIN_SCOPE_EXTERN_C
#define BEGIN_SCOPE_EXTERN_C extern "C" {
#define END_SCOPE_EXTERN_C }
#endif
#include "jaudio/dspinterface.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// The game routes global new through JKRHeap. The isolated renderer test has
// no game heap, so its host-allocation guard is intentionally a no-op.
bool pc_host_alloc_active() { return true; }
void pc_host_alloc_set(bool) {}

namespace {

int sFailures = 0;

void check(bool condition, const char* what)
{
	if (!condition) {
		std::printf("FAIL: %s\n", what);
		++sFailures;
	}
}

constexpr u32 kFrame     = 560;
constexpr u32 kUnity     = 0x800;
constexpr u32 kAramBase  = 0x10000;
constexpr s16 kFullScale = 0x7FFF;

/// Writes @p samples as big-endian PCM16 into host ARAM at @p offset.
void writePcm16(u32 offset, const std::vector<s16>& samples)
{
	u8* at = pc_aram_write(offset, samples.size() * 2);
	if (at == nullptr) {
		return;
	}
	for (size_t i = 0; i < samples.size(); ++i) {
		at[i * 2]     = static_cast<u8>((static_cast<u16>(samples[i]) >> 8) & 0xFF);
		at[i * 2 + 1] = static_cast<u8>(static_cast<u16>(samples[i]) & 0xFF);
	}
}

void writeBytes(u32 offset, const std::vector<u8>& bytes)
{
	u8* at = pc_aram_write(offset, bytes.size());
	if (at != nullptr) std::memcpy(at, bytes.data(), bytes.size());
}

/// A voice playing PCM16 from kAramBase at unity gain into the dry left bus.
DSPchannel_ makeChannel(u32 length)
{
	DSPchannel_ channel;
	std::memset(&channel, 0, sizeof(channel));
	channel.enabled            = DSP_TRUE;
	channel.resamplingRatio    = static_cast<u16>(kUnity);
	channel.samplesSourceType  = 16; // PCM16
	channel.baseAddress        = kAramBase;
	channel.remainingLength    = length;
	channel.mixChannels[0].id  = 0x0D00; // dry left
	channel.mixChannels[0].currentVolume = static_cast<u16>(kFullScale);
	channel.mixChannels[0].targetVolume  = static_cast<u16>(kFullScale);
	channel.mixChannels[1].id  = 0x0D60; // dry right
	channel.mixChannels[1].currentVolume = static_cast<u16>(kFullScale);
	channel.mixChannels[1].targetVolume  = static_cast<u16>(kFullScale);
	return channel;
}

} // namespace

int main()
{
	check(pc_aram_init(), "ARAM init");
	pc_dsp_host_init();
	pc_dsp_host_set_mixer_level(1.0f);
	check(pc_dsp_host_ready(), "renderer reports ready");

	// A ramp is easy to reason about under resampling. It has to outlast the
	// fastest pitch under test: 560 output samples at double rate read 1120.
	std::vector<s16> source(2048);
	for (size_t i = 0; i < source.size(); ++i) {
		source[i] = static_cast<s16>((i % 256) * 64);
	}
	writePcm16(kAramBase, source);

	std::vector<s16> out(kFrame * 2, 0);

	// 1. Unity pitch is transparent to within the interpolation error.
	{
		DSPchannel_ channel = makeChannel(static_cast<u32>(source.size()));
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);

		int mismatches = 0;
		for (u32 i = 0; i < 64; ++i) {
			// Full-scale volume is 0x7FFF/0x8000, one part in 32768 short.
			if (std::abs(static_cast<int>(out[i * 2]) - source[i] / 2) > 2) {
				++mismatches;
			}
		}
		check(mismatches == 0, "unity pitch reproduces the source");
		check(out[0] == out[1], "both dry buses receive the same signal");
		check(pc_dsp_host_active_voices() == 1, "one voice counted active");
		check(channel.currentPosition == kFrame,
		      "unity pitch advances one sample per output sample");
		check(channel.currentPosFrac == 0, "unity pitch leaves no phase debt");
	}

	// 2. Pitch scales the read rate.
	{
		DSPchannel_ channel  = makeChannel(static_cast<u32>(source.size()));
		channel.resamplingRatio = static_cast<u16>(kUnity * 2);
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		check(channel.currentPosition == kFrame * 2,
		      "double pitch consumes two samples per output sample");
	}
	{
		DSPchannel_ channel  = makeChannel(static_cast<u32>(source.size()));
		channel.resamplingRatio = static_cast<u16>(kUnity / 2);
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		check(channel.currentPosition == kFrame / 2,
		      "half pitch consumes one sample per two output samples");
	}

	// 3. A silent voice produces silence, and a disabled one is skipped.
	{
		DSPchannel_ channel = makeChannel(static_cast<u32>(source.size()));
		for (int m = 0; m < 6; ++m) {
			channel.mixChannels[m].currentVolume = 0;
			channel.mixChannels[m].targetVolume  = 0;
		}
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		bool silent = true;
		for (u32 i = 0; i < kFrame * 2; ++i) {
			if (out[i] != 0) {
				silent = false;
			}
		}
		check(silent, "zero volume renders silence");
	}
	{
		DSPchannel_ channel = makeChannel(static_cast<u32>(source.size()));
		channel.enabled     = DSP_FALSE;
		std::memset(out.data(), 0x7F, out.size() * sizeof(s16));
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		check(out[0] == 0 && out[kFrame * 2 - 1] == 0,
		      "a disabled voice clears the output buffer");
		check(pc_dsp_host_active_voices() == 0, "disabled voice is not counted");
	}

	// 4. Volume ramps land exactly on their target.
	{
		DSPchannel_ channel = makeChannel(static_cast<u32>(source.size()));
		channel.mixChannels[0].currentVolume = 0;
		channel.mixChannels[0].targetVolume  = static_cast<u16>(kFullScale);
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		check(channel.mixChannels[0].currentVolume == static_cast<u16>(kFullScale),
		      "ramp commits the target volume");
		check(std::abs(out[0]) < std::abs(out[158]),
		      "a rising ramp starts quieter than it ends");
	}

	// 5. A short looping voice wraps to the engine's loop point.
	{
		DSPchannel_ channel      = makeChannel(100);
		channel.isLooping        = DSP_TRUE;
		channel.loopStartPosition = 10;
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		check(channel.done == DSP_FALSE, "a looping voice does not finish");
		check(channel.currentPosition < 100,
		      "a looping voice stays inside the sample");
		check(channel.currentPosition >= 10,
		      "a looping voice wraps to the loop point, not to zero");
	}

	// 6. A short one-shot reports completion back to the driver.
	{
		DSPchannel_ channel = makeChannel(100);
		channel.isLooping   = DSP_FALSE;
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		check(channel.endReached == DSP_TRUE, "a finished voice sets endReached");
		check(channel.done == DSP_TRUE, "a finished voice sets done");
	}

	// 7. Paused voices hold their constant sample.
	{
		DSPchannel_ channel        = makeChannel(static_cast<u32>(source.size()));
		channel.useConstantSample  = 1;
		channel.constantSample     = 1000;
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		check(std::abs(static_cast<int>(out[0]) - 500) <= 2,
		      "a paused voice emits its constant sample");
		check(out[0] == out[100], "a paused voice emits a steady level");
	}

	// 8. A zero ratio is treated as unity rather than freezing the voice.
	{
		DSPchannel_ channel     = makeChannel(static_cast<u32>(source.size()));
		channel.resamplingRatio = 0;
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		check(channel.currentPosition == kFrame, "zero ratio falls back to unity");
	}

	// 9. Voices sum, and the mix saturates instead of wrapping.
	{
		DSPchannel_ pair[2] = { makeChannel(static_cast<u32>(source.size())),
			                    makeChannel(static_cast<u32>(source.size())) };
		pc_dsp_host_render_frame(pair, 2, out.data(), kFrame);
		check(pc_dsp_host_active_voices() == 2, "both voices counted active");
		// Direct mixer volumes use the console DSP's half-scale. Sample 4 is
		// 256, so two voices sum back to about 256.
		check(out[8] > 240 && out[8] < 272, "two voices sum");
	}
	{
		std::vector<s16> loud(64, 32767);
		writePcm16(kAramBase + 0x8000, loud);
		DSPchannel_ pair[2] = { makeChannel(64), makeChannel(64) };
		pair[0].baseAddress = kAramBase + 0x8000;
		pair[1].baseAddress = kAramBase + 0x8000;
		pair[0].isLooping   = DSP_TRUE;
		pair[1].isLooping   = DSP_TRUE;
		pc_dsp_host_render_frame(pair, 2, out.data(), kFrame);
		check(out[0] >= 32760, "the mix saturates rather than wrapping");
	}

	// 10. Degenerate arguments are refused without crashing.
	{
		DSPchannel_ channel = makeChannel(static_cast<u32>(source.size()));
		pc_dsp_host_render_frame(nullptr, 0, out.data(), kFrame);
		check(out[0] == 0, "a null channel array renders silence");
		pc_dsp_host_render_frame(&channel, 1, nullptr, kFrame);
		pc_dsp_host_render_frame(&channel, 1, out.data(), 0);
	}

	// 11. A voice reading outside ARAM is silent rather than unsafe.
	{
		DSPchannel_ channel = makeChannel(64);
		channel.baseAddress = PC_ARAM_SIZE - 8;
		channel.isLooping   = DSP_TRUE;
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		check(out[kFrame * 2 - 1] == 0, "an out-of-range voice renders silence");
	}

	// 12. Planar output puts the left channel in the SECOND plane.
	{
		DSPchannel_ channel = makeChannel(static_cast<u32>(source.size()));
		// Route to the dry left bus only.
		channel.mixChannels[1].id = 0x0000;
		channel.mixChannels[1].currentVolume = 0;
		channel.mixChannels[1].targetVolume  = 0;

		std::vector<s16> planar(kFrame * 2, 0);
		pc_dsp_host_render_frame_planar(&channel, 1, planar.data(), kFrame);

		bool firstPlaneSilent = true;
		for (u32 i = 1; i < kFrame; ++i) {
			if (planar[i] != 0) {
				firstPlaneSilent = false;
			}
		}
		check(firstPlaneSilent, "a left-only voice leaves the first plane silent");

		bool secondPlaneSounds = false;
		for (u32 i = 0; i < kFrame; ++i) {
			if (planar[kFrame + i] != 0) {
				secondPlaneSounds = true;
			}
		}
		check(secondPlaneSounds, "a left-only voice fills the second plane");
	}

	// 13. Interleaved output is unaffected by a preceding planar render.
	{
		DSPchannel_ channel = makeChannel(static_cast<u32>(source.size()));
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		check(std::abs(static_cast<int>(out[2]) - source[1] / 2) <= 2,
		      "interleaved layout is restored after a planar render");
	}

	// 14. Pikmin 2's short 3D effects start at zero in initAutoMixer. The DSP
	// must reach the requested gain in the first 80-sample subframe; the old
	// exponential ramp needed roughly 200 ms, so short Pikmin calls, throws
	// and impacts ended while still effectively silent (#129).
	{
		DSPchannel_ channel = makeChannel(static_cast<u32>(source.size()));
		for (int m = 0; m < 6; ++m) {
			channel.mixChannels[m].id            = 0;
			channel.mixChannels[m].currentVolume = 0;
			channel.mixChannels[m].targetVolume  = 0;
		}
		channel.useDolbyVolume     = DSP_TRUE;
		channel.dolbyVoicePosition = static_cast<u16>((64 << 8) | 0); // center, up front
		channel.dolbyVolumeCurrent = 0;
		channel.dolbyVolumeTarget  = 0x3FFF;

		std::memset(out.data(), 0, out.size() * sizeof(s16));
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		check(out[0] == 0, "auto mixer starts silent from a zero mixer value");
		bool fadesIn = false;
		for (u32 i = kFrame / 2; i < kFrame; ++i) {
			if (out[i * 2] != 0) {
				fadesIn = true;
			}
		}
		check(fadesIn, "auto mixer fades in toward the mixer level");
		check(channel.dolbyVolumeCurrent == 0x3FFF,
		      "short 3D voice reaches its requested gain in the first subframe");
		check(out[0] == out[1], "auto mixer center pan feeds both buses equally");

		// A finish request retargets the ramp to zero and the voice only
		// reports done once the fade lands.
		channel.endRequested = DSP_TRUE;
		s16 peakBefore       = 0;
		for (u32 i = 0; i < kFrame; ++i) {
			peakBefore = std::max<s16>(peakBefore, static_cast<s16>(std::abs(out[i * 2])));
		}
		bool silenced = false;
		for (int guard = 0; guard < 200 && !silenced; ++guard) {
			std::memset(out.data(), 0, out.size() * sizeof(s16));
			pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
			s16 peak = 0;
			for (u32 i = 0; i < kFrame; ++i) {
				peak = std::max<s16>(peak, static_cast<s16>(std::abs(out[i * 2])));
			}
			silenced = peak == 0;
		}
		check(silenced, "auto mixer fade-out reaches silence");
		check(channel.done == DSP_TRUE, "auto mixer voice finishes after its fade");
		(void)peakBefore;
	}

	// 15. An effect shorter than one DSP subframe must become audible before
	// its sample ends. This is the concrete throwing/carrying regression from
	// #129, rather than only checking the mixer's final bookkeeping value.
	{
		DSPchannel_ channel = makeChannel(40);
		for (int m = 0; m < 6; ++m) {
			channel.mixChannels[m].id            = 0;
			channel.mixChannels[m].currentVolume = 0;
			channel.mixChannels[m].targetVolume  = 0;
		}
		channel.useDolbyVolume     = DSP_TRUE;
		channel.dolbyVoicePosition = static_cast<u16>(64 << 8); // center, front
		channel.dolbyVolumeCurrent = 0;
		channel.dolbyVolumeTarget  = 0x3FFF;

		std::memset(out.data(), 0, out.size() * sizeof(s16));
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		bool audibleBeforeEnd = false;
		for (u32 i = 0; i < 40; ++i) {
			audibleBeforeEnd |= out[i * 2] != 0 || out[i * 2 + 1] != 0;
		}
		check(audibleBeforeEnd, "subframe-length 3D effect is audible before ending");
		check(channel.done == DSP_TRUE, "short 3D effect still reports completion");
	}

	// 16. All three intermediate/centre buses used by stereo and mono must
	// reach both output channels. These were the missing effects from #135.
	for (u16 bus : { u16(0x09A0), u16(0x0FA0), u16(0x0B00) }) {
		DSPchannel_ channel = makeChannel(static_cast<u32>(source.size()));
		for (int m = 0; m < 6; ++m) {
			channel.mixChannels[m].id            = 0;
			channel.mixChannels[m].currentVolume = 0;
			channel.mixChannels[m].targetVolume  = 0;
		}
		channel.mixChannels[0].id            = bus;
		channel.mixChannels[0].currentVolume = static_cast<u16>(kFullScale);
		channel.mixChannels[0].targetVolume  = static_cast<u16>(kFullScale);
		std::memset(out.data(), 0, out.size() * sizeof(s16));
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		bool left = false, right = false;
		for (u32 i = 0; i < kFrame; ++i) {
			left  |= out[i * 2] != 0;
			right |= out[i * 2 + 1] != 0;
		}
		check(left && right, "stereo/mono centre bus reaches both channels");
	}

	// 17. Pikmin 2 banks use both Nintendo AFC encodings. AFC2 is five bytes
	// per 16 samples; treating it as an oscillator made every such effect
	// silent even though AFC4 effects worked.
	{
		const u32 afc4Base = kAramBase + 0x10000;
		const u32 afc2Base = kAramBase + 0x10100;
		// Predictor 0, scale 4. Repeating positive residuals need no table.
		writeBytes(afc4Base, { 0x40, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77 });
		writeBytes(afc2Base, { 0x40, 0x55, 0x55, 0x55, 0x55 });
		for (const auto encoded : { std::pair<u32, u16>(afc4Base, 9), std::pair<u32, u16>(afc2Base, 5) }) {
			DSPchannel_ channel       = makeChannel(16);
			channel.baseAddress       = encoded.first;
			channel.samplesSourceType = encoded.second;
			std::memset(out.data(), 0, out.size() * sizeof(s16));
			pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
			bool audible = false;
			for (u32 i = 0; i < 16; ++i) audible |= out[i * 2] != 0 || out[i * 2 + 1] != 0;
			check(audible, encoded.second == 5 ? "AFC2 voice is decoded" : "AFC4 voice is decoded");
		}
	}

	// 18. Six full-scale sends may legally target one output bus. Their gain
	// sum exceeds 16 bits, so sample*gain must be evaluated in 64 bits before
	// the final output saturation.
	{
		std::vector<s16> loud(64, 32767);
		const u32 loudBase = kAramBase + 0x10200;
		writePcm16(loudBase, loud);
		DSPchannel_ channel = makeChannel(64);
		channel.baseAddress = loudBase;
		channel.isLooping   = DSP_TRUE;
		for (int m = 0; m < 6; ++m) {
			channel.mixChannels[m].id            = 0x0D00;
			channel.mixChannels[m].currentVolume = static_cast<u16>(kFullScale);
			channel.mixChannels[m].targetVolume  = static_cast<u16>(kFullScale);
		}
		pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
		check(out[0] >= 32760, "multi-bus gain saturates without signed overflow");
	}

	// 19. Waves the DSP generates itself (programs 0xF0 and up). The engine only
	// stores the wave number: no sample, no length, constantSample 0. Treating
	// them as samples silenced the task-finished jingle and the save chime.
	{
		std::vector<u16> tables(512, 0);
		for (int i = 0; i < 64; ++i) {
			tables[256 + i] = static_cast<u16>(static_cast<s16>(std::sin(i * 3.14159265358979 / 32.0) * kFullScale));
			tables[320 + i] = static_cast<u16>(static_cast<s16>((i < 32 ? 16 - std::abs(16 - i) : std::abs(48 - i) - 16) * 2047));
		}
		tables[446] = 0x1FFF; // Noise seeds, as in DSPRES_FILTER.
		tables[447] = 0x3FFF;
		tables[510] = 0x1FFF;
		tables[511] = 0xC001;
		pc_dsp_host_set_tables(reinterpret_cast<const u32*>(tables.data()), nullptr);

		// Unity pitch reads two table steps per sample: a period of 32 samples.
		auto render = [&out](u16 type) {
			DSPchannel_ channel       = makeChannel(0);
			channel.samplesSourceType = type;
			channel.baseAddress       = 0;
			channel.resetVpb          = DSP_TRUE;
			channel.loopStartPosition = 100; // Left over from an earlier sample.
			pc_dsp_host_render_frame(&channel, 1, out.data(), kFrame);
			check(channel.done == DSP_FALSE, "a generated wave ignores a stale sample length");
			return std::vector<s16>(out);
		};
		int squareErrors = 0, pulseErrors = 0, sawErrors = 0, triangleErrors = 0, sineErrors = 0;
		const std::vector<s16> square = render(0), pulse = render(3), saw = render(1), triangle = render(4), sine = render(7);
		for (int i = 0; i < static_cast<int>(kFrame); ++i) {
			const int step = i % 32;
			squareErrors += std::abs(square[i * 2] - (step < 16 ? 0x2000 : -0x2000)) > 2;
			pulseErrors += std::abs(pulse[i * 2] - (step < 8 ? 0x2000 : -0x2000)) > 2;
			sawErrors += std::abs(saw[i * 2] - (step < 16 ? step : step - 32) * 1024) > 2;
			triangleErrors += std::abs(triangle[i * 2] - static_cast<s16>(tables[320 + step * 2]) / 2) > 2;
			sineErrors += std::abs(sine[i * 2] - static_cast<s16>(tables[256 + step * 2]) / 2) > 2;
		}
		check(squareErrors == 0, "wave 0 is a 50% square");
		check(pulseErrors == 0, "wave 3 is a 25% square");
		check(sawErrors == 0, "wave 1 is a saw");
		check(triangleErrors == 0, "wave 4 plays the triangle table");
		check(sineErrors == 0, "wave 7 plays the sine table");
		for (const u16 type : { u16(11), u16(12) }) {
			const std::vector<s16> first = render(type), second = render(type);
			check(*std::max_element(first.begin(), first.end()) > 1000, "a noise wave is audible");
			check(first != second, "a noise wave changes from one frame to the next");
		}
		pc_dsp_host_set_tables(nullptr, nullptr);
	}

	pc_dsp_host_shutdown();
	pc_aram_shutdown();

	if (sFailures == 0) {
		std::printf("pc_dsp_host_test: all checks passed\n");
		return 0;
	}
	std::printf("pc_dsp_host_test: %d failure(s)\n", sFailures);
	return 1;
}
