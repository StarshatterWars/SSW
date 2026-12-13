// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatCrashReportTestSupport.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "CrashReports/NativeCrashUploadReceipts.h"
#include "NSAICrashReporter.h"
#include "Interfaces/IHttpRequest.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"

namespace CrashUploadLifecycleTestsPrivate
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
bool PumpUntil(TFunctionRef<bool()> Done, TFunctionRef<void()> Step)
{
 const double Deadline = FPlatformTime::Seconds() + 5;
 while (!Done() && FPlatformTime::Seconds() < Deadline) { Step(); FPlatformProcess::SleepNoStats(.001f); }
 return Done();
}
bool Admit(const TSharedRef<NeoStackCrashReports::FManualReportOperation>& Operation)
{ return PumpUntil([&] { return !Operation->GetReceipt().IsPending(); }, [&] { Operation->Poll(); }); }
bool Drain(const TSharedRef<NeoStackCrashReports::FManualReportService>& Service)
{ return PumpUntil([&] { return !Service->HasPersistenceForTest() && Service->OutstandingJobsForTest() == 0; }, [] { FTSTicker::GetCoreTicker().Tick(.04f); }); }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCrashUploadCallbackTest, "NeoStack.NativeChat.CrashUpload.CallbackLifecycle", CrashUploadLifecycleTestsPrivate::Flags)
bool FNativeCrashUploadCallbackTest::RunTest(const FString&)
{
 using namespace CrashUploadLifecycleTestsPrivate; using namespace NeoStackCrashReportTests; using namespace NeoStackCrashReports;
 FOwnedFiles Files; if (!TestTrue(TEXT("Only fresh owned diagnostics created"), Files.bOwned)) return false;
 int32 Dispatches = 0; FHttpRequestPtr Request;
 const auto Service = MakeShared<FManualReportService>();
 TestTrue(TEXT("Explicit fake HTTP boundary starts real service"), Service->StartForTest([&](const auto& Http) { ++Dispatches; Request = Http; return true; }));
 TSharedPtr<FManualReportOperation> Operation = Service->Begin(Files.Inputs());
 if (!TestTrue(TEXT("Real collection and second source validation reach HTTP admission"), Admit(Operation.ToSharedRef()))) return false;
 const auto Receipt = Service->FindReceipt(Files.HistoryPath, Files.CrashId, Files.Inputs().HistoryIdentity);
 if (!TestTrue(TEXT("Exact receipt remains Sending, not successful"), Receipt && Receipt->State == EManualReportState::Sending && Request)) return false;
 TestFalse(TEXT("Case alias does not observe another record"), Service->FindReceipt(Files.HistoryPath, TEXT("crash-owned"), Files.Inputs().HistoryIdentity).IsValid());
 TestTrue(TEXT("Pending upload cannot be submitted again by a second panel"), Service->Begin(Files.Inputs())->GetReceipt().State == EManualReportState::Failed);
 Operation.Reset(); TestTrue(TEXT("Panel closure preserves service-owned in-flight upload"), Receipt->State == EManualReportState::Sending);
 const auto OldCompletion = Request->OnProcessRequestComplete();
 const auto Failed = MakeShared<FUploadResponse>(503);
 Request->OnProcessRequestComplete().ExecuteIfBound(Request, Failed, true);
 TestTrue(TEXT("Actual HTTP error becomes retryable failure"), Receipt->State == EManualReportState::Failed && Receipt->HttpStatus == 503);
 TestEqual(TEXT("No response body, headers, URL or diagnostic details were read"), Failed->PrivateReads, 0);
 TestEqual(TEXT("Failed upload never marks legacy history successful"), Files.ReadHistory(), Files.Json);
 if (!TestTrue(TEXT("First worker has released captures"), Drain(Service))) return false;
 const auto Retry = Service->Begin(Files.Inputs());
 if (!TestTrue(TEXT("Explicit retry prepares current files again"), Admit(Retry))) return false;
 TestTrue(TEXT("Retry owns a new exact receipt identity"), Retry->GetReceipt().Id != Receipt->Id && Retry->GetReceipt().State == EManualReportState::Sending);
 OldCompletion.ExecuteIfBound(Request, MakeShared<FUploadResponse>(200), true);
 TestTrue(TEXT("Late previous completion cannot settle retry"), Retry->GetReceipt().State == EManualReportState::Sending);
 const auto Accepted = MakeShared<FUploadResponse>(202);
 Request->OnProcessRequestComplete().ExecuteIfBound(Request, Accepted, true);
 TestTrue(TEXT("HTTP acceptance shows a concise sent status and retains the actual response code"), Retry->GetReceipt().State == EManualReportState::Sent
  && Retry->GetReceipt().Message == TEXT("Sent to the report service.") && Retry->GetReceipt().HttpStatus == 202);
 TestEqual(TEXT("Accepted response remains private"), Accepted->PrivateReads, 0);
 TestTrue(TEXT("Separate receipt persists on owned worker"), Drain(Service) && Retry->GetReceipt().bReceiptRecorded);
 TestEqual(TEXT("Successful upload preserves canonical history bytes and unknown fields"), Files.ReadHistory(), Files.Json);
 TestTrue(TEXT("Known accepted report cannot be uploaded again"), Service->Begin(Files.Inputs())->GetReceipt().State == EManualReportState::Failed);
 Service->Shutdown(); Request.Reset();
 const auto Reopened = MakeShared<FManualReportService>();
 TestTrue(TEXT("Fresh service has no implicit network boundary"), Reopened->StartForTest([&](const auto&) { ++Dispatches; return true; }));
 const auto AlreadyAccepted = Reopened->Begin(Files.Inputs());
 TestTrue(TEXT("Persisted exact-source acceptance is re-admitted without HTTP"), Admit(AlreadyAccepted) && AlreadyAccepted->GetReceipt().State == EManualReportState::Sent);
 TestEqual(TEXT("Only initial upload and explicit failed retry reached HTTP"), Dispatches, 2);
 Reopened->Shutdown(); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCrashUploadReentrancyTest, "NeoStack.NativeChat.CrashUpload.InlineTimeoutAndShutdown", CrashUploadLifecycleTestsPrivate::Flags)
bool FNativeCrashUploadReentrancyTest::RunTest(const FString&)
{
 using namespace CrashUploadLifecycleTestsPrivate; using namespace NeoStackCrashReportTests; using namespace NeoStackCrashReports;
 {
  FOwnedFiles Files; const auto Service = MakeShared<FManualReportService>();
  TestTrue(TEXT("Inline completion boundary starts"), Service->StartForTest([](const FHttpRequestRef& Request)
  { Request->OnProcessRequestComplete().ExecuteIfBound(Request, MakeShared<FUploadResponse>(200), true); return false; }));
  const auto Operation = Service->Begin(Files.Inputs());
  TestTrue(TEXT("Inline real callback wins over following false return"), Admit(Operation) && Operation->GetReceipt().State == EManualReportState::Sent);
  TestTrue(TEXT("Inline accepted receipt still persists asynchronously"), Drain(Service) && Operation->GetReceipt().bReceiptRecorded); Service->Shutdown();
 }
 {
  FOwnedFiles Files; const auto Service = MakeShared<FManualReportService>(); FHttpRequestPtr Request; double Clock = 0;
  TestTrue(TEXT("Owned timeout clock starts without network"), Service->StartForTest([&](const auto& Http) { Request = Http; return true; }, {}, {}, [&] { return Clock; }));
  const auto Operation = Service->Begin(Files.Inputs());
  if (!TestTrue(TEXT("Timeout fixture reaches actual request owner"), Admit(Operation))) return false;
  const auto Late = Request->OnProcessRequestComplete(); Clock = NeoStackAuthAsync::FRequestOwner::MaxLifetimeSeconds + 1; Service->ExpireDueForTest();
  TestTrue(TEXT("Real owner's finite timeout becomes unconfirmed failure"), Operation->GetReceipt().State == EManualReportState::Failed && Operation->GetReceipt().HttpStatus == 0);
  Late.ExecuteIfBound(Request, MakeShared<FUploadResponse>(200), true);
  TestTrue(TEXT("Timed-out completion cannot invent later acceptance"), Operation->GetReceipt().State == EManualReportState::Failed);
  TestFalse(TEXT("Timeout writes no acceptance receipt"), IFileManager::Get().FileExists(*(Files.HistoryPath + TEXT(".uploads.json")))); Service->Shutdown();
 }
 {
  FOwnedFiles Files; const auto Service = MakeShared<FManualReportService>(); FHttpRequestPtr Request;
  TestTrue(TEXT("Reentrant shutdown boundary starts"), Service->StartForTest([&](const auto& Http) { Request = Http; Service->Shutdown(); return true; }));
  const auto Operation = Service->Begin(Files.Inputs());
  TestTrue(TEXT("Reentrant shutdown does not revive Sending"), Admit(Operation) && Operation->GetReceipt().State == EManualReportState::Failed);
  TestFalse(TEXT("Shutdown detaches plugin completion before cancelling request"), Request->OnProcessRequestComplete().IsBound());
  TestEqual(TEXT("Shutdown really joins owned worker captures"), Service->OutstandingJobsForTest(), 0);
 }
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCrashUploadGenerationTest, "NeoStack.NativeChat.CrashUpload.SourceGenerationAndCancellation", CrashUploadLifecycleTestsPrivate::Flags)
bool FNativeCrashUploadGenerationTest::RunTest(const FString&)
{
 using namespace CrashUploadLifecycleTestsPrivate; using namespace NeoStackCrashReportTests; using namespace NeoStackCrashReports;
 FOwnedFiles Files; const auto Gate = MakeShared<FPreparationGate, ESPMode::ThreadSafe>();
 const auto Service = MakeShared<FManualReportService>(); int32 Dispatches = 0;
 TestTrue(TEXT("Owned source validation gate starts"), Service->StartForTest([&](const auto&) { ++Dispatches; return true; }, {}, [Gate](const auto& Cancel) { Gate->Wait(Cancel); }));
 const auto Operation = Service->Begin(Files.Inputs());
 if (!TestTrue(TEXT("Real second-stage validator is pending"), PumpUntil([&] { return Gate->Entered->Wait(0); }, [&] { Operation->Poll(); }))) return false;
 FNSAICrashReporter::AdvanceCrashHistoryWriteGeneration();
 bool Writing = true; ON_SCOPE_EXIT { if (Writing) FNSAICrashReporter::AdvanceCrashHistoryWriteGeneration(); };
 Gate->Release->Trigger();
 if (!TestTrue(TEXT("Validator reads while production write generation is in progress"), PumpUntil([&] { return Operation->IsValidationReadyForTest(); }, [] {}))) return false;
 TestTrue(TEXT("Owned source update completes"), Files.WriteHistory(Files.Json + TEXT(" ")));
 FNSAICrashReporter::AdvanceCrashHistoryWriteGeneration(); Writing = false;
 Operation->Poll(); TestTrue(TEXT("Reading old bytes during an in-progress write cannot admit a report"), Operation->GetReceipt().State == EManualReportState::Failed);
 TestEqual(TEXT("Stale source never reaches HTTP"), Dispatches, 0); Service->Shutdown();
 TestTrue(TEXT("Owned source restored"), Files.WriteHistory(Files.Json));
 const auto CancelService = MakeShared<FManualReportService>(); const auto CancelGate = MakeShared<FPreparationGate, ESPMode::ThreadSafe>();
 TestTrue(TEXT("Cancellation gate uses real validator worker"), CancelService->StartForTest([&](const auto&) { ++Dispatches; return true; }, {}, [CancelGate](const auto& Cancel) { CancelGate->Wait(Cancel); }));
 const auto Cancelled = CancelService->Begin(Files.Inputs());
 if (!TestTrue(TEXT("Pending admission remains cancellable"), PumpUntil([&] { return CancelGate->Entered->Wait(0); }, [&] { Cancelled->Poll(); }))) return false;
 Cancelled->Cancel(); CancelService->Shutdown(); Cancelled->Poll();
 TestTrue(TEXT("Cancel retires pending admission and joins worker"), Cancelled->GetReceipt().State == EManualReportState::Cancelled && CancelGate->bCancelled.load());
 TestEqual(TEXT("No cancelled upload is dispatched"), Dispatches, 0); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCrashUploadReceiptBoundsTest, "NeoStack.NativeChat.CrashUpload.ReceiptBoundsAndSource", CrashUploadLifecycleTestsPrivate::Flags)
bool FNativeCrashUploadReceiptBoundsTest::RunTest(const FString&)
{
 using namespace CrashUploadLifecycleTestsPrivate; using namespace NeoStackCrashReportTests; using namespace NeoStackCrashReports;
 FOwnedFiles Files; const FString Path = Files.HistoryPath + TEXT(".uploads.json");
 auto Write = [&](const FString& Json) { return FFileHelper::SaveStringToFile(Json, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM); };
 const FString Prefix = TEXT("{\"owner\":\"neostack-native-crash-uploads-v1\",\"receipts\":[],\"unknown\":");
 FString Deep = Prefix; for (int32 I = 0; I < 18000; ++I) Deep += TEXT("["); Deep += TEXT("0"); for (int32 I = 0; I < 18000; ++I) Deep += TEXT("]"); Deep += TEXT("}");
 TestTrue(TEXT("Owned deeply nested receipt fits byte limit"), Write(Deep));
 TestFalse(TEXT("Depth guard refuses before recursive DOM construction/destruction"), ReadUploadReceipts(Files.HistoryPath, [] { return false; }).bWritable);
 TestTrue(TEXT("Escaped brackets in a JSON string are not nesting"), Write(TEXT("{\"owner\":\"neostack-native-crash-uploads-v1\",\"receipts\":[],\"note\":\"\\\"[[[]]]\\\\\"}")));
 TestTrue(TEXT("Escaped-string source remains safe"), ReadUploadReceipts(Files.HistoryPath, [] { return false; }).bWritable);
 TArray<TSharedPtr<FJsonValue>> Entries;
 for (int32 Index = 0; Index < FManualReportService::MaxReceipts + 1; ++Index)
 {
  const auto Object = MakeShared<FJsonObject>(); Object->SetStringField(TEXT("crashId"), FString::Printf(TEXT("Owned-%d"), Index));
  Object->SetStringField(TEXT("historyIdentity"), Files.Inputs().HistoryIdentity);
  Object->SetStringField(TEXT("requestId"), FGuid::NewGuid().ToString(EGuidFormats::Digits)); Object->SetNumberField(TEXT("httpStatus"), 200);
  Entries.Add(MakeShared<FJsonValueObject>(Object));
 }
 const auto Excess = MakeShared<FJsonObject>(); Excess->SetStringField(TEXT("owner"), TEXT("neostack-native-crash-uploads-v1")); Excess->SetArrayField(TEXT("receipts"), Entries);
 FString ExcessJson; FJsonSerializer::Serialize(Excess, TJsonWriterFactory<>::Create(&ExcessJson));
 TestTrue(TEXT("Owned count overflow stays under the byte cap"), Write(ExcessJson));
 TestFalse(TEXT("33 receipt records are refused atomically"), ReadUploadReceipts(Files.HistoryPath, [] { return false; }).bWritable);
 TestTrue(TEXT("Owned empty canonical receipt source"), Write(TEXT("{\"owner\":\"neostack-native-crash-uploads-v1\",\"receipts\":[]}")));
 FManualReportReceipt Accepted; Accepted.State = EManualReportState::Sent; Accepted.HttpStatus = 200;
 TestTrue(TEXT("One exact-source receipt publishes"), SaveUploadReceipt(Files.HistoryPath, Files.CrashId, Files.Inputs().HistoryIdentity, Accepted, [] { return false; }));
 TestEqual(TEXT("Canonical history remains byte-for-byte unchanged"), Files.ReadHistory(), Files.Json);
 TestTrue(TEXT("History changes after upload"), Files.WriteHistory(Files.Json + TEXT(" ")));
 TestFalse(TEXT("Delayed receipt cannot publish for obsolete history"), SaveUploadReceipt(Files.HistoryPath, TEXT("Another"), Files.Inputs().HistoryIdentity, Accepted, [] { return false; }));
 TestEqual(TEXT("Delayed publication preserves changed canonical source"), Files.ReadHistory(), Files.Json + TEXT(" "));
 TestTrue(TEXT("Oversized owned tracking file"), Write(FString::ChrN(64 * 1024 + 1, TEXT(' '))));
 TestFalse(TEXT("Receipt reads stay bounded"), ReadUploadReceipts(Files.HistoryPath, [] { return false; }).bWritable);
 TestTrue(TEXT("Owned empty receipts restored for cache exercise"), Write(TEXT("{\"owner\":\"neostack-native-crash-uploads-v1\",\"receipts\":[]}")));
 TestTrue(TEXT("Owned canonical source restored"), Files.WriteHistory(Files.Json));
 int32 Dispatches = 0; const auto Service = MakeShared<FManualReportService>();
 TestTrue(TEXT("Bounded-cache service starts without network"), Service->StartForTest([&](const auto&) { ++Dispatches; return true; }));
 for (int32 Index = 0; Index < FManualReportService::MaxReceipts + 3; ++Index)
 {
  auto Inputs = Files.Inputs(); Inputs.CrashId = FString::Printf(TEXT("Missing-%d"), Index);
  const auto Operation = Service->Begin(MoveTemp(Inputs));
  if (!TestTrue(TEXT("Unknown rows fail through real preparation"), Admit(Operation) && Operation->GetReceipt().State == EManualReportState::Failed && Drain(Service))) return false;
  TestTrue(TEXT("Completed receipt cache never exceeds 32 small outcomes"), Service->ReceiptCountForTest() <= FManualReportService::MaxReceipts);
 }
 TestEqual(TEXT("Invalid row identities never dispatch"), Dispatches, 0); Service->Shutdown();
 return true;
}
#endif
