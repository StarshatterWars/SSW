// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "MCPServer.h"
#include "Tools/NeoStackToolRegistry.h"
#include "EntitlementClient.h"
#include "HttpServerResponse.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
struct FHttpCaptureRelease
{
	int32 Responses = 0, Releases = 0;
	bool bReleasedOnGameThread = true;
};
struct FHttpCapture
{
	explicit FHttpCapture(TSharedRef<FHttpCaptureRelease> InResult) : Result(InResult) {}
	~FHttpCapture() { ++Result->Releases; Result->bReleasedOnGameThread &= IsInGameThread(); }
	TSharedRef<FHttpCaptureRelease> Result;
};
class FDeferredMCPFixtureTool final : public FNeoStackToolBase
{
public:
	explicit FDeferredMCPFixtureTool(FString InName) : Name(MoveTemp(InName)) {}
	FString GetName() const override { return Name; }
	FString GetDescription() const override { return TEXT("Isolated MCP response ownership fixture."); }
	TSharedPtr<FJsonObject> GetInputSchema() const override { return MakeShared<FJsonObject>(); }
	bool IsSynchronous() const override { return false; }
	bool IsReadOnly() const override { return true; }
	void Execute(const TSharedPtr<FJsonObject>&, const FResultCallback& Callback) override
	{
		++Starts; Current = Callback; Late = Callback;
		if (OnExecute) OnExecute();
		if (bCompleteInline)
		{
			auto Completed = MoveTemp(Current);
			if (Completed) Completed(bReturnImage
				? FToolResult::OkWithImage(TEXT("fixture"), TEXT(""), TEXT("image/png"), 1, 1)
				: FToolResult::Ok(TEXT("fixture")));
		}
	}
	void Cancel() override
	{
		++Cancels;
		if (OnCancel) OnCancel();
		auto Cancelled = MoveTemp(Current);
		if (Cancelled) Cancelled(FToolResult::Cancelled());
	}
	void DeliverLate() { if (Late) Late(FToolResult::Ok(TEXT("late fixture"))); }
	void CompleteCurrent() { auto Callback = MoveTemp(Current); if (Callback) Callback(FToolResult::Ok(TEXT("completed fixture"))); }
	FString Name; int32 Starts = 0, Cancels = 0;
	bool bCompleteInline = false, bReturnImage = false;
	TFunction<void()> OnExecute, OnCancel;
	FResultCallback Current, Late;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPServerStopOwnershipTest, "NeoStack.MCP.Timeout.ServerOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPServerStopOwnershipTest::RunTest(const FString&)
{
	// Source/full builds can exercise the actual registry offline. Never alter
	// entitlement or start auth/network work to make this fixture green.
	if (!TestTrue(TEXT("Actual registry execution is available without changing auth"), FEntitlementClient::Get().IsEntitled())) return false;
	auto& Registry = FNeoStackToolRegistry::Get();
	const FString Owner = TEXT("mcp-stop-fixture-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const auto Tool = MakeShared<FDeferredMCPFixtureTool>(Owner + TEXT("-owned"));
	const auto Other = MakeShared<FDeferredMCPFixtureTool>(Owner + TEXT("-other"));
	const auto Registered = Registry.RegisterOwned(Owner, Tool);
	const auto OtherRegistered = Registry.RegisterOwned(Owner, Other);
	ON_SCOPE_EXIT { Registry.Unregister(Registered.RegistrationId); Registry.Unregister(OtherRegistered.RegistrationId); };
	auto Params = MakeShared<FJsonObject>(); Params->SetStringField(TEXT("name"), Tool->Name);
	const auto Result = MakeShared<FHttpCaptureRelease>();
	TWeakPtr<FHttpCapture> WeakCapture;
	auto Submit = [&](FMCPServer& Server)
	{
		const auto Capture = MakeShared<FHttpCapture>(Result); WeakCapture = Capture;
		return Server.HandleToolsCallAsync(MakeShared<FJsonValueNumber>(1), Params,
			[Capture](TUniquePtr<FHttpServerResponse>&& Response) { ++Capture->Result->Responses; });
	};
	AddExpectedMessagePlain(TEXT("[AIK] Tool '") + Tool->Name + TEXT("' failed: Tool execution was cancelled."), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 6);
	AddExpectedMessagePlain(TEXT("[AIK] Tool '") + Other->Name + TEXT("' failed: Tool execution was cancelled."), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	{
		FMCPServer Server; // no route binding, ports, provider calls or sockets
		TestTrue(TEXT("First owned async request is accepted"), Submit(Server));
		TestTrue(TEXT("Second owned request is accepted behind it"), Submit(Server));
		const auto OtherHandle = Registry.Execute(Other->Name, MakeShared<FJsonObject>(), [](const FToolResult&) {});
		ON_SCOPE_EXIT { Registry.CancelExecute(OtherHandle); };
		TestEqual(TEXT("Only the active owned tool has started"), Tool->Starts, 1);
		TestTrue(TEXT("Unrelated caller waits in the actual shared registry"), Registry.IsHandleQueued(OtherHandle));
		TestEqual(TEXT("Server owns both pending response states"), Server.ToolResponses.Num(), 2);
		TestTrue(TEXT("Pending HTTP captures remain alive until Stop"), WeakCapture.IsValid());
		Tool->OnCancel = [&Server] { Server.Stop(); };
		Server.Stop();
		Tool->OnCancel = {};
		TestEqual(TEXT("Stopped queued MCP work never starts during active cancellation"), Tool->Starts, 1);
		TestEqual(TEXT("Active MCP work was cancelled once"), Tool->Cancels, 1);
		TestEqual(TEXT("No cancelled MCP response reaches HTTP"), Result->Responses, 0);
		TestEqual(TEXT("Stop releases both HTTP captures"), Result->Releases, 2);
		TestFalse(TEXT("A tool's retained late completion cannot retain HTTP state"), WeakCapture.IsValid());
		TestTrue(TEXT("HTTP captures were released on GT"), Result->bReleasedOnGameThread);
		TestEqual(TEXT("Reentrant Stop leaves no owned responses"), Server.ToolResponses.Num(), 0);
		TestTrue(TEXT("Unrelated caller remains active after its normal queue handoff"), Registry.IsHandleInFlight(OtherHandle));
		TestEqual(TEXT("Stop does not cancel other callers"), Other->Cancels, 0);
		Tool->DeliverLate();
		TestEqual(TEXT("Late tool completion cannot reply after Stop"), Result->Responses, 0);
		int32 Rejected = 0;
		Server.HandleToolsCallAsync(MakeShared<FJsonValueNumber>(2), Params, [&Rejected](TUniquePtr<FHttpServerResponse>&&) { ++Rejected; });
		TestEqual(TEXT("New work is explicitly rejected after Stop"), Rejected, 1);
		TestEqual(TEXT("Rejected work never enters the registry"), Tool->Starts, 1);
	}
	{
		FMCPServer Server;
		Tool->bCompleteInline = true;
		TestTrue(TEXT("Inline completion still uses the actual response path"), Submit(Server));
		TestEqual(TEXT("Inline completion replies exactly once"), Result->Responses, 1);
		TestEqual(TEXT("Inline completion retires pending response ownership"), Server.ToolResponses.Num(), 0);
		TestFalse(TEXT("Inline completion immediately releases its HTTP capture"), WeakCapture.IsValid());
		Tool->DeliverLate();
		TestEqual(TEXT("Duplicate completion cannot reply"), Result->Responses, 1);
	}
	{
		FMCPServer Server;
		Tool->bCompleteInline = false;
		Tool->OnExecute = [&Server] { Server.Stop(); };
		TestTrue(TEXT("Fixture stops the server before Execute returns a handle"), Submit(Server));
		Tool->OnExecute = {};
		TestEqual(TEXT("Late-arriving handle is cancelled after Stop"), Tool->Cancels, 2);
		TestEqual(TEXT("Late handle cancellation does not respond"), Result->Responses, 1);
		TestFalse(TEXT("Kickoff Stop releases HTTP ownership"), WeakCapture.IsValid());
	}
	{
		FMCPServer Server;
		Tool->bCompleteInline = true; Tool->bReturnImage = true;
		Server.OnToolExecuted.AddLambda([&Server](const FString&, bool, const FMCPToolResult&) { Server.Stop(); });
		TestTrue(TEXT("Result listener can stop the server after the completion gate wins"), Submit(Server));
		TestEqual(TEXT("Stop during result broadcast suppresses the HTTP response"), Result->Responses, 1);
		TestFalse(TEXT("Result-broadcast Stop releases HTTP state"), WeakCapture.IsValid());
		TestEqual(TEXT("No completed response remains owned"), Server.ToolResponses.Num(), 0);
	}
	{
		FMCPServer Server;
		Tool->bCompleteInline = false; Tool->bReturnImage = false;
		const int32 Starts = Tool->Starts, Cancels = Tool->Cancels;
		int32 TaskReplies = 0;
		const FHttpResultCallback Reply = [&TaskReplies](TUniquePtr<FHttpServerResponse>&&) { ++TaskReplies; };
		Server.HandleModernToolsCallAsTask(MakeShared<FJsonValueNumber>(3), Params, Reply, false);
		Server.HandleModernToolsCallAsTask(MakeShared<FJsonValueNumber>(4), Params, Reply, false);
		TestEqual(TEXT("Task mode acknowledges both accepted tasks immediately"), TaskReplies, 2);
		TestEqual(TEXT("Only the first task-mode tool starts"), Tool->Starts, Starts + 1);
		Server.Stop();
		TestEqual(TEXT("Queued task-mode work is also cancelled before it can start"), Tool->Starts, Starts + 1);
		TestEqual(TEXT("Active task-mode work is cancelled"), Tool->Cancels, Cancels + 1);
		Tool->DeliverLate();
		TestEqual(TEXT("Late task completion cannot add another HTTP reply"), TaskReplies, 2);
	}
	{
		FMCPServer Server;
		const int32 Cancels = Tool->Cancels;
		Tool->OnExecute = [&Server] { Server.Stop(); };
		int32 TaskReplies = 0;
		Server.HandleModernToolsCallAsTask(MakeShared<FJsonValueNumber>(5), Params,
			[&TaskReplies](TUniquePtr<FHttpServerResponse>&&) { ++TaskReplies; }, false);
		Tool->OnExecute = {};
		TestEqual(TEXT("Task-mode Stop also cancels a late-arriving handle"), Tool->Cancels, Cancels + 1);
		TestEqual(TEXT("Stopped task kickoff is not acknowledged as running"), TaskReplies, 0);
	}
	TestTrue(TEXT("All fixture capture destruction remains on GT"), Result->bReleasedOnGameThread);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPServerTaskExpiryOwnershipTest, "NeoStack.MCP.Timeout.TaskExpiryOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPServerTaskExpiryOwnershipTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Actual registry execution is available without changing auth"), FEntitlementClient::Get().IsEntitled())) return false;
	auto& Registry = FNeoStackToolRegistry::Get();
	const FString Owner = TEXT("mcp-expiry-fixture-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const auto Tool = MakeShared<FDeferredMCPFixtureTool>(Owner + TEXT("-owned"));
	const auto Other = MakeShared<FDeferredMCPFixtureTool>(Owner + TEXT("-other"));
	const auto Registered = Registry.RegisterOwned(Owner, Tool);
	const auto OtherRegistered = Registry.RegisterOwned(Owner, Other);
	ON_SCOPE_EXIT { Registry.Unregister(Registered.RegistrationId); Registry.Unregister(OtherRegistered.RegistrationId); };
	auto Params = MakeShared<FJsonObject>(); Params->SetStringField(TEXT("name"), Tool->Name);
	AddExpectedMessagePlain(TEXT("[AIK] Tool '") + Tool->Name + TEXT("' failed: Tool execution was cancelled."), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 4);
	const auto ExpiredTime = [] { return FDateTime::UtcNow() + FTimespan::FromHours(2); };
	{
		FMCPServer Server; // isolated server: no routes, ports or network activity
		const auto Blocker = Registry.Execute(Other->Name, MakeShared<FJsonObject>(), [](const FToolResult&) {});
		ON_SCOPE_EXIT { Registry.CancelExecute(Blocker); };
		const int32 Starts = Tool->Starts, OtherCancels = Other->Cancels;
		int32 Replies = 0;
		Server.HandleModernToolsCallAsTask(MakeShared<FJsonValueNumber>(1), Params,
			[&Replies](TUniquePtr<FHttpServerResponse>&&) { ++Replies; }, false);
		TestEqual(TEXT("Queued task is acknowledged while unrelated caller holds the registry"), Replies, 1);
		TestEqual(TEXT("Queued MCP work has not started"), Tool->Starts, Starts);
		TestEqual(TEXT("Unexpired task remains owned"), Server.PruneExpiredTasks(FDateTime::UtcNow()), 0);
		TestEqual(TEXT("Expired queued task is retired"), Server.PruneExpiredTasks(ExpiredTime()), 1);
		Server.Stop();
		TestTrue(TEXT("Expiry and Stop leave unrelated active work intact"), Registry.IsHandleInFlight(Blocker));
		TestEqual(TEXT("Unrelated blocker is not cancelled"), Other->Cancels, OtherCancels);
		Other->CompleteCurrent();
		TestFalse(TEXT("Blocker completes through the actual registry"), Registry.IsHandleInFlight(Blocker));
		TestEqual(TEXT("Expired queued work cannot start when blocker releases after Stop"), Tool->Starts, Starts);
		TestEqual(TEXT("Expiry and Stop do not send another task acknowledgement"), Replies, 1);
	}
	{
		FMCPServer Server;
		const int32 Starts = Tool->Starts, Cancels = Tool->Cancels, OtherCancels = Other->Cancels;
		int32 Replies = 0;
		const FHttpResultCallback Reply = [&Replies](TUniquePtr<FHttpServerResponse>&&) { ++Replies; };
		Server.HandleModernToolsCallAsTask(MakeShared<FJsonValueNumber>(2), Params, Reply, false);
		Server.HandleModernToolsCallAsTask(MakeShared<FJsonValueNumber>(3), Params, Reply, false);
		const auto OtherHandle = Registry.Execute(Other->Name, MakeShared<FJsonObject>(), [](const FToolResult&) {});
		ON_SCOPE_EXIT { Registry.CancelExecute(OtherHandle); };
		TestTrue(TEXT("Unrelated caller queues behind task-mode work"), Registry.IsHandleQueued(OtherHandle));
		Tool->OnCancel = [&Server] { Server.Stop(); };
		TestEqual(TEXT("Expiry retires both active and queued task records"), Server.PruneExpiredTasks(ExpiredTime()), 2);
		Tool->OnCancel = {};
		TestEqual(TEXT("Queued expiry happens before active cancellation advances the queue"), Tool->Starts, Starts + 1);
		TestEqual(TEXT("Expired active tool is cancelled once"), Tool->Cancels, Cancels + 1);
		TestTrue(TEXT("Unrelated queued caller receives the normal handoff"), Registry.IsHandleInFlight(OtherHandle));
		TestEqual(TEXT("Expiry does not cancel the unrelated caller"), Other->Cancels, OtherCancels);
		TestEqual(TEXT("Reentrant Stop leaves no task ownership for another expiry pass"), Server.PruneExpiredTasks(ExpiredTime()), 0);
		Tool->DeliverLate();
		TestEqual(TEXT("Late expired task completion adds no HTTP reply"), Replies, 2);
		Other->CompleteCurrent();
	}
	{
		FMCPServer Server;
		const int32 Cancels = Tool->Cancels;
		Tool->OnExecute = [this, &Server, &ExpiredTime]
		{
			TestEqual(TEXT("Expiry can retire the task before Execute returns its handle"), Server.PruneExpiredTasks(ExpiredTime()), 1);
		};
		int32 Replies = 0;
		Server.HandleModernToolsCallAsTask(MakeShared<FJsonValueNumber>(4), Params,
			[&Replies](TUniquePtr<FHttpServerResponse>&&) { ++Replies; }, false);
		Tool->OnExecute = {};
		TestEqual(TEXT("Expiry marker cancels the late-arriving handle"), Tool->Cancels, Cancels + 1);
		TestEqual(TEXT("Expired kickoff is never acknowledged as running"), Replies, 0);
		Tool->DeliverLate();
	}
	return true;
}
#endif
