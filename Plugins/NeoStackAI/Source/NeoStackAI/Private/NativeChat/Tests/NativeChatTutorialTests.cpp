// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatTutorialTestSupport.h"
#include "NativeChat/NativeChatEngineCompat.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Text/STextBlock.h"
namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTutorialCatalogTest, "NeoStack.NativeChat.Tutorials.Catalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTutorialCatalogTest::RunTest(const FString&)
{
	const auto Catalog = NativeTutorialCatalog();
	TestEqual(TEXT("Only verified optional topics are exposed"), Catalog.Num(), 2);
	TSet<FString> Ids;
	for (const auto& Info : Catalog)
	{
		TestTrue(TEXT("Exact lookup returns the catalog's identity"), FindNativeTutorial(Info.Topic) == &Info);
		TestEqual(TEXT("Video IDs have the standard fixed length"), Info.VideoId.Len(), 11);
		for (const TCHAR C : Info.VideoId)
			TestTrue(TEXT("No path, scheme, escape or argument can enter the launch URL"),
				(C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9') || C == '_' || C == '-');
		TestFalse(TEXT("Each topic has a distinct video"), Ids.Contains(Info.VideoId)); Ids.Add(Info.VideoId);
		TestFalse(TEXT("Actual video title exists"), Info.Title.IsEmpty());
		TestTrue(TEXT("Visible navigation label is compact and separate from the exact source title"),
			!Info.DisplayTitle.IsEmpty() && Info.DisplayTitle.ToString().Len() <= 32 && !Info.DisplayTitle.EqualTo(Info.Title));
		TestEqual(TEXT("Creator attribution matches the catalog"), Info.Creator.ToString(), FString(TEXT("LinxmaStudio")));
		TestTrue(TEXT("Older interface is disclosed"), Info.ContextNote.ToString().Contains(TEXT("interface")));
		TestEqual(TEXT("Only canonical HTTPS watch URLs are produced"), Info.WatchUrl(), TEXT("https://www.youtube.com/watch?v=") + Info.VideoId);
	}
	TestNull(TEXT("Unknown topics do not silently open the overview"), FindNativeTutorial(static_cast<ENativeTutorialTopic>(255)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTutorialActionsTest, "NeoStack.NativeChat.Tutorials.ActionLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTutorialActionsTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized())) return false;
	bool bCurrent = true, bBrowserAvailable = false;
	TArray<FString> Opens, Copies;
	TSharedPtr<SNativeTutorialCard> Card = BuildNativeTutorialCard(ENativeTutorialTopic::ClaudeCode,
		ENativeTutorialLayout::Compact, TAttribute<bool>::CreateLambda([&] { return bCurrent; }));
	FNativeTutorialTestAccess::OverrideHandoff(Card.ToSharedRef(), [&](const FString& Url) { Opens.Add(Url); return bBrowserAvailable; },
		[&](const FString& Url) { Copies.Add(Url); });
	const auto Watch = TutorialTests::Button(Card.ToSharedRef(), "NativeTutorial.Watch");
	const auto Caption = StaticCastSharedPtr<STextBlock>(TutorialTests::Find(Card.ToSharedRef(), "NativeTutorial.Title"));
	TestTrue(TEXT("Actual compact card uses its short label while retaining source metadata"), Caption
		&& Caption->GetText().EqualTo(FindNativeTutorial(ENativeTutorialTopic::ClaudeCode)->DisplayTitle)
		&& FindNativeTutorial(ENativeTutorialTopic::ClaudeCode)->Title.ToString().Equals(TEXT("Claude Code Setup For NeoStack AI"), ESearchCase::CaseSensitive));
	const auto Copy = TutorialTests::Button(Card.ToSharedRef(), "NativeTutorial.Copy");
	if (!TestTrue(TEXT("Actual card actions exist"), Watch && Copy)) return false;
	TestEqual(TEXT("Constructing the tutorial requests no browser"), Opens.Num(), 0);
	Copy->SimulateClick(); TestEqual(TEXT("Hidden recovery cannot copy a link"), Copies.Num(), 0);
	Watch->SimulateClick();
	TestEqual(TEXT("Explicit click makes exactly one handoff"), Opens.Num(), 1);
	TestEqual(TEXT("Exact selected tutorial reaches browser boundary"), Opens[0], FString(TEXT("https://www.youtube.com/watch?v=WXhZCylkJJ0")));
	TestTrue(TEXT("Handoff failure is recoverable, never marked watched"), FNativeTutorialTestAccess::Failed(Card.ToSharedRef()));
	// Recovery becomes visible in the next Slate frame; evaluate its real
	// enabled binding before asserting.
	NeoStackNativeChat::UpdateAllAttributes(*Copy);
	TestTrue(TEXT("Slate evaluation enables the newly visible recovery action"), Copy->IsEnabled());
	Copy->SimulateClick();
	TestTrue(TEXT("Recovery copies only the verified selected video"), Copies.Num() == 1 && Copies[0].Equals(Opens[0], ESearchCase::CaseSensitive));
	TestTrue(TEXT("Copy confirmation follows actual callback"), FNativeTutorialTestAccess::Copied(Card.ToSharedRef()));
	bCurrent = false;
	Watch->SimulateClick(); Copy->SimulateClick();
	TestTrue(TEXT("Changed owner/step refuses retained actions"), Opens.Num() == 1 && Copies.Num() == 1);
	bCurrent = true; bBrowserAvailable = true;
	Watch->SimulateClick();
	TestEqual(TEXT("Explicit retry requests the browser once"), Opens.Num(), 2);
	TestFalse(TEXT("Successful handoff clears the failure only; no completion is recorded"), FNativeTutorialTestAccess::Failed(Card.ToSharedRef()));
	Copy->SimulateClick(); TestEqual(TEXT("Recovery hides after successful handoff"), Copies.Num(), 1);
	Card->Shutdown(); Watch->SimulateClick();
	TestEqual(TEXT("Shutdown prevents reopening from retained controls"), Opens.Num(), 2);
	Card.Reset();
	// Retained children must have no raw card attributes, callbacks or styles.
	Watch->SlatePrepass(); Copy->SlatePrepass(); Watch->SimulateClick(); Copy->SimulateClick();
	TestTrue(TEXT("Actions remain inert after owner destruction"), Opens.Num() == 2 && Copies.Num() == 1);

	TSharedPtr<SNativeTutorialCard> Reentrant = BuildNativeTutorialCard(ENativeTutorialTopic::Overview);
	const auto ReentrantWatch = TutorialTests::Button(Reentrant.ToSharedRef(), "NativeTutorial.Watch");
	int32 ReentrantCalls = 0;
	FNativeTutorialTestAccess::OverrideHandoff(Reentrant.ToSharedRef(), [&](const FString&)
	{
		++ReentrantCalls;
		ReentrantWatch->SimulateClick(); // synchronous delegate reentry must not launch twice
		Reentrant->Shutdown(); Reentrant.Reset(); return false;
	});
	ReentrantWatch->SimulateClick();
	TestEqual(TEXT("Reentrant launch and synchronous owner retirement are safe"), ReentrantCalls, 1);
	ReentrantWatch->SlatePrepass(); ReentrantWatch->SimulateClick();
	TestEqual(TEXT("Retained child after reentrant destruction remains inert"), ReentrantCalls, 1);
	const auto Unknown = BuildNativeTutorialCard(static_cast<ENativeTutorialTopic>(255));
	TestFalse(TEXT("Invalid topic creates no actionable fallback"), TutorialTests::Button(Unknown, "NativeTutorial.Watch").IsValid());

	TSharedPtr<SNativeTutorialCard> DuringAdmission;
	bool bRetireOnCheck = false;
	DuringAdmission = BuildNativeTutorialCard(ENativeTutorialTopic::Overview, ENativeTutorialLayout::Compact,
		TAttribute<bool>::CreateLambda([&] { if (bRetireOnCheck && DuringAdmission) DuringAdmission->Shutdown(); return true; }));
	int32 AdmissionCalls = 0;
	FNativeTutorialTestAccess::OverrideHandoff(DuringAdmission.ToSharedRef(), [&](const FString&) { ++AdmissionCalls; return true; });
	bRetireOnCheck = true;
	TutorialTests::Button(DuringAdmission.ToSharedRef(), "NativeTutorial.Watch")->SimulateClick();
	TestEqual(TEXT("Retirement inside an admission callback cannot launch"), AdmissionCalls, 0);

	TSharedPtr<SNativeTutorialHelp> Help = BuildNativeTutorialHelp();
	TestEqual(TEXT("Help has stable settings identity"), Help->GetTag(), FName("NativeSettings.Content.Help"));
	const auto Overview = TutorialTests::Find(Help.ToSharedRef(), "NativeTutorial.Overview");
	const auto Claude = TutorialTests::Find(Help.ToSharedRef(), "NativeTutorial.ClaudeCode");
	if (!TestTrue(TEXT("Help exposes both distinct catalog cards"), Overview && Claude)) return false;
	int32 HelpCalls = 0;
	for (const auto& Topic : {Overview, Claude})
		FNativeTutorialTestAccess::OverrideHandoff(StaticCastSharedRef<SNativeTutorialCard>(Topic.ToSharedRef()),
			[&](const FString&) { ++HelpCalls; return true; });
	TutorialTests::Button(Overview.ToSharedRef(), "NativeTutorial.Watch")->SimulateClick();
	TestEqual(TEXT("Help has explicit working playback handoff"), HelpCalls, 1);
	ShutdownNativeTutorialHelp(Help.ToSharedRef()); Help.Reset();
	TutorialTests::Button(Overview.ToSharedRef(), "NativeTutorial.Watch")->SimulateClick();
	TutorialTests::Button(Claude.ToSharedRef(), "NativeTutorial.Watch")->SimulateClick();
	TestEqual(TEXT("Retained Help cards are retired together"), HelpCalls, 1);
	return true;
}
}
#endif
