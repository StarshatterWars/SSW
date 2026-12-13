// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "ACPSessionManager.h"
#include "Async/TaskGraphInterfaces.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatPromptProvenanceTest, "NeoStack.NativeChat.Composer.PromptProvenance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatPromptProvenanceTest::RunTest(const FString&)
{
	// Use the same submission classifier as native/WebUI SendPrompt, then the
	// actual canonical insertion and snapshot path. No provider or user DB write.
	FACPSessionManager Manager;
	const FString Id = TEXT("isolated-prompt-provenance");
	FACPActiveSession Session;
	Session.Metadata.SessionId = Id;
	Session.bIsLoadingHistory = true; // Suppress persistence in this private fixture.
	Manager.ActiveSessions.Add(Id, MoveTemp(Session));
	TArray<bool> AddedProvenance;
	Manager.OnSessionMessageAdded.AddLambda([&](const FString& Owner, const FACPChatMessage& Message)
	{
		TestEqual(TEXT("Legacy notification retains its isolated owner"), Owner, Id);
		AddedProvenance.Add(Message.bStandaloneTextPrompt);
	});
	ON_SCOPE_EXIT
	{
		// AddUserMessage/UpdateMessage queue game-thread callbacks. The manager and
		// callback targets must outlive them on all test exits.
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	};

	FACPChatMessage LegacyDefault;
	TestFalse(TEXT("A default/legacy message does not assert standalone provenance"), LegacyDefault.bStandaloneTextPrompt);
	Manager.AddUserMessage(Id, TEXT("Unknown historical display text"));

	FACPAgentPrompt Plain;
	Plain.Text = TEXT("A standalone prompt with e\u0301 and \U0001F680.");
	TestTrue(TEXT("Actual unchanged text with no extra content is standalone"), Plain.IsStandaloneTextSubmission(Plain.Text));
	Manager.AddUserMessage(Id, Plain.Text, {}, Plain.Text, Plain.IsStandaloneTextSubmission(Plain.Text));

	for (const EACPAttachmentType Type : {EACPAttachmentType::ImageAsset, EACPAttachmentType::FileAsset, EACPAttachmentType::GenericObject})
	{
		FACPAgentPrompt Attached;
		Attached.Text = TEXT("Describe this context");
		FACPContextAttachment Attachment; Attachment.Type = Type;
		Attached.Attachments.Add(MoveTemp(Attachment));
		const bool CapturedBeforeConsumption = Attached.IsStandaloneTextSubmission(Attached.Text);
		TestFalse(TEXT("Images, files and asset references all prevent standalone recall"), CapturedBeforeConsumption);
		Attached.Attachments.Reset();
		TestTrue(TEXT("Consumed payload no longer contains the evidence, so classification must be captured before consumption"),
			Attached.IsStandaloneTextSubmission(Attached.Text));
		Manager.AddUserMessage(Id, Attached.Text, {}, FString(), CapturedBeforeConsumption);
	}

	FACPMessageContext Mention;
	Mention.Path = TEXT("/Game/Fixture/Referenced.Referenced");
	TestFalse(TEXT("Explicit context prevents standalone classification even when display text is unchanged"),
		Plain.IsStandaloneTextSubmission(Plain.Text, true));
	Manager.AddUserMessage(Id, Plain.Text, {Mention}, Plain.Text, true);

	FACPAgentPrompt Expanded;
	Expanded.Text = TEXT("[Provider context]\nDisplay text");
	TestFalse(TEXT("Provider-expanded text is not standalone"), Expanded.IsStandaloneTextSubmission(TEXT("Display text")));
	Manager.AddUserMessage(Id, TEXT("Display text"), {}, Expanded.Text, true);
	Expanded.Text = TEXT("DISPLAY TEXT");
	TestFalse(TEXT("Case-only provider changes are still real changes"), Expanded.IsStandaloneTextSubmission(TEXT("Display text")));
	Manager.AddUserMessage(Id, TEXT("Display text"), {}, Expanded.Text, true);
	TestFalse(TEXT("An empty submission cannot establish provenance"), FACPAgentPrompt().IsStandaloneTextSubmission(FString()));
	Manager.AddUserMessage(Id, FString(), {}, FString(), true);

	TArray<FACPChatMessage> Stored;
	Manager.GetSessionMessageRange(Id, 0, 20, Stored);
	if (!TestEqual(TEXT("All nine canonical fixture rows were inserted"), Stored.Num(), 9)) return false;
	for (int32 Index = 0; Index < Stored.Num(); ++Index)
	{
		TestEqual(TEXT("Only the observed plain submission is eligible"), Stored[Index].bStandaloneTextPrompt, Index == 1);
		if (TestEqual(TEXT("Every insertion retains exactly its display text block"), Stored[Index].ContentBlocks.Num(), 1))
			TestEqual(TEXT("Display block remains text"), Stored[Index].ContentBlocks[0].Type, EACPContentBlockType::Text);
	}
	TestTrue(TEXT("Identical provider text is not duplicated as hidden context"), Stored[1].ProviderText.IsEmpty());
	TestEqual(TEXT("Explicit mention context survives canonical insertion"), Stored[5].Contexts.Num(), 1);
	TestEqual(TEXT("Case-only provider text is retained exactly"), Stored[7].ProviderText, Expanded.Text);
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	if (TestEqual(TEXT("Every canonical insertion publishes one legacy notification"), AddedProvenance.Num(), Stored.Num()))
	{
		for (int32 Index = 0; Index < AddedProvenance.Num(); ++Index)
			TestEqual(TEXT("Notification carries captured provenance rather than re-reading consumed attachments"), AddedProvenance[Index], Index == 1);
	}

	FACPTranscriptSnapshotPlan Before;
	if (!TestTrue(TEXT("Actual bounded snapshot can capture the canonical rows"), Manager.BeginTranscriptSnapshot(Id, 0, 20, Before))) return false;
	if (!TestEqual(TEXT("Snapshot includes each fixture descriptor"), Before.Messages.Num(), Stored.Num())) return false;
	for (int32 Index = 0; Index < Before.Messages.Num(); ++Index)
		TestEqual(TEXT("Snapshot eligibility follows canonical insertion"), Before.Messages[Index].bStandaloneTextPrompt, Index == 1);
	TestTrue(TEXT("Initial source generation validates"), Manager.ValidateTranscriptSnapshot(Before, true));
	FACPChatMessage Changed = Stored[1];
	Changed.bStandaloneTextPrompt = false;
	Manager.UpdateMessage(Id, 1, Changed);
	TestFalse(TEXT("A provenance-only correction invalidates a captured source generation"), Manager.ValidateTranscriptSnapshot(Before, true));
	FACPTranscriptSnapshotPlan After;
	if (TestTrue(TEXT("A fresh snapshot includes the corrected metadata"), Manager.BeginTranscriptSnapshot(Id, 0, 20, After))
		&& TestEqual(TEXT("Correction preserves all message slots"), After.Messages.Num(), Stored.Num()))
	{
		TestEqual(TEXT("Correction retains canonical message identity"), After.Messages[1].MessageId, Before.Messages[1].MessageId);
		TestFalse(TEXT("Fresh projection no longer offers the corrected row for recall"), After.Messages[1].bStandaloneTextPrompt);
	}
	return true;
}
#endif
