// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Tools/NeoStackToolRegistry.h"
#include "Tools/ExecuteNeoStackLuaTool.h"
#include "EntitlementClient.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
class FRegistryHandleFixture final : public FNeoStackToolBase
{
public:
	explicit FRegistryHandleFixture(FString InName, bool bInSynchronous = false)
		: Name(MoveTemp(InName)), bSynchronous(bInSynchronous) {}
	FString GetName() const override { return Name; }
	FString GetDescription() const override { return TEXT("Owned registry dispatch fixture; no editor changes."); }
	TSharedPtr<FJsonObject> GetInputSchema() const override { return MakeShared<FJsonObject>(); }
	bool IsReadOnly() const override { return true; }
	bool IsSynchronous() const override { return bSynchronous; }
	void Execute(const TSharedPtr<FJsonObject>&, const FResultCallback& Callback) override
	{
		++DirectCalls;
		Start(FGuid(), Callback);
	}
	void ExecuteWithHandle(const FGuid& Id, const TSharedPtr<FJsonObject>&, const FResultCallback& Callback) override
	{
		DeliveredHandles.Add(Id);
		Start(Id, Callback);
	}
	void Cancel() override { ++GlobalCancels; }
	void CancelHandle(const FGuid& Id) override
	{
		CancelledHandles.Add(Id);
		if (Active && Id.IsValid() && Id == ActiveHandle)
		{
			++UnderlyingStops;
			Finish(FToolResult::Cancelled());
		}
	}
	void Finish(const FToolResult& Result)
	{
		auto Callback = MoveTemp(Active);
		ActiveHandle.Invalidate();
		if (Callback) Callback(Result);
	}
	void Clear() { Active = nullptr; ActiveHandle.Invalidate(); }
	FString Name;
	TArray<FGuid> DeliveredHandles, CancelledHandles;
	FResultCallback Active;
	FGuid ActiveHandle;
	int32 DirectCalls = 0, GlobalCancels = 0, UnderlyingStops = 0;
	bool bInline = false;
private:
	void Start(const FGuid& Id, const FResultCallback& Callback)
	{
		ActiveHandle = Id; Active = Callback;
		if (bSynchronous || bInline) Finish(FToolResult::Ok(TEXT("owned completion")));
	}
	bool bSynchronous;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FToolRegistryHandleDispatchTest, "NeoStack.Tools.Registry.HandleDispatchAndCancellation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FToolRegistryHandleDispatchTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Registry is available without changing authentication"), FEntitlementClient::Get().IsEntitled())) return false;
	auto& Registry = FNeoStackToolRegistry::Get();
	const FString Owner = TEXT("registry-handle-fixture-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const auto Tool = MakeShared<FRegistryHandleFixture>(Owner + TEXT("-async"));
	const auto Sync = MakeShared<FRegistryHandleFixture>(Owner + TEXT("-sync"), true);
	const auto Registration = Registry.RegisterOwned(Owner, Tool), SyncRegistration = Registry.RegisterOwned(Owner, Sync);
	const auto Args = MakeShared<FJsonObject>();
	TArray<FNeoStackToolHandle> Handles;
	int32 FirstReplies = 0, SecondReplies = 0, InlineReplies = 0, SyncReplies = 0;
	bool bFirstSucceeded = true, bSecondSucceeded = false;
	ON_SCOPE_EXIT
	{
		for (const auto& Handle : Handles) Registry.CancelExecute(Handle);
		Tool->Clear(); Sync->Clear();
		Registry.Unregister(Registration.RegistrationId); Registry.Unregister(SyncRegistration.RegistrationId);
	};
	AddExpectedMessagePlain(TEXT("[AIK] Tool '") + Tool->Name + TEXT("' failed: Tool execution was cancelled."),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	const auto First = Registry.Execute(Tool->Name, Args, [&](const FToolResult& R) { ++FirstReplies; bFirstSucceeded = R.bSuccess; });
	Handles.Add(First);
	TestTrue(TEXT("Async body receives the returned registry handle before Execute returns"), First.IsValid()
		&& Tool->DeliveredHandles.Num() == 1 && Tool->DeliveredHandles[0] == First.Id && Registry.IsHandleInFlight(First));
	TestEqual(TEXT("Async dispatch never falls through the legacy Execute entry"), Tool->DirectCalls, 0);
	const FNeoStackToolBase::FResultCallback LateFirst = Tool->Active;
	const auto Second = Registry.Execute(Tool->Name, Args, [&](const FToolResult& R) { ++SecondReplies; bSecondSucceeded = R.bSuccess; });
	Handles.Add(Second);
	TestTrue(TEXT("Sibling stays queued until active execution settles"), Second.IsValid() && Second.Id != First.Id
		&& Registry.IsHandleQueued(Second) && !Registry.IsHandleInFlight(Second) && Tool->DeliveredHandles.Num() == 1);
	Registry.CancelExecute(FNeoStackToolHandle{FGuid::NewGuid()});
	TestTrue(TEXT("An unrelated handle cannot stop active work"), FirstReplies == 0 && Tool->CancelledHandles.IsEmpty() && Registry.IsHandleInFlight(First));

	Registry.CancelExecute(First);
	TestTrue(TEXT("Exact CancelHandle reaches and stops the underlying operation"), Tool->CancelledHandles.Num() == 1
		&& Tool->CancelledHandles[0] == First.Id && Tool->UnderlyingStops == 1 && Tool->GlobalCancels == 0);
	TestTrue(TEXT("Canceled result settles once and retires only the first handle"), FirstReplies == 1 && !bFirstSucceeded && !Registry.IsHandleInFlight(First));
	TestTrue(TEXT("Queued sibling receives its own original registry handle"), Tool->DeliveredHandles.Num() == 2
		&& Tool->DeliveredHandles[1] == Second.Id && Tool->ActiveHandle == Second.Id && Registry.IsHandleInFlight(Second) && SecondReplies == 0);
	Registry.CancelExecute(First);
	if (LateFirst) LateFirst(FToolResult::Ok(TEXT("late first success")));
	TestTrue(TEXT("Duplicate cancellation and late completion cannot stop or settle the sibling"), Tool->CancelledHandles.Num() == 1
		&& FirstReplies == 1 && SecondReplies == 0 && Registry.IsHandleInFlight(Second));
	Tool->Finish(FToolResult::Ok(TEXT("second survived")));
	TestTrue(TEXT("Sibling completes normally after cancellation"), SecondReplies == 1 && bSecondSucceeded && !Registry.IsHandleInFlight(Second));

	Tool->bInline = true;
	const auto Inline = Registry.Execute(Tool->Name, Args, [&](const FToolResult& R) { ++InlineReplies; TestTrue(TEXT("Inline async result is preserved"), R.bSuccess); });
	Handles.Add(Inline);
	TestTrue(TEXT("Inline async kickoff still receives the exact handle and releases it"), Tool->DeliveredHandles.Num() == 3
		&& Tool->DeliveredHandles[2] == Inline.Id && InlineReplies == 1 && !Registry.IsHandleInFlight(Inline));
	const auto SyncHandle = Registry.Execute(Sync->Name, Args, [&](const FToolResult& R) { ++SyncReplies; TestTrue(TEXT("Synchronous result is preserved"), R.bSuccess); });
	Handles.Add(SyncHandle);
	TestTrue(TEXT("Synchronous safety wrapper preserves Execute semantics"), SyncReplies == 1 && Sync->DirectCalls == 1
		&& Sync->DeliveredHandles.IsEmpty() && !Registry.IsHandleInFlight(SyncHandle));
	return true;
}

namespace
{
struct FRegistryLuaCompletion
{
	FGuid DeliveredHandle;
	int32 ToolReplies = 0;
	bool bSucceeded = true;
};
class FRegistryLuaFixture final : public FExecuteNeoStackLuaTool
{
public:
	FRegistryLuaFixture(FString InName, TSharedRef<FRegistryLuaCompletion> InCompletion)
		: Name(MoveTemp(InName)), Completion(MoveTemp(InCompletion)) {}
	FString GetName() const override { return Name; }
	void ExecuteWithHandle(const FGuid& Id, const TSharedPtr<FJsonObject>& Args, const FResultCallback& Callback) override
	{
		Completion->DeliveredHandle = Id;
		FExecuteNeoStackLuaTool::ExecuteWithHandle(Id, Args, [State = Completion, Callback](const FToolResult& R)
		{
			++State->ToolReplies; State->bSucceeded = R.bSuccess;
			Callback(R);
		});
	}
private:
	FString Name;
	TSharedRef<FRegistryLuaCompletion> Completion;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FToolRegistryLuaCancellationTest, "NeoStack.Tools.Registry.LuaRunnerCancellation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FToolRegistryLuaCancellationTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Registry is available without changing authentication"), FEntitlementClient::Get().IsEntitled())) return false;
	auto& Registry = FNeoStackToolRegistry::Get();
	const FString Owner = TEXT("registry-lua-cancel-fixture-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const auto Completion = MakeShared<FRegistryLuaCompletion>();
	const auto Tool = MakeShared<FRegistryLuaFixture>(Owner, Completion);
	const auto Registration = Registry.RegisterOwned(Owner, Tool);
	TArray<FNeoStackToolHandle> Handles;
	int32 Replies = 0; bool bSucceeded = true; FString Output;
	ON_SCOPE_EXIT
	{
		for (const auto& Handle : Handles) Registry.CancelExecute(Handle);
		Tool->Cancel(); // Also tears down an incorrectly keyed runner if this regression fails.
		Registry.Unregister(Registration.RegistrationId);
	};
	// Deliberate bare yield: no provider, ticker, asset or engine operation is started.
	AddExpectedMessagePlain(TEXT("Lua coroutine yielded with no pending await. Script will hang until cancelled."),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("[AIK] Tool '") + Owner + TEXT("' failed:"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const auto Args = MakeShared<FJsonObject>(); Args->SetStringField(TEXT("script"), TEXT("coroutine.yield(); return 'must not resume'"));
	const auto Handle = Registry.Execute(Owner, Args, [&](const FToolResult& R) { ++Replies; bSucceeded = R.bSuccess; Output = R.Output; });
	Handles.Add(Handle);
	TestTrue(TEXT("Real Lua runner receives the exact registered handle and remains yielded"), Handle.IsValid()
		&& Completion->DeliveredHandle == Handle.Id && Completion->ToolReplies == 0 && Replies == 0 && Registry.IsHandleInFlight(Handle));
	Registry.CancelExecute(Handle);
	TestTrue(TEXT("Cancellation completes the actual Lua runner, not only the registry response"), Completion->ToolReplies == 1
		&& !Completion->bSucceeded && Replies == 1 && !bSucceeded && !Registry.IsHandleInFlight(Handle));
	Registry.CancelExecute(Handle); Tool->Cancel();
	TestTrue(TEXT("Runner and registry cancellation are idempotent"), Completion->ToolReplies == 1 && Replies == 1);
	Args->SetStringField(TEXT("script"), TEXT("return 'owned runner ready'"));
	const auto Next = Registry.Execute(Owner, Args, [&](const FToolResult& R) { ++Replies; bSucceeded = R.bSuccess; Output = R.Output; });
	Handles.Add(Next);
	TestTrue(TEXT("A benign Lua call survives cancellation and receives a fresh handle"), Next.Id != Handle.Id
		&& Completion->DeliveredHandle == Next.Id && Completion->ToolReplies == 2 && Completion->bSucceeded
		&& Replies == 2 && bSucceeded && Output.Contains(TEXT("[return] owned runner ready")) && !Registry.IsHandleInFlight(Next));
	return true;
}
#endif
