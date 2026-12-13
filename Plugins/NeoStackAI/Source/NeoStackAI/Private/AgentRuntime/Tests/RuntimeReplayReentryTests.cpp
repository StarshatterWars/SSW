// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "ACPAgentManager.h"
#include "ACPSessionManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeReplayReentryTest, "NeoStack.Runtime.ReplayReentry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimeReplayReentryTest::RunTest(const FString&)
{
    FRuntimeHostSessionBridge Bridge;
    const FString Id = TEXT("owned-replay-reentry-") + FGuid::NewGuid().ToString();
    const auto Install = [&](uint64 Generation) -> FRuntimeHostSessionBridge::FBridgeSession&
    {
        FRuntimeHostSessionBridge::FBridgeSession Value;
        Value.ReplayGeneration = Generation;
        Value.bReplaying = true;
        Value.bReplayContentStarted = true;
        Value.ReplayWriteAllowed = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
        Bridge.Sessions.Add(Id, MoveTemp(Value));
        return Bridge.Sessions.FindChecked(Id);
    };
    ON_SCOPE_EXIT { Bridge.Shutdown(); };

    Install(1);
    const FGuid FirstLifetime = Bridge.Sessions.FindChecked(Id).PlanGoalLifetime;
    int32 Finishes = 0;
    const FDelegateHandle Listener = FACPAgentManager::Get().OnAgentMessage.AddLambda(
        [&](const FString& SessionId, const FString&, const FACPSessionUpdate& Update)
        {
            if (SessionId != Id || Update.UpdateType != EACPUpdateType::HistoryReplayFinished) return;
            ++Finishes;
            TestFalse(TEXT("Finished state is committed before callback"), Bridge.Sessions.FindChecked(Id).bReplaying);
            TestTrue(TEXT("Projection gate closes before callback can send"), Bridge.Sessions.FindChecked(Id).bReplayProjectionPending);
            Bridge.Sessions.Remove(Id);
            Install(1); // Same numeric generation still requires a new lifetime check.
            Bridge.PendingResumeCwd.Add(Id, TEXT("replacement-owned-cwd"));
        });
    ON_SCOPE_EXIT { FACPAgentManager::Get().OnAgentMessage.Remove(Listener); };
    Bridge.FinishReplayAndStart(Id);
    TestEqual(TEXT("Exactly one terminal notification"), Finishes, 1);
    TestTrue(TEXT("Same-ID replacement retains its replay state"), Bridge.Sessions.FindChecked(Id).bReplaying);
    TestTrue(TEXT("Replacement has distinct lifetime"), Bridge.Sessions.FindChecked(Id).PlanGoalLifetime != FirstLifetime);
    TestFalse(TEXT("Old finish cannot install a projection gate on replacement"), Bridge.Sessions.FindChecked(Id).bReplayProjectionPending);
    TestEqual(TEXT("Old finish cannot enqueue storage work"), Bridge.ReplayProjectionJobs.Num(), 0);
    TestFalse(TEXT("Old finish cannot start a provider"), Bridge.Client.IsValid());

    auto Manager = FACPSessionManager::CreateWithoutStorageForTest();
    TArray<FACPChatMessage> Seed;
    FACPChatMessage Message;
    FACPContentBlock Block; Block.Text = TEXT("owned cached text");
    Message.ContentBlocks.Add(MoveTemp(Block)); Seed.Add(MoveTemp(Message));
    TestTrue(TEXT("Isolated cached session seeded"), Manager->SeedSessionForTest(Id, MoveTemp(Seed)));
    Manager->SetSessionLoadingHistory(Id, true);
    Manager->SetSessionConnected(Id, true);
    Install(2);
    const auto OldEligibility = Bridge.Sessions.FindChecked(Id).ReplayWriteAllowed;
    const FGuid Lifetime = Bridge.Sessions.FindChecked(Id).PlanGoalLifetime;
    int32 Errors = 0, StaleFinishes = 0;
    FRuntimeHostSessionBridge::FailReplayUpdates(Bridge.Sessions.FindChecked(Id), Manager.Get(), Id,
        TEXT("synthetic incomplete replay"), [&](const FACPSessionUpdate& Update)
        {
            if (Update.UpdateType == EACPUpdateType::Error)
            {
                ++Errors;
                TestTrue(TEXT("Failure gate installed before callback"), Bridge.Sessions.FindChecked(Id).bReplayFailed);
                TestTrue(TEXT("Canonical persistence suppressed during error"), Manager->GetActiveSession(Id)->bIsLoadingHistory);
                Bridge.Sessions.Remove(Id);
                Install(3);
            }
            if (Update.UpdateType == EACPUpdateType::HistoryReplayFinished) ++StaleFinishes;
        }, [&]
        {
            const auto* Current = Bridge.Sessions.Find(Id);
            return Current && Current->PlanGoalLifetime == Lifetime && Current->ReplayGeneration == 2;
        });
    TestEqual(TEXT("One old-attempt error"), Errors, 1);
    TestEqual(TEXT("No old finish reaches replacement"), StaleFinishes, 0);
    TestFalse(TEXT("Old write token cancelled"), OldEligibility->Load());
    TestTrue(TEXT("Replacement loading is not cleared"), Manager->GetActiveSession(Id)->bIsLoadingHistory);
    TestTrue(TEXT("Replacement connection is not cleared"), Manager->GetActiveSession(Id)->bIsConnected);
    TestFalse(TEXT("Replacement bridge is not failed"), Bridge.Sessions.FindChecked(Id).bReplayFailed);

    // A close without replacement must also prevent any post-callback access.
    Install(4);
    FRuntimeHostSessionBridge::FinishReplayUpdates(Bridge.Sessions.FindChecked(Id),
        [&](const FACPSessionUpdate&) { Bridge.Sessions.Remove(Id); });
    TestFalse(TEXT("Synchronous close remains closed"), Bridge.Sessions.Contains(Id));
    return true;
}
#endif
