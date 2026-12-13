// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Containers/Ticker.h"

struct FMCPToolTimeoutState;
class FRunnableThread;

// A response ticket outlives its server safely. Normal completion removes its
// pending entry; deadline detection marks it ready in place. A ready entry
// rejects normal completion and is delivered once by the game-thread drain.
struct FMCPToolResponseTicket
{
    bool IsValid() const { return Id != 0; }
    bool TryComplete() const;
private:
    friend class FMCPToolTimeoutScheduler;
    uint64 Id = 0;
    TWeakPtr<FMCPToolTimeoutState, ESPMode::ThreadSafe> Owner;
};

// One interruptible worker only marks expired requests. An owned core ticker
// drains callbacks on the game thread, outside the registry lock. HTTPServer's
// connection callbacks are not thread safe; delivery waits if the GT is blocked.
// Pending and expired requests share one bounded registry. Public methods and
// normal ticket completion run on GT, including destruction of HTTP captures.
class FMCPToolTimeoutScheduler
{
public:
    FMCPToolTimeoutScheduler();
    ~FMCPToolTimeoutScheduler();
    bool Start(int32 MaxPending = 256);
    FMCPToolResponseTicket Register(double TimeoutSeconds, TUniqueFunction<void()>&& OnTimeout);
    int32 DrainReady();
    void Shutdown();
    int32 GetPendingCount() const;
    int32 GetReadyCount() const;
#if WITH_DEV_AUTOMATION_TESTS
    bool IsDrainTickerActiveForTest() const;
#endif
private:
    TSharedPtr<FMCPToolTimeoutState, ESPMode::ThreadSafe> State;
    TUniquePtr<FRunnableThread> Worker;
};
