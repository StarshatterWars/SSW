// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "HAL/PlatformTime.h"

namespace
{
using FGoalState = FRuntimeHostSessionBridge::FPlanGoalState;
using EGoalControl = FRuntimeHostSessionBridge::EGoalControlState;
TOptional<double> OptionalNonnegative(const FJsonObject& Object, const TCHAR* Field)
{
	double Value = 0;
	return Object.TryGetNumberField(Field, Value) && FMath::IsFinite(Value) && Value >= 0
		? TOptional<double>(Value) : TOptional<double>();
}
FString BoundedString(const FJsonObject& Object, const TCHAR* Field, int32 Limit)
{
	FString Value; Object.TryGetStringField(Field, Value); return Value.Left(Limit);
}
}

const FRuntimeHostSessionBridge::FPlanGoalState* FRuntimeHostSessionBridge::FindSessionPlanGoal(const FString& SessionId) const
{
	check(IsInGameThread());
	const FBridgeSession* Session = Sessions.Find(SessionId);
	return Session ? &Session->PlanGoal : nullptr;
}

bool FRuntimeHostSessionBridge::IsGoalControlSupported(const FString& ProviderId, const FPlanGoalState& State, const FString& Action)
{
	if (!State.bHasGoal || State.bGoalTextTruncated || State.bGoalFromHistory || (Action != TEXT("pause") && Action != TEXT("clear"))) return false;
	// Match the runtime adapter routes; a goal/command route that injects a
	// model prompt is deliberately not offered.
	if (ProviderId == TEXT("claude-code"))
		return Action == TEXT("clear") && State.ControlMethod == TEXT("_session/goal");
	if (ProviderId != TEXT("codex") || State.ControlMethod != TEXT("_codex/session/goal_control")) return false;
	return Action == TEXT("clear") || State.Status == TEXT("active");
}

void FRuntimeHostSessionBridge::CachePlan(const FString&, FBridgeSession& Session, const FACPPlan& Plan)
{
	FPlanGoalState& State = Session.PlanGoal;
	State.Plan.Entries.Reset();
	State.TotalPlanEntries = Plan.Entries.Num();
	State.bPlanTruncated = Plan.Entries.Num() > FPlanGoalState::MaxPlanEntries;
	for (int32 I = 0; I < FMath::Min(Plan.Entries.Num(), FPlanGoalState::MaxPlanEntries); ++I)
	{
		const FACPPlanEntry& Source = Plan.Entries[I];
		FACPPlanEntry& Entry = State.Plan.Entries.AddDefaulted_GetRef();
		Entry.Content = Source.Content.Left(FPlanGoalState::MaxPlanText);
		Entry.ActiveForm = Source.ActiveForm.Left(FPlanGoalState::MaxPlanText);
		Entry.Status = Source.Status; Entry.Priority = Source.Priority;
		State.bPlanTruncated |= Source.Content.Len() > Entry.Content.Len() || Source.ActiveForm.Len() > Entry.ActiveForm.Len();
	}
}

bool FRuntimeHostSessionBridge::CacheGoal(const FString&, FBridgeSession& Session, const TSharedPtr<FJsonObject>& Goal)
{
	FPlanGoalState& State = Session.PlanGoal;
	FString Objective, Status;
	if (Goal && (!Goal->TryGetStringField(TEXT("objective"), Objective) || Objective.IsEmpty()
		|| !Goal->TryGetStringField(TEXT("status"), Status) || Status.IsEmpty())) return false;
	// Only the caller's explicit JSON null clears a goal. Missing or malformed
	// wire fields must not erase the last authoritative snapshot.
	State.bHasGoal = Goal.IsValid();
	State.bGoalFromHistory = Session.bReplaying;
	State.bGoalTextTruncated = Objective.Len() > FPlanGoalState::MaxGoalText;
	State.Objective = Objective.Left(FPlanGoalState::MaxGoalText);
	State.Status = Status.Left(64);
	State.ControlMethod = Goal ? BoundedString(*Goal, TEXT("controlMethod"), 128) : FString();
	State.TokenBudget = Goal ? OptionalNonnegative(*Goal, TEXT("tokenBudget")) : TOptional<double>();
	State.TimeUsedSeconds = Goal ? OptionalNonnegative(*Goal, TEXT("timeUsedSeconds")) : TOptional<double>();
	State.CreatedAt = Goal ? OptionalNonnegative(*Goal, TEXT("createdAt")) : TOptional<double>();
	if (State.IsControlPending())
	{
		const bool SameGoal = State.Objective == Session.RequestedGoalObjective
			&& State.CreatedAt == Session.RequestedGoalCreatedAt && !State.bGoalTextTruncated;
		if (State.ControlAction == TEXT("clear") && !State.bHasGoal)
		{
			State.ControlState = EGoalControl::Confirmed; State.ControlMessage = TEXT("Goal cleared");
		}
		else if (State.ControlAction == TEXT("pause") && SameGoal && State.Status == TEXT("paused"))
		{
			State.ControlState = EGoalControl::Confirmed; State.ControlMessage = TEXT("Goal paused");
		}
		else if (!SameGoal)
		{
			State.ControlState = EGoalControl::Failed;
			State.ControlMessage = TEXT("The goal changed before this action was confirmed.");
		}
	}
	else if (State.ControlState == EGoalControl::Confirmed && State.bHasGoal
		&& (State.ControlAction == TEXT("clear") || State.Status != TEXT("paused")))
	{
		State.ControlState = EGoalControl::Idle; State.ControlMessage.Reset(); State.ControlAction.Reset();
	}
	RefreshGoalControlTicker();
	return true;
}

bool FRuntimeHostSessionBridge::SendGoalControl(const FString& SessionId, const FString& Action, FString* OutError)
{
	check(IsInGameThread());
	if (OutError) OutError->Reset();
	FBridgeSession* Session = Sessions.Find(SessionId);
	auto Refuse = [OutError](const TCHAR* Message) { if (OutError) *OutError = Message; return false; };
	if (!Session || !Session->bRuntimeReady || Session->bReplaying || Session->bReplayFailed
		|| (Session->LastState != EACPClientState::Ready && Session->LastState != EACPClientState::InSession && Session->LastState != EACPClientState::Prompting)
		|| !Client || !Client->IsReady()) return Refuse(TEXT("This chat is not connected to its agent."));
	if (Session->PlanGoal.IsControlPending()) return Refuse(TEXT("A goal action is already awaiting confirmation."));
	if (!IsGoalControlSupported(ProviderIdForAgent(Session->AgentName), Session->PlanGoal, Action))
		return Refuse(TEXT("This agent does not support that action for the current goal."));
	FPlanGoalState& State = Session->PlanGoal;
	State.ControlAction = Action; State.ControlState = EGoalControl::Sending;
	State.ControlMessage = Action == TEXT("pause") ? TEXT("Sending pause request...") : TEXT("Sending clear request...");
	Session->GoalControlToken = FGuid::NewGuid();
	Session->GoalControlDeadline = FPlatformTime::Seconds() + 45.0;
	Session->RequestedGoalObjective = State.Objective; Session->RequestedGoalCreatedAt = State.CreatedAt;
	const FGuid Lifetime = Session->PlanGoalLifetime, Token = Session->GoalControlToken;
	EnsureGoalControlTicker();
	auto Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), SessionId); Params->SetStringField(TEXT("action"), Action);
	// Keep the client alive through a synchronous failure callback. Its owned
	// pending callbacks are drained by Shutdown before this bridge is destroyed.
	const auto SendingClient = Client;
	const bool Sent = SendingClient->SendRequest(TEXT("session.goal_control"), Params,
		[this, SessionId, Lifetime, Token](bool Ok, TSharedPtr<FJsonObject> Response)
		{ HandleGoalControlResponse(SessionId, Lifetime, Token, Ok, Response); });
	if (!Sent)
	{
		// SendRequest normally completes synchronously on admission failure.
		// Also cover rejection without a callback without reporting fake success.
		HandleGoalControlResponse(SessionId, Lifetime, Token, false, nullptr);
		if (OutError) *OutError = TEXT("The goal request could not be sent.");
	}
	OnPlanGoalChanged.Broadcast(SessionId);
	return Sent;
}

void FRuntimeHostSessionBridge::HandleGoalControlResponse(const FString& SessionId, const FGuid& Lifetime, const FGuid& Token,
	bool bOk, const TSharedPtr<FJsonObject>& Payload)
{
	check(IsInGameThread());
	FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session || Session->PlanGoalLifetime != Lifetime || Session->GoalControlToken != Token || !Session->PlanGoal.IsControlPending()) return;
	FPlanGoalState& State = Session->PlanGoal;
	bool bEnqueued = false;
	if (bOk && Payload && Payload->TryGetBoolField(TEXT("enqueued"), bEnqueued) && bEnqueued)
	{
		State.ControlState = EGoalControl::WaitingForAgent;
		State.ControlMessage = TEXT("Request queued; waiting for the agent to confirm.");
	}
	else
	{
		State.ControlState = EGoalControl::Failed;
		State.ControlMessage = Payload ? BoundedString(*Payload, TEXT("message"), 1024) : FString();
		if (State.ControlMessage.IsEmpty()) State.ControlMessage = TEXT("The runtime did not accept this goal request.");
	}
	RefreshGoalControlTicker();
	OnPlanGoalChanged.Broadcast(SessionId);
}

void FRuntimeHostSessionBridge::HandleGoalControlRejected(const FString& SessionId, FBridgeSession& Session, const TSharedPtr<FJsonObject>& Payload)
{
	FPlanGoalState& State = Session.PlanGoal;
	FString Action;
	if (!Payload || !Payload->TryGetStringField(TEXT("action"), Action) || !State.IsControlPending() || Action != State.ControlAction) return;
	// This adapter event has no command ID. Describe the agent's report; do
	// not treat it as an exact acknowledgement or alter the actual goal state.
	State.ControlState = EGoalControl::Failed;
	State.ControlMessage = TEXT("Agent reported a goal-control failure: ") + BoundedString(*Payload, TEXT("message"), 1024);
	RefreshGoalControlTicker();
	OnPlanGoalChanged.Broadcast(SessionId);
}

void FRuntimeHostSessionBridge::EnsureGoalControlTicker()
{
	if (!GoalControlTicker.IsValid())
		GoalControlTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FRuntimeHostSessionBridge::TickGoalControls), 0.25f);
}

void FRuntimeHostSessionBridge::RefreshGoalControlTicker()
{
	for (const auto& Pair : Sessions) if (Pair.Value.PlanGoal.IsControlPending()) { EnsureGoalControlTicker(); return; }
	if (GoalControlTicker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(GoalControlTicker);
	GoalControlTicker.Reset();
}

bool FRuntimeHostSessionBridge::TickGoalControls(float)
{
	check(IsInGameThread());
	const auto TickingHandle = GoalControlTicker;
	const double Now = FPlatformTime::Seconds();
	TArray<FString> Changed;
	bool bPending = false;
	for (auto& Pair : Sessions)
	{
		FPlanGoalState& State = Pair.Value.PlanGoal;
		if (!State.IsControlPending()) continue;
		if (Now >= Pair.Value.GoalControlDeadline)
		{
			State.ControlState = EGoalControl::Failed;
			State.ControlMessage = TEXT("No confirmation received. The latest goal state is shown; the agent may still process the request.");
			Changed.Add(Pair.Key);
		}
		else bPending = true;
	}
	// Reset before broadcasting: a listener may close a chat, stop the bridge,
	// or submit new work. A new ticker must not inherit this expired handle.
	if (!bPending) GoalControlTicker.Reset();
	for (const FString& Id : Changed) OnPlanGoalChanged.Broadcast(Id);
	return bPending && GoalControlTicker.IsValid() && GoalControlTicker.HasSameObject(TickingHandle.Pin().Get());
}

void FRuntimeHostSessionBridge::ClearPlanGoals()
{
	if (GoalControlTicker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(GoalControlTicker);
	GoalControlTicker.Reset();
	TArray<FString> Ids;
	Sessions.GetKeys(Ids);
	for (auto& Pair : Sessions)
	{
		Pair.Value.PlanGoal = FPlanGoalState();
		Pair.Value.PlanGoalLifetime = FGuid::NewGuid();
	}
	for (const FString& Id : Ids) OnPlanGoalChanged.Broadcast(Id);
}
