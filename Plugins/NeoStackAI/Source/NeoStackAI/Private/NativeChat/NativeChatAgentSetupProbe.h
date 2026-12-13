// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatBackgroundJobs.h"

namespace NeoStackNativeChat
{
// Deliberately contains no credentials, environment, arguments, models, or
// borrowed settings/provider/widget objects. Finding files is not a login test.
struct FNativeAgentProbeInput
{
	FString AgentId, RuntimeExecutable, AgentExecutable;
	bool bExactAgentFile = false;
	bool operator==(const FNativeAgentProbeInput& Other) const
	{ return AgentId == Other.AgentId && RuntimeExecutable == Other.RuntimeExecutable && AgentExecutable == Other.AgentExecutable && bExactAgentFile == Other.bExactAgentFile; }
};
struct FNativeAgentProbeResult
{
	bool bRuntimeChecked = false, bRuntimeFound = false, bAgentChecked = false, bAgentFound = false;
	FString ResolvedAgentPath;
};
FNativeAgentProbeResult CheckNativeAgentFiles(const FNativeAgentProbeInput& Input, const FBackgroundJobCancellation& Cancellation);

class FNativeAgentSetupProbe
{
public:
	using FCheck = TFunction<FNativeAgentProbeResult(const FNativeAgentProbeInput&, const FBackgroundJobCancellation&)>;
	~FNativeAgentSetupProbe() { Shutdown(); }
	bool SetInput(const FNativeAgentProbeInput& Input);
	bool Start(FNativeChatBackgroundJobs& Jobs, FCheck Check = CheckNativeAgentFiles);
	// Call only while pending; widgets own a finite completion ticker.
	bool Poll(double Now);
	void Cancel();
	void Shutdown();
	bool IsPending() const { return bPending; }
	bool HasCompletion() const { return bPending && Future.IsValid() && Future.IsReady(); }
	const TOptional<FNativeAgentProbeResult>& GetResult() const { return Result; }
	const FText& GetMessage() const { return Message; }
	const FNativeAgentProbeInput& GetInput() const { return Input; }
private:
	FBackgroundJobScope Scope;
	TFuture<TOptional<FNativeAgentProbeResult>> Future;
	FNativeAgentProbeInput Input;
	TOptional<FNativeAgentProbeResult> Result;
	FText Message;
	uint64 Generation = 0, SubmittedGeneration = 0;
	double Deadline = 0;
	bool bPending = false, bStopped = false;
};
}
