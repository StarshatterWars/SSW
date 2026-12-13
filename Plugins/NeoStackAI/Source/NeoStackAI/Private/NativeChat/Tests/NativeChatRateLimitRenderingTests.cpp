// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatRateLimits.h"
#include "NativeChat/NativeChatUsage.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "ImageCore.h"

namespace
{
TSharedPtr<SWidget> RateControl(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (!Root->GetVisibility().IsVisible()) return {};
	if (Root->GetTag() == Tag) return Root;
	const auto Children = Root->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = RateControl(Children->GetChildAt(Index), Tag)) return Found;
	return {};
}
TSharedPtr<SWidget> RateFocus(const TSharedRef<SWidget>& Widget, int32& Budget)
{
	if (--Budget < 0 || !Widget->GetVisibility().IsVisible() || !Widget->IsEnabled()) return {};
	if (Widget->SupportsKeyboardFocus()) return Widget;
	for (int32 Index = 0; Index < Widget->GetChildren()->Num(); ++Index)
		if (auto Focus = RateFocus(Widget->GetChildren()->GetChildAt(Index), Budget)) return Focus;
	return {};
}
bool RateKey(const TSharedRef<SWidget>& Widget, FKey Key)
{
	// SComboButton owns a focusable SButton; the menu anchor itself cannot take focus.
	int32 Budget = 32;
	const auto Focus = RateFocus(Widget, Budget);
	if (!Focus) return false;
	auto& Slate = FSlateApplication::Get(); Slate.SetKeyboardFocus(Focus, EFocusCause::SetDirectly);
	if (Slate.GetKeyboardFocusedWidget() != Focus) return false;
	Slate.ProcessKeyDownEvent(FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0));
	Slate.ProcessKeyUpEvent(FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0));
	return true;
}
struct FRateFixture
{
	FAgentRateLimitData Data;
	FOnAgentUsageDataUpdated Changed;
	FString RequestedAgent;
	int32 Requests = 0;
};
class FRateRenderingCheck final : public IAutomationLatentCommand
{
public:
	FRateRenderingCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InHost, TSharedRef<SWidget> InUsage,
		TSharedRef<SMultiLineEditableText> InDraft, TSharedRef<FRateFixture> InFixture, TWeakPtr<SWidget> InPreviousFocus)
		: Test(InTest), Host(InHost), Usage(InUsage), Draft(InDraft), Fixture(InFixture), PreviousFocus(InPreviousFocus) {}
	bool Update() override
	{
		using namespace NeoStackNativeChat;
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 20)
		{
			Test->AddError(FString::Printf(TEXT("Rate-limit popup exceeded deadline at step %d; menu=%d requests=%d bound=%d"), Step, Menu && Menu->IsOpen(), Fixture->Requests, Fixture->Changed.IsBound()));
			Capture(TEXT("rate-limits-failed.png")); return Finish();
		}
		if (Now - Changed < 0.25) return false;
		if (Step == 0)
		{
			const FVector2D Actual = Host->GetContent()->GetCachedGeometry().GetLocalSize();
			if (Actual.X <= 0) return false;
			if (!FMath::IsNearlyEqual(Actual.X, 320.0, 4.0) && !Adjusted)
			{
				const float Scale = FSlateApplication::Get().GetApplicationScale() * Host->GetDPIScaleFactor();
				Host->Resize(Host->GetClientSizeInScreen() + FVector2D(320 - Actual.X, 0) * Scale);
				Adjusted = true; Changed = Now; return false;
			}
			Test->TestTrue(TEXT("Fixture host reaches logical 320 width"), FMath::IsNearlyEqual(Actual.X, 320.0, 4.0));
			const auto Control = RateControl(Usage, TEXT("NativeChat.Usage"));
			if (!Control || Control->GetCachedGeometry().GetLocalSize().X <= 0) return false;
			Menu = StaticCastSharedPtr<SComboButton>(Control);
			if (!Test->TestTrue(TEXT("Keyboard targets the actual focusable Usage button"), RateKey(Menu.ToSharedRef(), EKeys::Enter))) return Finish();
			Step = 1; Changed = Now; return false;
		}
		if (Step == 1)
		{
			const auto Popup = Menu->GetMenuWindow();
			if (!Popup || !Menu->IsOpen()) return false;
			const auto Found = RateControl(Popup->GetContent(), TEXT("NativeUsage.Rates.Refresh"));
			if (!Found || Found->GetCachedGeometry().GetLocalSize().X <= 0) return false;
			Refresh = StaticCastSharedPtr<SButton>(Found);
			Test->TestEqual(TEXT("Opening Usage performs no request"), Fixture->Requests, 0);
			Test->TestTrue(TEXT("Reported zero survives actual popup rendering"), Text(TEXT("NativeUsage.Rates.Window0")).Contains(TEXT("0.0% used")));
			const auto Bounds = Popup->GetContent()->GetCachedGeometry();
			const auto Geometry = Refresh->GetCachedGeometry();
			const FVector2D End = Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition() + Geometry.GetAbsoluteSize());
			const FVector2D Start = Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition());
			Test->TestTrue(TEXT("Refresh fits inside its actual narrow popup"), Start.X >= -1 && End.X <= Bounds.GetLocalSize().X + 1);
			Capture(TEXT("rate-limits320.png"));
			if (!Test->TestTrue(TEXT("Keyboard targets the actual Refresh button"), RateKey(Refresh.ToSharedRef(), EKeys::Enter))) return Finish();
			Test->TestEqual(TEXT("Routed Refresh invokes exactly one synthetic request"), Fixture->Requests, 1);
			Test->TestEqual(TEXT("Refresh uses this exact selected agent"), Fixture->RequestedAgent, FString(TEXT("Claude Agent")));
			Step = 2; Changed = Now; return false;
		}
		if (Step == 2)
		{
			Test->TestTrue(TEXT("Pending refresh disables only its own action"), !Refresh->IsEnabled() && Draft->IsEnabled());
			Test->TestTrue(TEXT("Pending view retains last report"), Text(TEXT("NativeUsage.Rates.Status")).Contains(TEXT("Previous report")));
			FAgentRateLimitData Foreign; Foreign.AgentName = TEXT("Codex CLI"); Foreign.bHasData = true;
			Foreign.Primary.bHasUsedPercent = true; Foreign.Primary.UsedPercent = 99;
			Fixture->Changed.Broadcast(Foreign.AgentName, Foreign);
			Test->TestTrue(TEXT("Foreign event cannot replace the rendered zero"), Text(TEXT("NativeUsage.Rates.Window0")).Contains(TEXT("0.0% used")));
			Fixture->Data.bIsLoading = false; Fixture->Data.ErrorMessage = TEXT("Authentication unavailable for this local CLI account.");
			Fixture->Changed.Broadcast(Fixture->Data.AgentName, Fixture->Data);
			Step = 3; Changed = Now; return false;
		}
		if (Step == 3)
		{
			Test->TestTrue(TEXT("Auth error remains actionable and preserves last report"), Refresh->IsEnabled()
				&& Text(TEXT("NativeUsage.Rates.Status")).Contains(TEXT("Authentication unavailable")) && Text(TEXT("NativeUsage.Rates.Window0")).Contains(TEXT("0.0% used")));
			Capture(TEXT("rate-limits-auth320.png"));
			Fixture->Data.ErrorMessage.Reset(); Fixture->Data.Primary.UsedPercent = 42; Fixture->Data.LastUpdated = FDateTime::UtcNow();
			Fixture->Changed.Broadcast(Fixture->Data.AgentName, Fixture->Data);
			Step = 4; Changed = Now; return false;
		}
		if (Step == 4)
		{
			Test->TestTrue(TEXT("Selected provider event refreshes the existing popup"), Text(TEXT("NativeUsage.Rates.Window0")).Contains(TEXT("42.0% used")));
			Test->TestEqual(TEXT("Popup and request do not change the draft"), Draft->GetText().ToString(), FString(TEXT("Retain this unsent native draft")));
			SetNativeUsageSession(Usage, TEXT("rate-render-next-session"));
			Test->TestFalse(TEXT("Changing session closes the obsolete popup"), Menu->IsOpen());
			Test->TestFalse(TEXT("Closed popup removes monitor subscription"), Fixture->Changed.IsBound());
			const int32 Before = Fixture->Requests;
			Refresh->SimulateClick();
			Test->TestEqual(TEXT("Retained old button cannot request after popup shutdown"), Fixture->Requests, Before);
			return Finish();
		}
		return false;
	}
private:
	FString Text(FName Tag) const
	{
		const auto Popup = Menu ? Menu->GetMenuWindow() : TSharedPtr<SWindow>();
		const auto Widget = Popup ? RateControl(Popup->GetContent(), Tag) : TSharedPtr<SWidget>();
		return Widget ? StaticCastSharedPtr<STextBlock>(Widget)->GetText().ToString() : FString();
	}
	void Capture(const TCHAR* Name)
	{
		const auto Popup = Menu ? Menu->GetMenuWindow() : TSharedPtr<SWindow>();
		const auto Content = Popup ? Popup->GetContent() : Host->GetContent();
		TArray<FColor> Pixels; FIntVector Size;
		if (Test->TestTrue(TEXT("Capture rate-limit popup"), FSlateApplication::Get().TakeScreenshot(Content, Pixels, Size)) && !Pixels.IsEmpty())
		{
			const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / Name;
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			Test->TestTrue(TEXT("Save rate-limit popup capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
		}
	}
	bool Finish()
	{
		using namespace NeoStackNativeChat;
		ShutdownNativeUsageIndicator(Usage); Host->SetContent(SNullWidget::NullWidget);
		FSlateApplication::Get().RequestDestroyWindow(Host);
		if (const auto Focus = PreviousFocus.Pin(); Focus && FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef()))
			FSlateApplication::Get().SetKeyboardFocus(Focus, EFocusCause::SetDirectly);
		return true;
	}
	FAutomationTestBase* Test;
	TSharedRef<SWindow> Host; TSharedRef<SWidget> Usage; TSharedRef<SMultiLineEditableText> Draft;
	TSharedRef<FRateFixture> Fixture; TWeakPtr<SWidget> PreviousFocus;
	TSharedPtr<SComboButton> Menu; TSharedPtr<SButton> Refresh;
	bool Adjusted = false; int32 Step = 0; double Started = FPlatformTime::Seconds(), Changed = Started;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRateLimitRenderingTest, "NeoStack.NativeChat.Usage.RateLimitPopupRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeRateLimitRenderingTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	if (!RequireNativeChatRendering(*this)) return false;
	const auto Fixture = MakeShared<FRateFixture>();
	Fixture->Data.AgentName = TEXT("Claude Agent"); Fixture->Data.bHasData = true; Fixture->Data.LastUpdated = FDateTime::UtcNow();
	Fixture->Data.Primary.bHasUsedPercent = true; Fixture->Data.Primary.UsedPercent = 0;
	Fixture->Data.Primary.WindowDurationMinutes = 300; Fixture->Data.Primary.ResetsAt = FDateTime::UtcNow() + FTimespan::FromHours(1);
	FNativeRateLimitSource Source; Source.Changed = &Fixture->Changed;
	Source.Read = [Fixture](const FString&) { return Fixture->Data; };
	Source.Refresh = [Fixture](const FString& Agent)
	{
		++Fixture->Requests; Fixture->RequestedAgent = Agent; Fixture->Data.bIsLoading = true;
		Fixture->Changed.Broadcast(Agent, Fixture->Data); return true;
	};
	const auto Usage = BuildNativeUsageWithRatesForTest(TEXT("Claude Agent"), Source);
	SetNativeUsageSession(Usage, TEXT("rate-render-session"));
	const auto Draft = SNew(SMultiLineEditableText).Text(FText::FromString(TEXT("Retain this unsent native draft"))).AutoWrapText(true);
	const auto Content = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(10)
		[SNew(SVerticalBox) + SVerticalBox::Slot().FillHeight(1)[Draft] + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)[Usage]];
	const auto Host = SNew(SWindow).Title(FText::FromString(TEXT("Native rate-limit popup fixture"))).ClientSize(FVector2D(320, 600)).MinWidth(280)[Content];
	const TWeakPtr<SWidget> PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
	FSlateApplication::Get().AddWindow(Host);
	ADD_LATENT_AUTOMATION_COMMAND(FRateRenderingCheck(this, Host, Usage, Draft, Fixture, PreviousFocus));
	return true;
}
#endif
