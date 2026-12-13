// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatLoadedSearch.h"
#include "NativeChat/NativeChatPreview.h"
#include "NativeChat/NativeChatComposerInteractions.h"
#include "ACPSessionManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "InputCoreTypes.h"
#include "ImageUtils.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Widgets/Text/STextBlock.h"
namespace
{
TSharedPtr<SWidget> FindSearchWidget(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag || (Tag == TEXT("Composer") && Root->GetTypeAsString() == TEXT("SNativeComposerText"))) return Root;
	FChildren* Children = Root->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I)
		if (auto Found = FindSearchWidget(Children->GetChildAt(I), Tag)) return Found;
	return nullptr;
}
class FLoadedSearchRendering final : public IAutomationLatentCommand
{
public:
	explicit FLoadedSearchRendering(FAutomationTestBase* InTest) : Test(InTest)
	{
		using namespace NeoStackNativeChat;
		Previous = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Manager = FACPSessionManager::CreateWithoutStorageForTest();
		FACPChatMessage Message; FACPContentBlock Block; Block.Text = TEXT("alpha tool alpha result alpha");
		Message.Role = EACPMessageRole::Assistant;
		Message.ContentBlocks.Add(MoveTemp(Block)); Id = Message.MessageId;
		FACPContentBlock Thought; Thought.Type = EACPContentBlockType::Thought; Thought.Text = TEXT("Analysis\nthought-needle-unique");
		Message.ContentBlocks.Add(MoveTemp(Thought));
		FACPContentBlock Call; Call.Type = EACPContentBlockType::ToolCall; Call.ToolCallId = TEXT("owned-search-tool"); Call.ToolName = TEXT("Read"); Call.ToolCallKind = TEXT("read"); Call.ToolArguments = TEXT("{}");
		Message.ContentBlocks.Add(MoveTemp(Call));
		FACPContentBlock Result; Result.Type = EACPContentBlockType::ToolResult; Result.ToolCallId = TEXT("owned-search-tool"); Result.ToolResultContent = TEXT("tool-needle-unique");
		Message.ContentBlocks.Add(MoveTemp(Result));
		TArray<FACPChatMessage> Messages; Messages.Add(MoveTemp(Message));
		Manager->SeedSessionForTest(Owner, MoveTemp(Messages));
		Manager->SeedSessionForTest(TEXT("search-other-owned"), {});
		Page = CreateLiveSnapshotForTest(Manager.ToSharedRef(), Owner);
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned loaded-search test"))).ClientSize(FVector2D(660, 500)).MinWidth(240)
			[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
	}
	~FLoadedSearchRendering() { Cleanup(); }
	bool Update() override
	{
		using namespace NeoStackNativeChat;
		if (FPlatformTime::Seconds() - Started > 12) { Test->AddError(TEXT("Loaded-search fixture deadline exceeded")); Cleanup(); return true; }
		if (Step == 0)
		{
			if (LiveSnapshotTextForTest(Page.ToSharedRef(), Id).IsEmpty()) return false;
			const FVector2D Actual = Page->GetCachedGeometry().GetLocalSize();
			if (!bNormalAdjusted)
			{
				Window->Resize(Window->GetClientSizeInScreen() + (FVector2D(660, 500) - Actual) * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale());
				bNormalAdjusted = true; Changed = FPlatformTime::Seconds(); return false;
			}
			if (FPlatformTime::Seconds() - Changed < 0.3) return false;
			Test->TestTrue(TEXT("Actual normal geometry is660x500"), Actual.Equals(FVector2D(660, 500), 4));
			Search = FindSearchWidget(Page.ToSharedRef(), TEXT("NativeChat.LoadedSearch"));
			Composer = StaticCastSharedPtr<SMultiLineEditableText>(FindSearchWidget(Page.ToSharedRef(), TEXT("Composer")));
			if (!Search || !Composer) { Test->AddError(TEXT("Actual Preview search/composer missing")); Cleanup(); return true; }
			Composer->SetText(FText::FromString(TEXT("exact unsent draft")));
			FSlateApplication::Get().SetKeyboardFocus(Composer);
			Composer->GoTo(FTextLocation(0, 5));
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::F,
				FModifierKeysState(false, false, true, false, false, false, false, false, false), 0, false, 0, 0));
			Test->TestTrue(TEXT("Actual Preview Ctrl+F opens loaded search"), IsNativeLoadedSearchOpen(Search.ToSharedRef()));
			Input = StaticCastSharedPtr<SSearchBox>(FindSearchWidget(Search.ToSharedRef(), TEXT("NativeChat.LoadedSearch.Query")));
			if (!Input) { Test->AddError(TEXT("Search query widget missing")); Cleanup(); return true; }
			Input->SetText(FText::FromString(TEXT("a")));
			Input->SetText(FText::FromString(TEXT("al")));
			Input->SetText(FText::FromString(TEXT("alp")));
			Input->SetText(FText::FromString(TEXT("alpha")));
			Test->TestEqual(TEXT("Rapid typing does not allocate captures"), NativeLoadedSearchCaptureStartsForTest(Search.ToSharedRef()), 0);
			++Step; return false;
		}
		if (Step == 1)
		{
			if (NativeLoadedSearchCountForTest(Search.ToSharedRef()) != 3) return false;
			Test->TestEqual(TEXT("Latest debounced query automatically starts exactly once"), NativeLoadedSearchCaptureStartsForTest(Search.ToSharedRef()), 1);
			Capture(TEXT("search-normal.png"));
			Test->TestEqual(TEXT("Search never jumps on result arrival"), NativeLoadedSearchSelectionForTest(Search.ToSharedRef()), INDEX_NONE);
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0));
			Test->TestEqual(TEXT("Routed Enter selects one explicit result"), NativeLoadedSearchSelectionForTest(Search.ToSharedRef()), 0);
			Test->TestEqual(TEXT("Draft is exact after search navigation"), Composer->GetText().ToString(), FString(TEXT("exact unsent draft")));
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0));
			Test->TestFalse(TEXT("Actual Escape closes search"), IsNativeLoadedSearchOpen(Search.ToSharedRef()));
			NativeLoadedSearchLateNavigateForTest(Search.ToSharedRef());
			Test->TestEqual(TEXT("Closed callback cannot navigate completed results"), NativeLoadedSearchSelectionForTest(Search.ToSharedRef()), 0);
			Test->TestTrue(TEXT("Weak prior composer focus restored"), Composer->HasKeyboardFocus());
			Test->TestEqual(TEXT("Original cursor preserved"), Composer->GetCursorLocation().GetOffset(), 5);
			OpenNativeLoadedSearch(Search.ToSharedRef());
			SelectNativeRecallSessionForTest(Page.ToSharedRef(), TEXT("search-other-owned")); ++Step; return false;
		}
		if (Step == 2)
		{
			Test->TestEqual(TEXT("Stale owner never navigates by itself"), NativeLoadedSearchSelectionForTest(Search.ToSharedRef()), INDEX_NONE);
			Scale = Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale();
			Window->Resize(FVector2D(320, 640) * Scale);
			Changed = FPlatformTime::Seconds(); ++Step; return false;
		}
		if (Step == 3)
		{
			if (FPlatformTime::Seconds() - Changed < 0.4) return false;
			const FVector2D Actual = Page->GetCachedGeometry().GetLocalSize();
			const FVector2D Target(320, 640);
			if (!Actual.Equals(Target, 4) && !bAdjusted && Actual.X > 0)
			{
				Window->Resize(Window->GetClientSizeInScreen() + (Target - Actual) * Scale);
				bAdjusted = true; Changed = FPlatformTime::Seconds(); return false;
			}
			Test->TestTrue(TEXT("Actual narrow logical geometry is320x640"), Actual.Equals(Target, 4));
			Capture(TEXT("search320.png"));
			const auto& RootGeometry = Page->GetCachedGeometry();
			const auto& InputGeometry = Input->GetCachedGeometry();
			const FVector2D InputEnd = RootGeometry.AbsoluteToLocal(InputGeometry.LocalToAbsolute(InputGeometry.GetLocalSize()));
			Test->TestTrue(TEXT("Search query remains usable and contained"), InputGeometry.GetLocalSize().X >= 80 && InputEnd.X <= Actual.X + 1);
			Input->SetText(FText::FromString(TEXT("new pending capture")));
			CloseNativeLoadedSearch(Search.ToSharedRef(), false);
			SelectNativeRecallSessionForTest(Page.ToSharedRef(), Owner);
			OpenNativeLoadedSearch(Search.ToSharedRef());
			Input->SetText(FText::FromString(TEXT("alpha")));
			++Step; return false;
		}
		if (Step == 4)
		{
			if (LiveSnapshotTextForTest(Page.ToSharedRef(), Id).IsEmpty()) return false;
			Input->SetText(FText::GetEmpty());
			Input->SetText(FText::FromString(TEXT("alpha")));
			++Step; return false;
		}
		if (Step == 5)
		{
			if (NativeLoadedSearchCountForTest(Search.ToSharedRef()) != 3) return false;
			Input->SetText(FText::FromString(TEXT("thought-needle-unique"))); ++Step; return false;
		}
		if (Step == 6)
		{
			if (NativeLoadedSearchCountForTest(Search.ToSharedRef()) != 1) return false;
			if (!AwaitRevealFrame()) return false;
			Test->TestTrue(TEXT("Fully folded result navigates Activity with disclosure guidance"), ContainsText(Search.ToSharedRef(), TEXT("Expand to view match")));
			if (!Click(TEXT("NativeChat.Activity")))
			{
				if (FPlatformTime::Seconds() - Changed > 2) return Fail(TEXT("Activity disclosure was not realized inside the window after search reveal"));
				return false;
			}
			bRevealRequested = false;
			Changed = FPlatformTime::Seconds(); ++Step; return false;
		}
		if (Step == 7)
		{
			if (FPlatformTime::Seconds() - Changed < 0.25) return false;
			if (!AwaitRevealFrame()) return false;
			Test->TestTrue(TEXT("Collapsed thought header gives disclosure guidance"), ContainsText(Search.ToSharedRef(), TEXT("Expand to view match")));
			if (!Click(TEXT("NativeChat.Thought"), true))
			{
				if (FPlatformTime::Seconds() - Changed > 2) return Fail(TEXT("Thought disclosure was not realized inside the window after search reveal"));
				return false;
			}
			bRevealRequested = false;
			Changed = FPlatformTime::Seconds(); ++Step; return false;
		}
		if (Step == 8)
		{
			if (FPlatformTime::Seconds() - Changed < 0.25) return false;
			if (!AwaitRevealFrame()) return false;
			Test->TestTrue(TEXT("Expanded thought reports visible match"), ContainsText(Search.ToSharedRef(), TEXT("Loaded text")) && !ContainsText(Search.ToSharedRef(), TEXT("Expand to view match")));
			if (!ContainsText(Page.ToSharedRef(), TEXT("thought-needle-unique"), true))
			{
				if (FPlatformTime::Seconds() - Changed > 2) return Fail(TEXT("Expanded thought body was not realized after search reveal"));
				return false;
			}
			Test->TestTrue(TEXT("Expanded thought body exists"), ContainsText(Page.ToSharedRef(), TEXT("thought-needle-unique"), true));
			bRevealRequested = false;
			Test->TestEqual(TEXT("Previous completed query has a selected result"), NativeLoadedSearchSelectionForTest(Search.ToSharedRef()), 0);
			const int32 CapturesBeforeEdit = NativeLoadedSearchCaptureStartsForTest(Search.ToSharedRef());
			Input->SetText(FText::FromString(TEXT("tool-needle-unique")));
			Test->TestEqual(TEXT("Edited query synchronously clears previous matches"), NativeLoadedSearchCountForTest(Search.ToSharedRef()), 0);
			Test->TestEqual(TEXT("Edited query synchronously clears previous selection"), NativeLoadedSearchSelectionForTest(Search.ToSharedRef()), INDEX_NONE);
			Test->TestEqual(TEXT("Immediate invalidation still defers new capture"), NativeLoadedSearchCaptureStartsForTest(Search.ToSharedRef()), CapturesBeforeEdit);
			++Step; return false;
		}
		if (Step == 9)
		{
			if (NativeLoadedSearchCountForTest(Search.ToSharedRef()) != 1) return false;
			if (!AwaitRevealFrame()) return false;
			if (!ContainsText(Search.ToSharedRef(), TEXT("Expand to view match")) && !bToolFailureCaptured)
			{
				bToolFailureCaptured = true;
				Capture(TEXT("search-tool-failure.png"));
				FString VisibleLabels;
				CollectLabels(Search.ToSharedRef(), VisibleLabels);
				Test->AddError(FString::Printf(TEXT("Collapsed paired result must navigate tool header with disclosure guidance. Query='%s'; selection=%d; visible search labels='%s'"),
					*Input->GetText().ToString(), NativeLoadedSearchSelectionForTest(Search.ToSharedRef()), *VisibleLabels));
			}
			if (!Click(TEXT("NativeChat.Tool")))
			{
				if (FPlatformTime::Seconds() - Changed > 2) return Fail(TEXT("Tool disclosure was not realized inside the window after search reveal"));
				return false;
			}
			bRevealRequested = false;
			Changed = FPlatformTime::Seconds(); ++Step; return false;
		}
		if (Step == 10)
		{
			if (FPlatformTime::Seconds() - Changed < 0.25) return false;
			if (!AwaitRevealFrame()) return false;
			Test->TestTrue(TEXT("Expanded tool result is navigable"), ContainsText(Search.ToSharedRef(), TEXT("1 of 1")));
			if (!ContainsText(Page.ToSharedRef(), TEXT("tool-needle-unique"), true))
			{
				if (FPlatformTime::Seconds() - Changed > 2) return Fail(TEXT("Expanded tool body was not realized after search reveal"));
				return false;
			}
			Test->TestTrue(TEXT("Expanded tool body exists"), ContainsText(Page.ToSharedRef(), TEXT("tool-needle-unique"), true));
			Test->TestEqual(TEXT("Mixed navigation preserves unsent draft"), Composer->GetText().ToString(), FString(TEXT("exact unsent draft")));
			SelectNativeRecallSessionForTest(Page.ToSharedRef(), TEXT("search-other-owned"));
			Enter();
			Test->TestTrue(TEXT("Enter on completed old-owner results is refused"), ContainsText(Search.ToSharedRef(), TEXT("Chat changed")));
			// Keep completed results for the terminal callback check.
			ShutdownNativeLoadedSearchWidget(Search.ToSharedRef());
			// Deliver the same commit handler and navigation callback a retained
			// input/button would invoke, after terminal shutdown with valid results.
			NativeLoadedSearchLateNavigateForTest(Search.ToSharedRef());
			OpenNativeLoadedSearch(Search.ToSharedRef());
			Test->TestEqual(TEXT("Late Enter/button cannot reveal retained results"), NativeLoadedSearchSelectionForTest(Search.ToSharedRef()), 0);
			Test->TestFalse(TEXT("Late callbacks cannot recreate widget wake"), NativeLoadedSearchHasWorkForTest(Search.ToSharedRef()));
			Test->TestFalse(TEXT("Terminal shutdown refuses reopen"), IsNativeLoadedSearchOpen(Search.ToSharedRef()));
			Cleanup(); return true;
		}
		return false;
	}
private:
	bool AwaitRevealFrame()
	{
		if (!bRevealRequested)
		{
			Enter();
			bRevealRequested = true;
			Changed = FPlatformTime::Seconds();
			return false;
		}
		// RequestScrollIntoView is deferred until the list's next tick. Do not
		// inspect or click children from the same input event that requested it.
		return FPlatformTime::Seconds() - Changed >= 0.05;
	}
	bool Fail(const TCHAR* Error) { Test->AddError(Error); Cleanup(); return true; }
	void Enter()
	{
		FSlateApplication::Get().SetKeyboardFocus(Input);
		FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0));
	}
	bool Click(FName Tag, bool bCaptureFolded = false)
	{
		const auto Button = FindSearchWidget(Page.ToSharedRef(), Tag);
		if (!Button) return false;
		const FGeometry& Geometry = Button->GetCachedGeometry();
		const FVector2D Size = Geometry.GetLocalSize();
		const FVector2D Center = Page->GetCachedGeometry().AbsoluteToLocal(Geometry.LocalToAbsolute(Size * 0.5));
		const FVector2D Bounds = Page->GetCachedGeometry().GetLocalSize();
		if (Size.X <= 0 || Size.Y <= 0 || Center.X < 0 || Center.Y < 0 || Center.X >= Bounds.X || Center.Y >= Bounds.Y) return false;
		if (bCaptureFolded) Capture(TEXT("search-folded.png"));
		FSlateApplication::Get().SetKeyboardFocus(Button);
		FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0));
		FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0));
		return true;
	}
	bool ContainsText(const TSharedRef<SWidget>& Root, const FString& Needle, bool bBodyOnly = false)
	{
		if (Root->GetTypeAsString() == TEXT("SNativeMessageText"))
			if (StaticCastSharedRef<SMultiLineEditableText>(Root)->GetText().ToString().Contains(Needle)) return true;
		if (!bBodyOnly && Root->GetTypeAsString() == TEXT("STextBlock"))
			if (StaticCastSharedRef<STextBlock>(Root)->GetText().ToString().Contains(Needle)) return true;
		FChildren* Children = Root->GetChildren();
		for (int32 I = 0; I < Children->Num(); ++I)
			if (ContainsText(Children->GetChildAt(I), Needle, bBodyOnly)) return true;
		return false;
	}
	void CollectLabels(const TSharedRef<SWidget>& Root, FString& Out)
	{
		if (Root->GetTypeAsString() == TEXT("STextBlock") && Root->GetVisibility().IsVisible())
		{
			if (!Out.IsEmpty()) Out += TEXT(" | ");
			Out += StaticCastSharedRef<STextBlock>(Root)->GetText().ToString();
		}
		FChildren* Children = Root->GetChildren();
		for (int32 I = 0; I < Children->Num(); ++I) CollectLabels(Children->GetChildAt(I), Out);
	}
	void Capture(const TCHAR* Name)
	{
		TArray<FColor> Pixels; FIntVector Size;
		if (Test->TestTrue(TEXT("Search produces rendered pixels"), FSlateApplication::Get().TakeScreenshot(Page.ToSharedRef(), Pixels, Size)) && !Pixels.IsEmpty())
		{
			const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / Name;
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			Test->TestTrue(TEXT("Save owned search screenshot"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
		}
	}
	void Cleanup()
	{
		using namespace NeoStackNativeChat;
		if (Search) CloseNativeLoadedSearch(Search.ToSharedRef(), false);
		if (Page) ShutdownForTest(Page.ToSharedRef());
		if (Window) { Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); }
		Input.Reset(); Search.Reset(); Composer.Reset(); Page.Reset(); Window.Reset(); Manager.Reset();
		if (auto Focus = Previous.Pin())
			if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef()).IsValid()) FSlateApplication::Get().SetKeyboardFocus(Focus);
		Previous.Reset();
	}
	FAutomationTestBase* Test;
	TSharedPtr<FACPSessionManager, ESPMode::ThreadSafe> Manager;
	TSharedPtr<SWidget> Page;
	FGuid Id;
	FString Owner = TEXT("owned-search-") + FGuid::NewGuid().ToString();
	TSharedPtr<SWidget> Search;
	TSharedPtr<SSearchBox> Input;
	TSharedPtr<SMultiLineEditableText> Composer;
	TSharedPtr<SWindow> Window;
	TWeakPtr<SWidget> Previous;
	int32 Step = 0;
	double Changed = 0;
	float Scale = 1;
	bool bAdjusted = false, bNormalAdjusted = false, bRevealRequested = false, bToolFailureCaptured = false;
	double Started = FPlatformTime::Seconds();
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoadedSearchRenderingTest, "NeoStack.NativeChat.SearchRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FLoadedSearchRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FLoadedSearchRendering(this));
	return true;
}
#endif
