// Copyright 2026 Betide Studio. All Rights Reserved.
#include "MCPGuidedCheck.h"
#include "MCPToolUseObservation.h"
#include "Tools/NeoStackToolBase.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include <cfloat>

namespace NeoStackGuidedCheck
{
struct FService::FImpl
{
	bool bStopped = true;
	uint64 Revision = 0;
	FGuid Generation, Editor;
	FString Project, PluginVersion;
	TFunction<bool(const FConnection&)> IsSessionCurrent;
	TMap<FGuid, TSharedRef<FAttempt>> Attempts;
	FTSTicker::FDelegateHandle Expiry;
};
FService::FService() : Impl(MakeUnique<FImpl>()) {}
FService::~FService()
{
	check(IsInGameThread());
	// The final shared owner is already gone. Do not ask TSharedFromThis for
	// either kind of reference or notify consumers from the destructor.
	ShutdownInternal(false);
}
void FService::Start(const FGuid& Generation, const FGuid& Editor, const FString& Project, const FString& PluginVersion,
	TFunction<bool(const FConnection&)> IsSessionCurrent)
{
	check(IsInGameThread()); Shutdown();
	Impl->Generation = Generation; Impl->Editor = Editor; Impl->Project = Project; Impl->PluginVersion = PluginVersion;
	Impl->IsSessionCurrent = MoveTemp(IsSessionCurrent); Impl->bStopped = false; ++Impl->Revision;
}
void FService::Shutdown()
{
	check(IsInGameThread());
	TSharedPtr<FService> KeepAlive;
	if (DoesSharedInstanceExist()) KeepAlive = AsShared();
	ShutdownInternal(KeepAlive.IsValid());
}
void FService::ShutdownInternal(bool bNotify)
{
	Impl->bStopped = true; ++Impl->Revision; Impl->IsSessionCurrent = nullptr;
	if (Impl->Expiry.IsValid()) { FTSTicker::GetCoreTicker().RemoveTicker(Impl->Expiry); Impl->Expiry.Reset(); }
	auto Retired = MoveTemp(Impl->Attempts); Impl->Attempts.Reset();
	for (auto& Pair : Retired)
	{
		const auto A = Pair.Value; A->Status.State = EState::Retired; A->Status.Message = TEXT("The editor connection changed. Copy a new check to retry.");
		A->Issue.IsCurrent = nullptr; auto Callback = MoveTemp(A->Changed); const FStatus Value = A->Status;
		if (bNotify && Callback) Callback(Value);
	}
}
TSharedPtr<FAttempt> FService::Issue(FIssue Request, TFunction<void(const FStatus&)> Changed, FString& OutError)
{
	check(IsInGameThread()); const auto KeepAlive = AsShared(); OutError.Reset();
	const uint64 Revision = Impl->Revision;
	if (Impl->bStopped || !Impl->Generation.IsValid() || !Impl->Editor.IsValid() || Impl->Project.IsEmpty())
	{ OutError = TEXT("The editor connection is not ready. Reopen NeoStack and try again."); return nullptr; }
	if (!Request.OwnerId.IsValid() || !Request.JourneyIdentity.IsValid() || !Request.Generation || !Request.IsCurrent
		|| Request.ExpectedFamily == EClientFamily::Unknown || Request.ExpectedFamily > EClientFamily::Antigravity
		|| Request.Operation > EOperation::InspectOpenLevel || Request.CanonicalProject.Len() > 4096
		|| !Request.CanonicalProject.Equals(Impl->Project, ESearchCase::CaseSensitive))
	{ OutError = TEXT("The selected setup is no longer current. Return to this project's setup and try again."); return nullptr; }
	auto Current = Request.IsCurrent;
	if (!Current() || Impl->bStopped || Impl->Revision != Revision)
	{ OutError = TEXT("This setup page changed. Return to it and copy a new check."); return nullptr; }
	if ((Request.Operation == EOperation::VerifyConnection && Request.RequiredConnection.IsSet())
		|| (Request.Operation == EOperation::InspectOpenLevel && (!Request.RequiredConnection.IsSet()
			|| Request.RequiredConnection->Family != Request.ExpectedFamily || !IsConnectionCurrent(*Request.RequiredConnection))))
	{ OutError = TEXT("Verify this client connection again before starting the first task."); return nullptr; }
	if (Impl->bStopped || Impl->Revision != Revision) { OutError = TEXT("The editor connection changed. Try again."); return nullptr; }
	TArray<FGuid> Prior;
	for (const auto& Pair : Impl->Attempts) if (Pair.Value->Issue.OwnerId == Request.OwnerId) Prior.Add(Pair.Key);
	for (const auto& Id : Prior) Retire(Id);
	if (Impl->Attempts.Num() >= 8) { OutError = TEXT("Other connection checks are still waiting. Close one or try again shortly."); return nullptr; }
	const auto A = MakeShared<FAttempt>(); A->ChallengeId = FGuid::NewGuid(); A->Issue = MoveTemp(Request); A->Changed = MoveTemp(Changed);
	A->Service = AsShared(); A->ExpiresAt = FPlatformTime::Seconds() + 120.0;
	A->Status.Message = TEXT("Paste and send the check in your app. Waiting for its NeoStack tool call.");
	Impl->Attempts.Add(A->ChallengeId, A); ScheduleExpiry(); return A;
}
bool FService::IsConnectionCurrent(const FConnection& C) const
{
	check(IsInGameThread()); const auto KeepAlive = AsShared(); const uint64 Revision = Impl->Revision;
	if (Impl->bStopped || C.ServerGeneration != Impl->Generation || C.EditorInstanceId != Impl->Editor || !C.ConnectionNonce.IsValid()
		|| C.SessionId.IsEmpty() || C.SessionId.Len() > 128 || C.Family == EClientFamily::Unknown
		|| !C.CanonicalProject.Equals(Impl->Project, ESearchCase::CaseSensitive) || !C.PluginVersion.Equals(Impl->PluginVersion, ESearchCase::CaseSensitive)
		|| !Impl->IsSessionCurrent) return false;
	auto Current = Impl->IsSessionCurrent; const bool Matches = Current(C);
	return Matches && !Impl->bStopped && Impl->Revision == Revision;
}
bool FService::Reserve(const FGuid& RequestId, const TSharedPtr<FJsonObject>& Args, const FMCPToolUseContext& Context, FString& Error)
{
	check(IsInGameThread()); const auto KeepAlive = AsShared(); FGuid Challenge; EOperation Operation;
	if (!RequestId.IsValid() || !ParseArguments(Args, Challenge, Operation)) { Error = TEXT("Copy a fresh check from NeoStack; its request is incomplete."); return false; }
	const auto* Found = Impl->Attempts.Find(Challenge);
	if (Impl->bStopped || !Found) { Error = TEXT("This check has expired or was replaced. Copy a new check from NeoStack."); return false; }
	const auto A = *Found;
	if (A->Status.State != EState::Waiting) { Error = TEXT("This check is already running. Wait for its result or copy a new check."); return false; }
	if (A->ExpiresAt <= FPlatformTime::Seconds()) { Error = TEXT("This check expired. Copy a new check and send it in your app."); FinishAttempt(A, EState::Expired, Error); return false; }
	auto Current = A->Issue.IsCurrent;
	if (!Current || !Current() || Impl->bStopped || !Impl->Attempts.Contains(Challenge))
	{ Error = TEXT("This setup page changed. Copy a new check from the current page."); Retire(Challenge); return false; }
	if (Operation != A->Issue.Operation) { Error = TEXT("This request belongs to a different setup step. Copy the current check."); return false; }
	if (Context.Transport != EMCPToolUseTransport::StreamableHTTP || !Context.bBridgeContextReported
		|| !Context.BridgeConnectionNonce.IsValid() || Context.ReportedFamily == EClientFamily::Unknown
		|| Context.ReportedFamily != A->Issue.ExpectedFamily)
	{ Error = TEXT("This connection does not identify the selected app. Use its updated NeoStack connection and copy a new check."); FinishAttempt(A, EState::Failed, Error); return false; }
	if (!Context.bGuidedCheckNegotiated)
	{ Error = TEXT("The app's NeoStack connection needs an update before this check. Update it in setup, then copy a new check."); FinishAttempt(A, EState::Failed, Error); return false; }
	FConnection C; C.ServerGeneration = Impl->Generation; C.EditorInstanceId = Impl->Editor; C.PluginVersion = Impl->PluginVersion;
	C.CanonicalProject = Impl->Project; C.ConnectionNonce = Context.BridgeConnectionNonce; C.SessionId = Context.SessionId;
	C.ClientName = Context.ReportedClientName; C.ClientVersion = Context.ReportedClientVersion; C.Family = Context.ReportedFamily;
	if (!IsConnectionCurrent(C) || (A->Issue.RequiredConnection && !C.Matches(*A->Issue.RequiredConnection)))
	{ Error = TEXT("The app connection changed. Verify it again before continuing."); FinishAttempt(A, EState::Failed, Error); return false; }
	if (Impl->bStopped || !Impl->Attempts.Contains(Challenge) || A->Status.State != EState::Waiting) { Error = TEXT("This check is no longer current."); return false; }
	for (const auto& Pair : Impl->Attempts) if (Pair.Value->RequestId == RequestId) { Error = TEXT("This request is already being handled."); return false; }
	A->RequestId = RequestId; A->Connection = MoveTemp(C); A->Status.State = EState::Running; A->Status.Message = TEXT("Your app's read-only check is running in this editor.");
	const FStatus Value = A->Status; auto Callback = A->Changed; if (Callback) Callback(Value);
	const bool Admitted = !Impl->bStopped && Impl->Attempts.Contains(Challenge) && A->Status.State == EState::Running;
	if (!Admitted) Error = TEXT("This check was closed before it could run. Copy a new check when you return.");
	return Admitted;
}
TSharedPtr<const FProof> FService::Complete(const FGuid& RequestId, const FToolResult& Result)
{
	check(IsInGameThread()); const auto KeepAlive = AsShared(); TSharedPtr<FAttempt> Found;
	for (const auto& Pair : Impl->Attempts) if (Pair.Value->RequestId == RequestId) { Found = Pair.Value; break; }
	if (Impl->bStopped || !Found || Found->Status.State != EState::Running) return nullptr;
	const auto A = Found.ToSharedRef();
	if (A->ExpiresAt <= FPlatformTime::Seconds()) { FinishAttempt(A, EState::Expired, TEXT("The check expired before it finished. Copy a new check to retry.")); return nullptr; }
	auto Current = A->Issue.IsCurrent;
	if (!Current || !Current() || Impl->bStopped || !Impl->Attempts.Contains(A->ChallengeId)) { Retire(A->ChallengeId); return nullptr; }
	if (!IsConnectionCurrent(A->Connection)) { FinishAttempt(A, EState::Failed, TEXT("The app connection changed during the check. Verify it again.")); return nullptr; }
	if (Impl->bStopped || !Impl->Attempts.Contains(A->ChallengeId) || A->Status.State != EState::Running) return nullptr;
	const auto E = Result.GuidedEvidence;
	if (!Result.bSuccess || !E || E->ChallengeId != A->ChallengeId || E->Operation != A->Issue.Operation || !ValidateEvidence(*E))
	{ FinishAttempt(A, EState::Failed, Result.bSuccess ? TEXT("The editor did not return the expected check result. Copy a new check to retry.") : Result.Output.Left(256)); return nullptr; }
	const auto P = MakeShared<FProof>(); P->ChallengeId = A->ChallengeId; P->RequestId = RequestId; P->Operation = E->Operation; P->Connection = A->Connection;
	P->Checks = E->Checks; P->WorldPackage = E->Level.WorldPackage; P->CurrentLevelPackage = E->Level.CurrentLevelPackage;
	P->SlotsScanned = E->Level.SlotsScanned; P->ValidActorsSeen = E->Level.ValidActorsSeen; P->bSampleTruncated = E->Level.bSampleTruncated;
	if (!BuildToolResponse(*E, *P)) { FinishAttempt(A, EState::Failed, TEXT("This editor's check result is too large. Reopen setup and try again.")); return nullptr; }
	FinishAttempt(A, EState::Succeeded, E->Operation == EOperation::VerifyConnection ? TEXT("This project answered the app's read-only check.") : TEXT("The editor level inspection succeeded. Review the result in your app."), P);
	return P;
}
void FService::Fail(const FGuid& RequestId, const FString& Message)
{
	check(IsInGameThread());
	for (const auto& Pair : Impl->Attempts) if (Pair.Value->RequestId == RequestId)
	{ const auto A = Pair.Value; FinishAttempt(A, EState::Failed, Message.Left(256)); return; }
}
void FService::FinishAttempt(const TSharedRef<FAttempt>& A, EState State, const FString& Message, TSharedPtr<const FProof> Proof)
{
	const auto KeepAlive = AsShared(); const auto* Found = Impl->Attempts.Find(A->ChallengeId);
	if (!Found || *Found != A) return;
	Impl->Attempts.Remove(A->ChallengeId); A->Status.State = State; A->Status.Message = Message.Left(256); A->Status.Proof = MoveTemp(Proof);
	A->Issue.IsCurrent = nullptr; auto Callback = MoveTemp(A->Changed); const FStatus Value = A->Status;
	ScheduleExpiry(); if (Callback) Callback(Value);
}
void FAttempt::Retire()
{
	check(IsInGameThread()); Changed = nullptr; Issue.IsCurrent = nullptr;
	if (const auto S = Service.Pin()) S->Retire(ChallengeId);
}
void FService::Retire(const FGuid& Id)
{
	check(IsInGameThread()); const auto* Found = Impl->Attempts.Find(Id); if (!Found) return;
	const auto A = *Found; A->Changed = nullptr; FinishAttempt(A, EState::Retired, TEXT("This check was closed. Copy a new check when you return."));
}
void FService::ScheduleExpiry()
{
	if (Impl->Expiry.IsValid()) { FTSTicker::GetCoreTicker().RemoveTicker(Impl->Expiry); Impl->Expiry.Reset(); }
	if (Impl->bStopped || Impl->Attempts.IsEmpty()) return;
	double Nearest = DBL_MAX; for (const auto& Pair : Impl->Attempts) Nearest = FMath::Min(Nearest, Pair.Value->ExpiresAt);
	const auto Weak = AsWeak();
	Impl->Expiry = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak](float Delta)
	{ if (const auto S = Weak.Pin()) return S->Expire(Delta); return false; }), static_cast<float>(FMath::Max(0.001, Nearest - FPlatformTime::Seconds())));
}
bool FService::Expire(float)
{
	Impl->Expiry.Reset(); ExpireAt(FPlatformTime::Seconds()); return false;
}
void FService::ExpireAt(double Now)
{
	const auto KeepAlive = AsShared(); TArray<TSharedRef<FAttempt>> Expired;
	for (const auto& Pair : Impl->Attempts) if (Pair.Value->ExpiresAt <= Now) Expired.Add(Pair.Value);
	for (const auto& A : Expired) FinishAttempt(A, EState::Expired, TEXT("This check expired. Copy a new check and send it in your app."));
	ScheduleExpiry();
}
}
