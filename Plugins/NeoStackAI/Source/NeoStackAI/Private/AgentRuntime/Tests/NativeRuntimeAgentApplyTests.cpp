// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/AgentConfigurationApply.h"
#include "AgentRuntime/CustomAgentConfiguration.h"
#include "AgentRuntime/CustomAgentDraftEditor.h"
#include "ACPAgentManager.h"
#include "ACPRegistryClient.h"
#include "ACPCustomAgentDraft.h"
#include "HAL/PlatformProcess.h"
#include "AgentRuntime/Tests/RuntimeHostWriterTestSupport.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/SWidget.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRuntimeAgentApplyTest, "NeoStack.NativeChat.Settings.CustomAgentApply.RuntimeAcknowledgement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRuntimeAgentApplyTest::RunTest(const FString&)
{
	using EApply = FRuntimeHostSessionBridge::EAgentConfigurationApplyState;
	FRuntimeHostSessionBridge Bridge;
	Bridge.Client = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
	auto Client = Bridge.Client;
	auto Apply = Bridge.AgentConfigurationApply;
	void* ReadPipe = nullptr;
	if (!TestTrue(TEXT("Create isolated request transport"), (FRuntimeHostWriter::CreateInputPipe(ReadPipe, Client->StdinWritePipe) && Client->StartWriter()))) return false;
	auto Hello = [&](const TSharedPtr<FJsonValue>& Version)
	{
		Client->State = FRuntimeHostClient::EState::AwaitingHello;
		auto Frame = MakeShared<FJsonObject>(); Frame->SetStringField(TEXT("t"), TEXT("hello"));
		Frame->SetNumberField(TEXT("protocolVersion"), 1); Frame->SetStringField(TEXT("runtimeVersion"), TEXT("fixture"));
		auto Capabilities = MakeShared<FJsonObject>(); Capabilities->SetBoolField(TEXT("providerReload"), true);
		if (Version) Capabilities->SetField(TEXT("providerReloadReceiptVersion"), Version);
		Frame->SetObjectField(TEXT("capabilities"), Capabilities); Client->HandleFrameOnGameThread(Frame);
	};
	Hello(nullptr);
	TestFalse(TEXT("Old configured-only capability cannot certify live apply"), Client->SupportsProviderReloadReceipt());
	Hello(MakeShared<FJsonValueString>(TEXT("1")));
	TestFalse(TEXT("String capability version is not coerced into support"), Client->SupportsProviderReloadReceipt());
	Hello(MakeShared<FJsonValueNumber>(1));
	TestTrue(TEXT("Strict receipt capability is recognized"), Client->SupportsProviderReloadReceipt());
	{
		// Missing GUID-isolated files represent an empty saved configuration; no file is created.
		NeoStackCustomAgents::FDraftFiles Files;
		const FString Root = FPaths::ProjectSavedDir() / TEXT("CustomApplyFixture") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
		Files.DefaultsPath = Root / TEXT("DefaultNeoStackAI.ini"); Files.GeneratedPath = Root / TEXT("SavedNeoStackAI.ini");
		FACPCustomAgentDraft Live;
		TSharedPtr<SWidget> Widget = NeoStackCustomAgents::BuildCustomAgentDraftEditorForTest(Files, Live, &Bridge);
		TestTrue(TEXT("A checked saved draft can offer apply to a capable ready runtime"), NeoStackCustomAgents::CanApplyCustomAgentDraftForTest(Widget.ToSharedRef()));
		FACPCustomAgentDraft Edited;
		auto& Entry = Edited.CustomAgents.AddDefaulted_GetRef(); Entry.AgentName = TEXT("Unsaved fixture"); Entry.ExecutablePath.FilePath = TEXT("fixture.exe");
		NeoStackCustomAgents::SetCustomAgentDraftForTest(Widget.ToSharedRef(), Edited);
		TestFalse(TEXT("Unsaved editing cannot apply an older saved snapshot by accident"), NeoStackCustomAgents::CanApplyCustomAgentDraftForTest(Widget.ToSharedRef()));
		NeoStackCustomAgents::ReloadCustomAgentDraftForTest(Widget.ToSharedRef());
		TestTrue(TEXT("Explicit discard/reload restores saved apply eligibility"), NeoStackCustomAgents::CanApplyCustomAgentDraftForTest(Widget.ToSharedRef()));
		TestFalse(TEXT("Apply status adds no polling timer"), NeoStackCustomAgents::CustomAgentDraftHasTimerForTest(Widget.ToSharedRef()));
		Widget.Reset();
		TestFalse(TEXT("Closing draft detaches the runtime status subscription"), Bridge.OnAgentConfigurationApplyChanged().IsBound());
	}
	auto Row = MakeShared<FJsonObject>(); Row->SetStringField(TEXT("id"), TEXT("fixture"));
	TArray<TSharedPtr<FJsonValue>> Rows{MakeShared<FJsonValueObject>(Row)};
	const TArray<FString> Ids{TEXT("fixture")};
	FString Error;
	int32 Published = 0;
	bool bSawPending = false;
	Apply->OnChanged.AddLambda([&] { bSawPending |= Apply->GetState().IsPending(); });
	auto Submit = [&](const FString& Revision)
	{ return Apply->Submit(Client, Revision, Rows, Ids, [&] { ++Published; return true; }, Error); };
	auto RequestId = [&](void* Pipe)
	{
		TSharedPtr<FJsonObject> Frame;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(NeoStackRuntimeWriterTest::ReadAdmitted(*Bridge.Client->Writer, Pipe)), Frame);
		return Frame ? Frame->GetStringField(TEXT("requestId")) : FString();
	};
	auto Reply = [&](const TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe>& Target, const FString& Id,
		bool bOk, TSharedRef<FJsonObject> Payload)
	{
		auto Frame = MakeShared<FJsonObject>(); Frame->SetStringField(TEXT("t"), TEXT("response"));
		Frame->SetStringField(TEXT("requestId"), Id); Frame->SetBoolField(TEXT("ok"), bOk);
		Frame->SetObjectField(bOk ? TEXT("result") : TEXT("error"), Payload); Target->HandleFrameOnGameThread(Frame);
	};
	auto Receipt = [](const FString& Revision, const FString& Id = TEXT("fixture"))
	{
		auto Value = MakeShared<FJsonObject>(); Value->SetStringField(TEXT("configRevision"), Revision);
		Value->SetArrayField(TEXT("acceptedProviderIds"), {MakeShared<FJsonValueString>(Id)});
		Value->SetNumberField(TEXT("configured"), 3); return Value;
	};
	Apply->NoteSaved(TEXT("saved-a"));
	void* WritePipe = Client->StdinWritePipe; Client->StdinWritePipe = nullptr;
	TestFalse(TEXT("Inline transport rejection is returned"), Submit(TEXT("saved-a")));
	TestTrue(TEXT("Pending was established before the inline callback and cleared afterward"), bSawPending && Apply->GetState().State == EApply::Rejected);
	TestEqual(TEXT("Inline rejection cannot publish config"), Published, 0);
	Client->StdinWritePipe = WritePipe;
	TestTrue(TEXT("Saved snapshot sends through real client"), Submit(TEXT("saved-a")));
	const FString First = RequestId(ReadPipe);
	TestFalse(TEXT("A second apply cannot overlap"), Submit(TEXT("saved-b")));
	TestEqual(TEXT("Queue admission is not config publication"), Published, 0);
	Apply->NoteSaved(TEXT("saved-b"));
	Reply(Client, First, true, Receipt(TEXT("saved-a")));
	TestTrue(TEXT("Receipt records exact older applied and newer saved revisions separately"), Apply->GetState().AppliedRevision == TEXT("saved-a")
		&& Apply->GetState().SavedRevision == TEXT("saved-b") && Apply->GetState().Message.Contains(TEXT("Newer saved")));
	TestEqual(TEXT("Confirmed snapshot publishes once"), Published, 1);
	for (const auto& Bad : {MakeShared<FJsonObject>(), Receipt(TEXT("SAVED-B")), Receipt(TEXT("saved-b"), TEXT("other"))})
	{
		Submit(TEXT("saved-b")); const FString Id = RequestId(ReadPipe); Reply(Client, Id, true, Bad);
		TestTrue(TEXT("Malformed, wrong revision, or incomplete accepted IDs cannot count applied"), Apply->GetState().State == EApply::Unconfirmed);
	}
	Submit(TEXT("saved-b")); const FString TimeoutId = RequestId(ReadPipe);
	for (auto& Pair : Client->PendingRequests) Pair.Value.Deadline = 0;
	Client->SweepExpiredRequests();
	TestTrue(TEXT("Timeout is uncertain, not a claim of rollback"), Apply->GetState().State == EApply::Unconfirmed && Apply->GetState().AppliedRevision.IsEmpty());
	Reply(Client, TimeoutId, true, Receipt(TEXT("saved-b")));
	TestEqual(TEXT("Late timed-out response cannot publish"), Published, 1);
	Submit(TEXT("saved-b")); const FString PriorClientId = RequestId(ReadPipe);
	Apply->Invalidate(TEXT("fixture client replaced"));
	auto NextClient = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
	void* NextRead = nullptr;
	if (TestTrue(TEXT("Create replacement isolated transport"), (FRuntimeHostWriter::CreateInputPipe(NextRead, NextClient->StdinWritePipe) && NextClient->StartWriter())))
	{
		NextClient->State = FRuntimeHostClient::EState::Ready; NextClient->bSupportsProviderReloadReceipt = true;
		Bridge.Client = NextClient;
		Apply->Submit(NextClient, TEXT("saved-b"), Rows, Ids, [&] { ++Published; return true; }, Error);
		const FString NextId = RequestId(NextRead);
		Reply(Client, PriorClientId, true, Receipt(TEXT("saved-b")));
		TestTrue(TEXT("Old client completion cannot finish new generation"), Apply->GetState().IsPending());
		Reply(NextClient, NextId, true, Receipt(TEXT("saved-b")));
		TestEqual(TEXT("New client matching acknowledgement publishes"), Published, 2);
		Apply->Submit(NextClient, TEXT("saved-b"), Rows, Ids, [&] { ++Published; return true; }, Error);
		const FString ClosingId = RequestId(NextRead);
		Bridge.Shutdown();
		Reply(NextClient, ClosingId, true, Receipt(TEXT("saved-b")));
		TestEqual(TEXT("Actual bridge shutdown severs pending config publication"), Published, 2);
		TestFalse(TEXT("Closed bridge cannot offer new applies"), Bridge.CanApplyAgentConfiguration());
		FPlatformProcess::ClosePipe(NextRead, nullptr);
	}
	Apply->OnChanged.RemoveAll(this); Apply->OnChanged.Clear();
	Bridge.Shutdown(); Client->Disconnect(); FPlatformProcess::ClosePipe(ReadPipe, nullptr);

	// An isolated manager owns no actual settings/session data.
	FACPAgentManager Manager(false);
	FACPAgentConfig RegistryConfig; RegistryConfig.AgentName = TEXT("Registry fixture"); RegistryConfig.RegistryId = TEXT("fixture-registry");
	Manager.AddAgentConfig(RegistryConfig);
	FACPAgentConfig OldCustom; OldCustom.AgentName = TEXT("Old fixture"); OldCustom.ExecutablePath = TEXT("fixture-old.exe");
	Manager.AddAgentConfig(OldCustom); Manager.ConfiguredCustomNames.Add(OldCustom.AgentName);
	FACPCustomAgentDraft Draft;
	auto& Custom = Draft.CustomAgents.AddDefaulted_GetRef(); Custom.AgentName = TEXT("New fixture"); Custom.ExecutablePath.FilePath = TEXT("fixture-new.exe");
	Custom.Arguments = {TEXT("--CASE"), TEXT("")}; Custom.EnvironmentVariables.Add(TEXT("DUMMY"), TEXT("fixture"));
	TArray<FACPAgentConfig> Candidate; uint64 Generation = 0;
	TestTrue(TEXT("Prepare custom manager snapshot without publication"), Manager.PrepareCustomAgentConfigs(Draft, Candidate, Generation, Error));
	TestTrue(TEXT("Preparation preserves active old config"), Manager.HasAgentConfig(TEXT("Old fixture")) && !Manager.HasAgentConfig(TEXT("New fixture")));
	FACPAgentConfig NewCustom; NeoStackCustomAgents::BuildRuntimeConfig(Custom, TEXT("fixture-project"), NewCustom);
	Manager.AddAgentConfig(RegistryConfig);
	TestFalse(TEXT("Changed manager generation prevents obsolete publication"), Manager.PublishCustomAgentConfigs({NewCustom}, Generation));
	Generation = Manager.GetConfigurationGeneration();
	TestTrue(TEXT("Confirmed custom publication preserves registry entry"), Manager.PublishCustomAgentConfigs({NewCustom}, Generation)
		&& Manager.HasAgentConfig(RegistryConfig.AgentName) && !Manager.HasAgentConfig(OldCustom.AgentName) && Manager.HasAgentConfig(NewCustom.AgentName));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentApplyProjectionTest, "NeoStack.NativeChat.Settings.CustomAgentApply.CompleteProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentApplyProjectionTest::RunTest(const FString&)
{
	FACPCustomAgentDraft Draft;
	auto& Custom = Draft.CustomAgents.AddDefaulted_GetRef(); Custom.AgentName = TEXT("Custom fixture"); Custom.ExecutablePath.FilePath = TEXT("fixture.exe");
	Custom.Arguments = {TEXT(""), TEXT("--CASE")}; Custom.EnvironmentVariables.Add(TEXT("DUMMY"), TEXT("fixture-value"));
	FACPAgentConfig CustomConfig; NeoStackCustomAgents::BuildRuntimeConfig(Custom, TEXT("fixture"), CustomConfig);
	FACPAgentConfig RegistryConfig; RegistryConfig.AgentName = TEXT("Registry"); RegistryConfig.RegistryId = TEXT("fixture-registry");
	FACPRegistryAgent Registry; Registry.Id = RegistryConfig.RegistryId; Registry.Name = RegistryConfig.AgentName; Registry.Version = TEXT("1.0.0");
	Registry.Distribution.NpxPackage = TEXT("fixture-package@1.0.0"); Registry.Distribution.NpxArgs = {TEXT("acp")};
	TArray<TSharedPtr<FJsonValue>> Rows; TArray<FString> Ids; FString Error;
	auto Prepare = [&](const TArray<FACPRegistryAgent>& Metadata, bool bExists = true)
	{ return NeoStackCustomAgents::BuildApplyRows(Draft, {CustomConfig, RegistryConfig}, {Registry.Id}, Metadata, TEXT("fixture-platform"),
		[bExists](const FString&) { return bExists; }, Rows, Ids, Error); };
	TestFalse(TEXT("Missing one enabled registry agent refuses the whole snapshot"), Prepare({}));
	TestTrue(TEXT("Failed projection publishes no partial rows"), Rows.IsEmpty() && Ids.IsEmpty());
	if (!TestTrue(TEXT("Complete custom and registry snapshot is admitted"), Prepare({Registry}))) return false;
	TestEqual(TEXT("Every expected provider is represented"), Rows.Num(), 2);
	const auto Json = Rows[0]->AsObject();
	const auto& Args = Json->GetArrayField(TEXT("arguments"));
	TestTrue(TEXT("Empty and case-sensitive arguments survive inline projection"), Args.Num() == 2 && Args[0]->AsString().IsEmpty()
		&& Args[1]->AsString().Equals(TEXT("--CASE"), ESearchCase::CaseSensitive));
	Draft.AgentPathOverrides.Add(Registry.Id, TEXT("missing-fixture.exe"));
	TestFalse(TEXT("Active missing executable override cannot silently fall back"), Prepare({Registry}, false));
	TestTrue(TEXT("Failure text contains no environment values"), !Error.Contains(TEXT("fixture-value")) && Rows.IsEmpty());
	Draft.AgentPathOverrides.Reset();
	TestFalse(TEXT("Duplicate provider IDs cannot silently drop an agent"), NeoStackCustomAgents::BuildApplyRows(Draft,
		{CustomConfig, CustomConfig}, {}, {}, TEXT("fixture-platform"), [](const FString&) { return true; }, Rows, Ids, Error));
	TestEqual(TEXT("Reserved custom name uses the same protected launch ID"), NeoStackCustomAgents::CustomProviderId(TEXT("Codex")), FString(TEXT("codex-custom")));
	return true;
}
#endif
