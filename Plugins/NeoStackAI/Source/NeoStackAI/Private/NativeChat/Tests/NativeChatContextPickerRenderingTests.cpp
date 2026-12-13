// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatContextPicker.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatComposerInteractions.h"
#include "NativeChat/NativeChatPreview.h"
#include "ACPSessionManager.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include <atomic>
namespace
{
TSharedPtr<SWidget> FindContextControl(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag || (Tag == TEXT("Composer") && Root->GetTypeAsString() == TEXT("SNativeComposerText"))) return Root;
	auto* Children = Root->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindContextControl(Children->GetChildAt(Index), Tag)) return Found;
	return {};
}
FKeyEvent ContextKey(FKey Value, bool Repeat = false) { return FKeyEvent(Value, FModifierKeysState(), 0, Repeat, 0, 0); }
FKeyEvent ContextControlKey(FKey Value, bool Repeat = false)
{ return FKeyEvent(Value, FModifierKeysState(false, false, true, false, false, false, false, false, false), 0, Repeat, 0, 0); }
struct FContextWorkerFixture
{
	std::atomic<int32> SlowStarted{0}, Cancelled{0}, Calls{0}, Reloads{0};
};
class FContextPickerRender final : public IAutomationLatentCommand
{
public:
	explicit FContextPickerRender(FAutomationTestBase* InTest) : Test(InTest)
	{
		using namespace NeoStackNativeChat;
		Previous = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Test->TestTrue(TEXT("Owned context worker starts"), Jobs.Start(1, 4)); Fixture = MakeShared<FContextWorkerFixture, ESPMode::ThreadSafe>();
		Manager = FACPSessionManager::CreateWithoutStorageForTest();
		Manager->SeedSessionForTest(TEXT("context-owned-A"), {}); Manager->SeedSessionForTest(TEXT("context-owned-B"), {});
		Page = CreateLiveSnapshotForTest(Manager.ToSharedRef(), TEXT("context-owned-A"));
		ConfigureNativeContextPickerForTest(Page.ToSharedRef(), Jobs,
			[State = Fixture.ToSharedRef()](const FString& Query, bool Reload, const FBackgroundJobCancellation& Cancel)
			{
				++State->Calls;
				if (Reload) ++State->Reloads;
				if (Query == TEXT("slow"))
				{
					++State->SlowStarted;
					while (!Cancel.IsCancelled()) FPlatformProcess::Sleep(0.001f);
					++State->Cancelled;
				}
				FNativeContextResults Result;
				if (Query == TEXT("folders")) Result.Items.Add({TEXT("Source/Actors"), ENativeContextKind::Folder});
				else if (Query == TEXT("asset")) Result.Items.Add({TEXT("/Game/Props/Crate"), ENativeContextKind::Asset});
				else Result.Items.Add({Query == TEXT("new") ? TEXT("Source/NewA.cpp") : Query == TEXT("Source/Actors/") ? TEXT("Source/Actors/Player.cpp") : TEXT("Source/FooA.cpp"), ENativeContextKind::File});
				Result.Items.Add({TEXT("Source/") + FString::ChrN(100, TEXT('x')) + TEXT("/FooB.cpp"), ENativeContextKind::File});
				return Result;
			});
		SetNativeComposerEnterForTest(Page.ToSharedRef(), false); // An unexpected fallthrough cannot call a provider.
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned native context picker"))).ClientSize(FVector2D(640, 620)).MinWidth(240)[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
	}
	~FContextPickerRender() { Cleanup(); }
	bool Update() override
	{
		using namespace NeoStackNativeChat;
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 18) { Test->AddError(FString::Printf(TEXT("Context picker stage %d timed out"), Step)); return Finish(); }
		if (Step == 0)
		{
			if (!SizeReady(FVector2D(640, 620))) return false;
			Composer = StaticCastSharedPtr<SMultiLineEditableText>(FindContextControl(Page.ToSharedRef(), TEXT("Composer")));
			Picker = FindContextControl(Page.ToSharedRef(), TEXT("NativeChat.ContextPicker"));
			if (!Test->TestTrue(TEXT("Production Preview composer and picker exist"), Composer && Picker)) return Finish();
			Draft(TEXT("prefix @Fo suffix"), 10); Next(); return false;
		}
		if (Step == 1)
		{
			if (Count() != 2 || Now - Changed < 0.25) return false;
			if (!bRefreshed)
			{
				FSlateApplication::Get().ProcessKeyDownEvent(ContextControlKey(EKeys::R));
				FSlateApplication::Get().ProcessKeyDownEvent(ContextControlKey(EKeys::R, true));
				FSlateApplication::Get().ProcessKeyUpEvent(ContextControlKey(EKeys::R));
				Test->TestEqual(TEXT("Keyboard refresh clears only the result snapshot"), Count(), 0);
				Test->TestEqual(TEXT("Keyboard refresh preserves the exact draft"), Composer->GetText().ToString(), FString(TEXT("prefix @Fo suffix")));
				bRefreshed = true; Changed = Now; return false;
			}
			Test->TestEqual(TEXT("Held refresh key launches one explicit cache reload"), Fixture->Reloads.load(), 1);
			if (!RowPainted(0) || !RowPainted(1)) return false;
			if (!bMovedSelection)
			{
				Capture(TEXT("context-picker-640.png"));
				CheckRow(0, TEXT("Source/FooA.cpp"), TEXT("MainFrame.OpenSourceCodeEditor"), true);
				Press(EKeys::Down); bMovedSelection = true;
				return false; // Down rebuilds rows; inspect their next actual allotted geometry.
			}
			CheckRow(0, TEXT("Source/FooA.cpp"), TEXT("MainFrame.OpenSourceCodeEditor"), false);
			CheckRow(1, TEXT("Source/") + FString::ChrN(100, TEXT('x')) + TEXT("/FooB.cpp"), TEXT("MainFrame.OpenSourceCodeEditor"), true);
			Press(EKeys::Tab);
			const FString Expected = TEXT("prefix @Source/") + FString::ChrN(100, TEXT('x')) + TEXT("/FooB.cpp  suffix");
			Test->TestEqual(TEXT("Actual Down/Tab inserts one exact path, preserving both draft sides"), Composer->GetText().ToString(), Expected);
			Test->TestTrue(TEXT("Selection keeps composer focus"), Composer->HasKeyboardFocus());
			Test->TestTrue(TEXT("Completed mention is dismissed without being sent"), Picker->GetVisibility() == EVisibility::Collapsed && Manager->GetSessionMessageCount(TEXT("context-owned-A")) == 0);
			FSlateApplication::Get().ProcessKeyDownEvent(ContextControlKey(EKeys::Z));
			FSlateApplication::Get().ProcessKeyUpEvent(ContextControlKey(EKeys::Z));
			Test->TestEqual(TEXT("Slate Undo restores the original mention and both adjacent draft ranges"), Composer->GetText().ToString(), FString(TEXT("prefix @Fo suffix")));
			Draft(Expected, Expected.Len());
			Composer->GoTo(FTextLocation(0, Expected.Len())); Composer->InsertTextAtCursor(TEXT(" more"));
			Test->TestTrue(TEXT("Typing after the inserted mention keeps it dismissed"), Picker->GetVisibility() == EVisibility::Collapsed);
			Draft(TEXT("@slow"), 5); Next(); return false;
		}
		if (Step == 2)
		{
			if (Fixture->SlowStarted.load() != 1) return false;
			Press(EKeys::Enter);
			Test->TestEqual(TEXT("Pending path search consumes Enter without changing or submitting the draft"), Composer->GetText().ToString(), FString(TEXT("@slow")));
			Test->TestEqual(TEXT("Pending Enter does not send to an agent"), Manager->GetSessionMessageCount(TEXT("context-owned-A")), 0);
			Draft(TEXT("@new"), 4); Next(); return false;
		}
		if (Step == 3)
		{
			if (Count() != 2 || Fixture->Cancelled.load() != 1 || Now - Changed < 0.25) return false;
			Press(EKeys::Enter);
			Test->TestEqual(TEXT("Cancelled old query cannot replace the fresh selection"), Composer->GetText().ToString(), FString(TEXT("@Source/NewA.cpp ")));
			// Exercise a held acceptance separately from the test's physical key-up.
			Draft(TEXT("@Fo"), 3); Next(); return false;
		}
		if (Step == 4)
		{
			if (Count() != 2) return false;
			FSlateApplication::Get().ProcessKeyDownEvent(ContextKey(EKeys::Enter));
			Test->TestTrue(TEXT("Repeated accepting Enter is consumed before newline/send"), NativeComposerKeyForTest(Page.ToSharedRef(), ContextKey(EKeys::Enter, true)).IsEventHandled());
			Test->TestEqual(TEXT("Held Enter does not alter inserted text"), Composer->GetText().ToString(), FString(TEXT("@Source/FooA.cpp ")));
			FSlateApplication::Get().ProcessKeyUpEvent(ContextKey(EKeys::Enter));
			Draft(TEXT("@Fo"), 3); Adjusted = false; Window->Resize(FVector2D(320, 400) * Scale()); Next(); return false;
		}
		if (Step == 5)
		{
			if (Count() != 2 || !SizeReady(FVector2D(320, 400))) return false;
			Capture(TEXT("context-picker-320.png"));
			const auto& Parent = Page->GetCachedGeometry(); const auto& Geometry = Picker->GetCachedGeometry();
			const FVector2D End = Parent.AbsoluteToLocal(Geometry.LocalToAbsolute(Geometry.GetLocalSize()));
			Test->TestTrue(TEXT("Picker remains bounded within a short narrow Preview"), Geometry.GetLocalSize().X >= 200 && End.X <= Parent.GetLocalSize().X + 1 && Geometry.GetLocalSize().Y <= 101);
			const auto& ComposerGeometry = Composer->GetCachedGeometry();
			const FVector2D ComposerStart = Parent.AbsoluteToLocal(ComposerGeometry.GetAbsolutePosition());
			const FVector2D ComposerEnd = Parent.AbsoluteToLocal(ComposerGeometry.LocalToAbsolute(ComposerGeometry.GetLocalSize()));
			Test->TestTrue(TEXT("The actual draft remains visible below the picker"), ComposerGeometry.GetLocalSize().Y >= 30 && ComposerStart.Y >= End.Y - 1 && ComposerEnd.Y <= Parent.GetLocalSize().Y + 1);
			Retained = StaticCastSharedPtr<SButton>(FindContextControl(Picker.ToSharedRef(), TEXT("NativeChat.ContextPicker.0")));
			if (!Test->TestTrue(TEXT("Production result button exists"), Retained.IsValid())) return Finish();
			SelectNativeRecallSessionForTest(Page.ToSharedRef(), TEXT("context-owned-B")); Draft(TEXT("@new"), 4);
			Retained->SimulateClick();
			Test->TestEqual(TEXT("Retained A button cannot edit B's exact draft"), Composer->GetText().ToString(), FString(TEXT("@new")));
			Next(); return false;
		}
		if (Step == 6)
		{
			if (Count() != 2) return false;
			Test->TestTrue(TEXT("Real composition context starts"), SetComposerCompositionForTest(Page.ToSharedRef(), true));
			Test->TestFalse(TEXT("IME Enter remains owned by composition"), NativeComposerKeyForTest(Page.ToSharedRef(), ContextKey(EKeys::Enter)).IsEventHandled());
			SetComposerCompositionForTest(Page.ToSharedRef(), false);
			Retained = StaticCastSharedPtr<SButton>(FindContextControl(Picker.ToSharedRef(), TEXT("NativeChat.ContextPicker.0")));
			FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
			Test->TestTrue(TEXT("Focus loss dismisses context choices"), Picker->GetVisibility() == EVisibility::Collapsed);
			Draft(TEXT("@Fo"), 3); Next(); return false;
		}
		if (Step == 7)
		{
			if (Count() != 2) return false;
			if (Retained) Retained->SimulateClick();
			Test->TestEqual(TEXT("A retained prior-query button cannot consume current results"), Composer->GetText().ToString(), FString(TEXT("@Fo")));
			const auto Button = StaticCastSharedPtr<SButton>(FindContextControl(Picker.ToSharedRef(), TEXT("NativeChat.ContextPicker.0")));
			if (!Test->TestTrue(TEXT("Fresh result is clickable"), Button.IsValid())) return Finish();
			Button->SimulateClick();
			Test->TestEqual(TEXT("Current button inserts its exact path"), Composer->GetText().ToString(), FString(TEXT("@Source/FooA.cpp ")));
			Draft(TEXT("@folders"), 8); Next(); return false;
		}
		if (Step == 8)
		{
			if (Count() != 2 || !RowPainted(0)) return false;
			CheckRow(0, TEXT("Source/Actors/"), TEXT("ContentBrowser.AssetTreeFolderClosed"), true);
			Press(EKeys::Tab);
			Test->TestEqual(TEXT("Choosing a folder extends the same mention for browsing"), Composer->GetText().ToString(), FString(TEXT("@Source/Actors/")));
			Test->TestTrue(TEXT("Folder navigation keeps the draft focused and the next path query visible"), Composer->HasKeyboardFocus() && Picker->GetVisibility() == EVisibility::Visible);
			Next(); return false;
		}
		if (Step == 9)
		{
			if (Count() != 2) return false;
			Press(EKeys::Enter);
			Test->TestEqual(TEXT("Folder result inserts one final path without losing its prefix"), Composer->GetText().ToString(), FString(TEXT("@Source/Actors/Player.cpp ")));
			Draft(TEXT("@asset"), 6); Next(); return false;
		}
		if (Step == 10)
		{
			if (Count() != 2 || !RowPainted(0)) return false;
			CheckRow(0, TEXT("/Game/Props/Crate"), TEXT("ContentBrowser.ColumnViewAssetIcon"), true);
			Retained = StaticCastSharedPtr<SButton>(FindContextControl(Picker.ToSharedRef(), TEXT("NativeChat.ContextPicker.0")));
			Press(EKeys::Escape); Test->TestTrue(TEXT("Actual Escape dismisses before other Preview actions"), Picker->GetVisibility() == EVisibility::Collapsed);
			Next(); return false;
		}
		if (Step == 11)
		{
			if (Now - Changed < 0.25) return false;
			Test->TestFalse(TEXT("Settled dismissed picker has no persistent active timer"), Picker->HasActiveTimers());
			Draft(TEXT("@slow"), 5); Next(); return false;
		}
		if (Step == 12)
		{
			if (Fixture->SlowStarted.load() != 2) return false;
			Press(EKeys::Escape);
			Test->TestTrue(TEXT("Dismiss cancels a pending query without keeping a hidden active timer"), Picker->GetVisibility() == EVisibility::Collapsed && !Picker->HasActiveTimers());
			Draft(TEXT("@new"), 4); Next(); return false;
		}
		if (Step == 13)
		{
			if (Count() != 2 || Fixture->Cancelled.load() != 2) return false;
			Test->TestTrue(TEXT("Reopening consumes the canceled future before showing fresh results"), Picker->GetVisibility() == EVisibility::Visible && Composer->GetText().ToString() == TEXT("@new"));
			Draft(TEXT("@slow"), 5); Next(); return false;
		}
		if (Step == 14)
		{
			if (Fixture->SlowStarted.load() != 3) return false;
			const auto RetainedRefresh = StaticCastSharedPtr<SButton>(FindContextControl(Picker.ToSharedRef(), TEXT("NativeChat.ContextPicker.Refresh")));
			ShutdownForTest(Page.ToSharedRef()); Jobs.Shutdown();
			if (Retained) Retained->SimulateClick();
			const int32 Calls = Fixture->Calls.load();
			if (RetainedRefresh) RetainedRefresh->SimulateClick();
			Test->TestEqual(TEXT("Closed Refresh action cannot enqueue more path work"), Fixture->Calls.load(), Calls);
			Test->TestEqual(TEXT("Closed view cannot consume its retained action"), Composer->GetText().ToString(), FString(TEXT("@slow")));
			Test->TestEqual(TEXT("Shutdown cancels and joins the final owned worker"), Fixture->Cancelled.load(), 3);
			Test->TestTrue(TEXT("No fixture interaction submits a chat message"), Manager->GetSessionMessageCount(TEXT("context-owned-A")) == 0 && Manager->GetSessionMessageCount(TEXT("context-owned-B")) == 0);
			return Finish();
		}
		return false;
	}
private:
	bool RowPainted(int32 Index) const
	{
		const auto Image = FindContextControl(Picker.ToSharedRef(), FName(*FString::Printf(TEXT("NativeChat.ContextPicker.Icon.%d"), Index)));
		if (!Image) return false;
		const auto Size = Image->GetCachedGeometry().GetLocalSize();
		return Size.X > 0 && Size.Y > 0; // Wait for arrangement, never for a matching expected size.
	}
	void CheckRow(int32 Index, const FString& Label, const TCHAR* Icon, bool Selected)
	{
		using namespace NeoStackNativeChat;
		const auto Surface = StaticCastSharedPtr<SBorder>(FindContextControl(Picker.ToSharedRef(), FName(*FString::Printf(TEXT("NativeChat.ContextPicker.Surface.%d"), Index))));
		const auto Image = StaticCastSharedPtr<SImage>(FindContextControl(Picker.ToSharedRef(), FName(*FString::Printf(TEXT("NativeChat.ContextPicker.Icon.%d"), Index))));
		const auto Text = StaticCastSharedPtr<STextBlock>(FindContextControl(Picker.ToSharedRef(), FName(*FString::Printf(TEXT("NativeChat.ContextPicker.Label.%d"), Index))));
		if (!Test->TestTrue(TEXT("Actual picker row has its surface, image and label"), Surface && Image && Text)) return;
		const auto& Rows = FNativeChatDesign::Get().NavigationRow;
		Test->TestTrue(TEXT("Keyboard selection uses the shared quiet row surface"), Surface->GetBorderImage() == (Selected ? &Rows.ActiveBrush : &Rows.EvenRowBackgroundBrush));
		// SImage's brush accessor is protected. Check the real allotted icon size
		// and resource availability here; captured pixels verify the chosen symbol.
		const auto IconSize = Image->GetCachedGeometry().GetLocalSize();
		Test->TestTrue(FString::Printf(TEXT("Actual row %d icon is 14x14 (allotted %.1fx%.1f)"), Index, IconSize.X, IconSize.Y),
			IconSize.Equals(FVector2D(14, 14), 0.1f));
		Test->TestFalse(TEXT("The intended icon resource is registered"), FAppStyle::GetBrush(Icon)->GetResourceName().IsNone());
		Test->TestEqual(TEXT("Visible path has no ASCII selection prefix"), Text->GetText().ToString(), Label);
	}
	int32 Count() const { return Picker ? NeoStackNativeChat::NativeContextPickerCountForTest(Picker.ToSharedRef()) : 0; }
	float Scale() const { return Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale(); }
	void Next() { ++Step; Changed = FPlatformTime::Seconds(); }
	void Draft(const FString& Text, int32 Caret)
	{ FSlateApplication::Get().SetKeyboardFocus(Composer); Composer->SetText(FText::FromString(Text)); Composer->GoTo(FTextLocation(0, Caret)); }
	void Press(FKey Key)
	{ FSlateApplication::Get().ProcessKeyDownEvent(ContextKey(Key)); FSlateApplication::Get().ProcessKeyUpEvent(ContextKey(Key)); }
	bool SizeReady(FVector2D Target)
	{
		const auto Actual = Page->GetCachedGeometry().GetLocalSize();
		if (Actual.X <= 0 || FPlatformTime::Seconds() - Changed < 0.2) return false;
		if (!Adjusted && !Actual.Equals(Target, 4))
		{ Window->Resize(Window->GetClientSizeInScreen() + (Target - Actual) * Scale()); Adjusted = true; Changed = FPlatformTime::Seconds(); return false; }
		Test->TestTrue(TEXT("Owned Preview uses the requested logical size"), Actual.Equals(Target, 4)); return true;
	}
	void Capture(const TCHAR* Name)
	{
		TArray<FColor> Pixels; FIntVector Size;
		if (Test->TestTrue(TEXT("Capture actual context picker pixels"), FSlateApplication::Get().TakeScreenshot(Page.ToSharedRef(), Pixels, Size)) && !Pixels.IsEmpty())
		{
			const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / Name; IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			Test->TestTrue(TEXT("Save context picker capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
		}
	}
	bool Finish() { Cleanup(); return true; }
	void Cleanup()
	{
		if (bClosed) return; bClosed = true;
		if (Page) NeoStackNativeChat::ShutdownForTest(Page.ToSharedRef()); Jobs.Shutdown();
		if (Window) { Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); }
		if (auto Prior = Previous.Pin()) FSlateApplication::Get().SetKeyboardFocus(Prior);
	}
	FAutomationTestBase* Test;
	NeoStackNativeChat::FNativeChatBackgroundJobs Jobs;
	TSharedPtr<FContextWorkerFixture, ESPMode::ThreadSafe> Fixture;
	TSharedPtr<FACPSessionManager, ESPMode::ThreadSafe> Manager;
	TSharedPtr<SWidget> Page, Picker;
	TSharedPtr<SMultiLineEditableText> Composer;
	TSharedPtr<SButton> Retained;
	TSharedPtr<SWindow> Window;
	TWeakPtr<SWidget> Previous;
	int32 Step = 0;
	bool bClosed = false, Adjusted = false, bRefreshed = false, bMovedSelection = false;
	double Started = FPlatformTime::Seconds(), Changed = Started;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeContextPickerRenderingTest, "NeoStack.NativeChat.Composer.ContextPickerRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeContextPickerRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FContextPickerRender(this)); return true;
}
#endif
