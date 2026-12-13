// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatWheelScroll.h"
#include "NativeChat/NativeChatPresentation.h"
#include "Misc/AutomationTest.h"
#include <limits>

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeWheelTailBoundTest, "NeoStack.NativeChat.Wheel.TailBound",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeWheelTailBoundTest::RunTest(const FString&)
{
	int32 Visits = 0;
	const auto NearTail = FindNativeWheelTailOffset(16, 760.0, [&Visits](int32 Index) -> TOptional<double>
	{ ++Visits; return Index % 2 == 0 ? 192.0 : 576.0; });
	TestTrue(TEXT("Known real suffix provides a bound"), NearTail.IsSet());
	if (NearTail.IsSet()) TestTrue(TEXT("Tail bound accounts for entire viewport"), FMath::IsNearlyEqual(NearTail.GetValue(), 14.0 + 8.0 / 192.0, 1e-10));
	TestEqual(TEXT("Only two existing suffix heights are read"), Visits, 2);
	const auto Missing = FindNativeWheelTailOffset(16, 760.0, [](int32 Index) -> TOptional<double>
	{ return Index == 15 ? TOptional<double>(576.0) : TOptional<double>(); });
	TestFalse(TEXT("Missing generated predecessor leaves bound unknown"), Missing.IsSet());
	Visits = 0;
	const auto Limit = FindNativeWheelTailOffset(10000, 5000.0, [&Visits](int32) -> TOptional<double> { ++Visits; return 1.0; });
	TestFalse(TEXT("Tiny-row suffix beyond quota remains unknown"), Limit.IsSet());
	TestEqual(TEXT("Quota never scans complete large source"), Visits, NativeWheelTailRowLimit);
	for (double Height : {0.0, -1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()})
		TestFalse(TEXT("Invalid heights cannot establish a guessed bound"), FindNativeWheelTailOffset(1, 400.0, [Height](int32) -> TOptional<double> { return Height; }).IsSet());
	const auto Tall = FindNativeWheelTailOffset(1, 400.0, [](int32) -> TOptional<double> { return 1536.0; });
	TestTrue(TEXT("Single oversized row tail can be measured"), Tall.IsSet());
	if (Tall.IsSet()) TestTrue(TEXT("Oversized row accounts for visible remainder"), FMath::IsNearlyEqual(Tall.GetValue(), 1.0 - 400.0 / 1536.0, 1e-10));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeWheelPresentationRevisionTest, "NeoStack.NativeChat.Wheel.PresentationGeometryRevision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeWheelPresentationRevisionTest::RunTest(const FString&)
{
	for (EACPContentBlockType Type : {EACPContentBlockType::Text, EACPContentBlockType::Thought})
	{
		FTranscriptDocument Document; FTranscriptPresentation View; TArray<FTranscriptBlockPtr> Rows;
		FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
		FACPContentBlock Part; Part.Type = Type; Part.Text = TEXT("Short source"); Part.bIsStreaming = true;
		Message.ContentBlocks.Add(Part); Document.UpdateMessage(Message, 1); View.Rebuild(Document, {Message.MessageId}, Rows);
		const uint64 Before = View.GetGeometryRevision(); const int32 Count = Rows.Num();
		FACPMessageAppend Append; TestTrue(TEXT("Fixture has actual append cursor"), Document.GetAppendCursor(Message.MessageId, Append.Base));
		Append.Revision = 2; Append.Type = Type; Append.Text = TEXT(" more");
		FTranscriptDocumentUpdate Update; TestTrue(TEXT("Actual document append accepted"), Document.ApplyAppend(Append, Update));
		bool Changed = false; TestTrue(TEXT("Actual same-count projection accepted"), View.TryApplyAppend(Document, Append, Rows, Changed));
		TestEqual(TEXT("Fixture keeps same projected row count"), Rows.Num(), Count);
		TestTrue(TEXT("Text and collapsed-thought title appends change layout revision"), View.GetGeometryRevision() > Before);
		uint64 Previous = View.GetGeometryRevision();
		View.Toggle({Message.MessageId, 0, -1});
		TestTrue(TEXT("Expansion invalidates geometry before any rebuild"), View.GetGeometryRevision() > Previous);
		Previous = View.GetGeometryRevision(); View.Rebuild(Document, {Message.MessageId}, Rows);
		TestTrue(TEXT("Projection rebuild advances layout revision"), View.GetGeometryRevision() > Previous);
		Previous = View.GetGeometryRevision(); View.Reset();
		TestTrue(TEXT("Reset does not reset the geometry generation"), View.GetGeometryRevision() > Previous);
	}
	return true;
}
}
#endif
