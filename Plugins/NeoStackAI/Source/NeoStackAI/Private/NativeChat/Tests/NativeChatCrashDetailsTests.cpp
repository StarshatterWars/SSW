// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatMaintenanceSettings.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

namespace
{
TSharedPtr<SWidget> FindCrashWidget(const TSharedRef<SWidget>& Widget, FName Tag)
{
	if (Widget->GetTag() == Tag) return Widget;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindCrashWidget(Children->GetChildAt(Index), Tag)) return Found;
	return nullptr;
}

class FNativeCrashDetailsCheck final : public IAutomationLatentCommand
{
public:
	FNativeCrashDetailsCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		State = MakeShared<NeoStackNativeChat::FMaintenanceCrashViewState>();
		State->Record.Id = TEXT("synthetic-read-only-render-fixture");
		State->Record.Label = FText::FromString(TEXT("Assert  |  2000-01-01 00:00 UTC"));
		State->Record.Summary = FText::FromString(TEXT("Assertion failed: Fixture"));
		State->Record.Detail = TEXT("Assertion failed: Fixture\n") + FString::ChrN(240000, TEXT('x'));
		Root = SNew(SBox).Padding(8);
		InstallEntry();
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Native crash disclosure test"))).ClientSize(FVector2D(640,400))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
		Window->Resize(FVector2D(640,400) * Window->GetDPIScaleFactor());
	}
	~FNativeCrashDetailsCheck() { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 15) { Test->AddError(TEXT("Crash disclosure rendering timed out.")); Cleanup(); return true; }
		if (Now - Changed < 0.5) return false;
		if (Stage == 0)
		{
			Test->TestFalse(TEXT("Collapsed crash has no diagnostic text layout"), FindCrashWidget(Entry.ToSharedRef(), TEXT("NativeSettings.Crash.Details")).IsValid());
			CollapsedHeight = Entry->GetCachedGeometry().GetLocalSize().Y;
			Test->TestTrue(TEXT("Large saved record stays compact while collapsed"), CollapsedHeight > 0 && CollapsedHeight < 110);
			if (auto Report = FindCrashWidget(Entry.ToSharedRef(), TEXT("NativeSettings.Crash.Report")))
				Test->TestFalse(TEXT("Background work disables report mutation without blocking disclosure"), Report->IsEnabled());
			CheckReportVisible(); Capture(TEXT("collapsed"));
			Toggle();
		}
		else if (Stage == 1)
		{
			Test->TestTrue(TEXT("Keyboard disclosure expands the saved record"), State->bExpanded);
			auto Details = FindCrashWidget(Entry.ToSharedRef(), TEXT("NativeSettings.Crash.Details"));
			if (!Test->TestTrue(TEXT("Expanded crash constructs details lazily"), Details.IsValid())) { Cleanup(); return true; }
			Test->TestTrue(TEXT("Expanded diagnostics have a bounded viewport"), Details->GetCachedGeometry().GetLocalSize().Y <= 182);
			const auto Text = StaticCastSharedPtr<SMultiLineEditableTextBox>(Details)->GetText().ToString();
			Test->TestEqual(TEXT("Pathological saved data has a bounded display preview"), Text, State->Record.Detail.Left(16000));
			Test->TestTrue(TEXT("Full data is retained for exact Copy details"), State->Record.Detail.Len() > 240000);
			WeakDetails = Details;
			CheckReportVisible(); Capture(TEXT("expanded")); Toggle();
		}
		else if (Stage == 2)
		{
			Test->TestFalse(TEXT("Collapse releases the expensive diagnostic layout"), WeakDetails.IsValid());
			Test->TestFalse(TEXT("Collapse updates the list-owned disclosure state"), State->bExpanded);
			Test->TestTrue(TEXT("Collapse restores identical compact height"), FMath::IsNearlyEqual(static_cast<float>(Entry->GetCachedGeometry().GetLocalSize().Y), CollapsedHeight, 1.0f));
			Test->TestEqual(TEXT("Only user disclosure changes notify the virtualized list"), DisclosureChanges, 2);
			bBusy = false; State->bExpanded = true; InstallEntry();
		}
		else
		{
			Test->TestTrue(TEXT("Recycling a row preserves expanded disclosure state"), FindCrashWidget(Entry.ToSharedRef(), TEXT("NativeSettings.Crash.Details")).IsValid());
			if (auto Report = FindCrashWidget(Entry.ToSharedRef(), TEXT("NativeSettings.Crash.Report")))
				Test->TestTrue(TEXT("Report action becomes available after background work ends"), Report->IsEnabled());
			Test->TestEqual(TEXT("Read-only disclosure never submits a crash report"), ReportsRequested, 0);
			Cleanup(); return true;
		}
		++Stage; Changed = Now; return false;
	}
private:
	void InstallEntry()
	{
		Entry = NeoStackNativeChat::BuildNativeCrashHistoryEntry(State.ToSharedRef(), FSimpleDelegate::CreateLambda([this] { ++ReportsRequested; }),
			TAttribute<bool>::CreateLambda([this] { return !bBusy; }), FSimpleDelegate::CreateLambda([this] { ++DisclosureChanges; }));
		Root->SetContent(SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[Entry.ToSharedRef()]);
	}
	void Toggle()
	{
		auto Button = FindCrashWidget(Entry.ToSharedRef(), TEXT("NativeSettings.Crash.Toggle"));
		if (!Test->TestTrue(TEXT("Crash details exposes a keyboard-focusable control"), Button.IsValid())) return;
		FSlateApplication::Get().SetKeyboardFocus(Button);
		const FKeyEvent Event(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
		FSlateApplication::Get().ProcessKeyDownEvent(Event); FSlateApplication::Get().ProcessKeyUpEvent(Event);
	}
	void CheckReportVisible()
	{
		auto Button = FindCrashWidget(Entry.ToSharedRef(), TEXT("NativeSettings.Crash.Report"));
		if (!Test->TestTrue(TEXT("Report action remains available outside diagnostic text"), Button.IsValid())) return;
		const auto& Geometry = Button->GetCachedGeometry();
		const auto Bottom = Root->GetCachedGeometry().AbsoluteToLocal(Geometry.LocalToAbsolute(Geometry.GetLocalSize()));
		Test->TestTrue(TEXT("Report action is visible without scrolling a stacktrace"), Geometry.GetLocalSize().Y > 0 && Bottom.Y < Root->GetCachedGeometry().GetLocalSize().Y);
	}
	void Capture(const FString& Case)
	{
		TArray<FColor> Pixels; FIntVector Size;
		const bool bCaptured = FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size);
		Test->TestTrue(TEXT("Crash disclosure renders real pixels"), bCaptured && Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty());
		if (!bCaptured || Size.X <= 0 || Size.Y <= 0 || Pixels.IsEmpty()) return;
		const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / (TEXT("settings-crash-details-") + Case + TEXT(".png"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(TEXT("Crash disclosure screenshot saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	void Cleanup()
	{
		if (bCleaned || !FSlateApplication::IsInitialized()) return;
		bCleaned = true;
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
		if (Window) Window->SetContent(SNullWidget::NullWidget);
		Entry.Reset(); Root.Reset();
		if (Window) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
		Window.Reset();
		if (auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<NeoStackNativeChat::FMaintenanceCrashViewState> State;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SBox> Root;
	TSharedPtr<SWidget> Entry;
	TWeakPtr<SWidget> SavedFocus, WeakDetails;
	int32 Stage = 0, ReportsRequested = 0, DisclosureChanges = 0;
	float CollapsedHeight = 0;
	bool bCleaned = false, bBusy = true;
	double Started = FPlatformTime::Seconds(), Changed = Started;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCrashDetailsRenderTest, "NeoStack.NativeChat.CrashDetailsRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeCrashDetailsRenderTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("This test requires a rendered editor with Slate.")); return false; }

	ADD_LATENT_AUTOMATION_COMMAND(FNativeCrashDetailsCheck(this));
	return true;
}
#endif
