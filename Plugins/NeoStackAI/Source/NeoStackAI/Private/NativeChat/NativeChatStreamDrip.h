// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

namespace NeoStackNativeChat
{
// Adaptive stream reveal. Buffered text is drained over a short
// window at a bounded character rate, so a burst of chunks reads as steady
// typing rather than a jump, while a pasted-code flush still lands fast.
constexpr double TranscriptStreamDrainWindowSeconds = 0.16;
constexpr double TranscriptStreamMaxCharactersPerSecond = 2000.0;
constexpr double TranscriptStreamVelocityLerp = 0.15;
constexpr double TranscriptStreamMaxFrameSeconds = 0.05;
// Tick cadence for the drip and the streaming flush (~30 Hz).
constexpr float TranscriptStreamTickSeconds = 1.0f / 30.0f;

struct FTranscriptStreamDrip
{
	double Velocity = 0, Accrued = 0;
	void Reset() { Velocity = 0; Accrued = 0; }
};

// How many more TCHARs of Full to reveal this tick, given Revealed so far.
// Never returns a count that would split a UTF-16 surrogate pair.
inline int32 DripTranscriptText(const FString& Full, int32 Revealed, double DeltaSeconds, FTranscriptStreamDrip& State)
{
	const int32 Pending = Full.Len() - Revealed;
	if (Pending <= 0) { State.Reset(); return 0; }
	const double Delta = FMath::Clamp(DeltaSeconds, 0.0, TranscriptStreamMaxFrameSeconds);
	const double Target = FMath::Min(double(Pending) / TranscriptStreamDrainWindowSeconds, TranscriptStreamMaxCharactersPerSecond);
	State.Velocity += (Target - State.Velocity) * TranscriptStreamVelocityLerp;
	State.Accrued += State.Velocity * Delta;
	int32 Take = static_cast<int32>(FMath::FloorToDouble(State.Accrued));
	if (Take <= 0) return 0;
	State.Accrued -= Take;
	Take = FMath::Min(Take, Pending);
	const int32 End = Revealed + Take;
	if (End < Full.Len() && sizeof(TCHAR) == 2 && uint32(Full[End - 1]) >= 0xD800 && uint32(Full[End - 1]) <= 0xDBFF
		&& uint32(Full[End]) >= 0xDC00 && uint32(Full[End]) <= 0xDFFF) ++Take;
	return FMath::Min(Take, Pending);
}
}
