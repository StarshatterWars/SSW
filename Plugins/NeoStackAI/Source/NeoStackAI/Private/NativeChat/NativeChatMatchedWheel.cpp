// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatMatchedWheel.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatJson.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace NeoStackNativeChat
{
namespace MatchedWheelPrivate
{
bool Finite(const FVector2D& V) { return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y); }
bool Valid(const FMatchedWheelObservation& S)
{
	if (S.bCapacityExceeded || !FMath::IsFinite(S.TailAnchor) || !FMath::IsFinite(S.Seconds) || !FMath::IsFinite(S.Scale) || S.Scale <= 0 || !Finite(S.ViewportPosition)
		|| !Finite(S.ViewportSize) || S.ViewportSize.X <= 0 || S.ViewportSize.Y <= 0
		|| S.MarkerCount < 0 || S.MarkerCount > MatchedWheelMaxMarkers || (S.bAtTail && !S.bTailAvailable)) return false;
	for (int32 I = 0; I < S.MarkerCount; ++I)
	{
		const auto& M = S.Markers[I];
		if (!M.Id.MessageId.IsValid() || !Finite(M.Position) || !Finite(M.Size) || M.Size.X <= 0 || M.Size.Y <= 0) return false;
		for (int32 J = 0; J < I; ++J) if (S.Markers[J].Id == M.Id) return false;
	}
	return true;
}
bool Number(const FJsonObject& O, const TCHAR* K, double& V)
{ return O.HasTypedField<EJson::Number>(K) && O.TryGetNumberField(K, V) && FMath::IsFinite(V); }
bool Integer(const FJsonObject& O, const TCHAR* K, int32& V, int32 Limit)
{
	double N = 0;
	if (!Number(O, K, N) || N < 0 || N > Limit || FMath::FloorToDouble(N) != N) return false;
	V = int32(N); return true;
}
bool Boolean(const FJsonObject& O, const TCHAR* K, bool& V)
{ return O.HasTypedField<EJson::Boolean>(K) && O.TryGetBoolField(K, V); }
bool Pair(const FJsonObject& O, const TCHAR* K, FVector2D& V)
{
	const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
	if (!O.TryGetArrayField(K, A) || !A || A->Num() != 2) return false;
	double X = 0, Y = 0;
	if (!(*A)[0] || !(*A)[1] || (*A)[0]->Type != EJson::Number || (*A)[1]->Type != EJson::Number
		|| !(*A)[0]->TryGetNumber(X) || !(*A)[1]->TryGetNumber(Y) || !FMath::IsFinite(X) || !FMath::IsFinite(Y)) return false;
	V = FVector2D(X, Y); return true;
}
void SetPair(const TSharedRef<FJsonObject>& O, const TCHAR* K, const FVector2D& V)
{ O->SetArrayField(K, {MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y)}); }
}

double MatchedWheelDueSeconds(int32 Index, bool bSetup)
{
	if (Index < 0 || Index >= (bSetup ? 12 : 24)) return -1;
	return Index < 12 ? 0.5 + Index * 0.125 : 2.875 + (Index - 12) * 0.125;
}
bool IsMatchedWheelDue(double Elapsed, int32 Index, bool bSetup, bool& bMissedSlot)
{
	const double Due = MatchedWheelDueSeconds(Index, bSetup);
	bMissedSlot = !FMath::IsFinite(Elapsed) || Due < 0 || Elapsed - Due >= 0.125;
	return !bMissedSlot && Elapsed >= Due;
}
bool BridgeMatchedWheel(const FMatchedWheelObservation& A, const FMatchedWheelObservation& B,
	double& PhysicalY, FString& Error)
{
	using namespace MatchedWheelPrivate;
	PhysicalY = 0; Error.Reset();
	if (!A.bReady || !B.bReady || !Valid(A) || !Valid(B)
		|| !A.ViewportPosition.Equals(B.ViewportPosition, 0.01f) || !A.ViewportSize.Equals(B.ViewportSize, 0.01f)
		|| FMath::Abs(A.Scale - B.Scale) > 0.0001)
	{ Error = TEXT("Unavailable or changed marker viewport/scale"); return false; }
	bool bFound = false;
	for (int32 I = 0; I < A.MarkerCount; ++I)
	{
		const auto& Left = A.Markers[I]; if (Left.bTail) continue;
		for (int32 J = 0; J < B.MarkerCount; ++J)
		{
			const auto& Right = B.Markers[J];
			if (Right.bTail || !(Left.Id == Right.Id) || Left.Revision != Right.Revision) continue;
			if (FMath::Abs(Left.Size.Y - Right.Size.Y) > MatchedWheelGeometryTolerance
				|| FMath::Abs(Left.Size.X - Right.Size.X) > 0.01 || FMath::Abs(Left.Position.X - Right.Position.X) > 0.01) continue;
			// Only a marker intersecting both actual viewports proves visible travel.
			if (Left.Position.X + Left.Size.X <= A.ViewportPosition.X || Left.Position.X >= A.ViewportPosition.X + A.ViewportSize.X
				|| Right.Position.X + Right.Size.X <= B.ViewportPosition.X || Right.Position.X >= B.ViewportPosition.X + B.ViewportSize.X
				|| Left.Position.Y + Left.Size.Y <= A.ViewportPosition.Y || Left.Position.Y >= A.ViewportPosition.Y + A.ViewportSize.Y
				|| Right.Position.Y + Right.Size.Y <= B.ViewportPosition.Y || Right.Position.Y >= B.ViewportPosition.Y + B.ViewportSize.Y) continue;
			const double Delta = Right.Position.Y - Left.Position.Y;
			if (bFound && FMath::Abs(Delta - PhysicalY) > MatchedWheelGeometryTolerance)
			{ Error = TEXT("Shared physical markers disagree; reflow is not scroll travel"); return false; }
			PhysicalY = Delta; bFound = true;
		}
	}
	if (!bFound) Error = TEXT("Missing unchanged visible marker bridge; distance is unobservable");
	return bFound;
}
FMatchedWheelAnalysis AnalyzeMatchedWheel(TConstArrayView<FMatchedWheelObservation> Samples,
	TConstArrayView<FMatchedWheelEvent> Events, bool bSetup, bool bStreaming)
{
	using namespace MatchedWheelPrivate;
	FMatchedWheelAnalysis Out;
	auto Fail = [&Out](const TCHAR* Why) { Out.Error = Why; return Out; };
	const int32 Count = bSetup ? 12 : 24;
	if (Events.Num() != Count || Samples.Num() < 4 || Samples.Num() > MatchedWheelMaxSamples)
		return Fail(TEXT("Missing exact wheel event/sample coverage"));
	Out.FirstMovementMs.Init(-1, Count);
	TArray<double, TInlineAllocator<24>> Travel; Travel.Init(0, Count);
	TArray<bool, TInlineAllocator<24>> AtEdge; AtEdge.Init(false, Count);
	for (int32 I = 0; I < Count; ++I)
		if (!(Events[I].bBrowserReceipt ? Events[I].bTrusted : Events[I].bHit && Events[I].bHandled) || !FMath::IsFinite(Events[I].Seconds)
			|| (I && Events[I].Seconds <= Events[I - 1].Seconds) || Events[I].Delta != (I < 12 ? 1.f : -1.f))
			return Fail(TEXT("Hit-test, route, event order or direction coverage failed"));
	int32 Previous = INDEX_NONE, Stable = 0; double PostInputDrift = 0; bool bStartedPostInput = false;
	for (int32 I = 0; I < Samples.Num(); ++I)
	{
		const auto& S = Samples[I];
		if (!Valid(S) || S.Sequence != I || !S.bFocused || !S.bDraftMatches || !S.bSelectionEmpty
			|| S.Received < 0 || S.Received > Count || (I && (S.Seconds <= Samples[I - 1].Seconds || S.Received < Samples[I - 1].Received)))
			return Fail(TEXT("Sample identity/order, actual geometry, focus or unchanged draft failed"));
		if ((S.Received > 0 && S.Seconds < Events[S.Received - 1].Seconds)
			|| (S.Received < Count && S.Seconds > Events[S.Received].Seconds))
			return Fail(TEXT("Sample receipt count and observation endpoint contradict the same local clock"));
		if (!S.bReady) { ++Out.PendingSamples; Stable = 0; continue; }
		if (S.bAtTop) return Fail(TEXT("Wheel workload reached the top; insufficient history for this scenario"));
		if (bStreaming && S.bFollowKnown && S.bFollowing) return Fail(TEXT("Streaming re-enabled follow while reading above tail"));
		if (Previous != INDEX_NONE)
		{
			const auto& Before = Samples[Previous]; double Delta = 0; FString Error;
			if (!BridgeMatchedWheel(Before, S, Delta, Error)) { Out.Error = Error; return Out; }
			++Out.Bridges; Out.RoundTrip += Delta;
			if (S.Received - Before.Received > 1) return Fail(TEXT("Multiple unobserved inputs share a geometry interval; per-notch coverage is missing"));
			if (S.Received > 0)
			{
				const int32 Event = S.Received - 1; Travel[Event] += Delta;
				AtEdge[Event] = S.bAtTail && Events[Event].Delta < 0;
				if (FMath::Abs(Delta) > MatchedWheelGeometryTolerance && Out.FirstMovementMs[Event] < 0)
					Out.FirstMovementMs[Event] = (S.Seconds - Events[Event].Seconds) * 1000.0;
				if (Events[Event].Delta > 0) Out.UpTravel += Delta; else Out.DownTravel += Delta;
			}
			if (S.Received == Count)
			{
				Stable = FMath::Abs(Delta) <= MatchedWheelGeometryTolerance ? Stable + 1 : 0;
				// Once three samples settle after the last input, later streamed
				// tail growth must not cumulatively pull the reader's marker.
				if (bStartedPostInput) PostInputDrift += Delta;
				else if (Stable >= 3) bStartedPostInput = true;
				if (bStreaming && FMath::Abs(PostInputDrift) > MatchedWheelGeometryTolerance)
					return Fail(TEXT("Streaming moved an unchanged settled non-tail marker without input"));
			}
		}
		Previous = I;
	}
	if (Previous != Samples.Num() - 1 || !Samples.Last().bReady || Samples[Previous].Received != Count || Stable < 3
		|| Samples[Previous].Seconds - Events.Last().Seconds < 2 * MatchedWheelSampleInterval)
		return Fail(TEXT("Final geometry did not reach three observed settled samples"));
	for (int32 I = 0; I < Count; ++I)
	{
		if (Travel[I] * Events[I].Delta <= MatchedWheelGeometryTolerance && !AtEdge[I])
			return Fail(TEXT("A routed notch has no observed physical movement in its requested direction"));
		if (Out.FirstMovementMs[I] > 3000 || (Out.FirstMovementMs[I] < 0 && !(Out.FirstMovementMs[I] == -1 && AtEdge[I])))
			return Fail(TEXT("Observed movement missed its bounded local-clock endpoint"));
	}
	if (!bSetup && !bStreaming && (!Samples[0].bAtTail || !Samples[Previous].bAtTail
		|| !Samples[0].bTailAvailable || !Samples[Previous].bTailAvailable
		|| FMath::Abs(Samples[Previous].TailAnchor - Samples[0].TailAnchor) > MatchedWheelGeometryTolerance
		|| FMath::Abs(Out.RoundTrip) > MatchedWheelGeometryTolerance))
		return Fail(TEXT("Idle round trip did not return to its actual initial tail geometry"));
	if ((bSetup || bStreaming) && Samples[Previous].bAtTail)
		return Fail(TEXT("Reader did not remain above the tail"));
	return Out;
}
bool FMatchedWheelChunks::Add(int32 Index, int32 InCount, int32 InTotal, const FString& Part, FString& Error)
{
	Error.Reset();
	if (Index != Next || Index < 0 || InCount <= 0 || InCount > MatchedWheelMaxChunks || Index >= InCount
		|| InTotal <= 0 || InTotal > MatchedWheelMaxCharacters || Part.IsEmpty() || Part.Len() > MatchedWheelChunkCharacters
		|| (Next && (Count != InCount || TotalCharacters != InTotal)) || Text.Len() > InTotal - Part.Len())
	{ Error = TEXT("Invalid, duplicate, changed or overflowing wheel result chunk"); return false; }
	if (!Next) { Count = InCount; TotalCharacters = InTotal; Text.Reserve(InTotal); }
	Text += Part; ++Next;
	if (Next == Count && Text.Len() != TotalCharacters) { Error = TEXT("Wheel result ended before its declared size"); return false; }
	return true;
}

TSharedRef<FJsonObject> MatchedWheelObservationJson(const FMatchedWheelObservation& S)
{
	using namespace MatchedWheelPrivate;
	auto O = MakeShared<FJsonObject>(); O->SetNumberField(TEXT("seconds"), S.Seconds); O->SetNumberField(TEXT("sequence"), S.Sequence);
	O->SetNumberField(TEXT("received"), S.Received); O->SetNumberField(TEXT("scale"), S.Scale);
	O->SetBoolField(TEXT("ready"), S.bReady); O->SetBoolField(TEXT("focused"), S.bFocused); O->SetBoolField(TEXT("draftMatches"), S.bDraftMatches);
	O->SetBoolField(TEXT("selectionEmpty"), S.bSelectionEmpty); O->SetBoolField(TEXT("atTop"), S.bAtTop); O->SetBoolField(TEXT("atTail"), S.bAtTail);
	O->SetBoolField(TEXT("tailAvailable"), S.bTailAvailable); O->SetNumberField(TEXT("tailAnchor"), S.TailAnchor);
	O->SetBoolField(TEXT("rangeEnd"), S.bRangeEnd); O->SetBoolField(TEXT("capacityExceeded"), S.bCapacityExceeded);
	O->SetBoolField(TEXT("followKnown"), S.bFollowKnown); O->SetBoolField(TEXT("following"), S.bFollowing);
	SetPair(O, TEXT("position"), S.ViewportPosition); SetPair(O, TEXT("size"), S.ViewportSize);
	TArray<TSharedPtr<FJsonValue>> Markers;
	for (int32 I = 0; I < FMath::Clamp(S.MarkerCount, 0, MatchedWheelMaxMarkers); ++I)
	{
		const auto& M = S.Markers[I]; auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("id"), M.Id.MessageId.ToString(EGuidFormats::DigitsWithHyphensLower));
		Row->SetNumberField(TEXT("part"), M.Id.PartIndex); Row->SetNumberField(TEXT("offset"), M.Id.SourceOffset);
		Row->SetNumberField(TEXT("revision"), M.Revision); Row->SetBoolField(TEXT("tail"), M.bTail);
		SetPair(Row, TEXT("position"), M.Position); SetPair(Row, TEXT("size"), M.Size); Markers.Add(MakeShared<FJsonValueObject>(Row));
	}
	O->SetArrayField(TEXT("markers"), Markers); return O;
}
TSharedRef<FJsonObject> MatchedWheelAnalysisJson(const FMatchedWheelAnalysis& A)
{
	auto O = MakeShared<FJsonObject>(); O->SetBoolField(TEXT("passed"), A.IsValid()); O->SetStringField(TEXT("error"), A.Error);
	O->SetNumberField(TEXT("upPhysicalY"), A.UpTravel); O->SetNumberField(TEXT("downPhysicalY"), A.DownTravel);
	O->SetNumberField(TEXT("roundTripPhysicalY"), A.RoundTrip); O->SetNumberField(TEXT("bridges"), A.Bridges);
	O->SetNumberField(TEXT("pendingSamples"), A.PendingSamples); TArray<TSharedPtr<FJsonValue>> Values;
	for (double V : A.FirstMovementMs) Values.Add(MakeShared<FJsonValueNumber>(V)); O->SetArrayField(TEXT("firstMovementMs"), Values); return O;
}

bool DecodeMatchedWheelPage(const FString& Json, const FVector2D& Position, double Scale, const FVector2D& Size,
	TArray<FMatchedWheelObservation>& Samples, TArray<FMatchedWheelEvent>& Events, FString& Error)
{
	using namespace MatchedWheelPrivate;
	Samples.Reset(); Events.Reset(); Error = TEXT("Malformed bounded page wheel report");
	if (!IsNativeJsonArgumentSafe(Json, MatchedWheelMaxCharacters) || !Finite(Position) || !Finite(Size) || !FMath::IsFinite(Scale) || Scale <= 0) return false;
	TSharedPtr<FJsonObject> O;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), O) || !O) return false;
	FString Failure; if (!O->HasTypedField<EJson::String>(TEXT("error")) || !O->TryGetStringField(TEXT("error"), Failure)) return false;
	if (!Failure.IsEmpty()) { Error = TEXT("Page observer: ") + Failure.Left(500); return false; }
	FVector2D Viewport; double Dpr = 0;
	if (!Pair(*O, TEXT("viewport"), Viewport) || !Viewport.Equals(Size, 1.0f) || !Number(*O, TEXT("dpr"), Dpr) || Dpr <= 0) return false;
	const TArray<TSharedPtr<FJsonValue>> *Rows = nullptr, *Wheel = nullptr;
	if (!O->TryGetArrayField(TEXT("samples"), Rows) || !Rows || Rows->Num() < 4 || Rows->Num() > MatchedWheelMaxSamples
		|| !O->TryGetArrayField(TEXT("events"), Wheel) || !Wheel || Wheel->Num() > MatchedWheelMaxEvents) return false;
	Samples.Reserve(Rows->Num()); Events.Reserve(Wheel->Num());
	for (const auto& Value : *Rows)
	{
		if (!Value || Value->Type != EJson::Object) return false; const auto Row = Value->AsObject(); FMatchedWheelObservation S;
		if (!Number(*Row, TEXT("seconds"), S.Seconds) || !Integer(*Row, TEXT("sequence"), S.Sequence, MatchedWheelMaxSamples)
			|| !Integer(*Row, TEXT("received"), S.Received, MatchedWheelMaxEvents) || !Pair(*Row, TEXT("position"), S.ViewportPosition)
			|| !Pair(*Row, TEXT("size"), S.ViewportSize) || !Boolean(*Row, TEXT("ready"), S.bReady)
			|| !Boolean(*Row, TEXT("focused"), S.bFocused) || !Boolean(*Row, TEXT("draftMatches"), S.bDraftMatches)
			|| !Boolean(*Row, TEXT("selectionEmpty"), S.bSelectionEmpty) || !Boolean(*Row, TEXT("atTop"), S.bAtTop)
			|| !Boolean(*Row, TEXT("atTail"), S.bAtTail) || !Boolean(*Row, TEXT("tailAvailable"), S.bTailAvailable)
			|| !Boolean(*Row, TEXT("rangeEnd"), S.bRangeEnd) || !Number(*Row, TEXT("tailAnchor"), S.TailAnchor)) return false;
		S.TailAnchor = Position.Y + S.TailAnchor * Scale;
		S.Scale = Scale; S.ViewportPosition = Position + S.ViewportPosition * Scale; S.ViewportSize *= Scale;
		const TArray<TSharedPtr<FJsonValue>>* Markers = nullptr;
		if (!Row->TryGetArrayField(TEXT("markers"), Markers) || !Markers || Markers->Num() > MatchedWheelMaxMarkers) return false;
		for (const auto& Marker : *Markers)
		{
			if (!Marker || Marker->Type != EJson::Object) return false; const auto M = Marker->AsObject(); auto& Target = S.Markers[S.MarkerCount++]; FString Id;
			if (!M->HasTypedField<EJson::String>(TEXT("id")) || !M->TryGetStringField(TEXT("id"), Id) || Id.Len() > 40 || !FGuid::ParseExact(Id, EGuidFormats::DigitsWithHyphensLower, Target.Id.MessageId)
				|| !Pair(*M, TEXT("position"), Target.Position) || !Pair(*M, TEXT("size"), Target.Size) || !Boolean(*M, TEXT("tail"), Target.bTail)) return false;
			Target.Id.PartIndex = -1; Target.Position = Position + Target.Position * Scale; Target.Size *= Scale;
		}
		if (!Valid(S)) return false; Samples.Add(MoveTemp(S));
	}
	for (const auto& Value : *Wheel)
	{
		if (!Value || Value->Type != EJson::Object) return false; const auto E = Value->AsObject(); FMatchedWheelEvent Event; double Delta = 0; bool Trusted = false;
		if (!Number(*E, TEXT("seconds"), Event.Seconds) || !Number(*E, TEXT("deltaY"), Delta) || Delta == 0
			|| !Boolean(*E, TEXT("trusted"), Trusted) || !Trusted || !Integer(*E, TEXT("deltaMode"), Event.DomDeltaMode, 2)) return false;
		// This proves browser reception only; native owned hit/route evidence is
		// separately retained by the controller. Never invent a route duration.
		Event.Delta = Delta < 0 ? 1.f : -1.f; Event.DomDeltaY = Delta; Event.bBrowserReceipt = Event.bTrusted = true; Events.Add(Event);
	}
	Error.Reset(); return true;
}
}
#endif
