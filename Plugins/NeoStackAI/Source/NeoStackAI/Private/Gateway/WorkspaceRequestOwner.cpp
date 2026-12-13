// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Gateway/WorkspaceRequestOwner.h"
#include "HAL/PlatformTime.h"

namespace NeoStackWorkspaceLink
{
FRequestOwner::FRequestOwner(TFunction<double()> InNow) : Now(MoveTemp(InNow))
{
	if (!Now) Now = [] { return FPlatformTime::Seconds(); };
}
FRequestOwner::~FRequestOwner()
{
	if (!bStopped) Shutdown();
}
TSharedPtr<FRequestOwner::FRequest> FRequestOwner::Begin(FDone Done)
{
	check(IsInGameThread());
	if (bStopped || Requests.Num() >= MaxOutstanding) return nullptr;
	auto State = MakeShared<FRequest>();
	State->Deadline = Now() + MaxLifetimeSeconds;
	State->Done = MoveTemp(Done);
	Requests.Add(State);
	StartExpiryTicker();
	return State;
}
void FRequestOwner::AwaitBearer(const TSharedRef<FRequest>& State, FAcquireBearer Acquire, FCompletion Ready)
{
	check(IsInGameThread());
	const auto KeepAlive = AsShared();
	if (bStopped || !State->bActive || !Requests.Contains(State)) return;
	State->BearerReady = MoveTemp(Ready);
	const TWeakPtr<FRequest> Weak = State;
	const TWeakPtr<FRequestOwner> WeakOwner = AsShared();
	Acquire([WeakOwner, Weak](bool bOk, const FString& Value)
	{
		check(IsInGameThread());
		const auto Owner = WeakOwner.Pin();
		const auto Live = Weak.Pin();
		if (Owner && Live && Live->bActive)
		{
			// A late auth callback may run before the next one-second ticker.
			// Enforce the same deadline at this dispatch boundary as well.
			if (Live->Deadline <= Owner->Now()) Owner->ExpireDue();
			if (!Live->bActive) return;
			auto Callback = MoveTemp(Live->BearerReady);
			if (Callback) Callback(bOk, Value);
		}
	});
}
bool FRequestOwner::Attach(const TSharedRef<FRequest>& State, const FHttpRequestRef& Http)
{
	check(IsInGameThread());
	if (bStopped || !State->bActive || State->Http || !Requests.Contains(State)) return false;
	// UE may otherwise deliver on the HTTP thread for requests configured by a
	// caller. These endpoints and their account/UI callbacks are GT-only.
	Http->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
	Http->SetTimeout(25.f);
	State->Http = Http;
	return true;
}
bool FRequestOwner::Finish(const TSharedRef<FRequest>& State, FRequestResult Result)
{
	return Retire(State, MoveTemp(Result), false);
}
bool FRequestOwner::Retire(const TSharedRef<FRequest>& State, FRequestResult Result, bool bCancelHttp)
{
	check(IsInGameThread());
	const auto KeepAlive = AsShared();
	if (bStopped || !State->bActive || !Requests.Contains(State)) return false;
	State->bActive = false;
	if (State->Http)
	{
		State->Http->OnProcessRequestComplete().Unbind();
		if (bCancelHttp) State->Http->CancelRequest();
	}
	State->Http.Reset();
	State->BearerReady = {};
	auto Done = MoveTemp(State->Done);
	Requests.RemoveSingleSwap(State);
	if (Requests.IsEmpty()) StopExpiryTicker();
	// Admission is retired before a callback can synchronously reload or stop.
	if (Done) Done(Result);
	return true;
}
void FRequestOwner::ExpireDue()
{
	check(IsInGameThread());
	const auto KeepAlive = AsShared();
	if (bStopped) return;
	const double DeadlineNow = Now();
	TArray<TSharedRef<FRequest>> Due;
	for (const auto& State : Requests) if (State->Deadline <= DeadlineNow) Due.Add(State);
	for (const auto& State : Due)
	{
		const bool bHttpStarted = State->Http.IsValid();
		Retire(State, {nullptr, false,
			bHttpStarted ? TEXT("The project request timed out; its outcome is unknown. Reload projects before retrying.")
				: TEXT("Sign-in did not complete in time. Reload projects to retry."),
			bHttpStarted ? TEXT("REQUEST_TIMEOUT") : TEXT("AUTH_TIMEOUT")}, true);
	}
}
void FRequestOwner::StartExpiryTicker()
{
	if (ExpiryTicker.IsValid() || bStopped || Requests.IsEmpty()) return;
	const TWeakPtr<FRequestOwner> Weak = AsShared();
	const uint64 Generation = ++ExpiryGeneration;
	ExpiryTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak, Generation](float)
	{
		const auto Self = Weak.Pin();
		if (!Self) return false;
		Self->ExpireDue();
		return Self->ExpiryTicker.IsValid() && Self->ExpiryGeneration == Generation && !Self->bStopped && !Self->Requests.IsEmpty();
	}), 1.f);
}
void FRequestOwner::StopExpiryTicker()
{
	if (!ExpiryTicker.IsValid()) return;
	FTSTicker::GetCoreTicker().RemoveTicker(ExpiryTicker);
	ExpiryTicker.Reset();
}
void FRequestOwner::Shutdown()
{
	check(IsInGameThread());
	if (bStopped) return;
	bStopped = true;
	StopExpiryTicker();
	auto Pending = MoveTemp(Requests);
	for (const auto& State : Pending)
	{
		State->bActive = false;
		State->Done = {};
		State->BearerReady = {};
		if (State->Http)
		{
			State->Http->OnProcessRequestComplete().Unbind();
			State->Http->CancelRequest();
			State->Http.Reset();
		}
	}
}
}
