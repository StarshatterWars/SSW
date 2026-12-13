// Copyright 2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/TaskGraphInterfaces.h"
#include "Lua/NeoLuaState.h"
#include "Misc/AutomationTest.h"
#include "HAL/PlatformTime.h"

extern "C"
{
#include "lua.h"
}

namespace
{
struct FLuaDispatchFixture
{
	TArray<TSharedPtr<FNeoLuaState>> Runners;
	int32 Completed = 0;
	int32 Pushed = 0;
	bool bStartedInsideTask = false;
	bool bAllSegmentsOutsideTasks = true;
	bool bResultsCorrect = true;
	double Deadline = FPlatformTime::Seconds() + 10.0;
};

class FWaitForLuaDispatch final : public IAutomationLatentCommand
{
public:
	FWaitForLuaDispatch(FAutomationTestBase* InTest, TSharedRef<FLuaDispatchFixture> InFixture)
		: Test(InTest), Fixture(InFixture) {}
	bool Update() override
	{
		if (Fixture->Completed < 3 && FPlatformTime::Seconds() < Fixture->Deadline) return false;
		Test->TestTrue(TEXT("fixture entered a real named-thread task"), Fixture->bStartedInsideTask);
		Test->TestEqual(TEXT("each script completes exactly once"), Fixture->Completed, 3);
		Test->TestEqual(TEXT("duplicate/cancelled awaits do not push values"), Fixture->Pushed, 1);
		Test->TestTrue(TEXT("start and resume execute outside task processing"), Fixture->bAllSegmentsOutsideTasks);
		Test->TestTrue(TEXT("return values and cancellation survive dispatch"), Fixture->bResultsCorrect);
		for (const TSharedPtr<FNeoLuaState>& Runner : Fixture->Runners) Runner->Cancel();
		return true;
	}
private:
	FAutomationTestBase* Test;
	TSharedRef<FLuaDispatchFixture> Fixture;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackLuaDispatchTest,
	"NeoStackAI.Lua.TaskGraphDispatchSurvival",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackLuaDispatchTest::RunTest(const FString& Parameters)
{
	const TSharedRef<FLuaDispatchFixture> Fixture = MakeShared<FLuaDispatchFixture>();
	// Weak callbacks avoid a fixture -> runner -> completion ownership cycle.
	const TWeakPtr<FLuaDispatchFixture> Weak = Fixture;
	FFunctionGraphTask::CreateAndDispatchWhenReady([Fixture, Weak]()
	{
		Fixture->bStartedInsideTask = FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread);
		const FScriptResult Sync = FNeoLuaState::ExecuteSyncBlocking(TEXT("return 'trusted read'"));
		Fixture->bResultsCorrect &= Sync.bSuccess && Sync.ReturnValue == TEXT("trusted read");
		for (int32 Case = 0; Case < 3; ++Case)
		{
			const TSharedPtr<FNeoLuaState> Runner = MakeShared<FNeoLuaState>();
			Fixture->Runners.Add(Runner);
			const FGuid Token = Runner->RegisterAwait();
			Runner->Execute(Case == 0 ? TEXT("return 'started'") : TEXT("return coroutine.yield()"),
				[Weak, Case](FScriptResult Result)
				{
					if (const TSharedPtr<FLuaDispatchFixture> State = Weak.Pin())
					{
						++State->Completed;
						if (Case != 2) State->bAllSegmentsOutsideTasks &= !FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread);
						State->bResultsCorrect &= Case == 2 ? (!Result.bSuccess && Result.Error == TEXT("Cancelled"))
							: (Result.bSuccess && Result.ReturnValue == (Case == 0 ? TEXT("started") : TEXT("resumed")));
					}
				});
			Fixture->bResultsCorrect &= Fixture->Completed == 0;
			if (Case == 2) Runner->Cancel();
			if (Case != 0)
			{
				for (int32 Duplicate = 0; Duplicate < 2; ++Duplicate)
				{
					Runner->FireAwait(Token, [Weak](lua_State* L)
					{
						if (const TSharedPtr<FLuaDispatchFixture> State = Weak.Pin())
						{
							++State->Pushed;
							State->bAllSegmentsOutsideTasks &= !FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread);
						}
						lua_pushstring(L, "resumed");
						return 1;
					});
				}
			}
		}
	}, TStatId(), nullptr, ENamedThreads::GameThread);
	ADD_LATENT_AUTOMATION_COMMAND(FWaitForLuaDispatch(this, Fixture));
	return true;
}

#endif
