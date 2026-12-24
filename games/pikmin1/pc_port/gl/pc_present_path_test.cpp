/**
 * @file pc_present_path_test.cpp
 * @brief The finished frame reaches the window, also when a driver makes the window multisampled.
 */

#include "pc_present_path.h"

#include <cstdio>

namespace {

constexpr unsigned kInvalidOperation = 0x0502;
int sFailures = 0;

void expect(bool ok, const char* what)
{
	if (!ok) {
		std::printf("FAIL: %s\n", what);
		++sFailures;
	}
}

// GL's rule: a multisampled window takes a copy only at equal size. A refused
// copy changes nothing and leaves an error for whoever reads it next.
struct FakeWindow {
	int samples    = 0;
	unsigned error = 0;
	bool shown     = false;
	int copies     = 0;
	int draws      = 0;
	int errorReads = 0;

	unsigned present(PcPresentPath& path, int srcW, int srcH, int dstW, int dstH)
	{
		shown = false;
		return pc_present_frame(
		    path, srcW, srcH, dstW, dstH,
		    [&] {
			    ++copies;
			    if (samples > 0 && (srcW != dstW || srcH != dstH)) {
				    if (error == 0) error = kInvalidOperation;
			    } else {
				    shown = true;
			    }
		    },
		    [&] {
			    ++draws;
			    shown = true;
		    },
		    [&] {
			    ++errorReads;
			    const unsigned first = error;
			    error                = 0;
			    return first;
		    });
	}
};

void normalWindowKeepsTheCopy()
{
	FakeWindow window;
	PcPresentPath path;
	expect(window.present(path, 853, 480, 1920, 1080) == 0 && window.shown, "normal window shows the frame");
	const int reads = window.errorReads;
	expect(window.present(path, 853, 480, 1920, 1080) == 0 && window.shown, "normal window shows the next frame");
	expect(window.draws == 0, "normal window never needs the quad");
	expect(window.errorReads == reads, "a size that worked is not checked again");
}

void forcedAntialiasingStillShowsTheFrame()
{
	FakeWindow window;
	window.samples = 4;
	PcPresentPath path;
	expect(window.present(path, 853, 480, 1920, 1080) == kInvalidOperation, "the refused copy is reported");
	expect(window.shown, "multisampled window shows the frame");
	expect(window.error == 0, "no error is left for the next GL call");
	expect(window.present(path, 853, 480, 1920, 1080) == 0 && window.shown, "later frames stay visible");
	expect(window.copies == 1, "a refused copy is not tried again");
}

void newSizeIsCheckedAgain()
{
	FakeWindow window;
	window.samples = 4;
	PcPresentPath path;
	expect(window.present(path, 1280, 720, 1280, 720) == 0 && window.shown, "equal size is legal");
	expect(window.present(path, 1280, 720, 1920, 1080) == kInvalidOperation, "the new size is checked");
	expect(window.shown && window.error == 0, "the resized window shows the frame");
}

void olderErrorIsNotBlamedOnTheCopy()
{
	FakeWindow window;
	window.error = kInvalidOperation;
	PcPresentPath path;
	expect(window.present(path, 853, 480, 1920, 1080) == 0 && window.shown, "an older error does not rule the copy out");
	expect(window.draws == 0, "the copy stays in use");
}

void knownMultisampledWindowIsDrawnAtOnce()
{
	FakeWindow window;
	window.samples = 8;
	PcPresentPath path;
	path.draw = true;
	expect(window.present(path, 853, 480, 1920, 1080) == 0 && window.shown, "the quad shows the frame");
	expect(window.copies == 0, "no copy is tried");
}

} // namespace

int main()
{
	normalWindowKeepsTheCopy();
	forcedAntialiasingStillShowsTheFrame();
	newSizeIsCheckedAgain();
	olderErrorIsNotBlamedOnTheCopy();
	knownMultisampledWindowIsDrawnAtOnce();
	if (sFailures == 0) std::printf("pc_present_path_test: all passed\n");
	return sFailures == 0 ? 0 : 1;
}
