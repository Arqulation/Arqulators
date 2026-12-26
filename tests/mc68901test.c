/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The 68901 against what its data sheet says of it
#include "mc68901.h"

#include <stdio.h>

static int checks, failures;
static void check(const char* what, long got, long want) {
	checks++;
	if (got != want) {
		failures++;
		printf("%s: %ld, not %ld\n", what, got, want);
	}
}

int main(void) {
	struct Mfp m = { .pins = 0xFF };
	mfpReset(&m);
	mfpWrite(&m, MFP_VR, 0x48);
	// Timer A: a tenth of the clock, 100 counts: every 1,000 clocks
	mfpWrite(&m, MFP_IERA, 0x20), mfpWrite(&m, MFP_IMRA, 0x20);
	mfpWrite(&m, MFP_TADR, 100), mfpWrite(&m, MFP_TACR, 2);
	check("the clocks to go", mfpNext(&m), 1000);
	mfpRun(&m, 999);
	check("not yet", mfpAsks(&m), 0);
	check("its counter at one", mfpRead(&m, MFP_TADR), 1);
	mfpRun(&m, 1);
	check("timed out", mfpAsks(&m), 1);
	check("and loaded again", mfpRead(&m, MFP_TADR), 100);
	check("its output", m.timer[0].output, 1);
	check("its vector", mfpAcknowledge(&m), 0x4D);
	check("in service", mfpRead(&m, MFP_ISRA), 0x20);
	mfpRun(&m, 1000);
	check("held while it's served", mfpAsks(&m), 0);
	check("though pending", mfpRead(&m, MFP_IPRA), 0x20);
	// A higher channel still gets through, and a lower one doesn't
	mfpWrite(&m, MFP_IERA, 0xA0), mfpWrite(&m, MFP_IMRA, 0xA0), mfpWrite(&m, MFP_IERB, 0x20), mfpWrite(&m, MFP_IMRB, 0x20);
	mfpWrite(&m, MFP_TCDR, 1), mfpWrite(&m, MFP_TCDCR, 0x10);
	mfpRun(&m, 4);
	check("a lower one waits", mfpAsks(&m), 0);
	mfpPins(&m, 0x7F);
	check("pin 7 falling", mfpAcknowledge(&m), 0x4F);
	mfpWrite(&m, MFP_ISRA, 0x7F), mfpWrite(&m, MFP_ISRA, 0xDF);
	check("then what waited", mfpAcknowledge(&m), 0x4D);
	mfpWrite(&m, MFP_ISRA, 0xDF);
	check("and the lower one", mfpAcknowledge(&m), 0x45);
	mfpWrite(&m, MFP_VR, 0x40);
	check("no more in service without S", mfpRead(&m, MFP_ISRB), 0);
	check("nothing asks: spurious", mfpAcknowledge(&m), -1);
	mfpWrite(&m, MFP_TCDCR, 0), mfpWrite(&m, MFP_TACR, 0);
	// 0 is 256, and data written while it runs waits for the end
	mfpWrite(&m, MFP_TADR, 0), mfpWrite(&m, MFP_TACR, 1);
	check("256 counts", mfpNext(&m), 1024);
	mfpWrite(&m, MFP_TADR, 3);
	mfpRun(&m, 1020);
	check("still the old count", mfpRead(&m, MFP_TADR), 1);
	mfpRun(&m, 4);
	check("then the new", mfpRead(&m, MFP_TADR), 3);
	mfpWrite(&m, MFP_IPRA, 0xDF);
	check("a pending one cleared", mfpRead(&m, MFP_IPRA), 0);
	// Timer B counts its input's edges, falling with the edge bit 0
	mfpInput(&m, 1, true);
	mfpWrite(&m, MFP_TBDR, 2), mfpWrite(&m, MFP_TBCR, 8), mfpWrite(&m, MFP_IERA, 1), mfpWrite(&m, MFP_IMRA, 1);
	mfpInput(&m, 1, false), mfpInput(&m, 1, true);
	check("one line", mfpRead(&m, MFP_TBDR), 1);
	mfpInput(&m, 1, false);
	check("two", mfpAcknowledge(&m), 0x48);
	mfpInput(&m, 1, true);
	check("none on the way up", mfpRead(&m, MFP_TBDR), 2);
	mfpWrite(&m, MFP_AER, 8);
	check("but the edge bit's change is one", mfpRead(&m, MFP_TBDR), 1);
	// A pulse on timer A's input, and pin 4's channel at its end
	mfpWrite(&m, MFP_AER, 16), mfpWrite(&m, MFP_TACR, 0), mfpWrite(&m, MFP_TADR, 200), mfpWrite(&m, MFP_TACR, 9);
	mfpWrite(&m, MFP_IERB, 0x40), mfpWrite(&m, MFP_IMRB, 0x40);
	mfpRun(&m, 400);
	check("no pulse", mfpRead(&m, MFP_TADR), 200);
	mfpInput(&m, 0, true), mfpRun(&m, 80);
	check("no interrupt in it", mfpAsks(&m), 0);
	mfpInput(&m, 0, false), mfpRun(&m, 80);
	check("20 counts of it", mfpRead(&m, MFP_TADR), 180);
	check("and one as it ends", mfpAcknowledge(&m), 0x46);
	// A byte sent round to itself: 8 bits, a stop bit, by sixteen
	mfpWrite(&m, MFP_IERA, 0x10), mfpWrite(&m, MFP_IMRA, 0x10);
	mfpWrite(&m, MFP_UCR, 0x88), mfpWrite(&m, MFP_RSR, 1), mfpWrite(&m, MFP_TSR, 7);
	mfpWrite(&m, MFP_UDR, 0xA5);
	check("its buffer's empty again", mfpRead(&m, MFP_TSR) >> 7, 1);
	mfpSerialClock(&m, 159);
	check("not all of it yet", mfpRead(&m, MFP_RSR) >> 7, 0);
	mfpSerialClock(&m, 1);
	check("received", mfpAcknowledge(&m), 0x4C);
	check("the same", mfpRead(&m, MFP_UDR), 0xA5);
	check("an underrun", mfpRead(&m, MFP_TSR) >> 6 & 1, 1);
	check("until it's been read", mfpRead(&m, MFP_TSR) >> 6 & 1, 0);
	printf("%d checks, %d failures\n", checks, failures);
	return failures != 0;
}
