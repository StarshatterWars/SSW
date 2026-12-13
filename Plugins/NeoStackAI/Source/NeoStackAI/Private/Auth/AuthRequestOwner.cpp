// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Auth/AuthRequestOwner.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IHttpRequest.h"

namespace NeoStackAuthAsync
{
FRequestOwner::FRequestOwner(TFunction<double()> InNow) : Now(MoveTemp(InNow))
{
	if (!Now) Now = [] { return FPlatformTime::Seconds(); };
}
FRequestOwner::~FRequestOwner() { Shutdown(); }

bool FRequestOwner::Send(const FHttpRequestRef& Request, FDone Done, FDispatch Dispatch)
{
	check(IsInGameThread());
	const auto KeepAlive = AsShared();
	if (bStopped) return false;
	if (Requests.Num() >= MaxOutstanding)
	{
		if (Done) Done(Request, nullptr, false);
		return false;
	}
	const uint64 Id = ++NextId;
	auto Pending = MakeShared<FPending>();
	Pending->Request = Request;
	Pending->Done = MoveTemp(Done);
	Pending->Deadline = Now() + MaxLifetimeSeconds;
	Requests.Add(Id, Pending);
	Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
	Request->SetTimeout(float(MaxLifetimeSeconds));
	const TWeakPtr<FRequestOwner> Weak = AsShared();
	Request->OnProcessRequestComplete().BindLambda([Weak, Id](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
	{
		check(IsInGameThread());
		if (const auto Owner = Weak.Pin()) Owner->Finish(Id, MoveTemp(Response), bConnected, false);
	});
	StartTicker();
	// UE Curl may execute completion inline from PreProcess before returning
	// false. The same ID retirement gate handles that and a silent rejection.
	const bool bStarted = Dispatch ? Dispatch(Request) : Request->ProcessRequest();
	if (!bStarted) Finish(Id, nullptr, false, false);
	return bStarted;
}

bool FRequestOwner::Finish(uint64 Id, FHttpResponsePtr Response, bool bConnected, bool bCancel)
{
	check(IsInGameThread());
	const auto KeepAlive = AsShared();
	const auto* Found = Requests.Find(Id);
	if (bStopped || !Found) return false;
	const auto Pending = *Found;
	Requests.Remove(Id);
	const auto Request = MoveTemp(Pending->Request);
	Request->OnProcessRequestComplete().Unbind();
	if (bCancel) Request->CancelRequest();
	auto Done = MoveTemp(Pending->Done);
	if (Requests.IsEmpty()) StopTicker();
	// No retained entry/reference into the map survives the external callback.
	if (Done) Done(Request, MoveTemp(Response), bConnected);
	return true;
}

void FRequestOwner::ExpireDue()
{
	check(IsInGameThread());
	const auto KeepAlive = AsShared();
	if (bStopped) return;
	const double Time = Now();
	TArray<uint64, TInlineAllocator<MaxOutstanding>> Due;
	for (const auto& Entry : Requests) if (Entry.Value->Deadline <= Time) Due.Add(Entry.Key);
	for (const uint64 Id : Due) Finish(Id, nullptr, false, true);
}
void FRequestOwner::StartTicker()
{
	if (bStopped || Ticker.IsValid() || Requests.IsEmpty()) return;
	const TWeakPtr<FRequestOwner> Weak = AsShared();
	const uint64 Generation = ++TickerGeneration;
	Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak, Generation](float)
	{
		const auto Self = Weak.Pin();
		if (!Self) return false;
		Self->ExpireDue();
		return !Self->bStopped && Self->Ticker.IsValid() && Self->TickerGeneration == Generation && !Self->Requests.IsEmpty();
	}), 1.f);
}
void FRequestOwner::StopTicker()
{
	if (!Ticker.IsValid()) return;
	FTSTicker::RemoveTicker(Ticker);
	Ticker.Reset();
}
void FRequestOwner::CancelAll()
{
	check(IsInGameThread());
	StopTicker();
	auto Pending = MoveTemp(Requests);
	for (auto& Entry : Pending)
	{
		Entry.Value->Done = {};
		Entry.Value->Request->OnProcessRequestComplete().Unbind();
		Entry.Value->Request->CancelRequest();
		Entry.Value->Request.Reset();
	}
}
void FRequestOwner::Shutdown()
{
	if (bStopped) return;
	check(IsInGameThread());
	bStopped = true;
	CancelAll();
}
}
