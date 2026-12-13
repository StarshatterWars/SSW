// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "ACPAgentManager.h"
#include "HAL/PlatformProcess.h"
#include "AgentRuntime/Tests/RuntimeHostWriterTestSupport.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRuntimePlanGoalTest, "NeoStack.NativeChat.PlanGoal.RuntimeAcknowledgement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRuntimePlanGoalTest::RunTest(const FString&)
{
	using FBridge = FRuntimeHostSessionBridge;
	using EControl = FBridge::EGoalControlState;
	FBridge Bridge;
	Bridge.Client = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
	const auto Client = Bridge.Client;
	void* ReadPipe = nullptr;
	if (!TestTrue(TEXT("Isolated transport pipe"), (FRuntimeHostWriter::CreateInputPipe(ReadPipe, Client->StdinWritePipe) && Client->StartWriter()))) return false;
	Client->State = FRuntimeHostClient::EState::Ready;
	const FString Target = TEXT("native-plan-goal-isolated-a"), Sibling = TEXT("native-plan-goal-isolated-b");
	auto AddSession = [&](const FString& Id, const TCHAR* Agent)
	{
		auto& Session = Bridge.Sessions.Add(Id); Session.AgentName = Agent;
		Session.bRuntimeReady = true; Session.LastState = EACPClientState::InSession;
	};
	AddSession(Target, TEXT("codex")); AddSession(Sibling, TEXT("claude-code"));
	int32 Changes = 0;
	Bridge.OnPlanGoalChanged.AddLambda([&](const FString&) { ++Changes; });
	auto Goal = [](const TCHAR* Method, const TCHAR* Status = TEXT("active"), const TCHAR* Objective = TEXT("Complete the fixture"))
	{
		auto Value = MakeShared<FJsonObject>(); Value->SetStringField(TEXT("objective"), Objective);
		Value->SetStringField(TEXT("status"), Status); Value->SetStringField(TEXT("controlMethod"), Method);
		Value->SetNumberField(TEXT("createdAt"), 100); Value->SetNumberField(TEXT("timeUsedSeconds"), 12);
		Value->SetNumberField(TEXT("tokenBudget"), 5000); return Value;
	};
	auto GoalEvent = [&](const FString& Id, TSharedPtr<FJsonObject> Value)
	{
		auto Meta = MakeShared<FJsonObject>(); Meta->SetStringField(TEXT("type"), TEXT("claudeGoalRawUpdate"));
		if (Value) Meta->SetObjectField(TEXT("goal"), Value); else Meta->SetField(TEXT("goal"), MakeShared<FJsonValueNull>());
		auto Record = MakeShared<FJsonObject>(); Record->SetStringField(TEXT("kind"), TEXT("meta")); Record->SetObjectField(TEXT("payload"), Meta);
		Bridge.HandleSessionEvent(Id, Record);
	};
	auto RequestId = [&]()
	{
		TSharedPtr<FJsonObject> Request;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe)), Request);
		return Request ? Request->GetStringField(TEXT("requestId")) : FString();
	};
	auto Reply = [&](const FString& Id, bool Ok, TSharedRef<FJsonObject> Payload)
	{
		auto Frame = MakeShared<FJsonObject>(); Frame->SetStringField(TEXT("t"), TEXT("response"));
		Frame->SetStringField(TEXT("requestId"), Id); Frame->SetBoolField(TEXT("ok"), Ok);
		Frame->SetObjectField(Ok ? TEXT("result") : TEXT("error"), Payload); Client->HandleFrameOnGameThread(Frame);
	};
	const auto Codex = Goal(TEXT("_codex/session/goal_control"));
	GoalEvent(Target, Codex); GoalEvent(Sibling, Goal(TEXT("_session/goal")));
	const auto* Cached = Bridge.FindSessionPlanGoal(Target);
	TestTrue(TEXT("Initial cache has authoritative objective and optional budget"), Cached && Cached->bHasGoal && Cached->TokenBudget == TOptional<double>(5000));
	TestNull(TEXT("Absent session never inherits another goal"), Bridge.FindSessionPlanGoal(TEXT("missing")));
	TestFalse(TEXT("Claude has no pause route"), Bridge.SendGoalControl(Sibling, TEXT("pause")));
	TestFalse(TEXT("Unsupported generic actions are rejected"), Bridge.SendGoalControl(Target, TEXT("resume")));
	TestTrue(TEXT("Rejected actions send no model prompt or wire request"), NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe).IsEmpty());
	TestFalse(TEXT("Idle cache needs no ticker"), Bridge.GoalControlTicker.IsValid());
	TestTrue(TEXT("Supported pause sends through real runtime client"), Bridge.SendGoalControl(Target, TEXT("pause")));
	const FString PauseId = RequestId(); TestFalse(TEXT("Wire request has correlation ID"), PauseId.IsEmpty());
	TestTrue(TEXT("Sending is pending"), Bridge.FindSessionPlanGoal(Target)->ControlState == EControl::Sending);
	TestFalse(TEXT("A pending action cannot be duplicated"), Bridge.SendGoalControl(Target, TEXT("clear")));
	auto Enqueued = MakeShared<FJsonObject>(); Enqueued->SetBoolField(TEXT("enqueued"), true);
	Reply(PauseId, true, Enqueued);
	TestTrue(TEXT("Hostd enqueue is not goal confirmation"), Bridge.FindSessionPlanGoal(Target)->ControlState == EControl::WaitingForAgent);
	TestEqual(TEXT("Queued request does not change reported status"), Bridge.FindSessionPlanGoal(Target)->Status, FString(TEXT("active")));
	GoalEvent(Sibling, nullptr);
	TestTrue(TEXT("Sibling clear cannot confirm target request"), Bridge.FindSessionPlanGoal(Target)->IsControlPending());
	GoalEvent(Target, Goal(TEXT("_codex/session/goal_control"), TEXT("paused")));
	TestTrue(TEXT("Matching authoritative paused state confirms"), Bridge.FindSessionPlanGoal(Target)->ControlState == EControl::Confirmed);
	TestFalse(TEXT("Confirmation releases timeout ticker"), Bridge.GoalControlTicker.IsValid());
	TestFalse(TEXT("Already paused goal cannot be paused again"), Bridge.SendGoalControl(Target, TEXT("pause")));
	TestTrue(TEXT("Clear is available for paused Codex goal"), Bridge.SendGoalControl(Target, TEXT("clear"))); const FString ClearId = RequestId();
	GoalEvent(Target, nullptr); // Goal update may race ahead of the hostd acknowledgement.
	Reply(ClearId, true, Enqueued);
	TestTrue(TEXT("Late enqueue reply cannot undo actual clear"), Bridge.FindSessionPlanGoal(Target)->ControlState == EControl::Confirmed);
	TestFalse(TEXT("Explicit null cleared cached goal"), Bridge.FindSessionPlanGoal(Target)->bHasGoal);
	GoalEvent(Target, Codex);
	TestTrue(TEXT("A new goal clears stale confirmed feedback"), Bridge.FindSessionPlanGoal(Target)->ControlState == EControl::Idle);
	Bridge.SendGoalControl(Target, TEXT("pause")); const FString FailId = RequestId();
	auto Failure = MakeShared<FJsonObject>(); Failure->SetStringField(TEXT("message"), TEXT("Agent disconnected"));
	Reply(FailId, false, Failure);
	TestTrue(TEXT("Transport failure is visible"), Bridge.FindSessionPlanGoal(Target)->ControlState == EControl::Failed);
	TestTrue(TEXT("Failure preserves authoritative goal"), Bridge.FindSessionPlanGoal(Target)->bHasGoal);
	Bridge.SendGoalControl(Target, TEXT("clear")); const FString MalformedId = RequestId(); Reply(MalformedId, true, MakeShared<FJsonObject>());
	TestTrue(TEXT("Malformed acknowledgement cannot pretend queued"), Bridge.FindSessionPlanGoal(Target)->ControlState == EControl::Failed);
	Bridge.SendGoalControl(Target, TEXT("pause")); const FString RejectedId = RequestId(); Reply(RejectedId, true, Enqueued);
	auto Rejected = MakeShared<FJsonObject>(); Rejected->SetStringField(TEXT("type"), TEXT("goalControlRejected"));
	Rejected->SetStringField(TEXT("action"), TEXT("pause")); Rejected->SetStringField(TEXT("message"), TEXT("not supported now"));
	auto RejectedRecord = MakeShared<FJsonObject>(); RejectedRecord->SetStringField(TEXT("kind"), TEXT("meta")); RejectedRecord->SetObjectField(TEXT("payload"), Rejected);
	Bridge.HandleSessionEvent(Target, RejectedRecord);
	TestTrue(TEXT("Adapter rejection ends waiting without changing goal"), Bridge.FindSessionPlanGoal(Target)->ControlState == EControl::Failed && Bridge.FindSessionPlanGoal(Target)->Status == TEXT("active"));
	Bridge.SendGoalControl(Target, TEXT("pause")); const FString ReplacedId = RequestId();
	GoalEvent(Target, Goal(TEXT("_codex/session/goal_control"), TEXT("paused"), TEXT("Different objective")));
	Reply(ReplacedId, true, Enqueued);
	TestTrue(TEXT("A different paused goal cannot confirm the old objective"), Bridge.FindSessionPlanGoal(Target)->ControlState == EControl::Failed);
	GoalEvent(Target, Codex);
	Bridge.SendGoalControl(Target, TEXT("pause")); const FString OldId = RequestId();
	const FGuid OldLifetime = Bridge.Sessions.FindChecked(Target).PlanGoalLifetime;
	Bridge.CloseSession(Target);
	TArray<FString> AdministrativeFrames;
	NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe).ParseIntoArrayLines(AdministrativeFrames);
	for (const FString& Line : AdministrativeFrames)
	{
		TSharedPtr<FJsonObject> Request;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Line), Request) || !Request) continue;
		const FString Method = Request->GetStringField(TEXT("method")), Id = Request->GetStringField(TEXT("requestId"));
		if (Method == TEXT("session.close")) Reply(Id, true, MakeShared<FJsonObject>());
		else if (Method == TEXT("session.list"))
		{
			// This fixture tests close/goal ownership, not the legacy singleton-
			// bound catalog callback. Drop only this isolated unused list request
			// so it cannot publish a fake catalog or fail at fixture shutdown.
			Client->PendingRequests.Remove(Id);
		}
	}
	TestNull(TEXT("Close discards cache"), Bridge.FindSessionPlanGoal(Target));
	TestFalse(TEXT("Close removes pending ticker"), Bridge.GoalControlTicker.IsValid());
	AddSession(Target, TEXT("codex")); GoalEvent(Target, Codex);
	TestTrue(TEXT("Reopened identity has new lifetime even if session ID matches"), Bridge.Sessions.FindChecked(Target).PlanGoalLifetime != OldLifetime);
	Bridge.SendGoalControl(Target, TEXT("pause")); const FString NewId = RequestId();
	Reply(OldId, false, Failure);
	TestTrue(TEXT("Late old-lifetime failure cannot label reopened chat"), Bridge.FindSessionPlanGoal(Target)->ControlState == EControl::Sending);
	Reply(NewId, true, Enqueued);
	Bridge.Sessions.FindChecked(Target).GoalControlDeadline = 0;
	// Directly exercise the production timeout function without retaining its
	// registered raw callback beyond this local fixture's lifetime.
	FTSTicker::GetCoreTicker().RemoveTicker(Bridge.GoalControlTicker);
	TestFalse(TEXT("Finite wait stops after deadline"), Bridge.TickGoalControls(0));
	TestTrue(TEXT("Timeout reports uncertainty, keeps actual goal"), Bridge.FindSessionPlanGoal(Target)->ControlState == EControl::Failed && Bridge.FindSessionPlanGoal(Target)->bHasGoal);
	TestFalse(TEXT("Expired ticker handle is released"), Bridge.GoalControlTicker.IsValid());
	Bridge.Sessions.FindChecked(Target).bReplaying = true;
	auto ReplayRaw = MakeShared<FJsonObject>(), ReplayMeta = MakeShared<FJsonObject>(), ReplayCodex = MakeShared<FJsonObject>();
	ReplayRaw->SetStringField(TEXT("sessionUpdate"), TEXT("session_info_update"));
	ReplayCodex->SetObjectField(TEXT("goal"), Goal(TEXT("_codex/session/goal_control"), TEXT("active"), TEXT("Restored Codex goal")));
	ReplayMeta->SetObjectField(TEXT("codex"), ReplayCodex); ReplayRaw->SetObjectField(TEXT("_meta"), ReplayMeta);
	auto ReplayPayload = MakeShared<FJsonObject>(); ReplayPayload->SetStringField(TEXT("sessionId"), Target); ReplayPayload->SetObjectField(TEXT("update"), ReplayRaw);
	Bridge.HandleUpdateRecord(Target, Bridge.Sessions.FindChecked(Target), ReplayPayload);
	TestEqual(TEXT("Real Codex update parsing hydrates its goal during replay"), Bridge.FindSessionPlanGoal(Target)->Objective, FString(TEXT("Restored Codex goal")));
	TestTrue(TEXT("Replayed Codex state is marked historical"), Bridge.FindSessionPlanGoal(Target)->bGoalFromHistory);
	TestFalse(TEXT("Historical replay never sends goal controls"), Bridge.SendGoalControl(Target, TEXT("clear")));
	TestTrue(TEXT("Goal replay cannot inject a hidden control request"), NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe).IsEmpty());
	auto PlanRaw = MakeShared<FJsonObject>(), PlanEntry = MakeShared<FJsonObject>();
	PlanRaw->SetStringField(TEXT("sessionUpdate"), TEXT("plan")); PlanEntry->SetStringField(TEXT("content"), TEXT("A restored pending step"));
	PlanEntry->SetStringField(TEXT("status"), TEXT("pending")); PlanRaw->SetArrayField(TEXT("entries"), {MakeShared<FJsonValueObject>(PlanEntry)});
	ReplayPayload->SetObjectField(TEXT("update"), PlanRaw);
	Bridge.HandleUpdateRecord(Target, Bridge.Sessions.FindChecked(Target), ReplayPayload);
	TestTrue(TEXT("The real replay parser populates the native plan cache"), Bridge.FindSessionPlanGoal(Target)->Plan.Entries.Num() == 1
		&& Bridge.FindSessionPlanGoal(Target)->Plan.Entries[0].Content == TEXT("A restored pending step"));
	auto ClaudeHistoryPayload = MakeShared<FJsonObject>(); ClaudeHistoryPayload->SetStringField(TEXT("type"), TEXT("claudeGoalRawUpdate"));
	auto ClaudeHistoryRecord = MakeShared<FJsonObject>(); ClaudeHistoryRecord->SetStringField(TEXT("kind"), TEXT("meta"));
	ClaudeHistoryRecord->SetObjectField(TEXT("payload"), ClaudeHistoryPayload);
	ClaudeHistoryPayload->SetObjectField(TEXT("goal"), Goal(TEXT("_session/goal"), TEXT("active"), TEXT("Saved Claude goal")));
	Bridge.ApplyReplayRecord(Target, Bridge.Sessions.FindChecked(Target), ClaudeHistoryRecord);
	TestTrue(TEXT("Claude goal meta rehydrates without raising requests"), Bridge.FindSessionPlanGoal(Target)->bGoalFromHistory
		&& Bridge.FindSessionPlanGoal(Target)->Objective == TEXT("Saved Claude goal"));
	ClaudeHistoryPayload->SetStringField(TEXT("goal"), TEXT("invalid"));
	Bridge.ApplyReplayRecord(Target, Bridge.Sessions.FindChecked(Target), ClaudeHistoryRecord);
	TestEqual(TEXT("Malformed replay metadata retains last valid goal"), Bridge.FindSessionPlanGoal(Target)->Objective, FString(TEXT("Saved Claude goal")));
	ClaudeHistoryPayload->RemoveField(TEXT("goal")); Bridge.ApplyReplayRecord(Target, Bridge.Sessions.FindChecked(Target), ClaudeHistoryRecord);
	TestTrue(TEXT("Missing replay goal is not a clear"), Bridge.FindSessionPlanGoal(Target)->bHasGoal);
	ClaudeHistoryPayload->SetField(TEXT("goal"), MakeShared<FJsonValueNull>());
	Bridge.ApplyReplayRecord(Target, Bridge.Sessions.FindChecked(Target), ClaudeHistoryRecord);
	TestFalse(TEXT("Explicit null in replay clears the historical goal"), Bridge.FindSessionPlanGoal(Target)->bHasGoal);
	ClaudeHistoryPayload->SetObjectField(TEXT("goal"), Codex);
	Bridge.ApplyReplayRecord(Target, Bridge.Sessions.FindChecked(Target), ClaudeHistoryRecord);
	Bridge.Sessions.FindChecked(Target).bReplaying = false;
	TestFalse(TEXT("Finishing replay alone cannot enable stale controls"), Bridge.SendGoalControl(Target, TEXT("clear")));
	GoalEvent(Target, Codex);
	TestFalse(TEXT("A fresh live goal clears historical provenance"), Bridge.FindSessionPlanGoal(Target)->bGoalFromHistory);
	TestTrue(TEXT("Supported fresh live goal regains controls"), Bridge.IsGoalControlSupported(TEXT("codex"), *Bridge.FindSessionPlanGoal(Target), TEXT("clear")));
	GoalEvent(Target, Goal(TEXT("_claude/goal/command")));
	TestFalse(TEXT("Legacy hidden-prompt controls remain display-only"), Bridge.SendGoalControl(Target, TEXT("clear")));
	GoalEvent(Target, Codex);
	const auto Malformed = MakeShared<FJsonObject>(); Malformed->SetStringField(TEXT("status"), TEXT("paused"));
	GoalEvent(Target, Malformed);
	TestEqual(TEXT("Malformed goal cannot overwrite last valid objective"), Bridge.FindSessionPlanGoal(Target)->Objective, FString(TEXT("Complete the fixture")));
	auto Raw = MakeShared<FJsonObject>(), Meta = MakeShared<FJsonObject>(), CodexMeta = MakeShared<FJsonObject>();
	Meta->SetObjectField(TEXT("codex"), CodexMeta); Raw->SetObjectField(TEXT("_meta"), Meta);
	CodexMeta->SetStringField(TEXT("goal"), TEXT("invalid")); TSharedPtr<FJsonObject> Parsed;
	TestFalse(TEXT("Malformed Codex goal is not interpreted as clear"), Bridge.ExtractCodexGoal(Raw, Parsed));
	CodexMeta->SetField(TEXT("goal"), MakeShared<FJsonValueNull>());
	TestTrue(TEXT("Explicit Codex null is accepted"), Bridge.ExtractCodexGoal(Raw, Parsed) && !Parsed);
	FACPPlan LargePlan;
	for (int32 I = 0; I < 300; ++I) { auto& Entry = LargePlan.Entries.AddDefaulted_GetRef(); Entry.Content = FString::ChrN(3000, TEXT('x')); }
	Bridge.CachePlan(Target, Bridge.Sessions.FindChecked(Target), LargePlan);
	TestEqual(TEXT("Plan cache bounds item count"), Bridge.FindSessionPlanGoal(Target)->Plan.Entries.Num(), FBridge::FPlanGoalState::MaxPlanEntries);
	TestEqual(TEXT("Plan cache bounds source text"), Bridge.FindSessionPlanGoal(Target)->Plan.Entries[0].Content.Len(), FBridge::FPlanGoalState::MaxPlanText);
	TestTrue(TEXT("Truncation remains explicit"), Bridge.FindSessionPlanGoal(Target)->bPlanTruncated);
	GoalEvent(Sibling, Goal(TEXT("_session/goal")));
	TestTrue(TEXT("Claude clear route is supported without prompts"), Bridge.SendGoalControl(Sibling, TEXT("clear"))); RequestId();
	TestTrue(TEXT("New work restarts finite ticker"), Bridge.GoalControlTicker.IsValid());
	Bridge.FailAllSessions(TEXT("fixture disconnect"));
	TestNull(TEXT("Disconnect clears selected caches"), Bridge.FindSessionPlanGoal(Sibling));
	TestFalse(TEXT("Disconnect cancels pending goal ticker"), Bridge.GoalControlTicker.IsValid());
	// Actual multicast callbacks may replace a selected session synchronously.
	// Use the isolated map only; no application chat or provider is created.
	AddSession(Target, TEXT("codex"));
	auto& Manager = FACPAgentManager::Get();
	auto ReplaceTarget = [&]
	{
		Bridge.Sessions.Remove(Target);
		AddSession(Target, TEXT("codex"));
	};
	auto CodexPayload = MakeShared<FJsonObject>(); CodexPayload->SetStringField(TEXT("sessionId"), Target);
	ReplayCodex->SetObjectField(TEXT("goal"), Codex); CodexPayload->SetObjectField(TEXT("update"), ReplayRaw);
	auto CodexRecord = MakeShared<FJsonObject>(); CodexRecord->SetStringField(TEXT("kind"), TEXT("update")); CodexRecord->SetObjectField(TEXT("payload"), CodexPayload);
	const FGuid BeforeRaw = Bridge.Sessions.FindChecked(Target).PlanGoalLifetime;
	const auto RawListener = Manager.OnAgentRawSessionUpdate.AddLambda([&](const FString& Id, const FString&, const TSharedRef<FJsonObject>&)
	{
		if (Id == Target) ReplaceTarget();
	});
	Bridge.HandleSessionEvent(Target, CodexRecord);
	Manager.OnAgentRawSessionUpdate.Remove(RawListener);
	TestTrue(TEXT("Raw update listener replaced the same ID with a new lifetime"), Bridge.Sessions.FindChecked(Target).PlanGoalLifetime != BeforeRaw);
	TestFalse(TEXT("Old raw frame cannot populate the replacement session's goal"), Bridge.FindSessionPlanGoal(Target)->bHasGoal);
	int32 LegacyGoalEvents = 0, Replacements = 0;
	const auto LegacyListener = Manager.OnAgentGoalChanged.AddLambda([&](const FString& Id, const FString&, const TSharedPtr<FJsonObject>&)
	{ if (Id == Target) ++LegacyGoalEvents; });
	const auto NativeListener = Bridge.OnPlanGoalChanged.AddLambda([&](const FString& Id)
	{
		if (Id == Target) { ++Replacements; ReplaceTarget(); }
	});
	GoalEvent(Target, Goal(TEXT("_session/goal")));
	TestEqual(TEXT("Claude native callback replaced the original session"), Replacements, 1);
	TestEqual(TEXT("Claude secondary legacy event cannot leak into reopened identity"), LegacyGoalEvents, 0);
	TestFalse(TEXT("Claude reentrant replacement keeps an empty current cache"), Bridge.FindSessionPlanGoal(Target)->bHasGoal);
	Bridge.HandleUpdateRecord(Target, Bridge.Sessions.FindChecked(Target), CodexPayload);
	TestEqual(TEXT("Codex native callback replaced the original session"), Replacements, 2);
	TestEqual(TEXT("Codex secondary legacy event cannot leak into reopened identity"), LegacyGoalEvents, 0);
	TestFalse(TEXT("Codex reentrant replacement keeps an empty current cache"), Bridge.FindSessionPlanGoal(Target)->bHasGoal);
	Bridge.OnPlanGoalChanged.Remove(NativeListener);
	Bridge.HandleUpdateRecord(Target, Bridge.Sessions.FindChecked(Target), CodexPayload);
	TestEqual(TEXT("An unchanged lifetime still receives its normal legacy goal event"), LegacyGoalEvents, 1);
	Manager.OnAgentGoalChanged.Remove(LegacyListener);
	// Real session.load pipe responses exercise page admission and each
	// record/continuation boundary on this isolated bridge, not a singleton.
	auto PrepareReplay = [&](uint64 Generation)
	{
		ReplaceTarget();
		auto& Session = Bridge.Sessions.FindChecked(Target);
		Session.bReplaying = true; Session.ReplayGeneration = Generation;
	};
	auto ReplayPage = MakeShared<FJsonObject>();
	ClaudeHistoryPayload->SetObjectField(TEXT("goal"), Goal(TEXT("_session/goal"), TEXT("active"), TEXT("First replayed goal")));
	auto FollowingPlanPayload = MakeShared<FJsonObject>(); FollowingPlanPayload->SetStringField(TEXT("sessionId"), Target);
	FollowingPlanPayload->SetObjectField(TEXT("update"), PlanRaw);
	auto FollowingPlanRecord = MakeShared<FJsonObject>(); FollowingPlanRecord->SetStringField(TEXT("kind"), TEXT("update"));
	FollowingPlanRecord->SetObjectField(TEXT("payload"), FollowingPlanPayload);
	ReplayPage->SetArrayField(TEXT("records"), {MakeShared<FJsonValueObject>(ClaudeHistoryRecord), MakeShared<FJsonValueObject>(FollowingPlanRecord)});
	ReplayPage->SetStringField(TEXT("nextCursor"), TEXT("old-page-next"));
	PrepareReplay(100);
	Bridge.RequestHistoryPage(Target, FString()); const FString LatePageId = RequestId();
	PrepareReplay(100); // Same replay number, different session lifetime.
	Reply(LatePageId, true, ReplayPage);
	TestFalse(TEXT("A page from an earlier lifetime cannot populate the same ID"), Bridge.FindSessionPlanGoal(Target)->bHasGoal);
	TestTrue(TEXT("A late page cannot request another page for its replacement"), NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe).IsEmpty());
	Bridge.RequestHistoryPage(Target, FString()); const FString OldGenerationId = RequestId();
	Bridge.Sessions.FindChecked(Target).ReplayGeneration = 101;
	Reply(OldGenerationId, false, Failure);
	TestFalse(TEXT("Failure from an older resume cannot fail the current replay"), Bridge.Sessions.FindChecked(Target).bReplayFailed);
	TestTrue(TEXT("An older-generation failure leaves current replay active"), Bridge.Sessions.FindChecked(Target).bReplaying);
	int32 PageReplacements = 0;
	const auto PageListener = Bridge.OnPlanGoalChanged.AddLambda([&](const FString& Id)
	{
		if (Id == Target) { ++PageReplacements; PrepareReplay(101); }
	});
	Bridge.RequestHistoryPage(Target, FString()); const FString ReentrantPageId = RequestId();
	Reply(ReentrantPageId, true, ReplayPage);
	TestEqual(TEXT("First replayed goal caused one synchronous replacement"), PageReplacements, 1);
	TestTrue(TEXT("The rest of the old page cannot install its plan on replacement"), Bridge.FindSessionPlanGoal(Target)->Plan.Entries.IsEmpty());
	TestTrue(TEXT("Reentrant old page does not enqueue its next cursor"), NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe).IsEmpty());
	TestTrue(TEXT("Replacement replay remains active"), Bridge.Sessions.FindChecked(Target).bReplaying);
	ReplayPage->SetArrayField(TEXT("records"), {MakeShared<FJsonValueObject>(CodexRecord)});
	ReplayPage->SetField(TEXT("nextCursor"), MakeShared<FJsonValueNull>());
	Bridge.RequestHistoryPage(Target, FString()); const FString LastRecordId = RequestId();
	Reply(LastRecordId, true, ReplayPage);
	TestEqual(TEXT("Last Codex record also exercised replacement"), PageReplacements, 2);
	TestTrue(TEXT("Old terminal page cannot finish the replacement's replay"), Bridge.Sessions.FindChecked(Target).bReplaying);
	TestTrue(TEXT("Old terminal page cannot start a replacement agent"), NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe).IsEmpty());
	Bridge.OnPlanGoalChanged.Remove(PageListener);
	const auto GenerationListener = Bridge.OnPlanGoalChanged.AddLambda([&](const FString& Id)
	{ if (Id == Target) ++Bridge.Sessions.FindChecked(Target).ReplayGeneration; });
	Bridge.RequestHistoryPage(Target, FString()); const FString MidPageGenerationId = RequestId();
	Reply(MidPageGenerationId, true, ReplayPage);
	TestTrue(TEXT("Generation changed during the last record cannot finish newer replay"), Bridge.Sessions.FindChecked(Target).bReplaying);
	TestTrue(TEXT("Generation mismatch cannot start the agent"), NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe).IsEmpty());
	Bridge.OnPlanGoalChanged.Remove(GenerationListener);
	ReplayPage->SetStringField(TEXT("nextCursor"), TEXT("valid-next-page"));
	Bridge.RequestHistoryPage(Target, FString()); const FString ValidPageId = RequestId();
	Reply(ValidPageId, true, ReplayPage);
	TSharedPtr<FJsonObject> NextRequest;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe)), NextRequest);
	TestTrue(TEXT("Unchanged lifetime and generation retain normal paging"), NextRequest && NextRequest->GetStringField(TEXT("method")) == TEXT("session.load")
		&& NextRequest->GetObjectField(TEXT("params"))->GetStringField(TEXT("cursor")) == TEXT("valid-next-page"));
	AddSession(Target, TEXT("codex")); GoalEvent(Target, Codex);
	Bridge.SendGoalControl(Target, TEXT("pause")); const FString ShutdownId = RequestId();
	Bridge.Shutdown();
	Reply(ShutdownId, true, Enqueued);
	TestNull(TEXT("Late reply after shutdown cannot recreate a goal"), Bridge.FindSessionPlanGoal(Target));
	TestFalse(TEXT("Shutdown removes owned timeout ticker"), Bridge.GoalControlTicker.IsValid());
	TestTrue(TEXT("State transitions notify native listeners"), Changes > 15);
	FPlatformProcess::ClosePipe(ReadPipe, nullptr);
	return true;
}
#endif
