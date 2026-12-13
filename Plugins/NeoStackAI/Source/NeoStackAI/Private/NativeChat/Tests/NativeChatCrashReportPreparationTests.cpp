// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatCrashReportTestSupport.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "NSAICrashReporter.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/IHttpRequest.h"
#include "Misc/AutomationTest.h"
#include "Misc/Compression.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/JsonSerializer.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

namespace CrashReportPreparationTestsPrivate
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
bool WaitPrepared(const TSharedRef<NeoStackCrashReports::FManualReportOperation>& Operation)
{
	const double Deadline = FPlatformTime::Seconds() + 5;
	while (!Operation->IsPreparationReadyForTest() && FPlatformTime::Seconds() < Deadline) FPlatformProcess::SleepNoStats(0.001f);
	return Operation->IsPreparationReadyForTest();
}
bool WaitAdmitted(const TSharedRef<NeoStackCrashReports::FManualReportOperation>& Operation)
{
 const double Deadline = FPlatformTime::Seconds() + 5;
 while (Operation->GetReceipt().IsPending() && FPlatformTime::Seconds() < Deadline)
 { Operation->Poll(); FPlatformProcess::SleepNoStats(.001f); }
 return !Operation->GetReceipt().IsPending();
}
FString ReadName(FMemoryReader& Reader, FAutomationTestBase& Test)
{
	int32 Length = 0; Reader << Length;
	if (!Test.TestEqual(TEXT("Wire ANSI field has its 260-byte fixed width"), Length, 260)) return {};
	ANSICHAR Name[261] = {}; Reader.Serialize(Name, 260);
	return ANSI_TO_TCHAR(Name);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCrashReportArchive, "NeoStack.NativeChat.CrashReportPreparation.ArchiveAndBounds", CrashReportPreparationTestsPrivate::Flags)
bool FNativeCrashReportArchive::RunTest(const FString&)
{
	using namespace CrashReportPreparationTestsPrivate; using namespace NeoStackCrashReportTests; using namespace NeoStackCrashReports;
	{
		FOwnedFiles Files; if (!TestTrue(TEXT("Owned tiny diagnostic files created"), Files.bOwned)) return false;
		auto Result = PrepareManualReport(Files.Inputs(), [] { return false; });
		if (!TestTrue(TEXT("Complete report prepares"), Result.bPrepared)) { AddError(Result.Error); return false; }
		TestEqual(TEXT("Exact CR1 format size including header and file counts"), Result.UncompressedBytes, 539 + 2 * 272 + 9);
		TArray<uint8> Raw; Raw.SetNumUninitialized(Result.UncompressedBytes);
		if (!TestTrue(TEXT("Real compressed payload decompresses"), FCompression::UncompressMemory(NAME_Zlib, Raw.GetData(), Raw.Num(), Result.Payload.GetData(), Result.Payload.Num()))) return false;
		FMemoryReader Reader(Raw); uint8 Magic[3] = {}; Reader.Serialize(Magic, 3);
		TestTrue(TEXT("Archive magic matches UE crash transport"), Magic[0] == 'C' && Magic[1] == 'R' && Magic[2] == '1');
		TestEqual(TEXT("Exact selected directory name"), ReadName(Reader, *this), Files.CrashId);
		TestEqual(TEXT("Exact archive name"), ReadName(Reader, *this), Files.CrashId + TEXT(".uecrash"));
		int32 Size = 0, Count = 0; Reader << Size << Count;
		TestEqual(TEXT("Header size includes itself"), Size, Raw.Num()); TestEqual(TEXT("Header count includes all files"), Count, 2);
		for (int32 Index = 0; Index < 2; ++Index)
		{
			int32 ActualIndex = -1; Reader << ActualIndex;
			TestEqual(TEXT("Contiguous file index"), ActualIndex, Index);
			TestEqual(TEXT("Stable exact file name"), ReadName(Reader, *this), FString(Index == 0 ? TEXT("a.log") : TEXT("b.dmp")));
			TArray<uint8> Bytes; Reader << Bytes;
			const TArray<uint8> Expected = Index == 0 ? TArray<uint8>{'o','w','n','e','d','\n'} : TArray<uint8>{0,1,255};
			TestTrue(TEXT("Every diagnostic byte preserved including binary NUL"), Bytes == Expected);
		}
		TestEqual(TEXT("No omitted/trailing archive bytes"), Reader.Tell(), static_cast<int64>(Raw.Num()));
		TestEqual(TEXT("Preparation alone cannot change history"), Files.ReadHistory(), Files.Json);
		TestTrue(TEXT("Unknown fields remain untouched because preparation never rewrites legacy history"), Files.ReadHistory().Contains(TEXT("preserved")));
		auto Wrong = Files.Inputs(); Wrong.CrashId = TEXT("crash-owned");
		TestFalse(TEXT("Case-folded row alias cannot prepare another identity"), PrepareManualReport(MoveTemp(Wrong), [] { return false; }).bPrepared);
		TestFalse(TEXT("Cancellation before collection yields no prepared payload"), PrepareManualReport(Files.Inputs(), [] { return true; }).bPrepared);
		TestTrue(TEXT("Owned nested diagnostic fixture created"), IFileManager::Get().MakeDirectory(*(Files.CrashFolder / TEXT("nested")), false));
		TestFalse(TEXT("Nested data is rejected instead of silently omitted"), PrepareManualReport(Files.Inputs(), [] { return false; }).bPrepared);
	}
	{
		FOwnedFiles Files; if (!TestTrue(TEXT("Owned count fixture created"), Files.bOwned)) return false;
		for (int32 I = 0; I < MaxReportFiles; ++I) TestTrue(TEXT("Owned empty file created"), Files.Write(FString::Printf(TEXT("extra-%02d.log"), I), {}));
		const auto Result = PrepareManualReport(Files.Inputs(), [] { return false; });
		TestTrue(TEXT("File-count overflow is actionable failure with no partial payload"), !Result.bPrepared && Result.Payload.IsEmpty() && Result.Error.Contains(TEXT("64-file")));
	}
	{
		FOwnedFiles Files; if (!TestTrue(TEXT("Owned size fixture created"), Files.bOwned)) return false;
		TUniquePtr<IFileHandle> Handle(IPlatformFile::GetPlatformPhysical().OpenWrite(*(Files.CrashFolder / TEXT("b.dmp"))));
		if (!TestTrue(TEXT("Owned size fixture can be extended without allocating a memory buffer"), Handle && Handle->Truncate(MaxReportFileBytes + 1))) return false;
		Handle.Reset();
		const auto Result = PrepareManualReport(Files.Inputs(), [] { return false; });
		TestTrue(TEXT("Byte overflow fails before reading or compressing oversized diagnostics"), !Result.bPrepared && Result.Payload.IsEmpty() && Result.Error.Contains(TEXT("64 MiB")));
	}
#if PLATFORM_WINDOWS
	{
		FOwnedFiles Files; if (!TestTrue(TEXT("Owned read-denial fixture created"), Files.bOwned)) return false;
		HANDLE Locked = CreateFileW(*(Files.CrashFolder / TEXT("a.log")), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (!TestTrue(TEXT("Only this owned fixture log is share-locked"), Locked != INVALID_HANDLE_VALUE)) return false;
		const auto Result = PrepareManualReport(Files.Inputs(), [] { return false; }); CloseHandle(Locked);
		TestTrue(TEXT("Unreadable file prevents partial upload preparation"), !Result.bPrepared && Result.Payload.IsEmpty() && Result.Error.Contains(TEXT("opened")));
	}
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCrashReportOwnership, "NeoStack.NativeChat.CrashReportPreparation.OwnershipAndAdmission", CrashReportPreparationTestsPrivate::Flags)
bool FNativeCrashReportOwnership::RunTest(const FString&)
{
	using namespace CrashReportPreparationTestsPrivate; using namespace NeoStackCrashReportTests; using namespace NeoStackCrashReports;
	FOwnedFiles Files; if (!TestTrue(TEXT("Owned files created"), Files.bOwned)) return false;
	int32 Dispatches = 0;
	{
		const auto Gate = MakeShared<FPreparationGate, ESPMode::ThreadSafe>();
		const auto Service = MakeShared<FManualReportService>();
		if (!TestTrue(TEXT("Owned gated worker starts without network"), Service->StartForTest([&](const FHttpRequestRef&) { ++Dispatches; return true; },
			[Gate](const auto& Cancellation) { Gate->Wait(Cancellation); }))) return false;
		auto Operation = Service->Begin(Files.Inputs());
		if (!TestTrue(TEXT("Preparation executes on owned worker"), Gate->Entered->Wait(5000))) { Gate->Release->Trigger(); Service->Shutdown(); return false; }
		TestFalse(TEXT("Preparation did not run inline on UI thread"), Gate->bWasGameThread.load());
		const auto Other = Service->Begin(Files.Inputs());
		TestTrue(TEXT("Another panel cannot allocate another pending report"), Other->GetReceipt().State == EManualReportState::Failed);
		Operation->Cancel();
		TestTrue(TEXT("Cancel publishes immediately before worker drain"), Operation->GetReceipt().State == EManualReportState::Cancelled);
		Service->Shutdown(); Operation->Poll();
		TestTrue(TEXT("Worker observes owner cancellation"), Gate->bCancelled.load());
		TestFalse(TEXT("Cancellation gate did not time out"), Gate->bTimedOut.load());
		TestEqual(TEXT("Late completion cannot dispatch"), Dispatches, 0);
		TestEqual(TEXT("Cancellation cannot persist requested flags"), Files.ReadHistory(), Files.Json);
	}
	{
		const auto Service = MakeShared<FManualReportService>();
		if (!TestTrue(TEXT("Owned source-recheck worker starts"), Service->StartForTest([&](const FHttpRequestRef&) { ++Dispatches; return true; }))) return false;
		const auto Operation = Service->Begin(Files.Inputs());
		if (!TestTrue(TEXT("Preparation finishes before explicit admission poll"), WaitPrepared(Operation))) return false;
		const FString Changed = Files.Json + TEXT(" "); TestTrue(TEXT("Owned history source changes"), Files.WriteHistory(Changed));
		TestTrue(TEXT("Bounded source validator finishes"), WaitAdmitted(Operation));
		TestTrue(TEXT("Changed source rejects admission"), Operation->GetReceipt().State == EManualReportState::Failed);
		TestEqual(TEXT("Stale prepared record cannot dispatch"), Dispatches, 0);
		TestEqual(TEXT("Stale prepared history cannot overwrite changes"), Files.ReadHistory(), Changed);
		Service->Shutdown(); TestTrue(TEXT("Owned history restored"), Files.WriteHistory(Files.Json));
	}
	{
		const auto Service = MakeShared<FManualReportService>();
		TestTrue(TEXT("Owned rejected dispatcher starts"), Service->StartForTest([&](const FHttpRequestRef&) { ++Dispatches; return false; }));
		const auto Operation = Service->Begin(Files.Inputs());
		if (!TestTrue(TEXT("Rejected fixture prepares"), WaitPrepared(Operation))) return false;
		TestTrue(TEXT("Rejected source validator finishes"), WaitAdmitted(Operation));
		TestTrue(TEXT("False HTTP admission stays failed"), Operation->GetReceipt().State == EManualReportState::Failed);
		TestEqual(TEXT("Failed admission does not mark history requested"), Files.ReadHistory(), Files.Json); Service->Shutdown();
	}
	{
		const auto Service = MakeShared<FManualReportService>(); FHttpRequestPtr Captured;
		TestTrue(TEXT("Owned accepting dispatcher starts"), Service->StartForTest([&](const FHttpRequestRef& Request) { ++Dispatches; Captured = Request; return true; }));
		const auto Operation = Service->Begin(Files.Inputs());
		if (!TestTrue(TEXT("Accepted fixture prepares"), WaitPrepared(Operation))) return false;

  TestTrue(TEXT("Accepted source validator finishes"), WaitAdmitted(Operation));
  TestTrue(TEXT("HTTP admission remains Sending until its real callback"), Operation->GetReceipt().State == EManualReportState::Sending && !Operation->GetReceipt().bReceiptRecorded);
  TestTrue(TEXT("Fake dispatcher receives actual compressed POST bytes"), Captured && Captured->GetVerb() == TEXT("POST") && !Captured->GetContent().IsEmpty());
  TestEqual(TEXT("Admission does not label legacy history as sent"), Files.ReadHistory(), Files.Json);
  Operation->Cancel(); TestTrue(TEXT("Panel close cannot retract an admitted HTTP request"), Operation->GetReceipt().State == EManualReportState::Sending);
  Service->Shutdown(); TestTrue(TEXT("Shutdown does not invent successful delivery"), Operation->GetReceipt().State == EManualReportState::Failed);
  Captured.Reset();

	}
	{
		const auto Service = MakeShared<FManualReportService>(); const FString ReentrantEdit = Files.Json + TEXT("\n");
		TestTrue(TEXT("Owned inline edit dispatcher starts"), Service->StartForTest([&](const FHttpRequestRef&) { ++Dispatches; Files.WriteHistory(ReentrantEdit); return true; }));
		const auto Operation = Service->Begin(Files.Inputs());
		if (!TestTrue(TEXT("Inline edit case prepares"), WaitPrepared(Operation))) return false;
  TestTrue(TEXT("Inline edit source validator finishes"), WaitAdmitted(Operation));
  TestTrue(TEXT("Admitted request stays Sending after an inline history edit"), Operation->GetReceipt().State == EManualReportState::Sending && !Operation->GetReceipt().bReceiptRecorded);
		TestEqual(TEXT("Reentrant history edit is never overwritten"), Files.ReadHistory(), ReentrantEdit); Service->Shutdown();
	}
	TestEqual(TEXT("Only the three deliberate fake admissions were dispatched"), Dispatches, 3);
	return true;
}
#endif
