// Copyright 2025 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "ACPAttachmentManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackAttachmentSessionIsolationTest,
	"NeoStack.Chat.Attachments.SessionIsolationAndAcknowledgement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackAttachmentSessionIsolationTest::RunTest(const FString& Parameters)
{
	FACPAttachmentManager& Manager = FACPAttachmentManager::Get();
	const FString SessionA = FString::Printf(TEXT("attachment-test-a-%s"), *FGuid::NewGuid().ToString());
	const FString SessionB = FString::Printf(TEXT("attachment-test-b-%s"), *FGuid::NewGuid().ToString());

	FACPContextAttachment AttachmentA;
	AttachmentA.Type = EACPAttachmentType::FileAsset;
	AttachmentA.FileAttachment.DisplayName = TEXT("a.txt");
	FACPContextAttachment AttachmentB;
	AttachmentB.Type = EACPAttachmentType::FileAsset;
	AttachmentB.FileAttachment.DisplayName = TEXT("b.txt");

	Manager.RestoreAttachments(SessionA, { AttachmentA });
	Manager.RestoreAttachments(SessionB, { AttachmentB });
	TestEqual(TEXT("Session A receives only its attachment"), Manager.GetAttachmentCount(SessionA), 1);
	TestEqual(TEXT("Session B receives only its attachment"), Manager.GetAttachmentCount(SessionB), 1);
	TestEqual(
		TEXT("Session A ID is stable"),
		Manager.GetAttachments(SessionA)[0].AttachmentId,
		AttachmentA.AttachmentId);

	// Capturing a prompt envelope is non-destructive. A dispatch rejection leaves
	// the manager untouched so retrying sends the same attachment IDs.
	const TArray<FACPContextAttachment> CapturedForPrompt = Manager.GetAttachments(SessionA);
	TestEqual(TEXT("Capture preserves queued attachment"), Manager.GetAttachmentCount(SessionA), 1);
	TestEqual(
		TEXT("Captured acknowledgement ID remains stable"),
		CapturedForPrompt[0].AttachmentId,
		AttachmentA.AttachmentId);

	// Only a positive runtime acknowledgement consumes the captured IDs, and it
	// cannot affect another session shown in a split pane.
	Manager.RemoveAttachments(SessionA, { CapturedForPrompt[0].AttachmentId });
	TestEqual(TEXT("Accepted prompt consumes Session A attachment"), Manager.GetAttachmentCount(SessionA), 0);
	TestEqual(TEXT("Session B remains isolated"), Manager.GetAttachmentCount(SessionB), 1);

	Manager.ClearAllAttachments(SessionA);
	Manager.ClearAllAttachments(SessionB);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
