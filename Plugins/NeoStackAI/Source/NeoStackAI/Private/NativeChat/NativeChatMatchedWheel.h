// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatDocument.h"

#if WITH_DEV_AUTOMATION_TESTS
class FJsonObject;
namespace NeoStackNativeChat
{
constexpr int32 MatchedWheelMaxMarkers = 64;
constexpr int32 MatchedWheelMaxSamples = 512;
constexpr int32 MatchedWheelMaxEvents = 24;
constexpr int32 MatchedWheelChunkCharacters = 48 * 1024;
constexpr int32 MatchedWheelMaxCharacters = 8 * 1024 * 1024;
constexpr int32 MatchedWheelMaxChunks = 192;
constexpr double MatchedWheelSampleInterval = 1.0 / 30.0;
constexpr double MatchedWheelGeometryTolerance = 2.0;

struct FMatchedWheelMarker
{
	FTranscriptBlockId Id;
	uint64 Revision = 0;
	FVector2D Position = FVector2D::ZeroVector, Size = FVector2D::ZeroVector;
	bool bTail = false;
};
struct FMatchedWheelObservation
{
	double Seconds = 0, Scale = 0, TailAnchor = 0;
	int32 Sequence = 0, Received = 0, MarkerCount = 0;
	bool bReady = false, bFocused = false, bDraftMatches = false, bSelectionEmpty = false;
	bool bAtTop = false, bAtTail = false, bFollowKnown = false, bFollowing = false;
	bool bTailAvailable = false, bRangeEnd = false, bCapacityExceeded = false;
	FVector2D ViewportPosition = FVector2D::ZeroVector, ViewportSize = FVector2D::ZeroVector;
	FMatchedWheelMarker Markers[MatchedWheelMaxMarkers];
};
struct FMatchedWheelEvent
{
	double Seconds = 0, Scheduled = 0, RouteMs = 0;
	float Delta = 0;
	bool bHit = false, bHandled = false, bBrowserReceipt = false, bTrusted = false;
	double DomDeltaY = 0;
	int32 DomDeltaMode = -1;
};
struct FMatchedWheelAnalysis
{
	double UpTravel = 0, DownTravel = 0, RoundTrip = 0;
	int32 Bridges = 0, PendingSamples = 0;
	TArray<double> FirstMovementMs;
	FString Error;
	bool IsValid() const { return Error.IsEmpty(); }
};

// A negative schedule value denotes an invalid index. Missing an entire slot
// invalidates cadence; callers never dispatch an unbounded catch-up batch.
double MatchedWheelDueSeconds(int32 Index, bool bSetup);
bool IsMatchedWheelDue(double Elapsed, int32 Index, bool bSetup, bool& bMissedSlot);
bool BridgeMatchedWheel(const FMatchedWheelObservation& Before, const FMatchedWheelObservation& After,
	double& PhysicalY, FString& Error);
FMatchedWheelAnalysis AnalyzeMatchedWheel(TConstArrayView<FMatchedWheelObservation> Samples,
	TConstArrayView<FMatchedWheelEvent> Events, bool bSetup, bool bStreaming);

// Strict sequential framing, used only after timed observation ends. Ownership
// belongs to one nonce/phase at the controller; stale phases never reach Add.
struct FMatchedWheelChunks
{
	int32 Count = 0, TotalCharacters = 0, Next = 0;
	FString Text;
	bool Add(int32 Index, int32 InCount, int32 InTotal, const FString& Part, FString& Error);
	bool IsComplete() const { return Count > 0 && Next == Count && Text.Len() == TotalCharacters; }
	void Reset() { Count = TotalCharacters = Next = 0; Text.Reset(); }
};
TSharedRef<FJsonObject> MatchedWheelObservationJson(const FMatchedWheelObservation& Sample);
TSharedRef<FJsonObject> MatchedWheelAnalysisJson(const FMatchedWheelAnalysis& Analysis);
// CSS positions are converted once using the admitted fixed widget transform,
// outside capture. Native/page monotonic times remain separate clock domains.
bool DecodeMatchedWheelPage(const FString& Json, const FVector2D& BrowserPosition, double BrowserScale,
	const FVector2D& BrowserLocalSize, TArray<FMatchedWheelObservation>& Samples,
	TArray<FMatchedWheelEvent>& ReceivedEvents, FString& Error);
}
#endif
