// Copyright 2026 Betide Studio. All Rights Reserved.
#include "MCPToolTimeoutScheduler.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include <atomic>

struct FMCPToolTimeoutState : FRunnable
{
    struct FDeadline
    {
        double Time = 0; // zero keeps the response ticket but disables timeout
        bool bReady = false;
        TUniqueFunction<void()> Callback;
    };
    FCriticalSection Lock;
    TMap<uint64, FDeadline> Pending;
    uint64 NextId = 0;
    int32 Capacity = 256;
    int32 ReadyCount = 0;
    int32 TimedCount = 0;
    FTSTicker::FDelegateHandle DrainTicker; // owned and changed only on GT
    std::atomic<bool> bStopping{false};
    FEvent* Wake = FPlatformProcess::GetSynchEventFromPool(false);
    ~FMCPToolTimeoutState() { if (Wake) FPlatformProcess::ReturnSynchEventToPool(Wake); }

    void ReleaseIdleTicker()
    {
        check(IsInGameThread());
        // The worker only changes readiness, never TimedCount. Disabled-timeout
        // tickets need no game-thread polling, even while they remain pending.
        if (TimedCount == 0)
        {
            FTSTicker::RemoveTicker(DrainTicker); DrainTicker.Reset();
        }
    }

    virtual uint32 Run() override
    {
        while (!bStopping.load())
        {
            bool HasDue = false;
            uint32 WaitMilliseconds = MAX_uint32;
            {
                FScopeLock Guard(&Lock);
                if (bStopping.load()) break;
                const double Now = FPlatformTime::Seconds();
                uint64 First = 0;
                double Nearest = TNumericLimits<double>::Max();
                // Capacity bounds this scan, including requests with no timeout.
                for (const auto& Pair : Pending)
                    if (!Pair.Value.bReady && Pair.Value.Time > 0 && Pair.Value.Time < Nearest) { First = Pair.Key; Nearest = Pair.Value.Time; }
                if (First && Nearest <= Now)
                {
                    // Claim expiry without touching HTTP captures. Even before
                    // GT delivery, a late normal result may no longer respond.
                    Pending.FindChecked(First).bReady = true; ++ReadyCount; HasDue = true;
                }
                else if (First)
                {
                    const double Milliseconds = FMath::Clamp((Nearest - Now) * 1000.0 + 1.0, 1.0, double(MAX_uint32 - 1));
                    WaitMilliseconds = static_cast<uint32>(Milliseconds);
                }
            }
            if (!HasDue) Wake->Wait(WaitMilliseconds);
        }
        return 0;
    }

    int32 DrainReady()
    {
        check(IsInGameThread());
        const double Deadline = FPlatformTime::Seconds() + 0.002;
        int32 Delivered = 0;
        while (Delivered < 16)
        {
            FDeadline Due;
            {
                FScopeLock Guard(&Lock);
                if (bStopping.load() || ReadyCount == 0) break;
                uint64 First = 0;
                for (const auto& Pair : Pending) if (Pair.Value.bReady) { First = Pair.Key; break; }
                check(First);
                Due = MoveTemp(Pending.FindChecked(First)); Pending.Remove(First); --ReadyCount; --TimedCount;
            }
            // HTTP responses and their default-mode shared/weak captures are
            // invoked and released only on their owning game thread. A callback
            // can stop the service; the next iteration then sees bStopping.
            if (Due.Callback) Due.Callback();
            ++Delivered;
            if (FPlatformTime::Seconds() >= Deadline) break;
        }
        ReleaseIdleTicker();
        return Delivered;
    }
};

bool FMCPToolResponseTicket::TryComplete() const
{
    check(IsInGameThread());
    const auto Pinned = Owner.Pin();
    if (!Pinned || !Id) return false;
    FMCPToolTimeoutState::FDeadline Removed;
    {
        FScopeLock Guard(&Pinned->Lock);
        if (Pinned->bStopping.load()) return false;
        auto* Existing = Pinned->Pending.Find(Id);
        if (!Existing || Existing->bReady) return false;
        if (Existing->Time > 0) --Pinned->TimedCount;
        Removed = MoveTemp(*Existing); Pinned->Pending.Remove(Id);
        Pinned->Wake->Trigger();
    }
    Pinned->ReleaseIdleTicker();
    // Release captures after dropping the registry lock, including on normal
    // completion. No dormant HTTP callback survives until the original deadline.
    return true;
}

FMCPToolTimeoutScheduler::FMCPToolTimeoutScheduler() = default;
FMCPToolTimeoutScheduler::~FMCPToolTimeoutScheduler() { Shutdown(); }
bool FMCPToolTimeoutScheduler::Start(int32 MaxPending)
{
    check(IsInGameThread());
    if (Worker) return true;
    State = MakeShared<FMCPToolTimeoutState, ESPMode::ThreadSafe>();
    State->Capacity = FMath::Clamp(MaxPending, 1, 256);
    if (!State->Wake) { State.Reset(); return false; }
    Worker.Reset(FRunnableThread::Create(State.Get(), TEXT("NeoStackMCPDeadlines"), 256 * 1024, TPri_BelowNormal));
    if (!Worker) { State.Reset(); return false; }
    return true;
}
FMCPToolResponseTicket FMCPToolTimeoutScheduler::Register(double TimeoutSeconds, TUniqueFunction<void()>&& OnTimeout)
{
    check(IsInGameThread());
    FMCPToolResponseTicket Ticket;
    if (!State || !FMath::IsFinite(TimeoutSeconds) || TimeoutSeconds < 0) return Ticket;
    {
        FScopeLock Guard(&State->Lock);
        if (State->bStopping.load() || State->Pending.Num() >= State->Capacity) return Ticket;
        Ticket.Id = ++State->NextId; Ticket.Owner = State;
        auto& Deadline = State->Pending.Add(Ticket.Id);
        Deadline.Time = TimeoutSeconds > 0 ? FPlatformTime::Seconds() + TimeoutSeconds : 0;
        if (TimeoutSeconds > 0) ++State->TimedCount;
        Deadline.Callback = MoveTemp(OnTimeout);
        State->Wake->Trigger();
    }
    if (TimeoutSeconds > 0 && !State->DrainTicker.IsValid())
    {
        const TWeakPtr<FMCPToolTimeoutState, ESPMode::ThreadSafe> WeakState = State;
        State->DrainTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakState](float)
        {
            const auto Pinned = WeakState.Pin();
            if (!Pinned || Pinned->bStopping.load()) return false;
            Pinned->DrainReady();
            return !Pinned->bStopping.load() && Pinned->DrainTicker.IsValid();
        }));
    }
    return Ticket;
}
int32 FMCPToolTimeoutScheduler::DrainReady()
{
    const auto Pinned = State;
    return Pinned ? Pinned->DrainReady() : 0;
}
void FMCPToolTimeoutScheduler::Shutdown()
{
    if (!State) return;
    check(IsInGameThread());
    TMap<uint64, FMCPToolTimeoutState::FDeadline> Abandoned;
    {
        FScopeLock Guard(&State->Lock);
        State->bStopping.store(true);
        Abandoned = MoveTemp(State->Pending);
        State->Pending.Reset(); State->ReadyCount = 0; State->TimedCount = 0;
    }
    State->ReleaseIdleTicker();
    State->Wake->Trigger();
    if (Worker) { Worker->WaitForCompletion(); Worker.Reset(); }
    State.Reset();
    // Abandoned callback captures are destroyed here, before module shutdown
    // can invalidate the server, HTTP module or executable code they refer to.
}
int32 FMCPToolTimeoutScheduler::GetReadyCount() const
{
    if (!State) return 0;
    FScopeLock Guard(&State->Lock); return State->ReadyCount;
}
int32 FMCPToolTimeoutScheduler::GetPendingCount() const
{
    if (!State) return 0;
    FScopeLock Guard(&State->Lock); return State->Pending.Num();
}
#if WITH_DEV_AUTOMATION_TESTS
bool FMCPToolTimeoutScheduler::IsDrainTickerActiveForTest() const
{
    check(IsInGameThread());
    return State && State->DrainTicker.IsValid();
}
#endif
