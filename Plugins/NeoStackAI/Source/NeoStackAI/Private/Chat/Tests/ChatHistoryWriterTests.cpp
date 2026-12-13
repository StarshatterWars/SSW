// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Chat/ChatHistoryWriter.h"
#include "HAL/Event.h"
#include "Misc/AutomationTest.h"
#include <atomic>

namespace
{
FNeoStackHistoryWriter::FPayload HistoryPayload(const FGuid& Generation, uint64 Revision,
	int32 Index = 0, uint64 Bytes = 100, ENeoStackHistoryWriteKind Kind = ENeoStackHistoryWriteKind::Row)
{
	auto Payload = MakeShared<FNeoStackHistoryWrite, ESPMode::ThreadSafe>();
	Payload->SessionId = TEXT("isolated-history-writer");
	Payload->StoreGeneration = Generation; Payload->SessionEpoch = 1;
	Payload->Revision = Revision; Payload->MessageIndex = Index;
	Payload->Metadata.Title = FString::ChrN(static_cast<int32>(Bytes), TEXT('x')); Payload->Kind = Kind;
	if (Kind == ENeoStackHistoryWriteKind::Row) Payload->Messages.AddDefaulted();
	return Payload;
}

struct FHistorySinkGate
{
	FEventRef Entered{EEventMode::ManualReset}, Release{EEventMode::ManualReset};
	std::atomic<bool> TimedOut{false};
	// Only the serial sink writes; assertions read after Drain joins its task.
	TArray<uint64> Seen;
	ENeoStackHistoryCommit Write(const FNeoStackHistoryWrite& Payload, FString&)
	{
		if (Seen.IsEmpty())
		{
			Entered->Trigger();
			if (!Release->Wait(5000)) TimedOut.store(true);
		}
		Seen.Add(Payload.Revision); return ENeoStackHistoryCommit::Committed;
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHistoryWriterCoalescingTest, "NeoStack.NativeChat.HistoryWriter.Coalescing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHistoryWriterCoalescingTest::RunTest(const FString&)
{
	const auto Gate = MakeShared<FHistorySinkGate, ESPMode::ThreadSafe>();
	FNeoStackHistoryWriter Writer([Gate](const FNeoStackHistoryWrite& Payload, FString& Error) { return Gate->Write(Payload, Error); });
	const FGuid Generation = FGuid::NewGuid(); uint64 Sequence = 0;
	TestTrue(TEXT("First immutable row admitted"), Writer.Enqueue(HistoryPayload(Generation, 1), Sequence) == ENeoStackHistoryAdmission::Accepted);
	TestTrue(TEXT("Admission assigns a sequence"), Sequence > 0);
	TestTrue(TEXT("Sink holds the admitted head"), Gate->Entered->Wait(5000));
	TestTrue(TEXT("A newer same row queues behind the immutable head"), Writer.Enqueue(HistoryPayload(Generation, 2), Sequence) == ENeoStackHistoryAdmission::Accepted);
	TestTrue(TEXT("Latest queued row coalesces"), Writer.Enqueue(HistoryPayload(Generation, 3, 0, 140), Sequence) == ENeoStackHistoryAdmission::Accepted);
	const uint64 LatestSequence = Sequence;
	TestEqual(TEXT("Head and latest snapshot are the only retained rows"), Writer.PendingCount(), 2);
	TestEqual(TEXT("Coalescing replaces retained bytes"), Writer.PendingBytes(), MeasureNeoStackHistoryWrite(*HistoryPayload(Generation, 1)) + MeasureNeoStackHistoryWrite(*HistoryPayload(Generation, 3, 0, 140)));
	TestTrue(TEXT("Older revision cannot replace a newer queued row"), Writer.Enqueue(HistoryPayload(Generation, 2), Sequence) == ENeoStackHistoryAdmission::Stale);
	TestEqual(TEXT("Rejected revision gets no acknowledgement sequence"), Sequence, uint64(0));
	TArray<FNeoStackHistoryWriteResult> Results; Writer.TakeResults(Results);
	TestTrue(TEXT("Admission while sink is held is not durability"), Results.IsEmpty());
	Writer.StopAdmission(); Gate->Release->Trigger();
	TestTrue(TEXT("Stopped writer drains"), Writer.Drain(FTimespan::FromSeconds(10)));
	TestFalse(TEXT("Held sink was released intentionally"), Gate->TimedOut.load());
	TestTrue(TEXT("Only original head and latest revision reach sink"), Gate->Seen == TArray<uint64>({1,3}));
	Writer.TakeResults(Results);
	TestTrue(TEXT("Latest durable row revision is acknowledged"), Results.ContainsByPredicate([LatestSequence](const auto& Result)
		{ return Result.bCommitted && Result.Sequence == LatestSequence && Result.Revision == 3 && Result.MessageIndex == 0; }));
	TestFalse(TEXT("Superseded queued revision is never reported committed"), Results.ContainsByPredicate([](const auto& Result) { return Result.Revision == 2; }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHistoryWriterBarrierTest, "NeoStack.NativeChat.HistoryWriter.BarrierOrdering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHistoryWriterBarrierTest::RunTest(const FString&)
{
	const auto Gate = MakeShared<FHistorySinkGate, ESPMode::ThreadSafe>();
	FNeoStackHistoryWriter Writer([Gate](const FNeoStackHistoryWrite& Payload, FString& Error) { return Gate->Write(Payload, Error); });
	const FGuid Generation = FGuid::NewGuid(); uint64 Sequence = 0;
	Writer.Enqueue(HistoryPayload(Generation, 1), Sequence);
	TestTrue(TEXT("First row holds worker"), Gate->Entered->Wait(5000));
	TestTrue(TEXT("Pre-barrier row admitted"), Writer.Enqueue(HistoryPayload(Generation, 2), Sequence) == ENeoStackHistoryAdmission::Accepted);
	TestTrue(TEXT("Checkpoint admitted in order"), Writer.Enqueue(HistoryPayload(Generation, 3, INDEX_NONE, 50, ENeoStackHistoryWriteKind::Checkpoint), Sequence) == ENeoStackHistoryAdmission::Accepted);
	TestTrue(TEXT("Post-barrier same row is separately retained"), Writer.Enqueue(HistoryPayload(Generation, 4), Sequence) == ENeoStackHistoryAdmission::Accepted);
	TestEqual(TEXT("Checkpoint seals earlier row coalescing"), Writer.PendingCount(), 4);
	Writer.StopAdmission(); Gate->Release->Trigger();
	TestTrue(TEXT("Barrier queue drains"), Writer.Drain(FTimespan::FromSeconds(10)));
	TestFalse(TEXT("Gate did not time out"), Gate->TimedOut.load());
	TestTrue(TEXT("Sink observes both revisions with checkpoint between"), Gate->Seen == TArray<uint64>({1,2,3,4}));
	TArray<FNeoStackHistoryWriteResult> Results; Writer.TakeResults(Results);
	TestTrue(TEXT("Checkpoint has its own successful receipt"), Results.ContainsByPredicate([](const auto& Result)
		{ return Result.Kind == ENeoStackHistoryWriteKind::Checkpoint && Result.Revision == 3 && Result.bCommitted; }));
	TestTrue(TEXT("Post-barrier row has its own durable acknowledgement"), Results.ContainsByPredicate([](const auto& Result)
		{ return Result.Kind == ENeoStackHistoryWriteKind::Row && Result.Revision == 4 && Result.bCommitted; }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHistoryWriterRetryTest, "NeoStack.NativeChat.HistoryWriter.FailureRetry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHistoryWriterRetryTest::RunTest(const FString&)
{
	const auto Gate = MakeShared<FHistorySinkGate, ESPMode::ThreadSafe>();
	bool FailFirst = true;
	FNeoStackHistoryWriter Writer([Gate, &FailFirst](const FNeoStackHistoryWrite& Payload, FString& Error)
	{
		Gate->Write(Payload, Error);
		if (FailFirst) { FailFirst = false; Error = TEXT("Synthetic disk failure"); return ENeoStackHistoryCommit::Failed; }
		return ENeoStackHistoryCommit::Committed;
	});
	const FGuid Generation = FGuid::NewGuid(); uint64 Sequence = 0;
	Writer.Enqueue(HistoryPayload(Generation, 1), Sequence); const uint64 FailedSequence = Sequence;
	TestTrue(TEXT("First attempt is held"), Gate->Entered->Wait(5000));
	Writer.Enqueue(HistoryPayload(Generation, 2, 1), Sequence);
	Writer.StopAdmission(); Gate->Release->Trigger();
	TestFalse(TEXT("Failed head is not reported as drained"), Writer.Drain(FTimespan::FromSeconds(10)));
	TestTrue(TEXT("Later row did not overtake failure"), Gate->Seen == TArray<uint64>({1}));
	TestEqual(TEXT("Failure retains both snapshots for retry"), Writer.PendingCount(), 2);
	TArray<FNeoStackHistoryWriteResult> Results; Writer.TakeResults(Results);
	TestTrue(TEXT("Failure receipt retains exact snapshot identity"), Results.Num() == 1 && !Results[0].bCommitted
		&& Results[0].Sequence == FailedSequence && Results[0].Error == TEXT("Synthetic disk failure"));
	Writer.Retry();
	TestTrue(TEXT("Retry after stopping admission drains owned snapshots"), Writer.Drain(FTimespan::FromSeconds(10)));
	TestTrue(TEXT("Head is retried before later row"), Gate->Seen == TArray<uint64>({1,1,2}));
	Writer.TakeResults(Results);
	TestTrue(TEXT("Retry success acknowledges original sequence then later row"), Results.Num() == 2 && Results[0].bCommitted && Results[1].bCommitted && Results[0].Sequence == FailedSequence);
	TestEqual(TEXT("Durable drain releases payload byte budget"), Writer.PendingBytes(), uint64(0));
	TestFalse(TEXT("Gate released before its timeout"), Gate->TimedOut.load());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHistoryWriterCapacityTest, "NeoStack.NativeChat.HistoryWriter.Capacity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHistoryWriterCapacityTest::RunTest(const FString&)
{
	// Test byte and operation limits independently; a rejected immutable snapshot
	// stays caller-owned so the producer can retain dirty state and retry later.
	for (const bool ByteLimit : {true, false})
	{
		const auto Gate = MakeShared<FHistorySinkGate, ESPMode::ThreadSafe>();
		const FGuid Generation = FGuid::NewGuid(); uint64 Sequence = 0;
		const uint64 OnePayloadBytes = MeasureNeoStackHistoryWrite(*HistoryPayload(Generation, 1));
		FNeoStackHistoryWriter Writer([Gate](const FNeoStackHistoryWrite& Payload, FString& Error) { return Gate->Write(Payload, Error); }, ByteLimit ? OnePayloadBytes + 1 : 8 * 1024 * 1024, ByteLimit ? 8 : 1);
		Writer.Enqueue(HistoryPayload(Generation, 1), Sequence);
		TestTrue(TEXT("Capacity fixture holds admitted head"), Gate->Entered->Wait(5000));
		const auto Rejected = HistoryPayload(Generation, 2, 1);
		TestTrue(TEXT("Full admission refuses excess retained work"), Writer.Enqueue(Rejected, Sequence) == ENeoStackHistoryAdmission::Full);
		TestEqual(TEXT("Full admission does not fabricate sequence"), Sequence, uint64(0));
		TestTrue(TEXT("Caller retains rejected row snapshot"), Rejected->Revision == 2 && Rejected->MessageIndex == 1 && Rejected->Messages.Num() == 1);
		TestEqual(TEXT("Rejected payload consumes no queue bytes"), Writer.PendingBytes(), OnePayloadBytes);
		TestEqual(TEXT("Rejected payload consumes no queue slot"), Writer.PendingCount(), 1);
		Writer.StopAdmission(); Gate->Release->Trigger();
		TestTrue(TEXT("Capacity fixture drains"), Writer.Drain(FTimespan::FromSeconds(10)));
		TestTrue(TEXT("Rejected row never reaches sink"), Gate->Seen == TArray<uint64>({1}));
		TestTrue(TEXT("Stopped producer rejects later admission"), Writer.Enqueue(Rejected, Sequence) == ENeoStackHistoryAdmission::Stopped);
		TestFalse(TEXT("Capacity gate did not time out"), Gate->TimedOut.load());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHistoryWriterObsoleteTest, "NeoStack.NativeChat.HistoryWriter.Obsolete",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHistoryWriterObsoleteTest::RunTest(const FString&)
{
	const auto Gate = MakeShared<FHistorySinkGate, ESPMode::ThreadSafe>();
	FNeoStackHistoryWriter Writer([Gate](const FNeoStackHistoryWrite& Payload, FString& Error)
	{
		Gate->Write(Payload, Error);
		return Payload.Revision == 1 ? ENeoStackHistoryCommit::Obsolete : ENeoStackHistoryCommit::Committed;
	});
	const FGuid Generation = FGuid::NewGuid(); uint64 Sequence = 0;
	Writer.Enqueue(HistoryPayload(Generation, 1), Sequence);
	TestTrue(TEXT("Obsolete fixture holds first write"), Gate->Entered->Wait(5000));
	Writer.Enqueue(HistoryPayload(Generation, 2, 1), Sequence);
	Writer.StopAdmission(); Gate->Release->Trigger();
	TestTrue(TEXT("Obsolete row retires without requiring Retry"), Writer.Drain(FTimespan::FromSeconds(10)));
	TestTrue(TEXT("Later valid row still reaches sink"), Gate->Seen == TArray<uint64>({1,2}));
	TArray<FNeoStackHistoryWriteResult> Results; Writer.TakeResults(Results);
	TestTrue(TEXT("Obsolete outcome is never represented as committed"), Results.Num() == 2
		&& Results[0].Outcome == ENeoStackHistoryCommit::Obsolete && !Results[0].bCommitted
		&& Results[1].Outcome == ENeoStackHistoryCommit::Committed && Results[1].bCommitted);
	TestEqual(TEXT("Obsolete payload releases retained capacity"), Writer.PendingBytes(), uint64(0));
	TestFalse(TEXT("Obsolete gate did not time out"), Gate->TimedOut.load());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHistoryWriterFailureIsolationTest, "NeoStack.NativeChat.HistoryWriter.FailureIsolation",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHistoryWriterFailureIsolationTest::RunTest(const FString&)
{
 const auto Gate = MakeShared<FHistorySinkGate, ESPMode::ThreadSafe>();
 FEventRef OtherDone{EEventMode::ManualReset}; std::atomic<bool> Retrying{false};
 TArray<FString> Order;
 FNeoStackHistoryWriter Writer([&](const FNeoStackHistoryWrite& P, FString& Error)
 {
  Gate->Write(P, Error); Order.Add(P.SessionId + FString::FromInt(static_cast<int32>(P.Revision)));
  if (P.SessionId == TEXT("A") && P.Revision == 1 && !Retrying.load()) { Error = TEXT("isolated conflict"); return ENeoStackHistoryCommit::Failed; }
  if (P.SessionId == TEXT("B")) OtherDone->Trigger();
  return ENeoStackHistoryCommit::Committed;
 });
 const auto Generation = FGuid::NewGuid(); uint64 Sequence = 0;
 auto Payload = [&](const TCHAR* Id, uint64 Revision, ENeoStackHistoryWriteKind Kind = ENeoStackHistoryWriteKind::Row)
 {
  auto P = MakeShared<FNeoStackHistoryWrite, ESPMode::ThreadSafe>(*HistoryPayload(Generation, Revision, 0, 100, Kind));
  P->SessionId = Id; return P;
 };
 Writer.Enqueue(Payload(TEXT("A"), 1), Sequence);
 TestTrue(TEXT("First owned write is held"), Gate->Entered->Wait(5000));
 Writer.Enqueue(Payload(TEXT("A"), 2), Sequence);
 Writer.Enqueue(Payload(TEXT("A"), 3, ENeoStackHistoryWriteKind::Checkpoint), Sequence);
 Writer.Enqueue(Payload(TEXT("B"), 1), Sequence);
 Gate->Release->Trigger();
 TestTrue(TEXT("Other session completes despite first session failure"), OtherDone->Wait(5000));
 Writer.StopAdmission();
 TestFalse(TEXT("Shutdown does not report failed owner saved"), Writer.Drain(FTimespan::FromSeconds(10)));
 TestTrue(TEXT("Failed owner rows and barrier stay ordered and pending"), Order == TArray<FString>({TEXT("A1"),TEXT("B1")}));
 Writer.Retry(TEXT("B"));
 TestFalse(TEXT("Retry of other owner cannot release failed session"), Writer.Drain(FTimespan::FromSeconds(10)));
 Retrying.store(true); Writer.Retry(TEXT("A"));
 TestTrue(TEXT("Explicit failed-owner retry drains remaining barriers"), Writer.Drain(FTimespan::FromSeconds(10)));
 TestTrue(TEXT("Same-owner ordering survives inter-session progress"), Order == TArray<FString>({TEXT("A1"),TEXT("B1"),TEXT("A1"),TEXT("A2"),TEXT("A3")}));
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHistoryWriterMemoryTest, "NeoStack.NativeChat.HistoryWriter.RetainedMemory",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHistoryWriterMemoryTest::RunTest(const FString&)
{
 auto P = MakeShared<FNeoStackHistoryWrite, ESPMode::ThreadSafe>(*HistoryPayload(FGuid::NewGuid(), 1));
 const uint64 Before = MeasureNeoStackHistoryWrite(*P);
 P->Messages[0].ProviderText.Reserve(4096);
 TestTrue(TEXT("Unused reserved string capacity is charged"), MeasureNeoStackHistoryWrite(*P) >= Before + 4096 * sizeof(TCHAR));
 auto& Block = P->Messages[0].ContentBlocks.AddDefaulted_GetRef();
 auto& Image = Block.ToolResultImages.AddDefaulted_GetRef();
 Image.CapturedBase64 = MakeShared<const FString, ESPMode::ThreadSafe>(FString::ChrN(1024, TEXT('a')));
 const uint64 ImageBytes = MeasureNeoStackHistoryWrite(*P);
 Image.CapturedBase64.Reset();
 TestTrue(TEXT("Shared accepted-image allocation is charged"), ImageBytes >= MeasureNeoStackHistoryWrite(*P) + 1024 * sizeof(TCHAR));
 Image.CapturedBase64 = MakeShared<const FString, ESPMode::ThreadSafe>(FString::ChrN(5 * 1024 * 1024, TEXT('a')));
 FNeoStackHistoryWriter Writer([](const FNeoStackHistoryWrite&, FString&) { return ENeoStackHistoryCommit::Committed; }); uint64 Sequence = 0;
 TestTrue(TEXT("Oversized retained shared image cannot bypass admission"), Writer.Enqueue(P, Sequence) == ENeoStackHistoryAdmission::Full);
 TestEqual(TEXT("Rejected image snapshot remains caller-owned"), Image.CapturedBase64->Len(), 5 * 1024 * 1024);
 Writer.StopAdmission(); TestTrue(TEXT("Rejected payload leaves no worker"), Writer.Drain(FTimespan::FromSeconds(1)));
 return true;
}
#endif
