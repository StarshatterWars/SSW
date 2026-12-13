// Copyright 2026 Betide Studio. All Rights Reserved.
// Opt-in real managed adapter acceptance. No prompt or authentication RPC.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentService.h"
#include "ACPAgentManager.h"
#include "ACPSettings.h"
#include "ACPSessionManager.h"
#include "AgentRuntime/Tests/OwnedDiagnosticSessionRetirement.h"
#include "AgentRuntime/RegistryAgentSetup.h"
#include "AgentRuntime/AgentRuntimeService.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
TSharedPtr<FJsonObject> FastReply(const FString& Json)
{
	TSharedPtr<FJsonObject> Result;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Result); return Result;
}
class FCodexFastModeAcceptance final : public IAutomationLatentCommand
{
public:
	explicit FCodexFastModeAcceptance(FAutomationTestBase* InTest) : Test(InTest)
	{
		auto* Settings = UACPSettings::Get();
		PriorSelection = Settings->LastUsedAgentName; PriorAgents = Settings->InstalledAgentIds;
		ExpectedAgents = PriorAgents; ExpectedAgents.AddUnique(TEXT("codex-acp"));
		AddedAgent = !PriorAgents.Contains(TEXT("codex-acp"));
		FString Error;
		if (AddedAgent && !NeoStackAgentSetup::SetRegistryAgentEnabled(TEXT("codex-acp"), true, Error))
		{ Fail(TEXT("Managed Codex setup failed: ") + Error); return; }
		for (const auto& Config : FACPAgentManager::Get().GetAllAgentConfigs())
			if (Config.RegistryId == TEXT("codex-acp") && Config.Status == EACPAgentStatus::Available)
			{ Agent = Config.AgentName; break; }
		if (Agent.IsEmpty()) { Fail(TEXT("No enabled managed Codex configuration is available.")); return; }
		OptionsHandle = FAgentService::Get().OnConfigOptionsAvailable.AddLambda([this](const FString& Id, const FString&, const FString&)
		{ if (Id == SessionId) ++OptionsRevision; });
		const auto Created = FastReply(FAgentService::Get().CreateSession(Agent));
		if (!Created || !Created->TryGetStringField(TEXT("sessionId"), SessionId) || SessionId.IsEmpty())
		{ Fail(TEXT("The actual agent service did not create an owned session.")); return; }
		Test->AddInfo(TEXT("Owned managed Codex session: ") + SessionId);
		// CreateSession records last-used selection. Restore only that owned change.
		if (Settings->LastUsedAgentName == Agent && PriorSelection != Agent)
		{
			Settings->LastUsedAgentName = PriorSelection;
			if (!Settings->SavePreferencesChecked(Error)) { Fail(TEXT("Last-used selection restoration failed: ") + Error); return; }
		}
		Deadline = FPlatformTime::Seconds() + 180.;
	}
	~FCodexFastModeAcceptance() { if (!Cleanup()) Test->AddError(TEXT("Diagnostic ended before owned session retirement completed.")); }
	bool Update() override
	{
		if (Finished) return Cleanup();
		auto& Bridge = FRuntimeHostSessionBridge::Get();
		const auto State = Bridge.GetSessionState(SessionId);
		if (Bridge.SessionNeedsAuthentication(SessionId))
		{ Fail(TEXT("Existing authentication is unavailable; no sign-in is performed by this diagnostic.")); return Cleanup(); }
		if (State.IsSet() && (State.GetValue() == EACPClientState::Error || State.GetValue() == EACPClientState::Disconnected))
		{ Fail(TEXT("Managed Codex failed or disconnected before fast-mode verification.")); return Cleanup(); }
		if (FPlatformTime::Seconds() > Deadline)
		{ Fail(TEXT("Timed out waiting for actual Codex boolean fast-mode advertisement/readback.")); return Cleanup(); }
		bool CurrentValue = false, Found = false;
		for (const auto& Item : Bridge.GetConfigOptions(SessionId))
		{
			if (!Item || Item->Type != EJson::Object) continue;
			const auto Option = Item->AsObject(); FString Id, Type;
			if (Option->TryGetStringField(TEXT("id"), Id) && Id == TEXT("fast-mode"))
			{
				if (!Option->TryGetStringField(TEXT("type"), Type) || Type != TEXT("boolean")
					|| !Option->HasTypedField<EJson::Boolean>(TEXT("currentValue")) || !Option->TryGetBoolField(TEXT("currentValue"), CurrentValue))
				{ Fail(TEXT("The real adapter advertised fast-mode with an unsupported scalar shape.")); return Cleanup(); }
				Found = true; break;
			}
		}
		if (!Found) return false;
		if (Stage == 0)
		{
			if (!State.IsSet() || (State.GetValue() != EACPClientState::Ready && State.GetValue() != EACPClientState::InSession)) return false;
			Send(true); return Finished ? Cleanup() : false;
		}
		if (OptionsRevision <= BeforeSendRevision || CurrentValue != (Stage == 1)) return false;
		Test->AddInfo(Stage == 1 ? TEXT("Actual fast-mode boolean readback: true") : TEXT("Actual fast-mode boolean readback: false"));
		if (Stage == 1) { Send(false); return Finished ? Cleanup() : false; }
		Test->TestEqual(TEXT("Two real service config requests completed with later provider readback"), Stage, 2);
		Finished = true; return Cleanup();
	}
private:
	void Send(bool Value)
	{
		BeforeSendRevision = OptionsRevision;
		const auto Result = FastReply(FAgentService::Get().SetSessionConfigOption(SessionId, TEXT("fast-mode"), Value ? TEXT("true") : TEXT("false")));
		bool Accepted = false;
		if (!Result || !Result->TryGetBoolField(TEXT("accepted"), Accepted) || !Accepted)
		{ Fail(TEXT("The service did not admit the real boolean config request.")); return; }
		Stage = Value ? 1 : 2; Deadline = FPlatformTime::Seconds() + 30.;
	}
	void Fail(const FString& Message) { Test->AddError(Message); Finished = true; Cleanup(); }
	bool Cleanup()
	{
		if (!Cleaned)
		{
			Cleaned = true;
			FAgentService::Get().OnConfigOptionsAvailable.Remove(OptionsHandle);
			if (!SessionId.IsEmpty()) FNeoStackAgentRuntimeService::Get().CloseSession(SessionId);
			Retirement.Begin(SessionId);
		}
		if (!Retirement.Poll(*Test)) return false;
		if (Restored) return true;
		Restored = true;
		auto* Settings = UACPSettings::Get(); FString Error;
		if (!Agent.IsEmpty() && Settings->LastUsedAgentName == Agent && PriorSelection != Agent)
		{
			Settings->LastUsedAgentName = PriorSelection;
			if (!Settings->SavePreferencesChecked(Error)) Test->AddError(TEXT("Failed restoring owned last-used selection: ") + Error);
		}
		if (AddedAgent && !Retirement.Succeeded())
		{ Test->AddError(TEXT("Temporary agent remains enabled because owned session retirement failed.")); return true; }
		if (AddedAgent)
		{
			if (Settings->InstalledAgentIds == ExpectedAgents)
			{
				if (!NeoStackAgentSetup::SetRegistryAgentEnabled(TEXT("codex-acp"), false, Error))
					Test->AddError(TEXT("Failed restoring temporary managed Codex selection: ") + Error);
			}
			else if (Settings->InstalledAgentIds != PriorAgents)
				Test->AddError(TEXT("Agent selection changed concurrently; diagnostic did not overwrite it."));
		}
		return true;
	}
	NeoStackDiagnostic::FSessionRetirement Retirement;
	bool Restored = false;
	FAutomationTestBase* Test;
	FString SessionId, Agent, PriorSelection;
	TArray<FString> PriorAgents, ExpectedAgents;
	FDelegateHandle OptionsHandle;
	uint64 OptionsRevision = 0, BeforeSendRevision = 0;
	double Deadline = 0;
	int32 Stage = 0;
	bool AddedAgent = false, Finished = false, Cleaned = false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCodexFastModeRuntimeAcceptanceTest, "NeoStack.Diagnostics.Codex.FastModeAcceptance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCodexFastModeRuntimeAcceptanceTest::RunTest(const FString&)
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("NSCodexFastModeAcceptance")))
	{ AddError(TEXT("Requires explicit -NSCodexFastModeAcceptance and an already authenticated managed Codex installation.")); return false; }
	if (!FAgentService::Get().IsInitialized())
	{ AddError(TEXT("The real editor agent service is not initialized.")); return false; }
	if (FACPSessionManager::Get().GetActiveSessionCount() != 0)
	{ AddError(TEXT("Use an isolated editor with no open chats for this managed Codex acceptance.")); return false; }
	ADD_LATENT_AUTOMATION_COMMAND(FCodexFastModeAcceptance(this)); return true;
}
#endif
