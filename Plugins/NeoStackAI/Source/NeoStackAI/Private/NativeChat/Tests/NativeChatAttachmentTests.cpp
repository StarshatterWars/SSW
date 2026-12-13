// Copyright 2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ACPAttachmentManager.h"
#include "AgentService.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatPendingAttachmentTest,
	"NeoStack.NativeChat.AttachmentsPendingAcceptance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNativeChatPendingAttachmentTest::RunTest(const FString& Parameters)
{
	// The isolated manager exercises worker completion transitions without disk I/O.
	FACPAttachmentManager Isolated;
	const FString SessionA = TEXT("pending-attachment-a");
	const FString SessionB = TEXT("pending-attachment-b");
	int32 Changes = 0;
	uint64 GenerationA = 0;
	uint64 GenerationA2 = 0;
	uint64 GenerationB = 0;
	Isolated.OnAttachmentsChanged.AddLambda([&Changes](const FString&) { ++Changes; });
	TestFalse(TEXT("An empty composer has no preparation in flight"), Isolated.HasPendingAttachments(SessionA));
	TestTrue(TEXT("First ingestion reserves a slot"), Isolated.ReserveQueuedAttachment(SessionA, GenerationA));
	TestTrue(TEXT("Second ingestion reserves a slot"), Isolated.ReserveQueuedAttachment(SessionA, GenerationA2));
	TestEqual(TEXT("One batch shares its cancellation generation"), GenerationA2, GenerationA);
	TestEqual(TEXT("Both outstanding completions remain visible"), Isolated.GetPendingAttachmentCount(SessionA), 2);
	TestEqual(TEXT("Reservations notify the composer immediately"), Changes, 2);
	TestFalse(TEXT("Preparation is isolated to its session"), Isolated.HasPendingAttachments(SessionB));
	Isolated.FinishQueuedAttachment(SessionA, GenerationA, MakeShared<FACPContextAttachment>());
	TestTrue(TEXT("One completion cannot unblock another unfinished attachment"), Isolated.HasPendingAttachments(SessionA));
	TestEqual(TEXT("Completed attachment is retained while waiting"), Isolated.GetAttachmentCount(SessionA), 1);
	AddExpectedError(TEXT("Background ingestion failed"), EAutomationExpectedErrorFlags::Contains, 1);
	Isolated.FinishQueuedAttachment(SessionA, GenerationA2, nullptr);
	TestFalse(TEXT("Failed final ingestion releases its reservation"), Isolated.HasPendingAttachments(SessionA));
	TestEqual(TEXT("Success and failure both notify readiness changes"), Changes, 4);
	TestTrue(TEXT("Pending-only session can be reserved"), Isolated.ReserveQueuedAttachment(SessionB, GenerationB));
	Isolated.ClearAllAttachments(SessionB);
	TestFalse(TEXT("Clearing a composer cancels its pending preparation"), Isolated.HasPendingAttachments(SessionB));
	TestEqual(TEXT("Clearing pending-only state notifies the composer"), Changes, 6);
	Isolated.FinishQueuedAttachment(SessionB, GenerationB, MakeShared<FACPContextAttachment>());
	TestEqual(TEXT("A completion after clear cannot restore its attachment"), Isolated.GetAttachmentCount(SessionB), 0);
	uint64 ReplacementGeneration = 0;
	Isolated.ReserveQueuedAttachment(SessionB, ReplacementGeneration);
	TestNotEqual(TEXT("Requeue receives a new cancellation identity"), ReplacementGeneration, GenerationB);
	const int32 ChangesBeforeStaleCompletion = Changes;
	Isolated.FinishQueuedAttachment(SessionB, GenerationB, MakeShared<FACPContextAttachment>());
	TestEqual(TEXT("Stale completion cannot consume replacement reservation"), Isolated.GetPendingAttachmentCount(SessionB), 1);
	TestEqual(TEXT("Stale completion cannot insert an old attachment"), Isolated.GetAttachmentCount(SessionB), 0);
	TestEqual(TEXT("Stale completion does not publish a false readiness change"), Changes, ChangesBeforeStaleCompletion);
	const TSharedPtr<FACPContextAttachment> Replacement = MakeShared<FACPContextAttachment>();
	const FGuid ReplacementId = Replacement->AttachmentId;
	Isolated.FinishQueuedAttachment(SessionB, ReplacementGeneration, Replacement);
	TestFalse(TEXT("Replacement completion releases its own reservation"), Isolated.HasPendingAttachments(SessionB));
	TestEqual(TEXT("Only the replacement attachment is inserted"), Isolated.GetAttachmentCount(SessionB), 1);
	TestEqual(TEXT("Replacement identity is preserved"), Isolated.GetAttachments(SessionB)[0].AttachmentId, ReplacementId);

	// SendPrompt uses the singleton attachment source, so reserve only a unique test
	// key there. The local service is never initialized and no real session/provider
	// exists: the pending gate must return before runtime lookup or persistence.
	FACPAttachmentManager& SharedAttachments = FACPAttachmentManager::Get();
	const FString TestSession = TEXT("pending-prompt-test-") + FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT { SharedAttachments.ClearAllAttachments(TestSession); };
	uint64 SharedGeneration = 0;
	SharedAttachments.ReserveQueuedAttachment(TestSession, SharedGeneration);
	const FACPContextAttachment ReadyAttachment;
	SharedAttachments.RestoreAttachments(TestSession, { ReadyAttachment });
	FAgentService Service;
	const FString Response = Service.SendPrompt(TestSession, TEXT("Review the selected file"), TEXT("pending-request"));
	TSharedPtr<FJsonObject> Result;
	if (!TestTrue(TEXT("Rejection is valid action JSON"),
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response), Result) && Result.IsValid()))
	{
		return false;
	}
	TestFalse(TEXT("A partially prepared prompt is rejected"), Result->GetBoolField(TEXT("accepted")));
	TestEqual(TEXT("Caller receives the retryable pending reason"), Result->GetStringField(TEXT("errorCode")), FString(TEXT("ATTACHMENTS_PENDING")));
	TestEqual(TEXT("Rejection preserves request correlation"), Result->GetStringField(TEXT("requestId")), FString(TEXT("pending-request")));
	TestTrue(TEXT("Rejected prompt leaves preparation running"), SharedAttachments.HasPendingAttachments(TestSession));
	TestEqual(TEXT("Rejected prompt retains completed attachments"), SharedAttachments.GetAttachmentCount(TestSession), 1);
	TestTrue(TEXT("No prompt is marked accepted"), Service.ActivePromptRequestIds.IsEmpty());
	TestFalse(TEXT("No provider service was initialized"), Service.IsInitialized());
	return true;
}

#endif
