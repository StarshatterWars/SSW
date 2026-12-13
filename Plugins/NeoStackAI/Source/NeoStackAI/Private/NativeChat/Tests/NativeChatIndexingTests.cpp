// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "ProjectIndex/ProjectIndexJobs.h"
#include "ProjectIndex/ProjectIndexStorage.h"
#include "ProjectIndex/ProjectIndexHttp.h"
#include "ProjectIndexManager.h"
#include "NativeChat/NativeChatIndexingSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/FileManager.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SWidget.h"
#include "Widgets/SNullWidget.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "ImageCore.h"
#include "ImageUtils.h"

namespace NeoStackNativeChat
{
namespace IndexingTestsPrivate
{
struct FIndexFixture
{
	FString Parent = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("NativeChat/Tests"));
	FString Root = Parent / (TEXT("Indexing-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	FString Index = Root / TEXT("index"), Project = Root / TEXT("project");
	FIndexFixture() { IFileManager::Get().MakeDirectory(*(Project / TEXT("Docs")), true); IFileManager::Get().MakeDirectory(*Index, true); }
	~FIndexFixture() { if (Root.StartsWith(Parent + TEXT("/Indexing-"))) IFileManager::Get().DeleteDirectory(*Root, false, true); }
	void Write(const FString& Name, const FString& Text) { FFileHelper::SaveStringToFile(Text, *(Project / TEXT("Docs") / Name)); }
};
NeoStackProjectIndex::FWorkControlRef Control() { return MakeShared<NeoStackProjectIndex::FWorkControl, ESPMode::ThreadSafe>(); }
NeoStackProjectIndex::FSettingsEdit Draft(const NeoStackProjectIndex::FSettingsResult& Saved)
{
	using namespace NeoStackProjectIndex;
	FSettingsEdit Edit; Edit.Values.Provider = Saved.Settings.Provider; Edit.Values.EndpointUrl = Saved.Settings.EndpointUrl;
	Edit.Values.Model = Saved.Settings.Model; Edit.Values.Dimensions = Saved.Settings.Dimensions; Edit.Values.Scope = Saved.Settings.Scope;
	Edit.Values.Revision = Saved.Revision; Edit.Values.bAutoIndex = Saved.Settings.bAutoIndex; return Edit;
}
NeoStackProjectIndex::FSettingsEdit FixtureDraft(const NeoStackProjectIndex::FSettingsView& Saved)
{
	using namespace NeoStackProjectIndex;
	FSettingsEdit Edit; Edit.Values = Saved; Edit.Values.Provider = TEXT("custom"); Edit.Values.EndpointUrl = TEXT("http://127.0.0.1:1");
	Edit.Values.Model = TEXT("fixture-model"); Edit.Values.Dimensions = 2;
	Edit.Values.Scope = {false, false, false, false, false, true}; return Edit;
}
bool Until(UProjectIndexManager& Manager, TFunctionRef<bool()> Done, double Seconds = 10)
{
	const double Deadline = FPlatformTime::Seconds() + Seconds;
	while (FPlatformTime::Seconds() < Deadline) { Manager.TickForTest(); if (Done()) return true; FPlatformProcess::Sleep(0.001f); }
	return false;
}
FString Response(int32 Count, int32 Dimensions)
{
	FString Result = TEXT("{\"data\":[");
	for (int32 I = 0; I < Count; ++I)
	{
		if (I) Result += TEXT(","); Result += FString::Printf(TEXT("{\"index\":%d,\"embedding\":["), I);
		for (int32 D = 0; D < Dimensions; ++D) { if (D) Result += TEXT(","); Result += D % 2 ? TEXT("0.5") : TEXT("1.0"); }
		Result += TEXT("]}");
	}
	return Result + TEXT("]}");
}
TSharedPtr<SWidget> FindIndexWidget(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	auto Children = Root->GetChildren(); for (int32 I = 0; I < Children->Num(); ++I) if (auto Found = FindIndexWidget(Children->GetChildAt(I), Tag)) return Found;
	return nullptr;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIndexSettingsPersistenceTest, "NeoStack.NativeChat.Indexing.CheckedSettings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeIndexSettingsPersistenceTest::RunTest(const FString&)
{
	using namespace IndexingTestsPrivate; using namespace NeoStackProjectIndex;
	FIndexFixture Fixture; auto Saved = ReadSettings(Fixture.Index);
	TestTrue(TEXT("Absent settings load defaults"), Saved.bSuccess);
	auto Edit = Draft(Saved); Edit.Values.Provider = TEXT("custom"); Edit.Values.EndpointUrl = TEXT("http://localhost:11434");
	Edit.KeyChange = EKeyChange::Replace; Edit.NewKey = TEXT("fixture-secret");
	auto Written = WriteSettings(Fixture.Index, Edit, Control()); TestTrue(TEXT("Checked initial write"), Written.bSuccess);
	auto Stale = WriteSettings(Fixture.Index, Edit, Control()); TestTrue(TEXT("Stale revision cannot overwrite"), !Stale.bSuccess && Stale.bConflict);
	auto Kept = Draft(Written); Kept.Values.Model = TEXT("another-model");
	const auto KeptResult = WriteSettings(Fixture.Index, Kept, Control()); TestTrue(TEXT("Blank keep action preserves credential"), KeptResult.bSuccess && KeptResult.Settings.ApiKey == TEXT("fixture-secret"));
	const FString SettingsPath = Fixture.Index / TEXT("settings.json");
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*SettingsPath, true);
	auto ReadOnlyEdit = Draft(KeptResult); ReadOnlyEdit.Values.Model = TEXT("must-not-persist");
	TestFalse(TEXT("Read-only settings write reports failure"), WriteSettings(Fixture.Index, ReadOnlyEdit, Control()).bSuccess);
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*SettingsPath, false);
	TestEqual(TEXT("Failed write preserves saved model"), ReadSettings(Fixture.Index).Settings.Model, KeptResult.Settings.Model);
	const auto Cancelled = Control(); Cancelled->Cancel();
	TestFalse(TEXT("Cancelled save cannot cross commit gate"), WriteSettings(Fixture.Index, Draft(KeptResult), Cancelled).bSuccess);
	TestEqual(TEXT("Cancelled save retains durable revision"), ReadSettings(Fixture.Index).Revision, KeptResult.Revision);
	const auto Commit = Control(); TestTrue(TEXT("Commit claims working operation"), Commit->TryBeginCommit()); TestFalse(TEXT("Cancellation cannot promise rollback after commit"), Commit->Cancel());
	FString Json; FFileHelper::LoadFileToString(Json, *(Fixture.Index / TEXT("settings.json")));
	Json.RemoveFromEnd(TEXT("}")); Json += TEXT(",\"futureOption\":{\"preserve\":true}}"); FFileHelper::SaveStringToFile(Json, *(Fixture.Index / TEXT("settings.json")));
	Saved = ReadSettings(Fixture.Index); TestTrue(TEXT("Unknown object fields are accepted"), Saved.bSuccess);
	Edit = Draft(Saved); Edit.KeyChange = EKeyChange::Clear;
	TestTrue(TEXT("Explicit credential clear succeeds"), WriteSettings(Fixture.Index, Edit, Control()).bSuccess);
	FFileHelper::LoadFileToString(Json, *(Fixture.Index / TEXT("settings.json")));
	TestTrue(TEXT("Unknown schema fields survive checked editing"), Json.Contains(TEXT("futureOption")) && Json.Contains(TEXT("preserve")));
	TestTrue(TEXT("Cleared credential is absent from saved value"), ReadSettings(Fixture.Index).Settings.ApiKey.IsEmpty());
	for (const TCHAR* Invalid : {TEXT("{\"dimensions\":true}"), TEXT("{\"dimensions\":\"768\"}"), TEXT("{\"autoIndex\":1}"), TEXT("{\"provider\":false}"), TEXT("{\"version\":true}"), TEXT("{\"scope\":{\"documents\":1}}"), TEXT("[")})
	{
		FFileHelper::SaveStringToFile(Invalid, *(Fixture.Index / TEXT("settings.json")));
		TestFalse(TEXT("Malformed or coerced settings are rejected"), ReadSettings(Fixture.Index).bSuccess);
		TestFalse(TEXT("Malformed settings are not overwritten"), WriteSettings(Fixture.Index, Edit, Control()).bSuccess);
		FString Unchanged; FFileHelper::LoadFileToString(Unchanged, *(Fixture.Index / TEXT("settings.json"))); TestEqual(TEXT("Rejected save retains exact file"), Unchanged, FString(Invalid));
	}
	IFileManager::Get().Delete(*(Fixture.Index / TEXT("settings.json"))); IFileManager::Get().MakeDirectory(*(Fixture.Index / TEXT("settings.json")));
	TestFalse(TEXT("Settings directory is not treated as absent"), ReadSettings(Fixture.Index).bSuccess);
	FSettings Settings; Settings.Provider = TEXT("custom"); FString Error;
	for (const TCHAR* Url : {TEXT("http://:"), TEXT("https:///path"), TEXT("http://localhost:0"), TEXT("http://localhost:65536"), TEXT("http://localhost:no"), TEXT("https://user:secret@host")})
	{ Settings.EndpointUrl = Url; TestFalse(TEXT("Invalid endpoint authority is rejected"), ValidateSettings(Settings, Error)); }
	Settings.EndpointUrl = TEXT("http://localhost:11434"); TestTrue(TEXT("Local endpoint accepts explicit port"), ValidateSettings(Settings, Error));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIndexPreparationTest, "NeoStack.NativeChat.Indexing.ContentPreparation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeIndexPreparationTest::RunTest(const FString&)
{
	using namespace IndexingTestsPrivate; using namespace NeoStackProjectIndex;
	FIndexFixture Fixture; Fixture.Write(TEXT("a.md"), FString::ChrN(4500, TEXT('a'))); Fixture.Write(TEXT("b.md"), TEXT("Second document.")); Fixture.Write(TEXT("skip.pdf"), TEXT("not extracted"));
	IFileManager::Get().MakeDirectory(*(Fixture.Project / TEXT("Docs/node_modules")), true); FFileHelper::SaveStringToFile(TEXT("excluded"), *(Fixture.Project / TEXT("Docs/node_modules/excluded.md")));
	FSettings Settings; Settings.Provider = TEXT("custom"); Settings.EndpointUrl = TEXT("http://localhost:11434"); Settings.Model = TEXT("fixture-model"); Settings.Dimensions = 2; Settings.Scope = {false,false,false,false,false,true};
	auto Scan = ScanSources(Fixture.Project, Settings, Control()); TestTrue(TEXT("Filesystem scan succeeds"), Scan.Error.IsEmpty()); TestEqual(TEXT("Derived directory is excluded"), Scan.Sources.Num(), 3);
	FIndexReadResult Empty; Empty.bSuccess = true;
	auto First = PrepareIndex(Scan.Sources, Empty, Settings, Control()); TestTrue(TEXT("Preparation succeeds"), First.Error.IsEmpty()); TestEqual(TEXT("PDF is explicitly counted as skipped"), First.Skipped, 1);
	TestTrue(TEXT("All first-generation chunks need embedding"), First.NeedsEmbedding.Num() == First.Data.Chunks.Num() && First.Data.Chunks.Num() >= 4);
	for (float& Value : First.Data.Embeddings) Value = 1;
	FIndexReadResult Previous; Previous.bSuccess = Previous.bFound = true; Previous.Data = First.Data;
	auto Reuse = PrepareIndex(Scan.Sources, Previous, Settings, Control()); TestTrue(TEXT("Matching endpoint/model/dimensions reuse validated vectors"), Reuse.NeedsEmbedding.IsEmpty());
	Settings.EndpointUrl = TEXT("http://localhost:11435");
	auto Different = PrepareIndex(Scan.Sources, Previous, Settings, Control()); TestEqual(TEXT("Endpoint change invalidates every vector even for identical model/dimensions"), Different.NeedsEmbedding.Num(), Different.Data.Chunks.Num());
	Settings.EndpointUrl = TEXT("http://localhost:11434"); IFileManager::Get().Delete(*(Fixture.Project / TEXT("Docs/b.md")));
	Scan = ScanSources(Fixture.Project, Settings, Control()); auto Deleted = PrepareIndex(Scan.Sources, Previous, Settings, Control());
	TestTrue(TEXT("Delete-only rebuild removes old document records"), Deleted.Data.Files.Num() == 1 && Deleted.Data.Chunks.Num() < Previous.Data.Chunks.Num());
	TestTrue(TEXT("Delete-only rebuild reuses remaining vectors"), Deleted.NeedsEmbedding.IsEmpty());
	Previous.Data.Embeddings.Reset(); TestFalse(TEXT("Mismatched prior vector storage cannot be memcpy-read"), PrepareIndex(Scan.Sources, Previous, Settings, Control()).Error.IsEmpty());
	const auto Cancelled = Control(); Cancelled->Cancel(); TestTrue(TEXT("Cancelled scan does not enumerate sources"), ScanSources(Fixture.Project, Settings, Cancelled).Sources.IsEmpty());
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIndexReceiveBoundTest, "NeoStack.NativeChat.Indexing.BoundedHttpReceive", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeIndexReceiveBoundTest::RunTest(const FString&)
{
	using namespace IndexingTestsPrivate; using namespace NeoStackProjectIndex;
	const auto Buffer = MakeShared<FEmbeddingReceiveBuffer, ESPMode::ThreadSafe>(8); const auto Archive = MakeEmbeddingReceiveArchive(Buffer);
	uint8 Bytes[8] = {}; Archive->Serialize(Bytes, 8); TestFalse(TEXT("Exact receive budget is accepted"), Archive->IsError());
	Archive->Serialize(Bytes, 1); TestTrue(TEXT("Overflow fails HTTP archive before append"), Archive->IsError() && Buffer->DidOverflow());
	TestEqual(TEXT("Excess receive bytes are never retained"), Buffer->Extract().Num(), 8);
	TestFalse(TEXT("Failed receive cannot resume after extraction"), Buffer->Append(Bytes, 1));
	const auto Invalid = MakeShared<FEmbeddingReceiveBuffer, ESPMode::ThreadSafe>(8); TestFalse(TEXT("Negative receive length rejected"), Invalid->Append(Bytes, -1));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIndexCoordinatorTest, "NeoStack.NativeChat.Indexing.CoordinatorLifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeIndexCoordinatorTest::RunTest(const FString&)
{
	using namespace IndexingTestsPrivate; using namespace NeoStackProjectIndex;
	FIndexFixture Fixture; Fixture.Write(TEXT("a.md"), TEXT("Initial fixture content."));
	TStrongObjectPtr<UProjectIndexManager> Manager(NewObject<UProjectIndexManager>()); Manager->InitializeForTest(Fixture.Index, Fixture.Project);
	if (!TestTrue(TEXT("Initial settings load finishes"), Until(*Manager, [&] { return !Manager->GetStatus().bBusy; }))) { Manager->Deinitialize(); return false; }
	TestEqual(TEXT("Loading absent index does not claim a finished build"), Manager->GetStatus().Phase, FString(TEXT("No index built")));
	FString Error; TestTrue(TEXT("Settings edit is admitted"), Manager->ApplySettings(FixtureDraft(Manager->GetSettingsView()), Error));
	TestTrue(TEXT("Settings save completes"), Until(*Manager, [&] { return !Manager->GetStatus().bBusy; })); TestTrue(TEXT("Save outcome is explicitly confirmed"), Manager->GetSettingsView().bLastSaveSucceeded);
	const uint64 Serial = Manager->GetSettingsView().SaveCompletionSerial; auto NoOp = FixtureDraft(Manager->GetSettingsView());
	TestTrue(TEXT("Same settings can be saved"), Manager->ApplySettings(MoveTemp(NoOp), Error)); Until(*Manager, [&] { return !Manager->GetStatus().bBusy; });
	TestTrue(TEXT("No-op save still has a new checked acknowledgement"), Manager->GetSettingsView().SaveCompletionSerial > Serial && Manager->GetSettingsView().bLastSaveSucceeded);
	int32 Calls = 0; Manager->SetEmbeddingTransportForTest([&Calls](const TArray<FString>& Texts, int32 Dims, UProjectIndexManager::FTestEmbeddingCompletion Complete) { ++Calls; Complete(Response(Texts.Num(), Dims), true); });
	TestTrue(TEXT("Build admitted without real HTTP"), Manager->RequestBuild(Error));
	TestFalse(TEXT("Settings cannot mutate admitted run"), Manager->ApplySettings(FixtureDraft(Manager->GetSettingsView()), Error));
	TestTrue(TEXT("Fake embedding build completes"), Until(*Manager, [&] { return !Manager->GetStatus().bBusy; }));
	TestTrue(TEXT("Checked generation was published"), Manager->GetStatus().bHasIndex && Manager->GetStatus().ErrorMessage.IsEmpty() && Calls == 1);
	auto Published = ReadIndex(Fixture.Index, [] { return false; }); TestTrue(TEXT("Published vector generation validates"), Published.bSuccess && Published.bFound);
	auto WatchEdit = FixtureDraft(Manager->GetSettingsView()); WatchEdit.Values.bAutoIndex = true;
	Manager->ApplySettings(MoveTemp(WatchEdit), Error); Until(*Manager, [&] { return !Manager->GetStatus().bBusy; });
	Manager->EnableFixtureWatchersForTest(); TestTrue(TEXT("Owned temporary project registers real watcher handles"), Manager->WatcherCountForTest() > 0);
	WatchEdit = FixtureDraft(Manager->GetSettingsView()); WatchEdit.Values.bAutoIndex = false;
	Manager->ApplySettings(MoveTemp(WatchEdit), Error); Until(*Manager, [&] { return !Manager->GetStatus().bBusy; });
	TestEqual(TEXT("Disabling auto indexing unregisters owned watchers"), Manager->WatcherCountForTest(), 0);
	TestTrue(TEXT("Reload is admitted"), Manager->ReloadSettings(Error)); Until(*Manager, [&] { return !Manager->GetStatus().bBusy; }); TestEqual(TEXT("Reloaded index retains source count"), Manager->GetStatus().SourceCount, 1);
	Fixture.Write(TEXT("a.md"), TEXT("Changed fixture content after first generation."));
	UProjectIndexManager::FTestEmbeddingCompletion Held;
	Manager->SetEmbeddingTransportForTest([&Held](const TArray<FString>&, int32, UProjectIndexManager::FTestEmbeddingCompletion Complete) { Held = MoveTemp(Complete); });
	Manager->RequestBuild(Error); if (!TestTrue(TEXT("Second build reaches held transport"), Until(*Manager, [&] { return !!Held; }))) { Manager->Deinitialize(); return false; }
	TestTrue(TEXT("Working build cancels"), Manager->RequestCancel(Error)); const FString CancelStatus = Manager->GetStatus().Phase;
	Held(Response(1,2), true); Held = {}; Manager->TickForTest();
	TestTrue(TEXT("Late response cannot publish after cancellation"), !Manager->GetStatus().bBusy && Manager->GetStatus().Phase == CancelStatus);
	TestEqual(TEXT("Cancellation preserves original durable generation"), ReadIndex(Fixture.Index, [] { return false; }).Revision, Published.Revision);
	Manager->SetEmbeddingTransportForTest([](const TArray<FString>&, int32, UProjectIndexManager::FTestEmbeddingCompletion Complete) { Complete(TEXT("{\"data\":[]}"), true); });
	Manager->RequestBuild(Error); Until(*Manager, [&] { return !Manager->GetStatus().bBusy; });
	TestTrue(TEXT("Malformed embedding has visible failure"), !Manager->GetStatus().ErrorMessage.IsEmpty());
	TestEqual(TEXT("Malformed embedding retains previous generation"), ReadIndex(Fixture.Index, [] { return false; }).Revision, Published.Revision);
	TestEqual(TEXT("Failed build restores published chunk counts"), Manager->GetStatus().TotalChunks, Published.Data.Chunks.Num());
	Manager->SetEmbeddingTransportForTest([&Held](const TArray<FString>&, int32, UProjectIndexManager::FTestEmbeddingCompletion Complete) { Held = MoveTemp(Complete); });
	Manager->RequestBuild(Error); Until(*Manager, [&] { return !!Held; }); Manager->Deinitialize();
	if (Held) Held(Response(1,2), true); Held = {};
	TestFalse(TEXT("Closed subsystem rejects late/new builds"), Manager->RequestBuild(Error));
	TestEqual(TEXT("Teardown preserved last published generation"), ReadIndex(Fixture.Index, [] { return false; }).Revision, Published.Revision);
	TestEqual(TEXT("Fixture retains no registered directory watchers after teardown"), Manager->WatcherCountForTest(), 0);
	const FString LegacyStatus = Manager->GetStatusJson();
	TestTrue(TEXT("Legacy status preserves required fields"), LegacyStatus.Contains(TEXT("errorMessage")) && LegacyStatus.Contains(TEXT("breakdown")) && LegacyStatus.Contains(TEXT("operationSerial")));
	const FString LegacySettings = Manager->GetSettingsJson();
	TestTrue(TEXT("Legacy settings includes checked save identity and masked-key field"), LegacySettings.Contains(TEXT("saveCompletionSerial")) && LegacySettings.Contains(TEXT("apiKey")) && LegacySettings.Contains(TEXT("lastSaveSucceeded")));
	Manager->StartIndexing();
	TestTrue(TEXT("Legacy action rejection reports its own admission result"), Manager->GetStatusJson().Contains(TEXT("lastActionAccepted")) && Manager->GetStatus().State == TEXT("error"));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIndexCompletionTest, "NeoStack.NativeChat.Indexing.CompletionReentrancy", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeIndexCompletionTest::RunTest(const FString&)
{
	using namespace IndexingTestsPrivate; using namespace NeoStackProjectIndex;
	FIndexFixture Fixture; Fixture.Write(TEXT("a.md"), TEXT("Clear completion fixture."));
	TStrongObjectPtr<UProjectIndexManager> Manager(NewObject<UProjectIndexManager>()); Manager->InitializeForTest(Fixture.Index, Fixture.Project);
	Until(*Manager, [&] { return !Manager->GetStatus().bBusy; }); FString Error;
	Manager->ApplySettings(FixtureDraft(Manager->GetSettingsView()), Error); Until(*Manager, [&] { return !Manager->GetStatus().bBusy; });
	Manager->SetEmbeddingTransportForTest([](const TArray<FString>& Texts, int32 Dims, UProjectIndexManager::FTestEmbeddingCompletion Complete) { Complete(Response(Texts.Num(), Dims), true); });
	Manager->RequestBuild(Error); Until(*Manager, [&] { return !Manager->GetStatus().bBusy; });
	if (!TestTrue(TEXT("Initial clear fixture generation published"), Manager->GetStatus().bHasIndex)) { Manager->Deinitialize(); return false; }
	const uint64 ClearSerial = Manager->GetStatus().OperationSerial + 1;
	bool Observed = false, FinalFailureVisible = false, NextAdmitted = false;
	const auto Handle = Manager->OnChanged.AddLambda([&]
	{
		const auto Status = Manager->GetStatus();
		if (Observed || Status.bBusy || Status.CompletionSerial != ClearSerial) return;
		Observed = true;
		FinalFailureVisible = !Status.bLastOperationSucceeded && !Status.bHasIndex && !Status.ErrorMessage.IsEmpty() && Status.Phase.Contains(TEXT("inactive"));
		SetIndexStorageFailureForTest(EIndexStorageFailure::None);
		NextAdmitted = Manager->RequestBuild(Error);
	});
	SetIndexStorageFailureForTest(EIndexStorageFailure::ClearFiles);
	TestTrue(TEXT("Clear operation admitted"), Manager->RequestClear(Error));
	TestTrue(TEXT("Committed partial clear notifies observer"), Until(*Manager, [&] { return Observed; }));
	SetIndexStorageFailureForTest(EIndexStorageFailure::None); Manager->OnChanged.Remove(Handle);
	TestTrue(TEXT("Observer sees final partial-clear failure before notification"), FinalFailureVisible);
	TestTrue(TEXT("Observer can admit the next operation"), NextAdmitted);
	const auto Status = Manager->GetStatus();
	TestTrue(TEXT("Old completion cannot overwrite reentrant operation state"), Status.bBusy && Status.OperationSerial == ClearSerial + 1 && Status.ErrorMessage.IsEmpty() && !Status.Phase.Contains(TEXT("inactive")));
	Manager->RequestCancel(Error); Manager->Deinitialize(); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIndexDraftTest, "NeoStack.NativeChat.Indexing.NativeDraft", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeIndexDraftTest::RunTest(const FString&)
{
	using namespace IndexingTestsPrivate; using namespace NeoStackProjectIndex;
	FIndexFixture Fixture; TStrongObjectPtr<UProjectIndexManager> Manager(NewObject<UProjectIndexManager>()); Manager->InitializeForTest(Fixture.Index, Fixture.Project);
	Until(*Manager, [&] { return !Manager->GetStatus().bBusy; });
	const auto DraftModel = MakeShared<FNativeIndexingDraft>(); auto Page = BuildNativeIndexingSettings(Manager.Get(), DraftModel);
	auto Model = StaticCastSharedPtr<SEditableTextBox>(FindIndexWidget(Page, TEXT("NativeSettings.Indexing.Model")));
	if (!TestTrue(TEXT("Actual native model control exists"), Model.IsValid())) { Manager->Deinitialize(); return false; }
	Model->SetText(FText::FromString(TEXT("unsaved-model"))); TestTrue(TEXT("Editing creates nonsecret draft"), DraftModel->bDirty);
	Page = SNullWidget::NullWidget; Model.Reset();
	Page = BuildNativeIndexingSettings(Manager.Get(), DraftModel);
	Model = StaticCastSharedPtr<SEditableTextBox>(FindIndexWidget(Page, TEXT("NativeSettings.Indexing.Model")));
	TestEqual(TEXT("Section navigation retains unsaved model"), Model->GetText().ToString(), FString(TEXT("unsaved-model")));
	auto Key = StaticCastSharedPtr<SEditableTextBox>(FindIndexWidget(Page, TEXT("NativeSettings.Indexing.Key")));
	Key->SetText(FText::FromString(TEXT("fixture-private-draft"))); Page = SNullWidget::NullWidget; Model.Reset(); Key.Reset();
	Page = BuildNativeIndexingSettings(Manager.Get(), DraftModel);
	Key = StaticCastSharedPtr<SEditableTextBox>(FindIndexWidget(Page, TEXT("NativeSettings.Indexing.Key")));
	TestTrue(TEXT("Secret draft is not retained across page teardown"), Key->GetText().IsEmpty());
	Manager->Deinitialize(); return true;
}
namespace IndexingTestsPrivate
{
class FIndexRenderCheck final : public IAutomationLatentCommand
{
public:
	FIndexRenderCheck(FAutomationTestBase* InTest, TUniquePtr<FIndexFixture> InFixture, TStrongObjectPtr<UProjectIndexManager> InManager,
		TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InRoot, TWeakPtr<SWidget> InFocus, float InWidth = 320)
		: Test(InTest), Fixture(MoveTemp(InFixture)), Manager(MoveTemp(InManager)), Window(InWindow), Root(InRoot), SavedFocus(InFocus), Width(InWidth)
	{ Scale = Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale(); Window->Resize(FVector2D(Width,540) * Scale); }
	~FIndexRenderCheck() { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds(); if (Now - Started < 0.4 || Now - Scrolled < 0.3) return false;
		const auto Size = Root->GetCachedGeometry().GetLocalSize();
		if (!Size.Equals(FVector2D(Width,540), 4) && Now - Started < 2)
		{
			if (!bAdjusted && Size.X > 0 && Size.Y > 0) { Window->Resize(Window->GetClientSizeInScreen() + (FVector2D(Width,540) - Size) * Scale); bAdjusted = true; }
			return false;
		}
		Test->TestTrue(TEXT("Index settings renders at requested logical width"), Size.Equals(FVector2D(Width,540),4));
		// Cached geometry is authoritative after painting in the relevant scroll viewport.
		// Check upper fields at the top and lower actions after scrolling them into view.
		const TArray<FName> VisibleTags = bBottom
			? TArray<FName>{TEXT("NativeSettings.Indexing.Build"), TEXT("NativeSettings.Indexing.Clear"), TEXT("NativeSettings.Indexing.Apply")}
			: TArray<FName>{TEXT("NativeSettings.Indexing.Endpoint"), TEXT("NativeSettings.Indexing.Model")};
		for (FName Tag : VisibleTags)
		{
			auto Widget = FindIndexWidget(Root, Tag); if (!Test->TestTrue(TEXT("Index control exists"), Widget.IsValid())) continue;
			const auto& Bounds = Root->GetCachedGeometry(); const auto& Geometry = Widget->GetCachedGeometry();
			const auto Start = Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition()), End = Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition() + Geometry.GetAbsoluteSize());
			const FString Check = FString::Printf(TEXT("%s (%s) fits painted narrow viewport: (%.1f, %.1f)-(%.1f, %.1f) in %.1fx%.1f"),
				*Tag.ToString(), bBottom ? TEXT("bottom") : TEXT("top"), Start.X, Start.Y, End.X, End.Y, Size.X, Size.Y);
			Test->TestTrue(Check, Start.X >= -1 && End.X <= Size.X + 1 && Geometry.GetLocalSize().X > 0 && End.Y > 0 && Start.Y < Size.Y);
		}
		const auto Details = StaticCastSharedPtr<SExpandableArea>(FindIndexWidget(Root, TEXT("NativeSettings.Indexing.Details")));
		Test->TestTrue(TEXT("One diagnostic disclosure starts collapsed"), Details.IsValid() && !Details->IsExpanded());

		TArray<FColor> Pixels; FIntVector PixelSize;
		if (Test->TestTrue(TEXT("Capture native indexing page"), FSlateApplication::Get().TakeScreenshot(Root, Pixels, PixelSize)) && !Pixels.IsEmpty())
		{
			const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / FString::Printf(TEXT("indexing%.0f-%s.png"), Width, bBottom ? TEXT("bottom") : TEXT("top"));
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true); Test->TestTrue(TEXT("Save indexing screenshot"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), PixelSize.X, PixelSize.Y)));
		}
		if (!bBottom)
		{
			bBottom = true; Scrolled = Now;
			StaticCastSharedPtr<SScrollBox>(FindIndexWidget(Root, TEXT("NativeSettings.Indexing.Scroll")))->ScrollToEnd(); return false;
		}
		auto Clear = FindIndexWidget(Root, TEXT("NativeSettings.Indexing.Clear")); const auto& Bounds = Root->GetCachedGeometry();
		const auto Bottom = Bounds.AbsoluteToLocal(Clear->GetCachedGeometry().GetAbsolutePosition() + Clear->GetCachedGeometry().GetAbsoluteSize());
		Test->TestTrue(TEXT("Last action remains reachable by scrolling"), Bottom.Y <= Size.Y + 1 && Bottom.Y > 0);
		Test->TestFalse(TEXT("Opening settings does not build or contact endpoints"), Manager->GetStatus().bBusy || Manager->GetStatus().bHasIndex);
		Cleanup(); return true;
	}
private:
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true;
		if (Manager.IsValid()) Manager->Deinitialize();
		if (FSlateApplication::IsInitialized()) { Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window); if (auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus); }
	}
	FAutomationTestBase* Test; TUniquePtr<FIndexFixture> Fixture; TStrongObjectPtr<UProjectIndexManager> Manager;
	TSharedRef<SWindow> Window; TSharedRef<SWidget> Root; TWeakPtr<SWidget> SavedFocus;
	double Started = FPlatformTime::Seconds(), Scrolled = 0; float Scale = 1, Width = 320; bool bAdjusted = false, bBottom = false, bCleaned = false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIndexNarrowRenderTest, "NeoStack.NativeChat.IndexingNarrowRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
static bool RunIndexRender(FAutomationTestBase& Test, float Width)
{
	using namespace IndexingTestsPrivate; using namespace NeoStackProjectIndex;
	if (!NeoStackNativeChat::RequireNativeChatRendering(Test)) return false;
	if (!Test.TestTrue(TEXT("Slate initialized for indexing render"), FSlateApplication::IsInitialized())) return false;
	auto Fixture = MakeUnique<FIndexFixture>(); TStrongObjectPtr<UProjectIndexManager> Manager(NewObject<UProjectIndexManager>());
	Manager->InitializeForTest(Fixture->Index, Fixture->Project); Until(*Manager, [&] { return !Manager->GetStatus().bBusy; });
	const TWeakPtr<SWidget> SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
	auto Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(0)[BuildNativeIndexingSettings(Manager.Get())];
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Native indexing test"))).ClientSize(FVector2D(Width,540)).MinWidth(240).MinHeight(240)[Root];
	FSlateApplication::Get().AddWindow(Window); ADD_LATENT_AUTOMATION_COMMAND(FIndexRenderCheck(&Test, MoveTemp(Fixture), MoveTemp(Manager), Window, Root, SavedFocus, Width)); return true;
}
bool FNativeIndexNarrowRenderTest::RunTest(const FString&) { return RunIndexRender(*this, 320); }
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIndexWideRenderTest, "NeoStack.NativeChat.IndexingWideRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeIndexWideRenderTest::RunTest(const FString&) { return RunIndexRender(*this, 1024); }
}
#endif
