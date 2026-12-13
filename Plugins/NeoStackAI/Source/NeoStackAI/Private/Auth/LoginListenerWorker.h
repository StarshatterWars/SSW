// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "AgentRuntime/ReplayProjectionWorker.h"

class FSocket;
class ISocketSubsystem;
namespace NeoStackAuthAsync
{
enum class ECallbackVerdict : uint8 { Accepted, Rejected, Foreign };
// Existing redirect-state/query semantics, independent of credentials or HTTP.
ECallbackVerdict ParseCallbackQuery(const FString& Query, const FString& ExpectedState, FString& CodeOrError);

struct FLoginListenerInput
{
	FSocket* Listener = nullptr;
	ISocketSubsystem* Sockets = nullptr;
	FString State;
	double TimeoutSeconds = 15.0 * 60.0;
	~FLoginListenerInput();
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<void()> AcceptedProbe;
	TFunction<void()> PartialRequestProbe;
	TFunction<void()> RetirementProbe;
#endif
};
struct FLoginListenerResult
{
	bool bCompleted = false, bOk = false;
	FString CodeOrError;
};

// Separate auth lane: never puts a browser wait on the runtime replay lane.
// Accepted inputs/callables (including cancelled jobs) retire on the worker;
// Shutdown joins their destruction rather than merely waiting for a future.
class FLoginListenerWorker
{
public:
	TFuture<FLoginListenerResult> TryStart(TUniquePtr<FLoginListenerInput>& Input,
		const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Eligibility);
	void Shutdown() { Lane.Shutdown(); }
	int32 Num() const { return Lane.GetOutstandingJobs(); }
	bool IsStopping() const { return Lane.IsStopping(); }
private:
	FReplayProjectionWorker Lane{2};
};
}
