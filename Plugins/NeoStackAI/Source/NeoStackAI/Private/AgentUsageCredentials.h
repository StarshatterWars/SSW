// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "HAL/Runnable.h"
#include <atomic>

class FEvent;
class FRunnableThread;

struct FAgentUsageCredentialResult
{
	FString AccessToken, AccountId, RateLimitTier, ErrorMessage;
	double ExpiresAtEpochMs = 0;
	bool bIsValid = false;
};

struct FAgentUsageCredentialControl
{
	std::atomic<bool> Cancelled{false};
	double Deadline = 0;
	bool IsStopped() const { return Cancelled.load() || FPlatformTime::Seconds() >= Deadline; }
};

struct FAgentUsageCredentialJob
{
	uint64 Ticket = 0;
	bool bClaude = false;
	TSharedRef<FAgentUsageCredentialControl, ESPMode::ThreadSafe> Control = MakeShared<FAgentUsageCredentialControl, ESPMode::ThreadSafe>();
	FAgentUsageCredentialResult Result;
};

/** One owned thread. No UObject, monitor, HTTP or game-thread callback on it. */
class FAgentUsageCredentialWorker final : public FRunnable
{
public:
	using FReader = TFunction<FAgentUsageCredentialResult(bool, const FAgentUsageCredentialControl&)>;
	explicit FAgentUsageCredentialWorker(FReader InReader = {});
	~FAgentUsageCredentialWorker();
	bool Enqueue(const TSharedRef<FAgentUsageCredentialJob, ESPMode::ThreadSafe>& Job);
	TArray<TSharedRef<FAgentUsageCredentialJob, ESPMode::ThreadSafe>> TakeCompleted();
	void Shutdown();
	static constexpr int32 MaxJobs = 4;
	static constexpr int32 MaxCredentialBytes = 256 * 1024;
	static constexpr double CredentialTimeoutSeconds = 10;
	static FAgentUsageCredentialResult Read(bool bClaude, const FAgentUsageCredentialControl& Control);
	static FAgentUsageCredentialResult Parse(bool bClaude, const FString& Json);
	// Explicit-path seam used by the file-cap fixture, never by the native view.
	static bool ReadFile(const FString& Path, const FAgentUsageCredentialControl& Control, FString& OutJson, FString& OutError);

private:
	virtual uint32 Run() override;
	FReader Reader;
	FEvent* Wake = nullptr;
	FRunnableThread* Thread = nullptr;
	FCriticalSection Mutex;
	TArray<TSharedRef<FAgentUsageCredentialJob, ESPMode::ThreadSafe>> Pending, Completed;
	TSharedPtr<FAgentUsageCredentialJob, ESPMode::ThreadSafe> Active;
	int32 Retained = 0;
	std::atomic<bool> Stopping{false};
};
