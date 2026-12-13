// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/RuntimeCloseGuard.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "AgentRuntime/Tests/RuntimeDaemonTestSupport.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
// Fixture names stay qualified: the release unity stress build merges this
// module into one translation unit, where a file-scope using-directive
// leaks into every file after it and makes ParseJson/WaitUntil/Serialize
// ambiguous against other helpers of the same name.

/** The scripted daemon every bridge test talks to: one live chat for this
 *  project, replay pages with an end cursor, attach accepted, start refused
 *  because the chat is already open. */
NeoStackRuntimeDaemonTest::FFakeDaemon::FHandler BridgeHandler(NeoStackRuntimeDaemonTest::FFakeDaemon& Daemon, const FString& ProjectDir)
{
	return [&Daemon, ProjectDir](const FString& Method, const TSharedPtr<FJsonObject>& Params, const FString& RequestId) -> TSharedPtr<FJsonObject>
	{
		const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
		if (Method == TEXT("runtime.status"))
		{
			Result->SetNumberField(TEXT("connections"), 1);
			Result->SetNumberField(TEXT("activeTurns"), 1);
			Result->SetNumberField(TEXT("openSessions"), 1);
			return NeoStackRuntimeDaemonTest::FFakeDaemon::Response(RequestId, true, Result);
		}
		if (Method == TEXT("session.list"))
		{
			const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("sessionId"), TEXT("kept-chat"));
			Row->SetStringField(TEXT("providerId"), TEXT("codex"));
			Row->SetStringField(TEXT("title"), TEXT("Kept running"));
			Row->SetNumberField(TEXT("updatedAtMs"), 5000);
			Row->SetStringField(TEXT("cwd"), ProjectDir);
			const TSharedPtr<FJsonObject> Live = MakeShared<FJsonObject>();
			Live->SetStringField(TEXT("runtimeState"), TEXT("ready"));
			Live->SetStringField(TEXT("turnState"), TEXT("running"));
			Live->SetNumberField(TEXT("attachedClients"), 0);
			Row->SetObjectField(TEXT("live"), Live);
			TArray<TSharedPtr<FJsonValue>> Rows;
			Rows.Add(MakeShared<FJsonValueObject>(Row));
			Result->SetArrayField(TEXT("sessions"), Rows);
			return NeoStackRuntimeDaemonTest::FFakeDaemon::Response(RequestId, true, Result);
		}
		if (Method == TEXT("session.load"))
		{
			Result->SetArrayField(TEXT("records"), {});
			Result->SetField(TEXT("nextCursor"), MakeShared<FJsonValueNull>());
			Result->SetStringField(TEXT("endCursor"), TEXT("41"));
			return NeoStackRuntimeDaemonTest::FFakeDaemon::Response(RequestId, true, Result);
		}
		if (Method == TEXT("session.attach"))
		{
			const FString SessionId = Params ? Params->GetStringField(TEXT("sessionId")) : FString();
			Result->SetBoolField(TEXT("attached"), true);
			Daemon.Push(NeoStackRuntimeDaemonTest::FFakeDaemon::SessionState(SessionId, TEXT("ready"), TEXT("running")));
			return NeoStackRuntimeDaemonTest::FFakeDaemon::Response(RequestId, true, Result);
		}
		if (Method == TEXT("session.start"))
		{
			return NeoStackRuntimeDaemonTest::FFakeDaemon::Error(RequestId, TEXT("SESSION_ALREADY_OPEN"), TEXT("chat already open"));
		}
		if (Method == TEXT("session.cancel"))
		{
			const FString SessionId = Params ? Params->GetStringField(TEXT("sessionId")) : FString();
			Result->SetBoolField(TEXT("enqueued"), true);
			Daemon.Push(NeoStackRuntimeDaemonTest::FFakeDaemon::SessionState(SessionId, TEXT("ready"), TEXT("idle")));
			return NeoStackRuntimeDaemonTest::FFakeDaemon::Response(RequestId, true, Result);
		}
		if (Method == TEXT("session.detach"))
		{
			Result->SetBoolField(TEXT("detached"), true);
			return NeoStackRuntimeDaemonTest::FFakeDaemon::Response(RequestId, true, Result);
		}
		return NeoStackRuntimeDaemonTest::FFakeDaemon::Error(RequestId, TEXT("UNSUPPORTED_METHOD"), TEXT("fixture"));
	};
}

struct FDetachedModeScope
{
	FDetachedModeScope() { FRuntimeHostSessionBridge::DetachedModeOverrideForTest = true; }
	~FDetachedModeScope() { FRuntimeHostSessionBridge::DetachedModeOverrideForTest.Reset(); }
};
}

// A stale manifest spawns a daemon and waits for its manifest; a live manifest
// is joined without spawning. On connect the chat list refresh names the chat
// the daemon kept running; resuming it replays history and then attaches
// after the last replayed cursor instead of starting, and the reattach is
// announced on the first ready state.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeDaemonElectionTest, "NeoStack.Runtime.Daemon.ElectionAndReattach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRuntimeDaemonElectionTest::RunTest(const FString&)
{
	FDetachedModeScope Detached;
	NeoStackRuntimeDaemonTest::FScratchStateRoot Root;
	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	NeoStackRuntimeDaemonTest::FFakeDaemon Daemon;
	Daemon.Handler = BridgeHandler(Daemon, ProjectDir);
	if (!TestTrue(TEXT("Fake daemon listens"), Daemon.Start())) return false;
	const uint32 OwnPid = FPlatformProcess::GetCurrentProcessId();

	FRuntimeHostSessionBridge Bridge;
	ON_SCOPE_EXIT { Bridge.Shutdown(); };
	Bridge.StateRootOverride = Root.Path;
	Bridge.BundledIdentityOverride = Daemon.RuntimeVersion;
	int32 Spawns = 0;
	Bridge.SpawnOverride = [&](const FString& StateRoot, const FString& Arguments, uint32& OutPid, FString*)
	{
		++Spawns;
		TestEqual(TEXT("Spawn targets the scratch state root"), StateRoot, Root.Path);
		TestTrue(TEXT("Spawn asks for listen mode"), Arguments.Contains(TEXT("--listen")));
		TestTrue(TEXT("Spawn names the state root"), Arguments.Contains(StateRoot));
		// The "spawned" daemon publishes a fresh manifest (new start time).
		Daemon.WriteManifest(StateRoot, OwnPid, 2000);
		OutPid = 0;
		return true;
	};
	// A manifest left by a dead daemon must not be trusted.
	Daemon.WriteManifest(Root.Path, 4000000000u, 1000);

	FString Error;
	TestTrue(TEXT("EnsureConnected succeeds"), Bridge.EnsureConnected(&Error));
	TestEqual(TEXT("A stale manifest spawned a daemon"), Spawns, 1);
	TestTrue(TEXT("Attached to the daemon"), NeoStackRuntimeDaemonTest::WaitUntil([&] { return Bridge.IsDaemonAttached(); }, 10.0, [&] { NeoStackRuntimeDaemonTest::PumpGameThread(0.3f); Bridge.PumpClientFrames(); }));
	TestTrue(TEXT("The list refresh names the kept chat"), NeoStackRuntimeDaemonTest::WaitUntil([&] { return Bridge.GetCachedChats().Num() == 1; }, 5.0, [&] { Bridge.PumpClientFrames(); }));
	if (Bridge.GetCachedChats().Num() == 1)
	{
		const auto& Row = Bridge.GetCachedChats()[0];
		TestTrue(TEXT("Row is live"), Row.bLive);
		TestEqual(TEXT("Live turn state"), Row.LiveTurnState, FString(TEXT("running")));
		TestEqual(TEXT("Row belongs to this project"), Row.Cwd, ProjectDir);
	}
	TestTrue(TEXT("Reattach flagged for the coordinator"), Bridge.ConsumeReattachPending());
	TestFalse(TEXT("Flag consumed once"), Bridge.ConsumeReattachPending());
	TestEqual(TEXT("Matching identity asks for no shutdown"), Daemon.Requests(TEXT("runtime.shutdown")).Num(), 0);

	// Resume of the live chat: the bridge decides to attach after replay.
	bool bReattached = false;
	Bridge.OnSessionReattached.AddLambda([&](const FString& Id) { bReattached |= Id == TEXT("kept-chat"); });
	FRuntimeHostSessionBridge::FBridgeSession Session;
	Session.AgentName = TEXT("codex");
	Session.bAttachInsteadOfStart = true;
	Session.LastLoadEndCursor = TEXT("41");
	Bridge.Sessions.Add(TEXT("kept-chat"), MoveTemp(Session));
	Bridge.StartResumedSession(TEXT("kept-chat"));
	TestTrue(TEXT("Reattach announced on the first ready state"), NeoStackRuntimeDaemonTest::WaitUntil([&] { return bReattached; }, 5.0, [&] { Bridge.PumpClientFrames(); }));
	const TArray<TSharedPtr<FJsonObject>> Attaches = Daemon.Requests(TEXT("session.attach"));
	if (TestEqual(TEXT("One attach"), Attaches.Num(), 1))
	{
		const TSharedPtr<FJsonObject>* Params = nullptr;
		Attaches[0]->TryGetObjectField(TEXT("params"), Params);
		TestEqual(TEXT("Attach continues after the replayed cursor"), Params ? (*Params)->GetNumberField(TEXT("afterSeq")) : -1.0, 41.0);
	}
	TestEqual(TEXT("No session.start for a live chat"), Daemon.Requests(TEXT("session.start")).Num(), 0);
	TestEqual(TEXT("Attached session is prompting"), static_cast<int32>(Bridge.GetSessionState(TEXT("kept-chat")).Get(EACPClientState::Error)), static_cast<int32>(EACPClientState::Prompting));
	TestEqual(TEXT("One active turn"), Bridge.CountActiveTurns(), 1);

	// A start refused as already open also turns into an attach.
	FRuntimeHostSessionBridge::FBridgeSession Second;
	Second.AgentName = TEXT("codex");
	Bridge.Sessions.Add(TEXT("kept-chat-2"), MoveTemp(Second));
	Bridge.SendResumedSessionStart(TEXT("kept-chat-2"));
	TestTrue(TEXT("SESSION_ALREADY_OPEN becomes an attach"), NeoStackRuntimeDaemonTest::WaitUntil([&] { return Daemon.Requests(TEXT("session.attach")).Num() == 2; }, 5.0, [&] { Bridge.PumpClientFrames(); }));

	// A second editor finds the live manifest and joins without spawning.
	{
		FRuntimeHostSessionBridge Other;
		ON_SCOPE_EXIT { Other.Shutdown(); };
		Other.StateRootOverride = Root.Path;
		Other.BundledIdentityOverride = Daemon.RuntimeVersion;
		int32 OtherSpawns = 0;
		Other.SpawnOverride = [&](const FString&, const FString&, uint32&, FString*) { ++OtherSpawns; return false; };
		TestTrue(TEXT("Second bridge connects"), Other.EnsureConnected(&Error));
		TestTrue(TEXT("Second bridge attached"), NeoStackRuntimeDaemonTest::WaitUntil([&] { return Other.IsDaemonAttached(); }, 5.0, [&] { NeoStackRuntimeDaemonTest::PumpGameThread(0.3f); Other.PumpClientFrames(); Bridge.PumpClientFrames(); }));
		TestEqual(TEXT("A live daemon is joined, not spawned"), OtherSpawns, 0);
		TestEqual(TEXT("Two connections accepted"), Daemon.Accepted.load(), 2);
	}
	TestEqual(TEXT("Shutdown detaches without stopping the daemon"), Daemon.Requests(TEXT("runtime.shutdown")).Num(), 0);
	Bridge.Sessions.Empty();
	return true;
}

// Closing the editor while a detached agent is mid-turn: keep working lets
// the close through untouched, stop cancels every open turn and waits for the
// daemon to settle, cancel keeps the editor open. No turn, no prompt.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeCloseGuardTest, "NeoStack.Runtime.CloseGuard.DecisionTable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRuntimeCloseGuardTest::RunTest(const FString&)
{
	using namespace NeoStackRuntimeCloseGuard;
	FDetachedModeScope Detached;
	NeoStackRuntimeDaemonTest::FScratchStateRoot Root;
	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	NeoStackRuntimeDaemonTest::FFakeDaemon Daemon;
	Daemon.Handler = BridgeHandler(Daemon, ProjectDir);
	if (!TestTrue(TEXT("Fake daemon listens"), Daemon.Start())) return false;
	Daemon.WriteManifest(Root.Path, FPlatformProcess::GetCurrentProcessId(), 3000);

	FRuntimeHostSessionBridge Bridge;
	ON_SCOPE_EXIT { Bridge.Shutdown(); PromptOverride = nullptr; StopWaitSecondsForTest = 5.0; };
	Bridge.StateRootOverride = Root.Path;
	Bridge.BundledIdentityOverride = Daemon.RuntimeVersion;
	Bridge.SpawnOverride = [](const FString&, const FString&, uint32&, FString*) { return false; };
	int32 Prompts = 0;
	EChoice NextChoice = EChoice::Cancel;
	PromptOverride = [&] { ++Prompts; return NextChoice; };
	StopWaitSecondsForTest = 3.0;

	// Not attached: closing is free.
	TestTrue(TEXT("No daemon: close proceeds"), CanCloseEditorFor(Bridge));
	FString Error;
	TestTrue(TEXT("Connect"), Bridge.EnsureConnected(&Error));
	TestTrue(TEXT("Attached"), NeoStackRuntimeDaemonTest::WaitUntil([&] { return Bridge.IsDaemonAttached(); }, 5.0, [&] { NeoStackRuntimeDaemonTest::PumpGameThread(0.3f); Bridge.PumpClientFrames(); }));
	TestTrue(TEXT("No open turn: close proceeds"), CanCloseEditorFor(Bridge));
	TestEqual(TEXT("No prompt without a turn"), Prompts, 0);

	// Legacy mode never prompts even with a turn open.
	FRuntimeHostSessionBridge::FBridgeSession Busy;
	Busy.AgentName = TEXT("codex");
	Busy.LastState = EACPClientState::Prompting;
	Bridge.Sessions.Add(TEXT("busy"), MoveTemp(Busy));
	FRuntimeHostSessionBridge::DetachedModeOverrideForTest = false;
	TestTrue(TEXT("Legacy mode: close proceeds"), CanCloseEditorFor(Bridge));
	FRuntimeHostSessionBridge::DetachedModeOverrideForTest = true;
	TestEqual(TEXT("Still no prompt"), Prompts, 0);

	NextChoice = EChoice::Cancel;
	TestFalse(TEXT("Cancel keeps the editor open"), CanCloseEditorFor(Bridge));
	TestEqual(TEXT("Prompted once"), Prompts, 1);
	TestEqual(TEXT("Cancel sends nothing"), Daemon.Requests(TEXT("session.cancel")).Num(), 0);

	NextChoice = EChoice::KeepWorking;
	TestTrue(TEXT("Keep working lets the close through"), CanCloseEditorFor(Bridge));
	TestEqual(TEXT("Keep working cancels nothing"), Daemon.Requests(TEXT("session.cancel")).Num(), 0);
	TestEqual(TEXT("The turn is still open"), Bridge.CountActiveTurns(), 1);

	NextChoice = EChoice::StopAgents;
	TestTrue(TEXT("Stop agents lets the close through"), CanCloseEditorFor(Bridge));
	TestEqual(TEXT("One cancel per open turn"), Daemon.Requests(TEXT("session.cancel")).Num(), 1);
	TestEqual(TEXT("Turn settled before close"), Bridge.CountActiveTurns(), 0);
	TestEqual(TEXT("Prompted three times"), Prompts, 3);
	Bridge.Sessions.Empty();
	return true;
}
#endif
