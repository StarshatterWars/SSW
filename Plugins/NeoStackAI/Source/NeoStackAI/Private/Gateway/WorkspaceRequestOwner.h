// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Interfaces/IHttpRequest.h"
#include "Gateway/WorkspaceLinkDispatch.h"

namespace NeoStackWorkspaceLink
{
struct FRequestResult
{
	FHttpResponsePtr Response;
	bool bConnected = false;
	FString Error, Code;
};

// GT ownership includes the bearer wait, before an HTTP request exists. This
// bounds repeated reloads and releases native callbacks during gateway shutdown.
// Construct with MakeShared: the demand-owned ticker retains only a weak owner.
class FRequestOwner final : public TSharedFromThis<FRequestOwner>
{
public:
	using FDone = TFunction<void(const FRequestResult&)>;
	struct FRequest
	{
		bool IsActive() const { return bActive; }
	private:
		friend class FRequestOwner;
		bool bActive = true;
		double Deadline = 0;
		FDone Done;
		FCompletion BearerReady;
		FHttpRequestPtr Http;
	};
	static constexpr int32 MaxOutstanding = 16;
	static constexpr double MaxLifetimeSeconds = 30.0;
	explicit FRequestOwner(TFunction<double()> InNow = {});
	~FRequestOwner();
	TSharedPtr<FRequest> Begin(FDone Done);
	void AwaitBearer(const TSharedRef<FRequest>& State, FAcquireBearer Acquire, FCompletion Ready);
	bool Attach(const TSharedRef<FRequest>& State, const FHttpRequestRef& Http);
	bool Finish(const TSharedRef<FRequest>& State, FRequestResult Result);
	// Production's finite ticker and fake-clock regression call the same pump.
	void ExpireDue();
	void Shutdown();
	int32 Num() const { return Requests.Num(); }
	bool HasExpiryTicker() const { return ExpiryTicker.IsValid(); }
private:
	bool Retire(const TSharedRef<FRequest>& State, FRequestResult Result, bool bCancelHttp);
	void StartExpiryTicker();
	void StopExpiryTicker();
	TArray<TSharedRef<FRequest>> Requests;
	TFunction<double()> Now;
	FTSTicker::FDelegateHandle ExpiryTicker;
	uint64 ExpiryGeneration = 0;
	bool bStopped = false;
};
}
