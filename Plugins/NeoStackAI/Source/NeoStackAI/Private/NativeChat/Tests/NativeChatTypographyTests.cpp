// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatPreview.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

namespace
{
TSharedPtr<SMultiLineEditableText> FindTypographyText(const TSharedRef<SWidget>& Widget, const FString& Type, const FString& Contains = FString())
{
	if (Widget->GetTypeAsString() == Type)
	{
		auto Text = StaticCastSharedRef<SMultiLineEditableText>(Widget);
		if (Contains.IsEmpty() || Text->GetText().ToString().Contains(Contains)) return Text;
	}
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindTypographyText(Children->GetChildAt(Index), Type, Contains)) return Found;
	return nullptr;
}
class FNativeTypographyCheck : public IAutomationLatentCommand
{
public:
	FNativeTypographyCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InWidget)
		: Test(InTest), Window(InWindow), Widget(InWidget) {}
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Changed < (Step == 3 ? 1.2 : 0.3)) return false;
		using namespace NeoStackNativeChat;
		if (Step == 2)
		{
			if (HasUiWakeForTest(Widget) && FPlatformTime::Seconds()-Changed<2.0) return false;
			Test->TestFalse(TEXT("Preference wake settles while composition remains active"),HasUiWakeForTest(Widget));
			Test->TestEqual(TEXT("Settling does not change composing font"),Composer->GetFont().Size,12.0f);
			// No text change, manual Refresh, or synthetic wake on completion.
			Test->TestFalse(TEXT("Real native IME context ends without inserting text"),SetComposerCompositionForTest(Widget,false));
			++Step; Changed=FPlatformTime::Seconds(); return false;
		}
		if (Step == 3)
		{
			Test->TestEqual(TEXT("No-op IME end applies pending font on native caret tick"), Composer->GetFont().Size, 10.0f);
			Test->TestEqual(TEXT("No-op IME round trip preserves exact draft"), Composer->GetText().ToString(), FString(TEXT("Unsent draft remains exact")));
			return Finish();
		}
		if (Step == 0)
		{
			Text = FindTypographyText(Widget, TEXT("SNativeMessageText"), TEXT("Typography body"));
			Composer = FindTypographyText(Widget, TEXT("SNativeComposerText"));
			if (!Test->TestTrue(TEXT("Rendered body and composer exist"), Text.IsValid() && Composer.IsValid())) return Finish();
			Composer->SetText(FText::FromString(TEXT("Unsent draft remains exact")));
			FSlateApplication::Get().SetKeyboardFocus(Text); Text->SelectAllText();
			Offset = ScrollOffsetForTest(Widget); Retained = RetainedMessagesForTest(Widget);
			SetTextSizesForTest(Widget, 12, 11);
			Test->TestEqual(TEXT("Selected body retains previous font"), Text->GetFont().Size, 10.0f);
			Test->TestTrue(TEXT("Selected widget remains intact"), Text->AnyTextSelected() && FindTypographyText(Widget,TEXT("SNativeMessageText"),TEXT("Typography body")) == Text);
			Capture(TEXT("typography-checklist-10.png"));
			const FModifierKeysState Modifiers;
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Right,Modifiers,0,false,0,0));
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::Right,Modifiers,0,false,0,0));
			++Step; Changed = FPlatformTime::Seconds(); return false;
		}
		auto Updated = FindTypographyText(Widget, TEXT("SNativeMessageText"), TEXT("Typography body"));
		auto Code = FindTypographyText(Widget, TEXT("SNativeMessageText"), TEXT("return 42"));
		if (Test->TestTrue(TEXT("Updated body and code remain visible"), Updated.IsValid() && Code.IsValid()))
		{
			Test->TestEqual(TEXT("Body receives chosen reading size"), Updated->GetFont().Size, 12.0f);
			Test->TestEqual(TEXT("Code receives independent chosen size"), Code->GetFont().Size, 11.0f);
			SetTextSizesForTest(Widget,12,11);
			Test->TestTrue(TEXT("Applying identical sizes does not discard cached widgets"), FindTypographyText(Widget,TEXT("SNativeMessageText"),TEXT("Typography body")) == Updated);
		}
		Test->TestEqual(TEXT("Composer receives reading size"), Composer->GetFont().Size, 12.0f);
		Capture(TEXT("typography-checklist-12.png"));
		Test->TestEqual(TEXT("Font application preserves draft"), Composer->GetText().ToString(), FString(TEXT("Unsent draft remains exact")));
		Test->TestEqual(TEXT("Font application preserves source window"), RetainedMessagesForTest(Widget), Retained);
		Test->TestTrue(TEXT("Top reading anchor remains stable"), FMath::IsNearlyEqual(ScrollOffsetForTest(Widget), Offset, 0.01));
		FSlateApplication::Get().SetKeyboardFocus(Composer);
		Test->TestTrue(TEXT("Real native IME context begins composition"),SetComposerCompositionForTest(Widget,true));
		SetTextSizesForTest(Widget,10,9);
		Test->TestEqual(TEXT("Active composition defers font application"),Composer->GetFont().Size,12.0f);
		// Let the finite preference wake drain before ending composition. UE's
		// own focused text caret timer must then drive the pending application.
		++Step; Changed=FPlatformTime::Seconds(); return false;
	}
private:
	void Capture(const TCHAR* Name)
	{
		TArray<FColor> Pixels; FIntVector Size;
		const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / Name;
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(TEXT("Checklist typography produces a saved rendered frame"), FSlateApplication::Get().TakeScreenshot(Widget, Pixels, Size)
			&& !Pixels.IsEmpty() && FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	bool Finish()
	{
		NeoStackNativeChat::ShutdownForTest(Widget); Window->SetContent(SNullWidget::NullWidget);
		FSlateApplication::Get().RequestDestroyWindow(Window); return true;
	}
	FAutomationTestBase* Test;
	TSharedRef<SWindow> Window;
	TSharedRef<SWidget> Widget;
	TSharedPtr<SMultiLineEditableText> Text, Composer;
	int32 Step = 0, Retained = 0;
	double Changed = FPlatformTime::Seconds(), Offset = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTypographyRenderingTest, "NeoStack.NativeChat.TypographyRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeTypographyRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	using namespace NeoStackNativeChat;
	auto Widget = CreateSelectionFollowForTest();
	FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant;
	FACPContentBlock Block; Block.Text = TEXT("Typography body\n\n- [ ] Pending item\n- [x] Completed item\n\n```cpp\nreturn 42;\n```"); Message.ContentBlocks.Add(MoveTemp(Block));
	SetTranscriptMessageForTest(Widget,Message); SetTextSizesForTest(Widget,10,9); ScrollToStartForTest(Widget);
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Native typography test"))).ClientSize(FVector2D(920,640))[Widget];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FNativeTypographyCheck(this,Window,Widget));
	return true;
}
#endif
