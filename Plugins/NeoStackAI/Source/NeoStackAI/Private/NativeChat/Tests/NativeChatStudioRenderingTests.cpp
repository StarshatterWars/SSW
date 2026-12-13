// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChatStudioTestFixture.h"
#include "NativeChat/NativeChatStudio.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "ImageUtils.h"
#include "ImageCore.h"

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> FindStudioWidget(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (!Root->GetVisibility().IsVisible()) return nullptr;
	if (Root->GetTag() == Tag) return Root;
	auto* Children = Root->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I) if (const auto Found = FindStudioWidget(Children->GetChildAt(I), Tag)) return Found;
	return nullptr;
}
void PressStudioButton(const TSharedRef<SWidget>& Widget)
{
	FSlateApplication::Get().SetKeyboardFocus(Widget);
	FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0));
	FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0));
}
class FNativeStudioRenderCheck final : public IAutomationLatentCommand
{
public:
	explicit FNativeStudioRenderCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		FPlatformApplicationMisc::ClipboardPaste(PreviousClipboard);
		Service = MakeShared<StudioTest::FService>(); State = MakeShared<FNativeStudioState>(Service.ToSharedRef());
		Page = BuildNativeChatStudioForTest(State.ToSharedRef());
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Native Studio synthetic test"))).ClientSize(FVector2D(660,640))[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
		SetNativeChatStudioActive(Page.ToSharedRef(), true);
		Service->Complete(TEXT("models"), StudioTest::Catalog()); Service->Complete(TEXT("jobs"), TEXT("{\"jobs\":[]}"));
	}
	~FNativeStudioRenderCheck() { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Reported != Step) { Reported = Step; Test->AddInfo(FString::Printf(TEXT("Studio rendering step %d"), Step)); }
		if (Now - Started > 20) { Capture(TEXT("studio-failure.png")); Test->AddError(FString::Printf(TEXT("Studio rendering timed out at step %d."), Step)); Cleanup(); return true; }
		if (Now - Changed < 0.2) return false;
		if (Step == 0)
		{
			const auto Combo = FindStudioWidget(Page.ToSharedRef(), TEXT("NativeStudio.Model")); if (!Combo) return false;
			// Exercise the real combo's selection callback; no private page mutation seam.
			StaticCastSharedPtr<SComboBox<TSharedPtr<FNativeStudioModel>>>(Combo)->SetSelectedItem(State->GetModels()[0]);
			Next(Now); return false;
		}
		if (Step == 1)
		{
			const auto Input = FindStudioWidget(Page.ToSharedRef(), TEXT("NativeStudio.Field.prompt"));
			const auto Generate = FindStudioWidget(Page.ToSharedRef(), TEXT("NativeStudio.Generate")); if (!Input || !Generate) return false;
			StaticCastSharedPtr<SMultiLineEditableTextBox>(Input)->SetText(FText::FromString(TEXT("A mossy archway in a quiet forest")));
			PressStudioButton(Generate.ToSharedRef());
			Test->TestEqual(TEXT("Real generate button reaches synthetic service once"), Service->SubmitCount, 1);
			Test->TestTrue(TEXT("Actual prompt field reaches submitted JSON"), Service->SubmittedInput && Service->SubmittedInput->GetStringField(TEXT("prompt")) == TEXT("A mossy archway in a quiet forest"));
			Service->Complete(TEXT("submit"), FString(), false, TEXT("Fixture quota exhausted."));
			Next(Now); return false;
		}
		if (Step == 2)
		{
			const auto Input = FindStudioWidget(Page.ToSharedRef(), TEXT("NativeStudio.Field.prompt"));
			const auto Generate = FindStudioWidget(Page.ToSharedRef(), TEXT("NativeStudio.Generate")); if (!Input || !Generate) return false;
			Test->TestEqual(TEXT("Failed submission keeps visible draft"), StaticCastSharedPtr<SMultiLineEditableTextBox>(Input)->GetText().ToString(), FString(TEXT("A mossy archway in a quiet forest")));
			const auto Status = FindStudioWidget(Page.ToSharedRef(), TEXT("NativeStudio.Status"));
			Test->TestTrue(TEXT("Gateway failure is displayed"), Status && StaticCastSharedPtr<STextBlock>(Status)->GetText().ToString().Contains(TEXT("Fixture quota exhausted.")));
			PressStudioButton(Generate.ToSharedRef()); Service->Complete(TEXT("submit"), StudioTest::Job());
			Next(Now); return false;
		}
		if (Step == 3)
		{
			const auto Cancel = FindStudioWidget(Page.ToSharedRef(), TEXT("NativeStudio.Cancel.fixture-job")); if (!Cancel) return false;
			PressStudioButton(Cancel.ToSharedRef()); Test->TestEqual(TEXT("Real cancel button reaches exact job"), Service->CancelCount, 1);
			Service->Complete(TEXT("cancel:fixture-job"), StudioTest::Job(TEXT("cancelled")));
			State->Refresh(); Service->Complete(TEXT("models"), StudioTest::Catalog()); Service->Complete(TEXT("jobs"), StudioTest::List(TEXT("succeeded")));
			Next(Now); return false;
		}
		if (Step == 4)
		{
			const auto Result = FindStudioWidget(Page.ToSharedRef(), TEXT("NativeStudio.Result.fixture-job.0")); if (!Result) return false;
			Test->TestTrue(TEXT("Reported result has an actionable native control"), Result->IsEnabled());
			Test->TestFalse(TEXT("Terminal result stops polling"), State->NeedsPolling());
			Capture(TEXT("studio-660.png"));
			Scale = FSlateApplication::Get().GetApplicationScale() * Window->GetDPIScaleFactor();
			Window->Resize(FVector2D(320,640) * Scale); Next(Now); return false;
		}
		if (Step == 5)
		{
			const FVector2D Actual = Page->GetCachedGeometry().GetLocalSize();
			if (!Actual.Equals(FVector2D(320,640), 4) && !bAdjusted)
			{ Window->Resize(FVector2D(Window->GetSizeInScreen()) + (FVector2D(320,640) - Actual) * Scale); bAdjusted = true; Changed = Now; return false; }
			Test->TestTrue(TEXT("Native Studio fits narrow parent"), Actual.Equals(FVector2D(320,640), 4));
			for (const FName Tag : {FName("NativeStudio.Model"), FName("NativeStudio.Generate"), FName("NativeStudio.Jobs")})
			{
				const auto Widget = FindStudioWidget(Page.ToSharedRef(), Tag);
				Test->TestTrue(TEXT("Narrow primary controls retain nonzero layout"), Widget && Widget->GetCachedGeometry().GetLocalSize().X > 0 && Widget->GetCachedGeometry().GetLocalSize().X <= Actual.X && Widget->GetCachedGeometry().GetLocalSize().Y > 0);
			}
			Capture(TEXT("studio-320.png"));
			State->Refresh(); Service->Complete(TEXT("models"), StudioTest::Catalog());
			Service->Complete(TEXT("jobs"), StudioTest::TextJob(TEXT("The gate opens at dawn.\nRecorded transcript.") + FString::ChrN(32768, TEXT(' ')), TEXT("text"), true));
			Next(Now); return false;
		}
		if (Step == 6)
		{
			const auto Text = FindStudioWidget(Page.ToSharedRef(), TEXT("NativeStudio.Text.fixture-transcription"));
			const auto Copy = FindStudioWidget(Page.ToSharedRef(), TEXT("NativeStudio.CopyText.fixture-transcription"));
			const auto Truncated = FindStudioWidget(Page.ToSharedRef(), TEXT("NativeStudio.TextTruncated.fixture-transcription"));
			const auto Url = FindStudioWidget(Page.ToSharedRef(), TEXT("NativeStudio.Result.fixture-transcription.0"));
			if (!Text || !Copy || !Truncated || !Url) return false;
			const FString Displayed = StaticCastSharedPtr<SMultiLineEditableTextBox>(Text)->GetText().ToString();
			Test->TestTrue(TEXT("Recorded transcript appears in native result field"), Displayed.StartsWith(TEXT("The gate opens at dawn.\nRecorded transcript.")) && Displayed.Len() == 32768);
			Test->TestTrue(TEXT("Truncation is visibly explained"), StaticCastSharedPtr<STextBlock>(Truncated)->GetText().ToString().Contains(TEXT("truncated")));
			PressStudioButton(Copy.ToSharedRef()); FString Copied; FPlatformApplicationMisc::ClipboardPaste(Copied);
			Test->TestEqual(TEXT("Real copy action copies exactly the displayed bounded transcript"), Copied, Displayed);
			Capture(TEXT("studio-transcription-320.png"));
			SetNativeChatStudioActive(Page.ToSharedRef(), false);
			const int32 Reads = Service->ReadCount; State->Poll(); Test->TestEqual(TEXT("Leaving Studio stops reads"), Service->ReadCount, Reads);
			Cleanup(); return true;
		}
		return false;
	}
private:
	void Next(double Now) { ++Step; Changed = Now; }
	void Capture(const TCHAR* Name)
	{
		if (!Page) return; TArray<FColor> Pixels; FIntVector Size;
		if (!Test->TestTrue(TEXT("Capture native Studio pixels"), FSlateApplication::Get().TakeScreenshot(Page.ToSharedRef(), Pixels, Size)) || Pixels.IsEmpty()) return;
		const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / Name;
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(TEXT("Save Studio acceptance capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	void Cleanup()
	{
		if (bClosed) return; bClosed = true;
		if (Page) ShutdownNativeChatStudio(Page.ToSharedRef());
		if (Window) { Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); Window.Reset(); }
		Page.Reset(); State.Reset(); Service.Reset();
		FPlatformApplicationMisc::ClipboardCopy(*PreviousClipboard);
		if (const auto Focus = PreviousFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<StudioTest::FService> Service; TSharedPtr<FNativeStudioState> State;
	TSharedPtr<SWidget> Page; TSharedPtr<SWindow> Window; TWeakPtr<SWidget> PreviousFocus;
	FString PreviousClipboard;
	double Started = FPlatformTime::Seconds(), Changed = Started; float Scale = 1;
	int32 Step = 0, Reported = INDEX_NONE; bool bAdjusted = false, bClosed = false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeStudioRenderingTest, "NeoStack.NativeChat.Studio.RoutedControlsRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeStudioRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!TestTrue(TEXT("Slate is initialized"), FSlateApplication::IsInitialized())) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FNativeStudioRenderCheck(this)); return true;
}
}
#endif
