// Copyright 2026 Betide Studio. All Rights Reserved.
#include "MCPToolTimeoutScheduler.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include <atomic>

namespace
{
struct FTimeoutTestSignal
{
    FEvent* Event = FPlatformProcess::GetSynchEventFromPool(true);
    std::atomic<int32> Calls{0};
    std::atomic<bool> bGameThread{true};
    ~FTimeoutTestSignal() { FPlatformProcess::ReturnSynchEventToPool(Event); }
    void Signal() { bGameThread.store(IsInGameThread()); Calls.fetch_add(1); Event->Trigger(); }
};
bool WaitForReady(FMCPToolTimeoutScheduler& Scheduler, int32 Count)
{
    const double Deadline = FPlatformTime::Seconds() + 5.0;
    while (Scheduler.GetReadyCount() < Count && FPlatformTime::Seconds() < Deadline) FPlatformProcess::Sleep(0.001f);
    return Scheduler.GetReadyCount() >= Count;
}
struct FGameThreadCapture
{
    explicit FGameThreadCapture(TSharedRef<FTimeoutTestSignal, ESPMode::ThreadSafe> InReleased) : Released(InReleased) {}
    ~FGameThreadCapture() { Released->Signal(); }
    TSharedRef<FTimeoutTestSignal, ESPMode::ThreadSafe> Released;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPTimeoutCompletionTest, "NeoStack.MCP.Timeout.CompletionAndCapacity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPTimeoutCompletionTest::RunTest(const FString&)
{
    FMCPToolTimeoutScheduler Scheduler;
    if (!TestTrue(TEXT("Isolated deadline worker starts"), Scheduler.Start(2))) return false;
    TestFalse(TEXT("Idle worker does not register a drain ticker"), Scheduler.IsDrainTickerActiveForTest());
    const auto IdleTicket = Scheduler.Register(0, [] {});
    TestFalse(TEXT("Disabled-timeout tickets need no game-thread polling"), Scheduler.IsDrainTickerActiveForTest());
    TSharedPtr<FTimeoutTestSignal, ESPMode::ThreadSafe> Capture = MakeShared<FTimeoutTestSignal, ESPMode::ThreadSafe>();
    const TWeakPtr<FTimeoutTestSignal, ESPMode::ThreadSafe> WeakCapture = Capture;
    const auto Completed = Scheduler.Register(3600, [Capture] { Capture->Signal(); });
    TestTrue(TEXT("Timed admission starts the drain ticker"), Scheduler.IsDrainTickerActiveForTest());
    Capture.Reset();
    TestTrue(TEXT("Long deadline initially owns its HTTP-like callback capture"), WeakCapture.IsValid());
    TestTrue(TEXT("Normal completion wins exactly once"), Completed.TryComplete());
    TestFalse(TEXT("A duplicate tool result cannot respond again"), Completed.TryComplete());
    TestFalse(TEXT("Normal completion immediately releases callback captures"), WeakCapture.IsValid());
    TestEqual(TEXT("Normal completion removes only the timed deadline"), Scheduler.GetPendingCount(), 1);
    TestFalse(TEXT("Last timed completion releases polling despite disabled-timeout tickets"), Scheduler.IsDrainTickerActiveForTest());
    TestTrue(TEXT("Disabled-timeout ticket still completes after polling stops"), IdleTicket.TryComplete());

    const auto First = Scheduler.Register(3600, [] {});
    TestTrue(TEXT("Later timed work restarts the drain ticker"), Scheduler.IsDrainTickerActiveForTest());
    const auto NoTimeout = Scheduler.Register(0, [] {});
    TestTrue(TEXT("Disabled timeouts retain a shutdown-cancellable response ticket"), NoTimeout.IsValid());
    TestFalse(TEXT("Pending response registry enforces its finite capacity"), Scheduler.Register(1, [] {}).IsValid());
    TestTrue(TEXT("Completing a request frees admission capacity"), First.TryComplete());
    const auto Admitted = Scheduler.Register(3600, [] {});
    TestTrue(TEXT("Freed capacity can admit another request"), Admitted.IsValid());
    Scheduler.Shutdown();
    TestFalse(TEXT("Shutdown clears ticker ownership"), Scheduler.IsDrainTickerActiveForTest());
    TestFalse(TEXT("Shutdown invalidates disabled-timeout requests too"), NoTimeout.TryComplete());
    TestFalse(TEXT("Shutdown invalidates pending timed requests"), Admitted.TryComplete());
    TestFalse(TEXT("Registration after shutdown cannot silently restart work"), Scheduler.Register(1, [] {}).IsValid());
    TestTrue(TEXT("Explicit server restart creates a fresh worker generation"), Scheduler.Start());
    const auto Fresh = Scheduler.Register(3600, [] {});
    TestFalse(TEXT("Previous generation ticket cannot consume a fresh request"), Admitted.TryComplete());
    TestTrue(TEXT("Fresh generation request still completes"), Fresh.TryComplete());
    Scheduler.Shutdown();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPTimeoutNearestTest, "NeoStack.MCP.Timeout.NearestDeadline",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPTimeoutNearestTest::RunTest(const FString&)
{
    FMCPToolTimeoutScheduler Scheduler;
    if (!TestTrue(TEXT("Isolated deadline worker starts"), Scheduler.Start())) return false;
    const auto FarSignal = MakeShared<FTimeoutTestSignal, ESPMode::ThreadSafe>();
    const auto NearSignal = MakeShared<FTimeoutTestSignal, ESPMode::ThreadSafe>();
    const auto Far = Scheduler.Register(3600, [FarSignal] { FarSignal->Signal(); });
    // Give the worker a chance to enter its long event wait. Registering the
    // nearer deadline must interrupt it, with no Slate/game-thread pumping.
    FPlatformProcess::Sleep(0.01f);
    const auto Near = Scheduler.Register(0.02, [NearSignal] { NearSignal->Signal(); });
    TestTrue(TEXT("New nearest deadline is detected while the game thread is blocked"), WaitForReady(Scheduler, 1));
    TestEqual(TEXT("Deadline detection never invokes an HTTP callback on its worker"), NearSignal->Calls.load(), 0);
    TestFalse(TEXT("Late tool result is rejected even before the timeout response drains"), Near.TryComplete());
    TestEqual(TEXT("One ready response drains"), Scheduler.DrainReady(), 1);
    TestTrue(TEXT("Timeout response delivery runs on the game thread"), NearSignal->bGameThread.load());
    TestEqual(TEXT("Timeout callback fires exactly once"), NearSignal->Calls.load(), 1);
    TestEqual(TEXT("A repeated drain cannot redeliver the response"), Scheduler.DrainReady(), 0);
    TestEqual(TEXT("A later deadline is still pending"), FarSignal->Calls.load(), 0);
    TestTrue(TEXT("Later deadline can still complete normally"), Far.TryComplete());
    Scheduler.Shutdown();
    TestEqual(TEXT("Stopping does not redeliver a timeout"), NearSignal->Calls.load(), 1);
    TestEqual(TEXT("Cancelled later callback never runs"), FarSignal->Calls.load(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPTimeoutShutdownTest, "NeoStack.MCP.Timeout.ShutdownLifetime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPTimeoutShutdownTest::RunTest(const FString&)
{
    FMCPToolTimeoutScheduler Scheduler;
    if (!TestTrue(TEXT("Isolated deadline worker starts"), Scheduler.Start())) return false;
    TSharedPtr<FTimeoutTestSignal, ESPMode::ThreadSafe> Captured = MakeShared<FTimeoutTestSignal, ESPMode::ThreadSafe>();
    const TWeakPtr<FTimeoutTestSignal, ESPMode::ThreadSafe> WeakCaptured = Captured;
    const auto Pending = Scheduler.Register(24 * 3600, [Captured] { Captured->Signal(); });
    Captured.Reset();
    const double Start = FPlatformTime::Seconds();
    Scheduler.Shutdown();
    const double Milliseconds = (FPlatformTime::Seconds() - Start) * 1000.0;
    TestTrue(TEXT("Shutdown wakes the deadline wait instead of waiting for hours"), Milliseconds < 1000.0);
    TestFalse(TEXT("Shutdown releases all pending module callback captures"), WeakCaptured.IsValid());
    TestFalse(TEXT("Late completion stays ineligible after worker destruction"), Pending.TryComplete());
    AddInfo(FString::Printf(TEXT("MCPDeadlineShutdown pendingDeadlineHours=24 elapsedMs=%.3f"), Milliseconds));

    // Expiry retains HTTP captures in the bounded map until GT delivery or
    // shutdown; worker detection must never copy/release default-mode owners.
    TestTrue(TEXT("Worker restarts for the queued-response lifetime fixture"), Scheduler.Start());
    const auto Released = MakeShared<FTimeoutTestSignal, ESPMode::ThreadSafe>();
    const auto Response = MakeShared<FTimeoutTestSignal, ESPMode::ThreadSafe>();
    TSharedPtr<FGameThreadCapture> HttpCapture = MakeShared<FGameThreadCapture>(Released);
    const TWeakPtr<FGameThreadCapture> WeakHttpCapture = HttpCapture;
    const auto Ready = Scheduler.Register(0.01, [HttpCapture, Response] { Response->Signal(); });
    HttpCapture.Reset();
    TestTrue(TEXT("Worker detects the request awaiting game-thread delivery"), WaitForReady(Scheduler, 1));
    TestTrue(TEXT("Ready response still owns its HTTP capture"), WeakHttpCapture.IsValid());
    TestEqual(TEXT("Worker has not invoked the response"), Response->Calls.load(), 0);
    Scheduler.Shutdown();
    TestFalse(TEXT("Shutdown releases ready HTTP captures before module unload"), WeakHttpCapture.IsValid());
    TestTrue(TEXT("HTTP capture destruction happens on the game thread"), Released->bGameThread.load());
    TestEqual(TEXT("HTTP capture released exactly once"), Released->Calls.load(), 1);
    TestEqual(TEXT("No queued response can drain after shutdown"), Scheduler.DrainReady(), 0);
    TestEqual(TEXT("Cancelled response callback never ran"), Response->Calls.load(), 0);
    TestFalse(TEXT("Late completion cannot consume a shutdown-cancelled ready response"), Ready.TryComplete());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPTimeoutDrainTest, "NeoStack.MCP.Timeout.GameThreadDrain",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPTimeoutDrainTest::RunTest(const FString&)
{
    FMCPToolTimeoutScheduler Scheduler;
    if (!TestTrue(TEXT("Bounded response fixture starts"), Scheduler.Start(17))) return false;
    const auto Responses = MakeShared<FTimeoutTestSignal, ESPMode::ThreadSafe>();
    for (int32 Index = 0; Index < 17; ++Index) Scheduler.Register(0.01, [Responses] { Responses->Signal(); });
    TestTrue(TEXT("All fixture deadlines expire without game-thread callbacks"), WaitForReady(Scheduler, 17));
    TestEqual(TEXT("No socket-like response runs during worker detection"), Responses->Calls.load(), 0);
    TestFalse(TEXT("Expired responses count against the same admission bound"), Scheduler.Register(1, [] {}).IsValid());
    const int32 FirstDrain = Scheduler.DrainReady();
    TestTrue(TEXT("A game-thread drain is capped at sixteen responses"), FirstDrain > 0 && FirstDrain <= 16);
    TestEqual(TEXT("Unsent responses remain owned and pending"), Scheduler.GetPendingCount(), 17 - FirstDrain);
    while (Scheduler.GetReadyCount() > 0) Scheduler.DrainReady();
    TestEqual(TEXT("Each response was delivered exactly once"), Responses->Calls.load(), 17);
    TestTrue(TEXT("The response callback runs on the game thread"), Responses->bGameThread.load());
    TestEqual(TEXT("Draining releases all pending capacity"), Scheduler.GetPendingCount(), 0);
    TestFalse(TEXT("Draining the last expired response releases the ticker"), Scheduler.IsDrainTickerActiveForTest());

    // A slow primitive cannot be interrupted, but the 2 ms drain budget must
    // yield before beginning the next callback after that primitive returns.
    Scheduler.Register(0.01, [] { FPlatformProcess::Sleep(0.003f); });
    Scheduler.Register(0.01, [] { FPlatformProcess::Sleep(0.003f); });
    TestTrue(TEXT("New deadlines restart polling after an idle drain"), Scheduler.IsDrainTickerActiveForTest());
    TestTrue(TEXT("Budget fixture responses are ready"), WaitForReady(Scheduler, 2));
    TestEqual(TEXT("Time budget yields after one slow response"), Scheduler.DrainReady(), 1);
    TestEqual(TEXT("The next response is retained for a later tick"), Scheduler.GetReadyCount(), 1);
    Scheduler.Shutdown();

    TestTrue(TEXT("Service restarts for reentrant shutdown"), Scheduler.Start());
    const auto Abandoned = Scheduler.Register(3600, [Responses] { Responses->Signal(); });
    Scheduler.Register(0.01, [&Scheduler] { Scheduler.Shutdown(); });
    TestTrue(TEXT("Shutdown callback is ready"), WaitForReady(Scheduler, 1));
    TestEqual(TEXT("A response may shut down its owner safely while draining"), Scheduler.DrainReady(), 1);
    TestFalse(TEXT("Reentrant shutdown cancels outstanding completion gates"), Abandoned.TryComplete());
    TestEqual(TEXT("Reentrant shutdown leaves no response delivery"), Scheduler.DrainReady(), 0);
    TestFalse(TEXT("Reentrant shutdown leaves no ticker owner"), Scheduler.IsDrainTickerActiveForTest());
    return true;
}
#endif
