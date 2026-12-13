// Copyright 2026 Betide Studio. All Rights Reserved.
// Opt-in real native tool acceptance; sends one fixed read-only prompt, never grants permissions.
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
#include "Misc/Paths.h"
#include "MCPServer.h"
#include "NeoStackAIModule.h"
#include "NeoStackSessionMirror.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
TSharedPtr<FJsonObject> ToolReply(const FString& Json)
{
	TSharedPtr<FJsonObject> Result;
	FString Value = Json.TrimStartAndEnd();
	if (Value.StartsWith(TEXT("[return] "))) Value.RightChopInline(9);
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Value), Result); return Result;
}
class FCodexReadOnlyToolAcceptance final : public IAutomationLatentCommand
{
public:
	explicit FCodexReadOnlyToolAcceptance(FAutomationTestBase* InTest) : Test(InTest)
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
		Nonce = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		Script = TEXT("local r,e=guided_check(\"verify_connection\"); if not r then error(e) end; r.acceptance=\"") + Nonce + TEXT("\"; return r");
		Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()); FPaths::NormalizeDirectoryName(Project);
		FPaths::CollapseRelativeDirectories(Project);
		ServerGeneration = FMCPServer::Get().GetToolUseGeneration();
		const auto* Module = FModuleManager::GetModulePtr<FNeoStackAIModule>(TEXT("NeoStackAI"));
		if (!Module || !FGuid::Parse(Module->GetProjectDiscoveryInstanceId(), EditorInstance))
		{ Fail(TEXT("Current editor identity is unavailable.")); return; }
		MessageHandle = FACPAgentManager::Get().OnAgentMessage.AddLambda(
			[this](const FString& Id, const FString& Name, const FACPSessionUpdate& Update)
			{
				if (!Sent || Id != SessionId || Name != Agent) return;
				if (Update.UpdateType != EACPUpdateType::ToolCall && Update.UpdateType != EACPUpdateType::ToolCallUpdate) return;
				if (!Update.ToolArguments.IsEmpty())
				{
					const auto Envelope = ToolReply(Update.ToolArguments); FString Actual, Server, Tool;
					// The real Codex adapter wraps MCP inputs; guardian review is provider
					// status for that exact call, not another requested tool or permission.
					if (Envelope && Update.ToolCallKind == TEXT("think") && Update.ToolName == TEXT("Guardian Review"))
					{
						FString Target, ActionType; const TSharedPtr<FJsonObject>* Action = nullptr;
						if (!ToolId.IsEmpty() && Envelope->TryGetStringField(TEXT("targetItemId"), Target) && Target == ToolId
							&& Envelope->TryGetObjectField(TEXT("action"), Action) && Action && *Action
							&& (*Action)->TryGetStringField(TEXT("type"), ActionType) && ActionType == TEXT("mcpToolCall")
							&& (*Action)->TryGetStringField(TEXT("server"), Server) && Server == TEXT("unreal-editor")
							&& (*Action)->TryGetStringField(TEXT("toolName"), Tool) && Tool == TEXT("execute_script")) return;
					}
					TSharedPtr<FJsonObject> Args = Envelope;
					const TSharedPtr<FJsonObject>* Nested = nullptr;
					if (Envelope && Envelope->Values.Num() == 3
						&& Envelope->TryGetStringField(TEXT("server"), Server) && Server == TEXT("unreal-editor")
						&& Envelope->TryGetStringField(TEXT("tool"), Tool) && Tool == TEXT("execute_script")
						&& Envelope->TryGetObjectField(TEXT("arguments"), Nested) && Nested) Args = *Nested;
					if (Args && Args->Values.Num() == 1 && Args->TryGetStringField(TEXT("script"), Actual) && Actual == Script
						&& (Update.ToolName.EndsWith(TEXT("execute_script")) || (!ToolId.IsEmpty() && Update.ToolCallId == ToolId))) ToolId = Update.ToolCallId;
					else
					{
						TArray<FString> Keys; if (Envelope) for (const auto& Pair : Envelope->Values) Keys.Add(FString(*Pair.Key)); Keys.Sort();
						Failure = FString::Printf(TEXT("Provider tool did not match exact read-only request: name=%s kind=%s status=%s argumentKeys=%s scriptMatches=%s"),
							*Update.ToolName.Left(96), *Update.ToolCallKind.Left(32), *Update.ToolCallStatus.Left(32),
							*FString::Join(Keys, TEXT(",")).Left(192), Actual == Script ? TEXT("true") : TEXT("false")); return;
					}
				}
				if (!ToolId.IsEmpty() && Update.ToolCallId == ToolId && Update.ToolCallStatus == TEXT("completed") && Update.bToolSuccess)
					ToolResultVerified = HasEvidence(Update.ToolResult);
			});
		PermissionHandle = FACPAgentManager::Get().OnAgentPermissionRequest.AddLambda(
			[this](const FString& Id, const FString& Name, const FACPPermissionRequest&)
			{ if (Id == SessionId && Name == Agent) Failure = TEXT("Normal provider consent is required; diagnostic grants no permission."); });
		ObservationHandle = FMCPServer::Get().OnToolUseObserved.AddLambda([this](const FMCPToolUseObservation& O)
		{
			if (!Sent || O.ToolName != TEXT("execute_script") || O.ServerGeneration != ServerGeneration
				|| O.EditorInstanceId != EditorInstance || O.CanonicalProject != Project || O.CompletionSequence == 0) return;
			Test->AddInfo(FString::Printf(TEXT("Candidate editor receipt: transport=%d clientReported=%d client=%s version=%s"),
				static_cast<int32>(O.Context.Transport), O.Context.bClientInfoReported, *O.Context.ClientName.Left(96), *O.Context.ClientVersion.Left(48)));
			if (!O.Context.bClientInfoReported || O.Context.ClientName != TEXT("codex-mcp-client")) return;
			EditorObserved = true;
			Test->AddInfo(FString::Printf(TEXT("Editor tool receipt: project=%s instance=%s generation=%s request=%s completion=%llu client=%s"),
				*Project, *EditorInstance.ToString(), *ServerGeneration.ToString(), *O.RequestId.ToString(), O.CompletionSequence, *O.Context.ClientName));
		});
		const auto Created = ToolReply(FAgentService::Get().CreateSession(Agent));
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
	~FCodexReadOnlyToolAcceptance() { if (!Cleanup()) Test->AddError(TEXT("Diagnostic ended before owned session retirement completed.")); }
	bool Update() override
	{
		if (Finished) return Cleanup();
		auto& Bridge = FRuntimeHostSessionBridge::Get();
		const auto State = Bridge.GetSessionState(SessionId);
		if (Bridge.SessionNeedsAuthentication(SessionId))
		{ Fail(TEXT("Existing authentication is unavailable; no sign-in is performed by this diagnostic.")); return Cleanup(); }
		if (State.IsSet() && (State.GetValue() == EACPClientState::Error || State.GetValue() == EACPClientState::Disconnected))
		{ Fail(TEXT("Managed Codex failed or disconnected before read-only tool verification.")); return Cleanup(); }
		if (FPlatformTime::Seconds() > Deadline)
		{ Fail(TEXT("Timed out waiting for actual Codex tool result and current editor execution evidence.")); return Cleanup(); }
		if (!Failure.IsEmpty()) { Fail(Failure); return Cleanup(); }
		if (!FMCPServer::Get().IsRunning() || FMCPServer::Get().GetToolUseGeneration() != ServerGeneration)
		{ Fail(TEXT("Editor MCP lifetime changed during acceptance.")); return Cleanup(); }
		if (!Sent)
		{
			if (!State.IsSet() || (State.GetValue() != EACPClientState::Ready && State.GetValue() != EACPClientState::InSession)) return false;
			Sent = true;
			const FString Prompt = TEXT("Call only the loaded unreal-editor execute_script MCP tool with this exact Lua script: ") + Script
				+ TEXT(" . Use the existing Unreal connection for ") + Project
				+ TEXT(". Do not use shell commands, modify files, call other tools, or invent results. Report the actual returned checks.");
			const auto Reply = ToolReply(FAgentService::Get().SendPrompt(SessionId, Prompt, FGuid::NewGuid().ToString()));
			bool Accepted = false;
			if (!Reply || !Reply->TryGetBoolField(TEXT("accepted"), Accepted) || !Accepted)
			{ Fail(TEXT("Native service refused the read-only prompt.")); return Cleanup(); }
			Deadline = FPlatformTime::Seconds() + 120.; return false;
		}
		if (!ToolResultVerified || !EditorObserved) return false;
		FNeoStackRemoteSessionStatus Remote;
		if (FNeoStackSessionMirror::Get().GetRemoteSessionStatus(SessionId, Remote) && !Remote.ChatId.IsEmpty())
		{
			FGuid ChatGuid;
			if (!FGuid::ParseExact(Remote.ChatId, EGuidFormats::DigitsWithHyphens, ChatGuid)
				|| (ChatGuid.B & 0x0000f000u) != 0x00004000u || (ChatGuid.C & 0xc0000000u) != 0x80000000u)
			{ Fail(TEXT("New cloud mirror ID does not satisfy the gateway UUID contract.")); return Cleanup(); }
		}
		Test->AddInfo(TEXT("Codex session executed the read-only tool and the editor observed the call."));
		Finished = true; return Cleanup();
	}
private:
	bool HasEvidence(const FString& Raw) const
	{
		if (Raw.Len() > 65536) return false;
		const auto Object = ToolReply(Raw);
		if (!Object) return false;
		TFunction<bool(const TSharedPtr<FJsonObject>&, int32)> Check = [&](const TSharedPtr<FJsonObject>& O, int32 Depth)
		{
			if (!O || Depth > 6) return false;
			FString Token, Version; bool Help = false, Read = false;
			if (O->TryGetStringField(TEXT("acceptance"), Token) && Token == Nonce
				&& O->TryGetStringField(TEXT("lua_version"), Version) && !Version.IsEmpty()
				&& O->TryGetBoolField(TEXT("help_available"), Help) && Help
				&& O->TryGetBoolField(TEXT("asset_read_available"), Read) && Read) return true;
			for (const auto& Pair : O->Values)
			{
				const auto& V = Pair.Value; if (!V) continue;
				if (V->Type == EJson::Object && Check(V->AsObject(), Depth + 1)) return true;
				if (V->Type == EJson::String && Check(ToolReply(V->AsString()), Depth + 1)) return true;
				if (V->Type == EJson::Array) for (const auto& Item : V->AsArray())
					if (Item && Item->Type == EJson::Object && Check(Item->AsObject(), Depth + 1)) return true;
			}
			return false;
		};
		return Check(Object, 0);
	}
	void Fail(const FString& Message) { Test->AddError(Message); Finished = true; Cleanup(); }
	bool Cleanup()
	{
		if (!Cleaned)
		{
			Cleaned = true;
			FACPAgentManager::Get().OnAgentMessage.Remove(MessageHandle);
			FACPAgentManager::Get().OnAgentPermissionRequest.Remove(PermissionHandle);
			FMCPServer::Get().OnToolUseObserved.Remove(ObservationHandle);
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
	FDelegateHandle MessageHandle, PermissionHandle, ObservationHandle;
	FString Nonce, Script, Project, ToolId, Failure;
	FGuid ServerGeneration, EditorInstance;
	bool Sent = false, ToolResultVerified = false, EditorObserved = false;
	double Deadline = 0;
	bool AddedAgent = false, Finished = false, Cleaned = false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCodexReadOnlyToolRuntimeAcceptanceTest, "NeoStack.Diagnostics.Codex.ReadOnlyToolAcceptance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCodexReadOnlyToolRuntimeAcceptanceTest::RunTest(const FString&)
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("NSCodexReadOnlyToolAcceptance")))
	{ AddError(TEXT("Requires explicit -NSCodexReadOnlyToolAcceptance and an already authenticated managed Codex installation.")); return false; }
	if (!FAgentService::Get().IsInitialized() || !FMCPServer::Get().IsRunning())
	{ AddError(TEXT("The real editor agent service is not initialized.")); return false; }
	if (FACPSessionManager::Get().GetActiveSessionCount() != 0)
	{ AddError(TEXT("Use an isolated editor with no open chats for this managed Codex acceptance.")); return false; }
	ADD_LATENT_AUTOMATION_COMMAND(FCodexReadOnlyToolAcceptance(this)); return true;
}
#endif
