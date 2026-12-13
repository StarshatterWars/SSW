// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "NeoStackSessionJournal.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJournalFlushCoalescingTest, "NeoStack.RemoteReliability.Journal.CoalescedFlushLifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJournalFlushCoalescingTest::RunTest(const FString&)
{
	const FString Id = TEXT("native-journal-test-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FNeoStackSessionJournal Journal;
	if (!TestTrue(TEXT("Create isolated journal"), Journal.Create(Id, TEXT("test"), TEXT("test"), TEXT(".")))) return false;
	const auto Gate = MakeShared<FNeoStackSessionJournal::FFlushTestGate, ESPMode::ThreadSafe>();
	Journal.SetFlushGateForTest(Gate);
	ON_SCOPE_EXIT { Gate->Release->Trigger(); Journal.Delete(); };
	Journal.FlushToDisk();
	if (!TestTrue(TEXT("Worker reaches controlled pre-flush gate"), Gate->Entered->Wait(5000))) return false;
	for (int32 Index = 1; Index <= 100; ++Index)
	{
		const auto Record = MakeShared<FJsonObject>();
		Record->SetStringField(TEXT("kind"), TEXT("update"));
		Record->SetNumberField(TEXT("testIndex"), Index);
		TestEqual(TEXT("Write-before-action append assigns sequence synchronously"), Journal.Append(Record), int64(Index));
		Journal.FlushToDisk();
	}
	TestEqual(TEXT("Repeated append/flush requests share one pending worker"), Journal.ScheduledFlushCountForTest(), 1);
	TArray<TSharedPtr<FJsonValue>> Records;
	TestTrue(TEXT("All appends are readable before worker flush is released"), FNeoStackSessionJournal::ReadRecords(Id, Records));
	TestEqual(TEXT("Coalescing does not defer or discard canonical records"), Records.Num(), 101);
	Gate->Release->Trigger();
	if (!TestTrue(TEXT("Worker completes after release"), Gate->Finished->Wait(5000))) return false;
	Journal.FlushToDisk();
	TestEqual(TEXT("A successful flush clears dirty state without extra work"), Journal.ScheduledFlushCountForTest(), 1);
	Journal.SetFlushGateForTest(nullptr);
	Journal.Close();
	const double CloseDeadline = FPlatformTime::Seconds() + 5.0;
	while (Journal.IsOpen() && FPlatformTime::Seconds() < CloseDeadline) FPlatformProcess::Sleep(0.001f);
	if (!TestFalse(TEXT("Close worker releases file before reopen"), Journal.IsOpen())) return false;
	if (!TestTrue(TEXT("Journal reopens after close"), Journal.OpenExisting(Id))) return false;
	const auto LastRecord = MakeShared<FJsonObject>(); LastRecord->SetStringField(TEXT("kind"), TEXT("turnEnd"));
	TestEqual(TEXT("Reopen retains the last durable sequence"), Journal.Append(LastRecord), int64(101));
	Records.Reset();
	TestTrue(TEXT("Reopened journal is readable"), FNeoStackSessionJournal::ReadRecords(Id, Records));
	TestEqual(TEXT("Reopen does not duplicate or lose lines"), Records.Num(), 102);

	// A delayed flush must retain its state safely through authoritative delete,
	// and must never reopen or resurrect the deleted file.
	const FString DeletedId = TEXT("native-journal-delete-test-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FNeoStackSessionJournal Deleted;
	if (!TestTrue(TEXT("Create deletion fixture"), Deleted.Create(DeletedId, TEXT("test"), TEXT("test"), TEXT(".")))) return false;
	const auto DeleteGate = MakeShared<FNeoStackSessionJournal::FFlushTestGate, ESPMode::ThreadSafe>();
	Deleted.SetFlushGateForTest(DeleteGate);
	ON_SCOPE_EXIT { DeleteGate->Release->Trigger(); };
	Deleted.FlushToDisk();
	if (!TestTrue(TEXT("Deletion fixture flush is pending"), DeleteGate->Entered->Wait(5000))) return false;
	TestTrue(TEXT("Deletion intent accepted while flush waits"), Deleted.Delete());
	DeleteGate->Release->Trigger();
	TestTrue(TEXT("Delayed flush safely finishes across deletion"), DeleteGate->Finished->Wait(5000));
	const FString DeletedPath = FNeoStackSessionJournal::FilePathFor(DeletedId);
	const double DeleteDeadline = FPlatformTime::Seconds() + 5.0;
	while (IFileManager::Get().FileExists(*DeletedPath) && FPlatformTime::Seconds() < DeleteDeadline) FPlatformProcess::Sleep(0.001f);
	TestFalse(TEXT("Deleted journal is not resurrected by queued flush"), IFileManager::Get().FileExists(*DeletedPath));
	return true;
}
#endif
