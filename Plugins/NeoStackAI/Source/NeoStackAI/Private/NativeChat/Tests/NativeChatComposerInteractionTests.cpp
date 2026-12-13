// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatComposerInteractions.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatPreview.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/SMultiLineEditableText.h"
namespace NeoStackNativeChat
{
namespace ComposerInteractionTestsPrivate
{
TArray<FACPSlashCommand> Commands()
{
	TArray<FACPSlashCommand> Result;
	for (const TCHAR* Name : {TEXT("clear"), TEXT("compact"), TEXT("config")})
	{
		FACPSlashCommand Command; Command.Name = Name; Result.Add(Command);
	}
	return Result;
}
FKeyEvent Key(FKey KeyValue) { return FKeyEvent(KeyValue, FModifierKeysState(), 0, false, 0, 0); }
TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Widget, const FString& Type, FName Tag = NAME_None)
{
	if ((!Type.IsEmpty() && Widget->GetTypeAsString() == Type) || (!Tag.IsNone() && Widget->GetTag() == Tag)) return Widget;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
	{
		if (auto Found = Find(Children->GetChildAt(Index), Type, Tag)) return Found;
	}
	return nullptr;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCompletionStateTest, "NeoStack.NativeChat.Composer.CompletionState", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeCompletionStateTest::RunTest(const FString&)
{
	using namespace ComposerInteractionTestsPrivate;
	FNativeComposerCompletions State;
	FACPSlashCommand Nested; Nested.Name = TEXT("git/status");
	TArray<FACPSlashCommand> NestedCommands{Nested};
	State.Update(TEXT("A"), TEXT("/git/"), &NestedCommands);
	TestEqual(TEXT("Advertised nested slash name is preserved"),
		State.Accept(TEXT("A"), TEXT("/git/"), State.Generation, 0), FString(TEXT("/git/status ")));

	auto Source = Commands();
	State.Update(TEXT("A"), TEXT("/c"), &Source);
	const uint64 OldGeneration = State.Generation;
	TestEqual(TEXT("Advertised matches available"), State.Matches.Num(), 3);
	State.Key(Key(EKeys::Down), false);
	TestEqual(TEXT("Down selects next"), State.Selected, 1);
	TestEqual(TEXT("Enter accepts before send"), State.Key(Key(EKeys::Enter), false), ECompletionKeyResult::Accept);
	TestEqual(TEXT("Exact selected expansion"), State.Accept(TEXT("A"), TEXT("/c"), State.Generation, State.Selected), FString(TEXT("/compact ")));
	TestTrue(TEXT("Different session cannot consume visible match"), State.Accept(TEXT("B"), TEXT("/c"), State.Generation, 0).IsEmpty());
	TestTrue(TEXT("Changed query cannot consume visible match"), State.Accept(TEXT("A"), TEXT("/config"), State.Generation, 0).IsEmpty());
	TestEqual(TEXT("IME Enter never consumes completion"), State.Key(Key(EKeys::Enter), true), ECompletionKeyResult::Unhandled);
	const FModifierKeysState Shift(true, false, false, false, false, false, false, false, false);
	TestEqual(TEXT("Shift Enter remains newline"), State.Key(FKeyEvent(EKeys::Enter, Shift, 0, false, 0, 0), false), ECompletionKeyResult::Unhandled);
	State.Update(TEXT("A"), TEXT("/c"), &Source);
	TestTrue(TEXT("Replaced command generation rejects old button"), State.Accept(TEXT("A"), TEXT("/c"), OldGeneration, 0).IsEmpty());
	State.Key(Key(EKeys::Escape), false);
	TestTrue(TEXT("Escape dismisses"), State.Matches.IsEmpty());
	State.Update(TEXT("A"), TEXT("/c\n"), &Source);
	TestTrue(TEXT("Multiline text is not replaced by a command"), State.Matches.IsEmpty());
	for (int32 Index = 0; Index < 300; ++Index) { FACPSlashCommand Command; Command.Name = FString::Printf(TEXT("command%d"), Index); Source.Add(Command); }
	State.Update(TEXT("A"), TEXT("/"), &Source);
	TestEqual(TEXT("Only six choices retained"), State.Matches.Num(), 6);
	FACPSlashCommand Distant; Distant.Name = TEXT("zz-distant"); Source.Add(Distant);
	State.Update(TEXT("A"), TEXT("/zz"), &Source);
	TestTrue(TEXT("Late catalog continues instead of truncating"), State.IsSearching() && State.Matches.IsEmpty());
	TestEqual(TEXT("Pending Enter cannot fall through to send"), State.Key(Key(EKeys::Enter), false), ECompletionKeyResult::Changed);
	TestEqual(TEXT("Pending search preserves printable keys"), State.Key(Key(EKeys::Z), false), ECompletionKeyResult::Unhandled);
	State.Continue(TEXT("A"), TEXT("/zz"), &Source, State.Generation);
	TestEqual(TEXT("Match beyond256 is discoverable"), State.Matches.Num(), 1);
	if (!State.Matches.IsEmpty()) TestEqual(TEXT("Distant match is exact"), State.Matches[0].Name, FString(TEXT("zz-distant")));
	TestFalse(TEXT("Exhausted search becomes idle"), State.IsSearching());
	State.Update(TEXT("A"), TEXT("/absent"), &Source);
	const uint64 PendingGeneration = State.Generation;
	State.Key(Key(EKeys::Escape), false);
	TestFalse(TEXT("Pending Escape cancels continuation"), State.IsSearching());
	State.Continue(TEXT("A"), TEXT("/absent"), &Source, PendingGeneration);
	TestTrue(TEXT("Cancelled continuation cannot publish"), State.Matches.IsEmpty());
	State.Update(TEXT("A"), TEXT("/zz"), &Source);
	State.Continue(TEXT("B"), TEXT("/zz"), &Source, State.Generation);
	TestFalse(TEXT("Session replacement retires search"), State.IsSearching());
	State.Update(TEXT("A"), TEXT("/zz"), &Source);
	State.Continue(TEXT("A"), TEXT("/other"), &Source, State.Generation);
	TestFalse(TEXT("Query replacement retires search"), State.IsSearching());
	State.Update(TEXT("A"), FString::ChrN(100000, TEXT('x')), &Source);
	TestEqual(TEXT("Ordinary large drafts are never retained by completion state"), State.RetainedQueryCharacters(), 0);

	return true;
}
class FComposerInteractionCheck final : public IAutomationLatentCommand
{
public:
	FComposerInteractionCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		Focus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Page = CreateSelectionFollowForTest();
		Chip = BuildNativeAttachmentChip(TEXT("Keep this attachment"), FSimpleDelegate::CreateLambda([this] { ++Removed; }));
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Composer interaction test"))).ClientSize(FVector2D(680, 640))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().FillHeight(1)[Page.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight()[Chip.ToSharedRef()]
		];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
	}
	~FComposerInteractionCheck() { Cleanup(); }
	bool Update() override
	{
		using namespace ComposerInteractionTestsPrivate;
		if (FPlatformTime::Seconds() - Started > 10) { Test->AddError(TEXT("Composer interaction timed out")); Cleanup(); return true; }
		if (FPlatformTime::Seconds() - Started < 0.3) return false;
		auto Found = Find(Page.ToSharedRef(), TEXT("SNativeComposerText"));
		if (!Test->TestTrue(TEXT("Actual composer exists"), Found.IsValid())) { Cleanup(); return true; }
		auto Composer = StaticCastSharedPtr<SMultiLineEditableText>(Found);
		ConfigureNativeCompletionsForTest(Page.ToSharedRef(), TEXT("isolated-completion-A"), Commands());
		Composer->SetText(FText::FromString(TEXT("/c")));
		FSlateApplication::Get().SetKeyboardFocus(Composer);
		FSlateApplication::Get().ProcessKeyDownEvent(Key(EKeys::Down));
		FSlateApplication::Get().ProcessKeyUpEvent(Key(EKeys::Down));
		FSlateApplication::Get().ProcessKeyDownEvent(Key(EKeys::Tab));
		FSlateApplication::Get().ProcessKeyUpEvent(Key(EKeys::Tab));
		Test->TestEqual(TEXT("Routed Down and Tab expand selected command without send"), Composer->GetText().ToString(), FString(TEXT("/compact ")));
		Composer->SetText(FText::FromString(TEXT("/c")));
		Test->TestTrue(TEXT("Real IME context begins"), SetComposerCompositionForTest(Page.ToSharedRef(), true));
		Test->TestFalse(TEXT("Composer handler yields Enter during IME"), NativeComposerKeyForTest(Page.ToSharedRef(), Key(EKeys::Enter)).IsEventHandled());
		Test->TestEqual(TEXT("IME keeps draft exact"), Composer->GetText().ToString(), FString(TEXT("/c")));
		SetComposerCompositionForTest(Page.ToSharedRef(), false);
		NativeComposerKeyForTest(Page.ToSharedRef(), Key(EKeys::Enter));
		Test->TestEqual(TEXT("Enter after composition accepts, never sends"), Composer->GetText().ToString(), FString(TEXT("/clear ")));
		NativeComposerKeyForTest(Page.ToSharedRef(), FKeyEvent(EKeys::Enter, FModifierKeysState(), 0, true, 0, 0));
		Test->TestEqual(TEXT("Held Enter cannot send expanded command"), Composer->GetText().ToString(), FString(TEXT("/clear ")));
		FSlateApplication::Get().ProcessKeyUpEvent(Key(EKeys::Enter));
		SetNativeComposerEnterForTest(Page.ToSharedRef(), false);
		Composer->SetText(FText::FromString(TEXT("Ordinary multiline draft")));
		Test->TestFalse(TEXT("Repeated ordinary Enter remains available to native newline handling"),
			NativeComposerKeyForTest(Page.ToSharedRef(), FKeyEvent(EKeys::Enter, FModifierKeysState(), 0, true, 0, 0)).IsEventHandled());
		Test->TestFalse(TEXT("Fresh ordinary Enter resets acceptance and remains newline"),
			NativeComposerKeyForTest(Page.ToSharedRef(), Key(EKeys::Enter)).IsEventHandled());

		auto Label = Find(Chip.ToSharedRef(), FString(), TEXT("NativeChat.Attachment.Label"));
		auto Remove = Find(Chip.ToSharedRef(), FString(), TEXT("NativeChat.Attachment.Remove"));
		Test->TestTrue(TEXT("Attachment label is non-destructive and not a button"), Label && Label->GetTypeAsString() == TEXT("STextBlock"));
		Test->TestEqual(TEXT("Inspecting chip did not remove"), Removed, 0);
		if (Test->TestTrue(TEXT("Explicit remove target exists"), Remove.IsValid()))
		{
			FSlateApplication::Get().SetKeyboardFocus(Remove);
			FSlateApplication::Get().ProcessKeyDownEvent(Key(EKeys::Enter));
			FSlateApplication::Get().ProcessKeyUpEvent(Key(EKeys::Enter));
			Test->TestEqual(TEXT("Explicit keyboard remove fires once"), Removed, 1);
		}
		Cleanup(); return true;
	}
private:
	void Cleanup()
	{
		if (!Window) return;
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
		ShutdownForTest(Page.ToSharedRef());
		Window->SetContent(SNullWidget::NullWidget);
		FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
		Window.Reset(); Page.Reset(); Chip.Reset();
		if (auto Previous = Focus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Previous);
	}
	FAutomationTestBase* Test;
	TSharedPtr<SWidget> Page, Chip;
	TSharedPtr<SWindow> Window;
	TWeakPtr<SWidget> Focus;
	int32 Removed = 0;
	double Started = FPlatformTime::Seconds();
};
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeComposerInteractionRenderingTest, "NeoStack.NativeChat.Composer.InteractionRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeComposerInteractionRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FComposerInteractionCheck(this));
	return true;
}
}
#endif
