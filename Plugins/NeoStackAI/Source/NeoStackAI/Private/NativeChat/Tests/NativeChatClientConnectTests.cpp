// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatClientConnectSettings.h"
#include "NativeChat/NativeChatClientConnectionsSettings.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Widgets/Text/STextBlock.h"
#include "InputCoreTypes.h"
#include <atomic>

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> ConnectControl(const TSharedRef<SWidget>& Root, FName Tag)
{
 if (Root->GetTag() == Tag) return Root;
 auto* Children = Root->GetChildren();
 for (int32 I = 0; I < Children->Num(); ++I)
  if (auto Found = ConnectControl(Children->GetChildAt(I), Tag)) return Found;
 return nullptr;
}
FString ConnectText(const TSharedRef<SWidget>& Root, FName Tag)
{
 auto Control = ConnectControl(Root, Tag);
 return Control ? StaticCastSharedPtr<STextBlock>(Control)->GetText().ToString() : FString();
}
bool PressConnectControl(const TSharedRef<SWidget>& Root, FName Tag)
{
 auto Control = ConnectControl(Root, Tag); if (!Control) return false;
 // Exercise the real button delegate through Slate's keyboard activation.
 const FKeyEvent Key(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
 const auto Down = Control->OnKeyDown(Control->GetCachedGeometry(), Key);
 const auto Up = Control->OnKeyUp(Control->GetCachedGeometry(), Key);
 return Down.IsEventHandled() && Up.IsEventHandled();
}
bool SettleConnect(const TSharedRef<SWidget>& Panel)
{
 const double End = FPlatformTime::Seconds() + 5;
 while (FPlatformTime::Seconds() < End)
 {
  if (PollNativeClientConnectForTest(Panel)) return true;
  FPlatformProcess::Sleep(0.001f);
 }
 return false;
}
struct FConnectGate
{
 FEventRef Started{EEventMode::ManualReset}, Release{EEventMode::ManualReset};
 std::atomic<bool> SawCancel{false}, OnGameThread{false};
 std::atomic<NeoStackClientConnectionInstall::EAction> LastAction{NeoStackClientConnectionInstall::EAction::Inspect};
 NeoStackClientConnection::FResult Work(const NeoStackClientConnection::FContext&, NeoStackClientConnectionInstall::EAction Action, TFunctionRef<bool()> Cancelled)
 {
  using namespace NeoStackClientConnectionInstall;
  LastAction.store(Action);
  OnGameThread.store(IsInGameThread()); Started->Trigger(); Release->Wait(5000);
  SawCancel.store(Cancelled());
  NeoStackClientConnection::FResult R; R.bCatalogAvailable = true; R.bBundledArtifactAvailable = R.bDesiredArtifactCurrent = true;
  R.Installation.State = EState::Committed; R.Installation.bRegistrationCommitted = true;
  R.Installation.bOwnedEntryUnchanged = true; R.Installation.bArtifactVerified = true; R.Installation.bEntryPresent = R.Installation.bOwnershipRecorded = true;
  R.Installation.Message = FText::FromString(TEXT("Owned fixture commit completed")); return R;
 }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeConnectProductionConstructionTest, "NeoStack.NativeChat.ClientConnect.ProductionConstruction",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeConnectProductionConstructionTest::RunTest(const FString&)
{
 using namespace NeoStackClientConnectionInstall;
 // Construct through the production builder (no injected pool) so its default
 // worker path is exercised.
 auto& Jobs = GetClientSetupJobs();
 if (!TestTrue(TEXT("Production setup pool is running"), Jobs.IsRunning())) return false;
 for (const auto Route : {ERoute::ClaudeCodeProject, ERoute::CodexProject})
 {
  NeoStackClientConnection::FContext Context; Context.Route = Route;
  // Empty paths are deliberately rejected by production inspection, before
  // any filesystem work; the real worker and constructor are still exercised.
  const auto Panel = BuildNativeClientConnectSettings(Context);
  const bool Settled = SettleConnect(Panel);
  TestTrue(TEXT("Default production pool completes initial inspection"), Settled);
  if (Settled)
  {
   TestFalse(TEXT("Invalid context never enables installation"), ConnectControl(Panel, TEXT("NativeConnect.Connect"))->IsEnabled());
   TestFalse(TEXT("Inspection produces a visible status"), ConnectText(Panel, TEXT("NativeConnect.Status")).IsEmpty());
  }
  ShutdownNativeClientConnectSettings(Panel);
 }
 const double End = FPlatformTime::Seconds() + 5;
 while (Jobs.GetOutstandingJobs() && FPlatformTime::Seconds() < End) FPlatformProcess::Sleep(0.001f);
 TestEqual(TEXT("Production construction leaves no setup jobs"), Jobs.GetOutstandingJobs(), 0);
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeConnectOwnershipTest, "NeoStack.NativeChat.ClientConnect.OperationOwnership",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeConnectOwnershipTest::RunTest(const FString&)
{
 using namespace NeoStackClientConnectionInstall;
 FNativeChatBackgroundJobs Jobs; if (!TestTrue(TEXT("Owned workers start"), Jobs.Start(1, 2))) return false;
 NeoStackClientConnection::FContext Context;
 for (bool Close : {false, true})
 {
  NeoStackClientConnection::FOperation Operation;
  const auto Gate = MakeShared<FConnectGate, ESPMode::ThreadSafe>();
  TestTrue(TEXT("Worker admitted"), Operation.Start(Jobs, Context, EAction::Connect,
   [Gate](const auto& C, EAction A, TFunctionRef<bool()> Cancel) { return Gate->Work(C, A, Cancel); }));
  const bool Started = Gate->Started->Wait(5000); TestTrue(TEXT("Worker entered before cancellation"), Started);
  if (Close) Operation.Shutdown(); else Operation.Cancel();
  TestFalse(TEXT("Setup work is off game thread"), Gate->OnGameThread.load());
  if (!Close) TestTrue(TEXT("Cancellation waits for actual result"), Operation.IsPending() && Operation.IsCancelRequested());
  Gate->Release->Trigger();
  const double End = FPlatformTime::Seconds() + 5;
  while (Jobs.GetOutstandingJobs() && FPlatformTime::Seconds() < End) FPlatformProcess::Sleep(0.001f);
  TestEqual(TEXT("Owned work drained"), Jobs.GetOutstandingJobs(), 0);
  if (Close)
  {
   TestFalse(TEXT("Closed owner cannot publish late commit"), Operation.Poll());
   TestFalse(TEXT("Closed owner cannot restart"), Operation.Start(Jobs, Context, EAction::Inspect));
  }
  else
  {
   TestTrue(TEXT("Cancel signal reached running worker"), Gate->SawCancel.load());
   TestTrue(TEXT("Completed commit remains publishable after cancel"), Operation.Poll());
   TestEqual(TEXT("Committed result is not relabeled cancelled"), Operation.GetResult().Installation.State, EState::Committed);
   TestTrue(TEXT("Write receipt retained"), Operation.GetResult().Installation.bRegistrationCommitted);
  }
 }
 Jobs.Shutdown(); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeConnectCatalogTest, "NeoStack.NativeChat.ClientConnect.CatalogAdmission",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeConnectCatalogTest::RunTest(const FString&)
{
 using namespace NeoStackClientConnectionInstall;
#if PLATFORM_WINDOWS && PLATFORM_CPU_X86_FAMILY
 FNativeChatBackgroundJobs Jobs; if (!TestTrue(TEXT("Catalog worker starts"), Jobs.Start(1, 2))) return false;
 const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/ConnectCatalog") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
 NeoStackClientConnection::FContext C;
 C.ProjectDirectory = Root / TEXT("project"); C.ArtifactRoot = Root / TEXT("cache"); C.BundledDirectory = Root / TEXT("bundle");
 IFileManager::Get().MakeDirectory(*C.ProjectDirectory, true); IFileManager::Get().MakeDirectory(*C.BundledDirectory, true);
 auto Inspect = [&](EAction Action)
 {
  NeoStackClientConnection::FOperation Operation;
  TestTrue(TEXT("Real Run admitted to worker"), Operation.Start(Jobs, C, Action));
  const double End = FPlatformTime::Seconds() + 5;
  while (Operation.IsPending() && FPlatformTime::Seconds() < End) { Operation.Poll(); FPlatformProcess::Sleep(0.001f); }
  TestFalse(TEXT("Real Run completes within fixture bound"), Operation.IsPending());
  return Operation.GetResult();
 };
 const FString Good = FString::Printf(TEXT("{\"schemaVersion\":1,\"id\":\"neostack-connect\",\"platform\":\"win32-x64\",\"executable\":\"neostack-bridge.exe\",\"sha256\":\"%s\",\"sourceCommit\":\"%s\",\"sourceTreeSha256\":\"%s\",\"version\":\"0.1.8-test\",\"sizeBytes\":64}"), *FString::ChrN(64, 'a'), *FString::ChrN(40, 'b'), *FString::ChrN(64, 'c'));
 TArray<TPair<FString, FString>> Cases;
 Cases.Emplace(TEXT("valid"), Good);
 Cases.Emplace(TEXT("valid exact cap"), Good + FString::ChrN(8192 - Good.Len(), ' '));
 Cases.Emplace(TEXT("malformed"), TEXT("{"));
 Cases.Emplace(TEXT("duplicate identity"), Good.Replace(TEXT("\"schemaVersion\":1"), TEXT("\"schemaVersion\":1,\"schemaVersion\":1")));
 Cases.Emplace(TEXT("wrong schema"), Good.Replace(TEXT("\"schemaVersion\":1"), TEXT("\"schemaVersion\":2")));
 Cases.Emplace(TEXT("wrong platform"), Good.Replace(TEXT("win32-x64"), TEXT("darwin-arm64")));
 Cases.Emplace(TEXT("wrong version characters"), Good.Replace(TEXT("0.1.8-test"), TEXT("../0.1.8")));
 Cases.Emplace(TEXT("oversized version"), Good.Replace(TEXT("0.1.8-test"), *FString::ChrN(65, 'v')));
 Cases.Emplace(TEXT("fractional size"), Good.Replace(TEXT("\"sizeBytes\":64"), TEXT("\"sizeBytes\":64.5")));
 Cases.Emplace(TEXT("nested identity"), Good.Replace(TEXT("\"version\":\"0.1.8-test\""), TEXT("\"version\":{\"id\":\"nested\"}")));
 Cases.Emplace(TEXT("oversized catalog"), FString::ChrN(8193, ' '));
 for (const auto& Pair : Cases)
 {
  TestTrue(TEXT("Write isolated catalog"), FFileHelper::SaveStringToFile(Pair.Value, *(C.BundledDirectory / TEXT("neostack-connect.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
  // Real parser and real Inspect, with no executable needed or run.
  const auto R = Inspect(EAction::Inspect);
  TestEqual(Pair.Key, R.bCatalogAvailable, Pair.Key.StartsWith(TEXT("valid")));
  TestFalse(TEXT("Inspect cannot create project registration"), IFileManager::Get().FileExists(*(C.ProjectDirectory / TEXT(".mcp.json"))));
 }
 FFileHelper::SaveStringToFile(Good, *(C.BundledDirectory / TEXT("neostack-connect.json")));
 const auto Missing = Inspect(EAction::Connect);
 TestFalse(TEXT("Admitted metadata without real verified bytes cannot commit"), Missing.Installation.bRegistrationCommitted);
 TestFalse(TEXT("Missing artifact cannot create project registration"), IFileManager::Get().FileExists(*(C.ProjectDirectory / TEXT(".mcp.json"))));
 Jobs.Shutdown();
 // Deletion is confined to this freshly generated fixture directory.
 IFileManager::Get().DeleteDirectory(*Root, false, true);
#endif
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeConnectWidgetTest, "NeoStack.NativeChat.ClientConnect.WidgetOwnershipAndEvidence",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeConnectWidgetTest::RunTest(const FString&)
{
 using namespace NeoStackClientConnectionInstall;
 if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized())) return false;
 FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 4)) return false;
 const auto Gate = MakeShared<FConnectGate, ESPMode::ThreadSafe>();
 auto Panel = BuildNativeClientConnectSettingsForTest({}, Jobs,
  [Gate](const auto& C, EAction A, TFunctionRef<bool()> Cancel) { return Gate->Work(C, A, Cancel); });
 TestTrue(TEXT("First paint only schedules injected worker"), Gate->Started->Wait(5000));
 TestTrue(TEXT("Initial inspect communicates checking"), ConnectText(Panel, "NativeConnect.Status").Contains(TEXT("Checking")));
 TestFalse(TEXT("Concurrent connect disabled"), ConnectControl(Panel, "NativeConnect.Connect")->IsEnabled());
 TestTrue(TEXT("Actual cancel button activates"), PressConnectControl(Panel, "NativeConnect.Cancel"));
 TestFalse(TEXT("Repeated cancellation disabled"), ConnectControl(Panel, "NativeConnect.Cancel")->IsEnabled());
 Gate->Release->Trigger(); TestTrue(TEXT("Cancelled wait receives committed evidence"), SettleConnect(Panel));
 TestTrue(TEXT("Committed message retained"), ConnectText(Panel, "NativeConnect.Status").Contains(TEXT("commit completed")));
 TestTrue(TEXT("Project ready never implies external client verified"), ConnectText(Panel, "NativeConnect.NextStep").Contains(TEXT("have not been verified")));
 TestTrue(TEXT("Owned removal enabled"), ConnectControl(Panel, "NativeConnect.Remove")->IsEnabled());
 TestTrue(TEXT("Actual remove button activates"), PressConnectControl(Panel, "NativeConnect.Remove"));
 TestTrue(TEXT("Remove action settles"), SettleConnect(Panel));
 TestEqual(TEXT("Button dispatches owned removal, not reconnect"), Gate->LastAction.load(), EAction::Remove);
 const FString Before = ConnectText(Panel, "NativeConnect.Status");
 ShutdownNativeClientConnectSettings(Panel); StartNativeClientConnectForTest(Panel, EAction::Remove);
 TestEqual(TEXT("Closed widget cannot accept another action"), ConnectText(Panel, "NativeConnect.Status"), Before);
 NeoStackClientConnection::FContext Codex; Codex.Route = ERoute::CodexProject; Codex.ProjectDirectory = TEXT("C:/fixture/selected project");
 auto CodexPanel = BuildNativeClientConnectSettingsForTest(Codex, Jobs,
  [Gate](const auto& C, EAction A, TFunctionRef<bool()> Cancel) { return Gate->Work(C, A, Cancel); });
 TestTrue(TEXT("Codex observation settles without a real client"), SettleConnect(CodexPanel));
 const FString CodexNext = ConnectText(CodexPanel, "NativeConnect.NextStep");
 TestTrue(TEXT("Codex handoff explicitly requires project trust and actual tool verification"), CodexNext.Contains(TEXT("trust it if prompted"))
  && CodexNext.Contains(TEXT("have not been verified")) && !CodexNext.Contains(TEXT("Claude")));
 TestEqual(TEXT("No located app presents file preparation"), ConnectText(CodexPanel, "NativeConnect.ConnectLabel"), FString(TEXT("Prepare project setup")));
 SetNativeClientConnectAppLocated(CodexPanel, true);
 TestEqual(TEXT("Observed installation presents Connect without inferring sign-in"), ConnectText(CodexPanel, "NativeConnect.ConnectLabel"), FString(TEXT("Connect")));
 ShutdownNativeClientConnectSettings(CodexPanel);
 // Currentness is supplied by the embedding view and can synchronously close it.
 TSharedPtr<SWidget> RetiredPanel; bool RetireDuringAdmission = false; int32 ObservedChanges = 0;
 FNativeProjectSetupGuidance Guidance;
 Guidance.IsCurrent = TAttribute<bool>::CreateLambda([&]
 {
  if (RetireDuringAdmission && RetiredPanel) ShutdownNativeClientConnectSettings(RetiredPanel.ToSharedRef());
  return true;
 });
 Guidance.Changed = [&](const auto&, bool) { ++ObservedChanges; };
 RetiredPanel = BuildNativeClientConnectSettingsForTest(Codex, Jobs,
  [Gate](const auto& C, EAction A, TFunctionRef<bool()> Cancel) { return Gate->Work(C, A, Cancel); }, Guidance);
 TestTrue(TEXT("Reentrant admission fixture settles"), SettleConnect(RetiredPanel.ToSharedRef()));
 const FString PriorLabel = ConnectText(RetiredPanel.ToSharedRef(), "NativeConnect.ConnectLabel");
 const int32 PriorChanges = ObservedChanges;
 RetireDuringAdmission = true;
 SetNativeClientConnectAppLocated(RetiredPanel.ToSharedRef(), true);
 TestEqual(TEXT("Retirement inside current predicate cannot update a stale label"), ConnectText(RetiredPanel.ToSharedRef(), "NativeConnect.ConnectLabel"), PriorLabel);
 TestEqual(TEXT("Retired panel cannot publish another setup result"), ObservedChanges, PriorChanges);
 // Parent fixture on the actual connect-enabled route must not instantiate a real disk worker.
 FNativeClientConnectionsFixture Parent; Parent.Jobs = &Jobs;
 Parent.Input.Key.Client = NeoStackClientReadiness::EClient::Claude; Parent.Input.Key.Surface = NeoStackClientReadiness::ESurface::CLI;
 Parent.Input.Key.Environment = NeoStackClientReadiness::CurrentEnvironment();
 Parent.Input.Key.CanonicalProject = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
 auto Shell = BuildNativeClientConnectionsForTest(MoveTemp(Parent));
 TestFalse(TEXT("Injected parent omits production connect/disk route"), ConnectControl(Shell, "NativeConnect.Status").IsValid());
 SelectNativeClientForTest(Shell, NeoStackClientReadiness::EClient::Codex, NeoStackClientReadiness::ESurface::Desktop);
 TestFalse(TEXT("Fixture app switch never creates real setup worker"), ConnectControl(Shell, "NativeConnect.Status").IsValid());
 ShutdownNativeClientConnectionsForTest(Shell); Jobs.Shutdown(); return true;
}
}
#endif
