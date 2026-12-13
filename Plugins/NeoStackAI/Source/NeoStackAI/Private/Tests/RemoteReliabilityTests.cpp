// Copyright 2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "IWebSocket.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "NeoGatewayClient.h"
#include "NeoStackSessionJournal.h"
#include "NeoStackSessionMirror.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{

class FFakeWebSocket final : public IWebSocket
{
public:
	virtual void Connect() override
	{
		bConnected = true;
		Connected.Broadcast();
	}

	virtual void Close(int32 Code = 1000, const FString& Reason = FString()) override
	{
		const bool bWasConnected = bConnected;
		bConnected = false;
		Closed.Broadcast(Code, Reason, bWasConnected);
	}

	virtual bool IsConnected() override { return bConnected; }
	virtual void Send(const FString& Data) override { Sent.Add(Data); }
	virtual void Send(const void* Data, SIZE_T Size, bool bIsBinary = false) override
	{
		if (!bIsBinary)
		{
			Sent.Add(FString(UTF8_TO_TCHAR(static_cast<const ANSICHAR*>(Data))));
		}
	}
	virtual void SetTextMessageMemoryLimit(uint64) override {}
	virtual FWebSocketConnectedEvent& OnConnected() override { return Connected; }
	virtual FWebSocketConnectionErrorEvent& OnConnectionError() override { return ConnectionError; }
	virtual FWebSocketClosedEvent& OnClosed() override { return Closed; }
	virtual FWebSocketMessageEvent& OnMessage() override { return Message; }
	virtual FWebSocketBinaryMessageEvent& OnBinaryMessage() override { return BinaryMessage; }
	virtual FWebSocketRawMessageEvent& OnRawMessage() override { return RawMessage; }
	virtual FWebSocketMessageSentEvent& OnMessageSent() override { return MessageSent; }

	bool bConnected = false;
	TArray<FString> Sent;

private:
	FWebSocketConnectedEvent Connected;
	FWebSocketConnectionErrorEvent ConnectionError;
	FWebSocketClosedEvent Closed;
	FWebSocketMessageEvent Message;
	FWebSocketBinaryMessageEvent BinaryMessage;
	FWebSocketRawMessageEvent RawMessage;
	FWebSocketMessageSentEvent MessageSent;
};

TSharedPtr<FJsonObject> LoadJournalFixture()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
	if (!Plugin.IsValid())
	{
		return nullptr;
	}
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *FPaths::Combine(
		Plugin->GetBaseDir(), TEXT("Content/TestFixtures/remote-journal-v1.json"))))
	{
		return nullptr;
	}
	TSharedPtr<FJsonObject> Fixture;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	return FJsonSerializer::Deserialize(Reader, Fixture) ? Fixture : nullptr;
}

} // namespace

/** Friend-only test access keeps the shipping API free of mutable test hooks. */
struct FNeoRemoteReliabilityTestAccess
{
	static void ResetGateway()
	{
		FNeoGatewayClient& Gateway = FNeoGatewayClient::Get();
		Gateway.DeviceSocket.Reset();
		Gateway.bDeviceConnected = false;
		Gateway.PendingRejects.Reset();
	}

	static int32 PendingRejectCount()
	{
		return FNeoGatewayClient::Get().PendingRejects.Num();
	}

	static void AttachDeviceSocketAndFlush(const TSharedRef<IWebSocket>& Socket)
	{
		FNeoGatewayClient& Gateway = FNeoGatewayClient::Get();
		Gateway.DeviceSocket = Socket;
		Gateway.bDeviceConnected = true;
		Gateway.FlushPendingRejects();
	}

	static void DeliverDeviceFrame(const FString& Frame)
	{
		FNeoGatewayClient::Get().HandleDeviceMessage(Frame);
	}

	static void ResetMirror()
	{
		FNeoStackSessionMirror& Mirror = FNeoStackSessionMirror::Get();
		Mirror.Sessions.Reset();
		Mirror.PickupsInFlight.Reset();
		Mirror.RecentRejections.Reset();
		Mirror.bShutdown = false;
		Mirror.bActive = true;
	}

	static bool AppendFailureStalls(const FString& LocalId, const FString& ChatId)
	{
		FNeoStackSessionMirror& Mirror = FNeoStackSessionMirror::Get();
		FNeoStackSessionMirror::FMirroredSession& State = Mirror.Sessions.Add(LocalId);
		State.ServerSessionId = ChatId;
		State.bFlushInFlight = true;
		State.InFlightAppendId = TEXT("append-1");
		State.InFlightFirstSeq = 7;
		State.SameBatchAttempts = 1;
		Mirror.HandleGatewayAppendFailed(
			ChatId, TEXT("append-1"), TEXT("JOURNAL_CONFLICT"), TEXT("Sequence 7 changed"));
		return State.bUploadStalled && !State.bFlushInFlight &&
			State.LastUploadErrorCode == TEXT("JOURNAL_CONFLICT") &&
			State.SameBatchAttempts == 1;
	}

	static bool StaleAppendFailureIsIgnored(const FString& LocalId, const FString& ChatId)
	{
		FNeoStackSessionMirror& Mirror = FNeoStackSessionMirror::Get();
		FNeoStackSessionMirror::FMirroredSession& State = Mirror.Sessions.Add(LocalId);
		State.ServerSessionId = ChatId;
		State.bFlushInFlight = true;
		State.InFlightAppendId = TEXT("append-current");
		Mirror.HandleGatewayAppendFailed(
			ChatId, TEXT("append-stale"), TEXT("JOURNAL_GAP"), TEXT("stale failure"));
		return State.bFlushInFlight && State.InFlightAppendId == TEXT("append-current") &&
			!State.bUploadStalled && State.LastUploadErrorCode.IsEmpty();
	}

	static bool TerminalCloseClearsPickup(const FString& LocalId, const FString& ChatId)
	{
		FNeoStackSessionMirror& Mirror = FNeoStackSessionMirror::Get();
		FNeoStackSessionMirror::FMirroredSession& State = Mirror.Sessions.Add(LocalId);
		State.ServerSessionId = ChatId;
		Mirror.PickupsInFlight.Add(ChatId);
		Mirror.HandleGatewaySessionClosed(
			ChatId, true, TEXT("SUPERSEDED"), TEXT("another executor took over"));
		return !Mirror.PickupsInFlight.Contains(ChatId) && State.bReleased &&
			State.ReleasedServerSessionId == ChatId;
	}

	static bool OfflineDeletionPurgesClosedJournal(const FString& LocalId, const FString& ChatId)
	{
		FNeoStackSessionMirror& Mirror = FNeoStackSessionMirror::Get();
		FNeoStackSessionMirror::FMirroredSession& State = Mirror.Sessions.Add(LocalId);
		State.ServerSessionId = ChatId;
		const FString Path = FNeoStackSessionJournal::FilePathFor(LocalId);
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		IFileManager::Get().Delete(*Path);
		if (!FFileHelper::SaveStringToFile(TEXT("{}\n"), *Path))
		{
			return false;
		}

		Mirror.HandleGatewaySessionClosed(
			ChatId, true, TEXT("FORBIDDEN"), TEXT("Session was deleted"));
		const bool bPurged = !IFileManager::Get().FileExists(*Path) && State.bReleased &&
			State.ReleasedServerSessionId == ChatId;
		IFileManager::Get().Delete(*Path);
		return bPurged;
	}

	static bool JournalFailureRejectsPickup(const FString& LocalId, const FString& ChatId)
	{
		FNeoStackSessionMirror& Mirror = FNeoStackSessionMirror::Get();
		FNeoStackSessionMirror::FMirroredSession& State = Mirror.Sessions.Add(LocalId);
		State.AgentName = TEXT("Codex");
		State.ServerSessionId = ChatId;
		Mirror.PickupsInFlight.Add(ChatId);
		const bool bOpened = Mirror.EnsureJournalOpen(LocalId, State);
		const bool bRejected = Mirror.RecentRejections.ContainsByPredicate(
			[&ChatId](const FNeoStackSessionMirror::FRecentRejection& Rejection)
			{
				return Rejection.ChatId == ChatId;
			});
		return !bOpened && State.bReleased && State.bUploadStalled && bRejected &&
			!Mirror.PickupsInFlight.Contains(ChatId);
	}

	static TSharedRef<FJsonObject> PromptRecord()
	{
		return FNeoStackSessionMirror::BuildPromptRecord(TEXT("hello"));
	}

	static TSharedRef<FJsonObject> UpdateRecord()
	{
		const TSharedRef<FJsonObject> Content = MakeShared<FJsonObject>();
		Content->SetStringField(TEXT("type"), TEXT("text"));
		Content->SetStringField(TEXT("text"), TEXT("world"));
		const TSharedRef<FJsonObject> Update = MakeShared<FJsonObject>();
		Update->SetStringField(TEXT("sessionUpdate"), TEXT("agent_message_chunk"));
		Update->SetObjectField(TEXT("content"), Content);
		return FNeoStackSessionMirror::BuildUpdateRecord(Update);
	}

	static TSharedRef<FJsonObject> PermissionRecord()
	{
		const TSharedRef<FJsonObject> ToolCall = MakeShared<FJsonObject>();
		ToolCall->SetStringField(TEXT("title"), TEXT("Write a file"));
		const TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
		Request->SetObjectField(TEXT("toolCall"), ToolCall);
		return FNeoStackSessionMirror::BuildPermissionRequestRecord(
			TEXT("permission-1"), Request);
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRemoteAppendFailureStallsTest,
	"NeoStack.RemoteReliability.Mirror.AppendFailureStalls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRemoteAppendFailureStallsTest::RunTest(const FString& Parameters)
{
	FNeoRemoteReliabilityTestAccess::ResetMirror();
	AddExpectedErrorPlain(
		TEXT("[mirror] journal upload stalled for local-append at seq 7: JOURNAL_CONFLICT Sequence 7 changed"),
		EAutomationExpectedErrorFlags::Contains, 1);
	TestTrue(TEXT("a terminal append error stalls the batch without looping it"),
		FNeoRemoteReliabilityTestAccess::AppendFailureStalls(TEXT("local-append"), TEXT("chat-append")));
	TestTrue(TEXT("a stale append error cannot fail the current batch"),
		FNeoRemoteReliabilityTestAccess::StaleAppendFailureIsIgnored(
			TEXT("local-stale-append"), TEXT("chat-stale-append")));
	FNeoRemoteReliabilityTestAccess::ResetMirror();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRemoteQueuedRejectFlushTest,
	"NeoStack.RemoteReliability.Gateway.QueuedRejectFlushesOnConnect",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRemoteQueuedRejectFlushTest::RunTest(const FString& Parameters)
{
	FNeoRemoteReliabilityTestAccess::ResetGateway();
	FNeoGatewayClient::Get().RejectAssignment(TEXT("chat-reject"), TEXT("agent unavailable"));
	TestEqual(TEXT("socket-down rejection is retained"),
		FNeoRemoteReliabilityTestAccess::PendingRejectCount(), 1);
	const TSharedRef<FFakeWebSocket> Socket = MakeShared<FFakeWebSocket>();
	Socket->bConnected = true;
	FNeoRemoteReliabilityTestAccess::AttachDeviceSocketAndFlush(Socket);
	TestEqual(TEXT("connect resends but retains the rejection until acknowledgement"),
		FNeoRemoteReliabilityTestAccess::PendingRejectCount(), 1);
	TestEqual(TEXT("one rejection frame is sent"), Socket->Sent.Num(), 1);
	TestTrue(TEXT("the flushed frame keeps the chat identity"),
		Socket->Sent.Num() == 1 && Socket->Sent[0].Contains(TEXT("\"chatId\":\"chat-reject\"")));
	FNeoRemoteReliabilityTestAccess::DeliverDeviceFrame(
		TEXT("{\"t\":\"reject-ack\",\"chatId\":\"chat-reject\"}"));
	TestEqual(TEXT("the matching acknowledgement clears the rejection"),
		FNeoRemoteReliabilityTestAccess::PendingRejectCount(), 0);
	FNeoRemoteReliabilityTestAccess::ResetGateway();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRemoteTerminalPickupGuardTest,
	"NeoStack.RemoteReliability.Mirror.TerminalCloseClearsPickupGuard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRemoteTerminalPickupGuardTest::RunTest(const FString& Parameters)
{
	FNeoRemoteReliabilityTestAccess::ResetMirror();
	TestTrue(TEXT("terminal close releases the session and pickup guard"),
		FNeoRemoteReliabilityTestAccess::TerminalCloseClearsPickup(
			TEXT("local-terminal"), TEXT("chat-terminal")));
	const FString OfflineLocalId = FString::Printf(
		TEXT("offline-delete-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	TestTrue(TEXT("an offline deletion tombstone purges the closed local journal"),
		FNeoRemoteReliabilityTestAccess::OfflineDeletionPurgesClosedJournal(
			OfflineLocalId, TEXT("chat-offline-delete")));
	FNeoRemoteReliabilityTestAccess::ResetMirror();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRemoteJournalCreateFailureTest,
	"NeoStack.RemoteReliability.Mirror.JournalCreateFailureRejectsAssignment",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRemoteJournalCreateFailureTest::RunTest(const FString& Parameters)
{
	FNeoRemoteReliabilityTestAccess::ResetGateway();
	FNeoRemoteReliabilityTestAccess::ResetMirror();
	const FString MissingParent = FString::Printf(
		TEXT("remote-reliability-missing-%s/child"),
		*FGuid::NewGuid().ToString(EGuidFormats::Digits));
	AddExpectedErrorPlain(
		FString::Printf(TEXT("[journal:%s] cannot open for write:"), *MissingParent),
		EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(
		FString::Printf(TEXT("[mirror] journal unavailable: %s"),
			*FNeoStackSessionJournal::FilePathFor(MissingParent)),
		EAutomationExpectedErrorFlags::Contains, 1);
	TestTrue(TEXT("a journal create failure visibly rejects the assignment"),
		FNeoRemoteReliabilityTestAccess::JournalFailureRejectsPickup(
			MissingParent, TEXT("chat-journal-failure")));
	TestEqual(TEXT("the rejection is queued while the device socket is down"),
		FNeoRemoteReliabilityTestAccess::PendingRejectCount(), 1);
	FNeoRemoteReliabilityTestAccess::ResetMirror();
	FNeoRemoteReliabilityTestAccess::ResetGateway();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRemoteJournalRecordShapeTest,
	"NeoStack.RemoteReliability.Mirror.JournalRecordShapesMatchContracts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRemoteJournalRecordShapeTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<FJsonObject> Fixture = LoadJournalFixture();
	if (!TestNotNull(TEXT("the packaged contracts fixture is readable"), Fixture.Get()))
	{
		return false;
	}
	const TSharedPtr<FJsonObject>* Records = nullptr;
	if (!TestTrue(TEXT("fixture contains records"),
		Fixture->TryGetObjectField(TEXT("records"), Records)))
	{
		return false;
	}
	auto Matches = [Records](const TCHAR* Name, const TSharedRef<FJsonObject>& Actual)
	{
		const TSharedPtr<FJsonObject>* Expected = nullptr;
		return (*Records)->TryGetObjectField(Name, Expected) &&
			FJsonValue::CompareEqual(
				*MakeShared<FJsonValueObject>(Actual),
				*MakeShared<FJsonValueObject>((*Expected).ToSharedRef()));
	};
	TestTrue(TEXT("prompt record matches the runtime-host-v1 record schema"),
		Matches(TEXT("prompt"), FNeoRemoteReliabilityTestAccess::PromptRecord()));
	TestTrue(TEXT("update record matches the runtime-host-v1 record schema"),
		Matches(TEXT("update"), FNeoRemoteReliabilityTestAccess::UpdateRecord()));
	TestTrue(TEXT("permission record matches the runtime-host-v1 record schema"),
		Matches(TEXT("permissionRequest"), FNeoRemoteReliabilityTestAccess::PermissionRecord()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRemoteJournalPruningTest,
	"NeoStack.RemoteReliability.Journal.PrunesOldestClosedOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRemoteJournalPruningTest::RunTest(const FString& Parameters)
{
	IFileManager& Files = IFileManager::Get();
	const FString Directory = FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("NeoStackAI/Tests"),
		TEXT("RemoteReliability-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	Files.MakeDirectory(*Directory, /*Tree*/ true);
	const FString OldPath = FPaths::Combine(Directory, TEXT("old.ndjson"));
	const FString NewPath = FPaths::Combine(Directory, TEXT("new.ndjson"));
	const FString ActivePath = FPaths::Combine(Directory, TEXT("active.ndjson"));
	const FString Payload = FString::ChrN(64, TCHAR('x'));
	TestTrue(TEXT("old fixture journal is created"), FFileHelper::SaveStringToFile(Payload, *OldPath));
	TestTrue(TEXT("new fixture journal is created"), FFileHelper::SaveStringToFile(Payload, *NewPath));
	TestTrue(TEXT("active fixture journal is created"), FFileHelper::SaveStringToFile(Payload, *ActivePath));
	Files.SetTimeStamp(*OldPath, FDateTime(2025, 1, 1));
	Files.SetTimeStamp(*NewPath, FDateTime(2025, 1, 2));
	Files.SetTimeStamp(*ActivePath, FDateTime(2025, 1, 3));

	TSet<FString> ActiveIds;
	ActiveIds.Add(TEXT("active"));
	TestEqual(TEXT("one closed journal is evicted to reach the cap"),
		FNeoStackSessionJournal::PruneDirectory(Directory, ActiveIds, 128), 1);
	TestFalse(TEXT("the least-recently-written closed journal is removed"), Files.FileExists(*OldPath));
	TestTrue(TEXT("the newer closed journal remains"), Files.FileExists(*NewPath));
	TestTrue(TEXT("an active journal is never removed"), Files.FileExists(*ActivePath));

	// The prune sweep runs on a worker with a snapshot captured on the game
	// thread. A journal opened after that snapshot must still be protected at
	// the instant the worker deletes candidates.
	const FString LateId = TEXT("late-active-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString LatePath = FPaths::Combine(Directory, LateId + TEXT(".ndjson"));
	FNeoStackSessionJournal LateJournal;
	TestTrue(TEXT("late active journal opens"),
		LateJournal.Create(LateId, TEXT("codex"), TEXT("acp-late"), Directory));
	TestTrue(TEXT("late active fixture is created"),
		FFileHelper::SaveStringToFile(Payload, *LatePath));
	TestEqual(TEXT("one older closed journal is removed after the late open"),
		FNeoStackSessionJournal::PruneDirectory(Directory, ActiveIds, 128), 1);
	TestTrue(TEXT("a journal opened after the snapshot is never removed"),
		Files.FileExists(*LatePath));
	LateJournal.Delete();

	Files.DeleteDirectory(*Directory, /*RequireExists*/ false, /*Tree*/ true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRemoteJournalDeletionRetryTest,
	"NeoStack.RemoteReliability.Journal.DeletionIntentSurvivesUntilRetry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRemoteJournalDeletionRetryTest::RunTest(const FString& Parameters)
{
	const FString SessionId = TEXT("delete-retry-") +
		FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Path = FNeoStackSessionJournal::FilePathFor(SessionId);
	const FString IntentPath = FNeoStackSessionJournal::DeletionIntentPathFor(SessionId);
	IFileManager& Files = IFileManager::Get();
	Files.Delete(*Path, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
	Files.Delete(*IntentPath, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
	{
		FNeoStackSessionJournal ActiveJournal;
		if (!TestTrue(TEXT("active journal is created"),
			ActiveJournal.Create(SessionId, TEXT("codex"), TEXT("provider-old"), TEXT("."))))
		{
			return false;
		}
		TestFalse(TEXT("a closed-path delete cannot unlink an active journal"),
			FNeoStackSessionJournal::DeleteClosed(SessionId));
		TestTrue(TEXT("the failed unlink leaves durable deletion intent"),
			Files.FileExists(*IntentPath));
	}

	const double Deadline = FPlatformTime::Seconds() + 2.0;
	while (Files.FileExists(*Path) && FPlatformTime::Seconds() < Deadline)
	{
		FNeoStackSessionJournal::RetryPendingDeletions(
			FNeoStackSessionJournal::SessionsDirectory());
		FPlatformProcess::Sleep(0.01f);
	}
	TestFalse(TEXT("the closed journal is removed on retry"), Files.FileExists(*Path));
	TestFalse(TEXT("the durable intent clears only after unlink"), Files.FileExists(*IntentPath));
	Files.Delete(*Path, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
	Files.Delete(*IntentPath, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
