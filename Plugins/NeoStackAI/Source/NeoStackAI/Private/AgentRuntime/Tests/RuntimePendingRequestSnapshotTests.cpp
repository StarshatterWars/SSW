// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "ACPAgentManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimePendingRequestSnapshotTest, "NeoStack.Runtime.PendingRequestSnapshots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimePendingRequestSnapshotTest::RunTest(const FString&)
{
	// Exercise the same cache mutation helpers used by the wire-record handlers,
	// without connecting a provider. The terminal-error case also verifies cleanup
	// ordering through the manager's real resolution and error delegates.
	FRuntimeHostSessionBridge Bridge;
	FRuntimeHostSessionBridge::FBridgeSession A; A.AgentName = TEXT("agent-a");
	FRuntimeHostSessionBridge::FBridgeSession B; B.AgentName = TEXT("agent-b");
	A.LastState = EACPClientState::Prompting;
	B.LastState = EACPClientState::InSession;
	Bridge.Sessions.Add(TEXT("a"), MoveTemp(A)); Bridge.Sessions.Add(TEXT("b"), MoveTemp(B));
	TestFalse(TEXT("Unknown session has no invented runtime state"), Bridge.GetSessionState(TEXT("missing")).IsSet());
	const TOptional<EACPClientState> StateA = Bridge.GetSessionState(TEXT("a"));
	const TOptional<EACPClientState> StateB = Bridge.GetSessionState(TEXT("b"));
	if (!TestTrue(TEXT("Tracked session states are readable"), StateA.IsSet() && StateB.IsSet())) return false;
	TestEqual(TEXT("Reopened pane recovers an active turn without a pending form"), StateA.GetValue(), EACPClientState::Prompting);
	TestEqual(TEXT("Runtime state is isolated per session"), StateB.GetValue(), EACPClientState::InSession);
	FACPPermissionRequest Permission; Permission.RequestId = TEXT("permission-a"); Permission.ToolCall.Title = TEXT("Review this action");
	Bridge.CachePermissionRequest(TEXT("a"), TEXT("agent-a"), Permission);
	const auto Request = MakeShared<FJsonObject>(); Request->SetStringField(TEXT("message"), TEXT("Choose an answer"));
	Bridge.CacheElicitationRequest(TEXT("a"), TEXT("agent-a"), TEXT("form-a"), Request);
	const auto Permissions = Bridge.GetPendingPermissionRequests(TEXT("a"));
	const auto Forms = Bridge.GetPendingElicitationRequests(TEXT("a"));
	TestEqual(TEXT("Late-opening UI receives existing permission"), Permissions.Num(), 1);
	TestEqual(TEXT("Late-opening UI receives existing form"), Forms.Num(), 1);
	if (Permissions.Num() != 1 || Forms.Num() != 1) return false;
	TestEqual(TEXT("Permission payload preserved"), Permissions[0].Request.ToolCall.Title, Permission.ToolCall.Title);
	TestEqual(TEXT("Permission agent preserved"), Permissions[0].AgentName, FString(TEXT("agent-a")));
	TestEqual(TEXT("Form request id preserved"), Forms[0].RequestId, FString(TEXT("form-a")));
	TestEqual(TEXT("Raw form payload preserved"), Forms[0].Request->GetStringField(TEXT("message")), FString(TEXT("Choose an answer")));
	TestEqual(TEXT("Reading snapshots does not resolve permission"), Bridge.FindSessionForPermission(Permission.RequestId), FString(TEXT("a")));
	TestEqual(TEXT("Reading snapshots does not resolve form"), Bridge.FindSessionForElicitation(TEXT("form-a")), FString(TEXT("a")));
	TestFalse(TEXT("Snapshot reads do not connect or respond to a provider"), Bridge.Client.IsValid());
	TestEqual(TEXT("Sibling session sees no permission"), Bridge.GetPendingPermissionRequests(TEXT("b")).Num(), 0);
	TestEqual(TEXT("Sibling session sees no form"), Bridge.GetPendingElicitationRequests(TEXT("b")).Num(), 0);
	Bridge.CachePermissionRequest(TEXT("a"), TEXT("agent-a"), Permission);
	TestEqual(TEXT("Duplicate event replaces snapshot without duplicating request"), Bridge.GetPendingPermissionRequests(TEXT("a")).Num(), 1);
	Bridge.ResolvePermissionRequest(Permission.RequestId); Bridge.ResolveElicitationRequest(TEXT("form-a"));
	TestEqual(TEXT("Resolved permission is not rehydrated"), Bridge.GetPendingPermissionRequests(TEXT("a")).Num(), 0);
	TestEqual(TEXT("Resolved form is not rehydrated"), Bridge.GetPendingElicitationRequests(TEXT("a")).Num(), 0);
	for (int32 Index = 0; Index < 300; ++Index)
	{
		Permission.RequestId = FString::FromInt(Index); Bridge.CachePermissionRequest(TEXT("a"), TEXT("agent-a"), Permission);
	}
	TestEqual(TEXT("Default snapshot remains bounded"), Bridge.GetPendingPermissionRequests(TEXT("a")).Num(), 64);
	TestEqual(TEXT("Oversized request is capped"), Bridge.GetPendingPermissionRequests(TEXT("a"), MAX_int32).Num(), 256);
	TestEqual(TEXT("Zero limit is empty"), Bridge.GetPendingPermissionRequests(TEXT("a"), 0).Num(), 0);
	Bridge.CacheElicitationRequest(TEXT("a"), TEXT("agent-a"), TEXT("form-a2"), Request);
	Bridge.CacheElicitationRequest(TEXT("b"), TEXT("agent-b"), TEXT("form-b"), Request);
	Bridge.DropPendingRequestsForSession(TEXT("a"));
	TestEqual(TEXT("Closing one session drops its permissions"), Bridge.GetPendingPermissionRequests(TEXT("a")).Num(), 0);
	TestEqual(TEXT("Closing one session drops its forms"), Bridge.GetPendingElicitationRequests(TEXT("a")).Num(), 0);
	TestEqual(TEXT("Closing one session preserves sibling request"), Bridge.GetPendingElicitationRequests(TEXT("b")).Num(), 1);
	Permission.RequestId = TEXT("permission-error"); Bridge.CachePermissionRequest(TEXT("a"), TEXT("agent-a"), Permission);
	Bridge.CacheElicitationRequest(TEXT("a"), TEXT("agent-a"), TEXT("form-error"), Request);
	Bridge.Sessions.FindChecked(TEXT("a")).bRuntimeReady = true;
	Bridge.Sessions.FindChecked(TEXT("a")).bToolActive = true;
	int32 PermissionResolved = 0, FormResolved = 0, ErrorEvents = 0;
	auto& Manager = FACPAgentManager::Get();
	const auto PermissionHandle = Manager.OnAgentPermissionResolved.AddLambda([&](const FString& Id, const FString&, const FString& RequestId, const FString&)
	{
		if (Id == TEXT("a") && RequestId == TEXT("permission-error")) ++PermissionResolved;
	});
	const auto FormHandle = Manager.OnAgentElicitationResolved.AddLambda([&](const FString& Id, const FString&, const FString& RequestId)
	{
		if (Id == TEXT("a") && RequestId == TEXT("form-error")) ++FormResolved;
	});
	const auto ErrorHandle = Manager.OnAgentError.AddLambda([&](const FString& Id, const FString&, int32, const FString&)
	{
		if (Id != TEXT("a")) return;
		++ErrorEvents;
		TestTrue(TEXT("Terminal error reaches consumers after stale requests have been retired"), Bridge.GetPendingPermissionRequests(Id).IsEmpty() && Bridge.GetPendingElicitationRequests(Id).IsEmpty());
	});
	auto Record = MakeShared<FJsonObject>(); Record->SetStringField(TEXT("kind"), TEXT("turnError"));
	auto Payload = MakeShared<FJsonObject>(); Payload->SetStringField(TEXT("message"), TEXT("Synthetic terminal error")); Record->SetObjectField(TEXT("payload"), Payload);
	Bridge.HandleSessionEvent(TEXT("a"), Record);
	Manager.OnAgentPermissionResolved.Remove(PermissionHandle); Manager.OnAgentElicitationResolved.Remove(FormHandle); Manager.OnAgentError.Remove(ErrorHandle);
	TestEqual(TEXT("Existing surfaces are told that the permission is gone"), PermissionResolved, 1);
	TestEqual(TEXT("Existing surfaces are told that the form is gone"), FormResolved, 1);
	TestEqual(TEXT("Terminal failure is still reported"), ErrorEvents, 1);
	TestTrue(TEXT("Failed-turn permission routing is removed"), Bridge.FindSessionForPermission(TEXT("permission-error")).IsEmpty());
	TestTrue(TEXT("Failed-turn form routing is removed"), Bridge.FindSessionForElicitation(TEXT("form-error")).IsEmpty());
	TestFalse(TEXT("Tool progress is no longer running after a terminal error"), Bridge.Sessions.FindChecked(TEXT("a")).bToolActive);
	TestEqual(TEXT("Reopening a failed turn does not recover a stale Prompting state"), Bridge.GetSessionState(TEXT("a")).GetValue(), EACPClientState::InSession);
	TestEqual(TEXT("Failure in one session preserves the sibling form"), Bridge.GetPendingElicitationRequests(TEXT("b")).Num(), 1);
	// Tester reports 2026-09-17: a prompt stuck on "Response sent." with dead buttons,
	// and "This agent does not support image attachments" on a chat that accepts them.
	Permission.RequestId = TEXT("permission-late"); Bridge.CachePermissionRequest(TEXT("b"), TEXT("agent-b"), Permission);
	int32 LateResolved = 0, LateFormResolved = 0, Rejected = 0; FString RejectedReason;
	const auto LateHandle = Manager.OnAgentPermissionResolved.AddLambda([&](const FString& Id, const FString&, const FString& RequestId, const FString&)
	{ if (Id == TEXT("b") && RequestId == TEXT("permission-late")) ++LateResolved; });
	const auto LateFormHandle = Manager.OnAgentElicitationResolved.AddLambda([&](const FString& Id, const FString&, const FString& RequestId)
	{ if (Id == TEXT("b") && RequestId == TEXT("form-b")) ++LateFormResolved; });
	const auto RejectedHandle = Bridge.OnInteractionResponseRejected.AddLambda([&](const FString& Id, const FString& RequestId, const FString& Message)
	{ if (Id == TEXT("b") && RequestId == TEXT("permission-late")) { ++Rejected; RejectedReason = Message; } });
	auto MetaRecord = [](const TCHAR* Type, const TCHAR* IdField, const TCHAR* Id, const TCHAR* Error)
	{
		auto Meta = MakeShared<FJsonObject>(); Meta->SetStringField(TEXT("type"), Type); Meta->SetStringField(IdField, Id);
		if (Error) Meta->SetStringField(TEXT("error"), Error);
		auto Out = MakeShared<FJsonObject>(); Out->SetStringField(TEXT("kind"), TEXT("meta")); Out->SetObjectField(TEXT("payload"), Meta); return Out;
	};
	Bridge.HandleSessionEvent(TEXT("b"), MetaRecord(TEXT("permissionInvalidResponse"), TEXT("permissionId"), TEXT("permission-late"), TEXT("missing outcome")));
	TestEqual(TEXT("A refused answer tells the prompt to unlock"), Rejected, 1);
	TestEqual(TEXT("The refusal carries the runtime's reason"), RejectedReason, FString(TEXT("missing outcome")));
	TestEqual(TEXT("A refused answer leaves the request open to answer again"), Bridge.FindSessionForPermission(TEXT("permission-late")), FString(TEXT("b")));
	Bridge.HandleSessionEvent(TEXT("b"), MetaRecord(TEXT("permissionStaleResponse"), TEXT("permissionId"), TEXT("permission-late"), nullptr));
	TestEqual(TEXT("An answer to a request the runtime no longer holds retires its prompt"), LateResolved, 1);
	TestTrue(TEXT("A retired permission is not rehydrated"), Bridge.FindSessionForPermission(TEXT("permission-late")).IsEmpty());
	Bridge.HandleSessionEvent(TEXT("b"), MetaRecord(TEXT("elicitationStaleResponse"), TEXT("elicitationId"), TEXT("form-b"), nullptr));
	TestEqual(TEXT("A stale form answer retires its form"), LateFormResolved, 1);
	TestTrue(TEXT("A retired form is not rehydrated"), Bridge.GetPendingElicitationRequests(TEXT("b")).IsEmpty());
	Manager.OnAgentPermissionResolved.Remove(LateHandle); Manager.OnAgentElicitationResolved.Remove(LateFormHandle); Bridge.OnInteractionResponseRejected.Remove(RejectedHandle);

	auto& Reattached = Bridge.Sessions.FindChecked(TEXT("b"));
	TestFalse(TEXT("Image support starts unknown, which is not a refusal"), Reattached.bImageSupportKnown);
	auto PromptCaps = MakeShared<FJsonObject>(); PromptCaps->SetBoolField(TEXT("image"), true);
	auto AgentCaps = MakeShared<FJsonObject>(); AgentCaps->SetObjectField(TEXT("promptCapabilities"), PromptCaps);
	auto InitResponse = MakeShared<FJsonObject>(); InitResponse->SetObjectField(TEXT("agentCapabilities"), AgentCaps);
	auto InitRecord = MetaRecord(TEXT("acpInitialized"), TEXT("unused"), TEXT(""), nullptr);
	InitRecord->GetObjectField(TEXT("payload"))->SetObjectField(TEXT("response"), InitResponse);
	Bridge.ApplyReplayRecord(TEXT("b"), Reattached, InitRecord);
	TestTrue(TEXT("A reattached chat learns image support from its replayed initialize record"), Reattached.bImageSupportKnown && Reattached.bSupportsImage);
	PromptCaps->SetBoolField(TEXT("image"), false);
	Bridge.HandleSessionEvent(TEXT("b"), InitRecord);
	TestTrue(TEXT("Only a reported false makes images unsupported"), Bridge.Sessions.FindChecked(TEXT("b")).bImageSupportKnown && !Bridge.Sessions.FindChecked(TEXT("b")).bSupportsImage);
	Bridge.Shutdown();
	TestFalse(TEXT("Shutdown removes cached runtime state"), Bridge.GetSessionState(TEXT("a")).IsSet());
	TestTrue(TEXT("Shutdown releases permission payload cache"), Bridge.PendingPermissionRequests.IsEmpty());
	TestTrue(TEXT("Shutdown releases form payload cache"), Bridge.PendingElicitationRequests.IsEmpty());
	return true;
}
#endif
