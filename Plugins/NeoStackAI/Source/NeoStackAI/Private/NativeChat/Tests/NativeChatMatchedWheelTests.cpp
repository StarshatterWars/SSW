// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatMatchedWheel.h"
#include "NativeChat/NativeChatMatchedPerformanceData.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMatchedWheelScheduleTest, "NeoStack.NativeChat.MatchedPerformance.Wheel.ScheduleAndFraming", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMatchedWheelScheduleTest::RunTest(const FString&)
{
	bool Missed = false;
	TestFalse(TEXT("No early wheel input"), IsMatchedWheelDue(0.499, 0, false, Missed)); TestFalse(TEXT("Early input is not a missed slot"), Missed);
	TestTrue(TEXT("First fixed event due"), IsMatchedWheelDue(0.5, 0, false, Missed));
	TestTrue(TEXT("One frame late remains measurable"), IsMatchedWheelDue(0.533, 0, false, Missed));
	TestFalse(TEXT("An entire missed slot cannot become a burst"), IsMatchedWheelDue(0.625, 0, false, Missed)); TestTrue(TEXT("Miss recorded"), Missed);
	TestEqual(TEXT("Pause after 12th up is one second"), MatchedWheelDueSeconds(12, false) - MatchedWheelDueSeconds(11, false), 1.0);
	TestEqual(TEXT("Setup has exactly 12 events"), MatchedWheelDueSeconds(12, true), -1.0);
	TestEqual(TEXT("Measured phase has exactly 24 events"), MatchedWheelDueSeconds(24, false), -1.0);
	TestFalse(TEXT("Negative event is refused"), IsMatchedWheelDue(1, -1, false, Missed)); TestTrue(TEXT("Invalid index fails cadence"), Missed);

	FMatchedWheelChunks Chunks; FString Error;
	TestTrue(TEXT("First bounded chunk admitted"), Chunks.Add(0, 2, 6, TEXT("abc"), Error));
	TestFalse(TEXT("Not complete before exact terminal chunk"), Chunks.IsComplete());
	TestFalse(TEXT("Duplicate chunk rejected"), Chunks.Add(0, 2, 6, TEXT("abc"), Error));
	TestEqual(TEXT("Duplicate does not append data"), Chunks.Text, FString(TEXT("abc")));
	TestFalse(TEXT("Changed total rejected"), Chunks.Add(1, 2, 7, TEXT("def"), Error));
	TestFalse(TEXT("Changed chunk count rejected"), Chunks.Add(1, 3, 6, TEXT("def"), Error));
	TestTrue(TEXT("Exact terminal chunk accepted"), Chunks.Add(1, 2, 6, TEXT("def"), Error)); TestTrue(TEXT("Complete exact payload"), Chunks.IsComplete());
	TestFalse(TEXT("Post-completion chunk rejected"), Chunks.Add(2, 3, 9, TEXT("ghi"), Error));
	Chunks.Reset(); TestTrue(TEXT("Reset drops payload"), Chunks.Text.IsEmpty());
	TestFalse(TEXT("Aggregate cap checked before reserve"), Chunks.Add(0, 1, MatchedWheelMaxCharacters + 1, TEXT("x"), Error));
	TestFalse(TEXT("Chunk count cap"), Chunks.Add(0, MatchedWheelMaxChunks + 1, 1, TEXT("x"), Error));
	TestFalse(TEXT("Per-envelope data cap"), Chunks.Add(0, 1, MatchedWheelChunkCharacters + 1, FString::ChrN(MatchedWheelChunkCharacters + 1, TEXT('x')), Error));
	TestFalse(TEXT("Short terminal payload fails"), Chunks.Add(0, 1, 4, TEXT("abc"), Error)); TestFalse(TEXT("Short terminal never complete"), Chunks.IsComplete());

	return true;
}

namespace
{
FMatchedWheelObservation WheelSample(double Time, int32 Sequence, int32 Received, double Travel)
{
	FMatchedWheelObservation S; S.Seconds = Time; S.Sequence = Sequence; S.Received = Received; S.Scale = 1;
	S.bReady = S.bFocused = S.bDraftMatches = S.bSelectionEmpty = true; S.ViewportSize = FVector2D(600, 400);
	S.MarkerCount = 1; auto& Marker = S.Markers[0]; Marker.Id.MessageId = FGuid(1, 2, 3, 4); Marker.Revision = 7;
	Marker.Position = FVector2D(0, -1400 + Travel); Marker.Size = FVector2D(600, 3000);
	S.bAtTail = S.bTailAvailable = S.bRangeEnd = Received == 0 || Received == 24; S.TailAnchor = 400 + Travel;
	return S;
}
void WheelRoundTrip(TArray<FMatchedWheelObservation>& Samples, TArray<FMatchedWheelEvent>& Events)
{
	Samples.Add(WheelSample(0, 0, 0, 0)); double Travel = 0;
	for (int32 I = 0; I < 24; ++I)
	{
		FMatchedWheelEvent Event; Event.Seconds = Event.Scheduled = MatchedWheelDueSeconds(I, false); Event.Delta = I < 12 ? 1.f : -1.f;
		Event.bHit = Event.bHandled = true; Events.Add(Event); Travel += Event.Delta * 96;
		Samples.Add(WheelSample(Event.Seconds + 0.01, Samples.Num(), I + 1, Travel));
	}
	for (int32 I = 0; I < 3; ++I) Samples.Add(WheelSample(Events.Last().Seconds + 0.05 + I * 0.04, Samples.Num(), 24, 0));
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMatchedWheelOracleTest, "NeoStack.NativeChat.MatchedPerformance.Wheel.PhysicalCoverage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMatchedWheelOracleTest::RunTest(const FString&)
{
	TArray<FMatchedWheelObservation> Samples; TArray<FMatchedWheelEvent> Events; WheelRoundTrip(Samples, Events);
	auto Result = AnalyzeMatchedWheel(Samples, Events, false, false);
	TestTrue(TEXT("Independent declared physical round trip accepted"), Result.IsValid());
	TestEqual(TEXT("Up travel comes from actual marker positions"), Result.UpTravel, 1152.0);
	TestEqual(TEXT("Down travel comes from actual marker positions"), Result.DownTravel, -1152.0);
	TestTrue(TEXT("Local endpoint remains positive"), Result.FirstMovementMs.Num() == 24 && FMath::IsNearlyEqual(Result.FirstMovementMs[0], 10.0, 0.001));
	const auto Original = Samples;
	for (auto& Sample : Samples) Sample.Markers[0].Position.X = 10000;
	TestFalse(TEXT("Y motion of an entirely offscreen-X marker is not visible travel"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Samples = Original;
	Samples[1].Markers[0].Position.X += 5;
	TestFalse(TEXT("Horizontal reflow invalidates a vertical marker bridge"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Samples = Original;
	auto Pending = Samples.Last(); Pending.Seconds += 0.04; Pending.Sequence = Samples.Num(); Pending.bReady = false; Pending.MarkerCount = 0;
	Samples.Add(Pending);
	TestFalse(TEXT("Trailing unavailable final observation cannot inherit an old settled tail"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid());
	auto OneReady = Original.Last(); OneReady.Seconds = Pending.Seconds + 0.04; OneReady.Sequence = Samples.Num(); Samples.Add(OneReady);
	TestFalse(TEXT("A pending interruption resets three-consecutive-ready settlement"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Samples = Original;
	Events.Last().Seconds += 0.04;
	TestFalse(TEXT("A tail edge cannot excuse movement observed before its reported receipt"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Events.Last().Seconds -= 0.04;
	Samples[1].Markers[0].Revision++;
	TestFalse(TEXT("Changed revision cannot fabricate scroll travel"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Samples = Original;
	Samples[1].Markers[0].Id.SourceOffset++;
	TestFalse(TEXT("Missing stable identity bridge rejected"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Samples = Original;
	Samples[1].ViewportSize.Y++;
	TestFalse(TEXT("Viewport change invalidates comparison"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Samples = Original;
	Samples[1].Scale = 1.5;
	TestFalse(TEXT("Scale change cannot be counted as input"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Samples = Original;
	Samples[1].Markers[0].Size.Y += 100;
	TestFalse(TEXT("Height change cannot masquerade as distance"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Samples = Original;
	Samples[1].bDraftMatches = false;
	TestFalse(TEXT("Unchanged draft is an acceptance gate"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Samples = Original;
	Samples[1].bFocused = false;
	TestFalse(TEXT("Focus loss is not an eligible run"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Samples = Original;
	Samples[1].bReady = false;
	TestFalse(TEXT("Two notches without intermediate geometry fail coverage"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Samples = Original;
	Samples[1].bCapacityExceeded = true;
	TestFalse(TEXT("Overflow cannot silently truncate visible markers"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Samples = Original;
	Samples.Last().TailAnchor += 16;
	TestFalse(TEXT("Changing decorative range cannot substitute a different initial content anchor"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Samples = Original;
	Events[0].bHit = false;
	TestFalse(TEXT("Missing owned hit never passes through geometry alone"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Events[0].bHit = true;
	Events[0].bHandled = false;
	TestFalse(TEXT("Unhandled route remains a failure"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid()); Events[0].bHandled = true;
	for (auto& Event : Events) { Event.bBrowserReceipt = Event.bTrusted = true; Event.bHit = Event.bHandled = false; }
	TestTrue(TEXT("Trusted browser reception uses its separate endpoint without inventing native hit fields"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid());
	Events[0].bTrusted = false;
	TestFalse(TEXT("Synthetic DOM dispatch does not establish default input"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMatchedWheelInitialTailTest, "NeoStack.NativeChat.MatchedPerformance.Wheel.InitialTailAdmission", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMatchedWheelInitialTailTest::RunTest(const FString&)
{
	TArray<FMatchedWheelObservation> Samples; TArray<FMatchedWheelEvent> Events; WheelRoundTrip(Samples, Events);
	Samples[0].bAtTail = false;
	TestFalse(TEXT("A completed round trip cannot legitimize an initially hidden tail"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid());
	Samples[0].bAtTail = true; Samples[0].bTailAvailable = false;
	TestFalse(TEXT("A claimed tail without actual final geometry is not admission"), AnalyzeMatchedWheel(Samples, Events, false, false).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMatchedWheelStreamOracleTest, "NeoStack.NativeChat.MatchedPerformance.Wheel.SetupAndStreaming", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMatchedWheelStreamOracleTest::RunTest(const FString&)
{
	TArray<FMatchedWheelObservation> Samples; TArray<FMatchedWheelEvent> Events; WheelRoundTrip(Samples, Events);
	Events.SetNum(12); Samples.SetNum(13);
	for (int32 I = 0; I < 3; ++I) Samples.Add(WheelSample(Events.Last().Seconds + 0.05 + I * 0.04, Samples.Num(), 12, 1152));
	TestTrue(TEXT("Separate12-up setup physically moves reader above tail"), AnalyzeMatchedWheel(Samples, Events, true, false).IsValid());
	Samples.Last().bAtTail = Samples.Last().bTailAvailable = true;
	TestFalse(TEXT("Setup still at tail cannot admit streaming comparison"), AnalyzeMatchedWheel(Samples, Events, true, false).IsValid());
	Samples.Reset(); Events.Reset(); WheelRoundTrip(Samples, Events);
	for (int32 I = 0; I < 6; ++I) Samples.Add(WheelSample(5.0 + I, Samples.Num(), 24, 0));
	for (auto& Sample : Samples) { Sample.bAtTail = Sample.bTailAvailable = false; Sample.bFollowKnown = true; Sample.bFollowing = false; }
	const auto Stable = Samples;
	TestTrue(TEXT("Streaming wheel round trip retains its non-tail marker through no-input remainder"), AnalyzeMatchedWheel(Samples, Events, false, true).IsValid());
	Samples.Last().Markers[0].Position.Y += 8;
	TestFalse(TEXT("Post-settlement stream pull-back fails without more input"), AnalyzeMatchedWheel(Samples, Events, false, true).IsValid()); Samples = Stable;
	Samples[0].bFollowing = true;
	TestFalse(TEXT("Known follow state cannot reactivate while streaming above tail"), AnalyzeMatchedWheel(Samples, Events, false, true).IsValid()); Samples = Stable;
	Samples.Last().bAtTail = Samples.Last().bTailAvailable = true;
	TestFalse(TEXT("Streaming final reader must remain above growing tail"), AnalyzeMatchedWheel(Samples, Events, false, true).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMatchedWheelPageProtocolTest, "NeoStack.NativeChat.MatchedPerformance.Wheel.PageProtocol", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMatchedWheelPageProtocolTest::RunTest(const FString&)
{
	auto Payload = []()
	{
		auto Root = MakeShared<FJsonObject>(); Root->SetStringField(TEXT("error"), TEXT(""));
		Root->SetArrayField(TEXT("viewport"), {MakeShared<FJsonValueNumber>(600), MakeShared<FJsonValueNumber>(400)}); Root->SetNumberField(TEXT("dpr"), 1.5);
		TArray<TSharedPtr<FJsonValue>> Samples;
		for (int32 I = 0; I < 4; ++I) Samples.Add(MakeShared<FJsonValueObject>(MatchedWheelObservationJson(WheelSample(I * 0.04, I, 0, 0))));
		Root->SetArrayField(TEXT("samples"), Samples); Root->SetArrayField(TEXT("events"), {}); return Root;
	};
	auto Decode = [](const TSharedRef<FJsonObject>& Root, TArray<FMatchedWheelObservation>& Samples, FString& Error)
	{
		FString Text; FJsonSerializer::Serialize(Root, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
		TArray<FMatchedWheelEvent> Events; return DecodeMatchedWheelPage(Text, FVector2D(100, 200), 1.5, FVector2D(600, 400), Samples, Events, Error);
	};
	TArray<FMatchedWheelObservation> Samples; FString Error; auto Root = Payload();
	TestTrue(TEXT("Bounded page geometry decoded with actual owned transform"), Decode(Root, Samples, Error));
	if (Samples.Num() == 4)
	{
		TestTrue(TEXT("CSS transform applied once, not multiplied by DPR again"), Samples[0].ViewportSize.Equals(FVector2D(900, 600), 0.001f));
		TestEqual(TEXT("Actual tail anchor transformed from CSS to screen"), Samples[0].TailAnchor, 800.0);
	}
	Root->SetNumberField(TEXT("error"), 0);
	TestFalse(TEXT("Numeric string coercion is refused by the real decoder"), Decode(Root, Samples, Error)); Root = Payload();
	Root->SetArrayField(TEXT("viewport"), {MakeShared<FJsonValueString>(TEXT("600")), MakeShared<FJsonValueNumber>(400)});
	TestFalse(TEXT("Numeric strings cannot masquerade as viewport measurements"), Decode(Root, Samples, Error)); Root = Payload();
	Root->GetArrayField(TEXT("samples"))[0]->AsObject()->SetStringField(TEXT("focused"), TEXT("true"));
	TestFalse(TEXT("String booleans are refused"), Decode(Root, Samples, Error)); Root = Payload();
	Root->GetArrayField(TEXT("samples"))[0]->AsObject()->GetArrayField(TEXT("markers"))[0]->AsObject()->SetStringField(TEXT("id"), TEXT("not-the-real-marker"));
	TestFalse(TEXT("Malformed identity cannot enter physical analysis"), Decode(Root, Samples, Error)); Root = Payload();
	TArray<TSharedPtr<FJsonValue>> TooMany;
	for (int32 I = 0; I <= MatchedWheelMaxMarkers; ++I) TooMany.Add(Root->GetArrayField(TEXT("samples"))[0]->AsObject()->GetArrayField(TEXT("markers"))[0]);
	Root->GetArrayField(TEXT("samples"))[0]->AsObject()->SetArrayField(TEXT("markers"), TooMany);
	TestFalse(TEXT("Actual decoder rejects marker capacity before fixed-array writes"), Decode(Root, Samples, Error)); Root = Payload();
	auto Event = MakeShared<FJsonObject>(); Event->SetNumberField(TEXT("seconds"), 0.01); Event->SetNumberField(TEXT("deltaY"), -120);
	Event->SetNumberField(TEXT("deltaMode"), 0); Event->SetBoolField(TEXT("trusted"), false); Root->SetArrayField(TEXT("events"), {MakeShared<FJsonValueObject>(Event)});
	TestFalse(TEXT("Untrusted DOM input fails actual protocol decode"), Decode(Root, Samples, Error));
	return true;
}
}
#endif
