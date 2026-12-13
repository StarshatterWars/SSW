// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "HttpFwd.h"

namespace NeoStackAuthAsync
{
// GT-owned bounded requests. HTTP delegates retain only this owner's weak
// identity; Shutdown clears plugin callbacks before cancellation.
class FRequestOwner final : public TSharedFromThis<FRequestOwner>
{
public:
	using FDone = TFunction<void(FHttpRequestPtr, FHttpResponsePtr, bool)>;
	using FDispatch = TFunction<bool(const FHttpRequestRef&)>;
	static constexpr int32 MaxOutstanding = 16;
	static constexpr double MaxLifetimeSeconds = 60.0;
	explicit FRequestOwner(TFunction<double()> InNow = {});
	~FRequestOwner();
	// The optional dispatch seam lets fixtures exercise immediate completion
	// followed by false without starting network traffic.
	bool Send(const FHttpRequestRef& Request, FDone Done, FDispatch Dispatch = {});
	void ExpireDue();
	void CancelAll();
	void Shutdown();
	int32 Num() const { return Requests.Num(); }
	bool HasTicker() const { return Ticker.IsValid(); }
private:
	struct FPending
	{
		FHttpRequestPtr Request;
		FDone Done;
		double Deadline = 0;
	};
	bool Finish(uint64 Id, FHttpResponsePtr Response, bool bConnected, bool bCancel);
	void StartTicker();
	void StopTicker();
	TMap<uint64, TSharedRef<FPending>> Requests;
	TFunction<double()> Now;
	FTSTicker::FDelegateHandle Ticker;
	uint64 NextId = 0, TickerGeneration = 0;
	bool bStopped = false;
};
}
