// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatEngineCompat.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace NeoStackNativeChat::DesignTests
{
struct FState
{
	bool Enabled = false;
	ECheckBoxState Checked = ECheckBoxState::Unchecked;
	int32 Actions = 0, Changes = 0, Cards = 0;
};
class FRendering final : public IAutomationLatentCommand
{
public:
	explicit FRendering(FAutomationTestBase* InTest) : Test(InTest), State(MakeShared<FState>())
	{
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		const auto& D = FNativeChatDesign::Get();
		const auto Owned = State;
		FNativeDesignAction Continue; Continue.Label = FText::FromString(TEXT("Continue")); Continue.Emphasis = ENativeDesignEmphasis::Primary;
		Continue.IsEnabled = TAttribute<bool>::CreateLambda([Owned] { return Owned->Enabled; });
		Continue.Icon = ENativeDesignIcon::ArrowRight;
		Continue.OnClicked = FOnClicked::CreateLambda([Owned] { ++Owned->Actions; return FReply::Handled(); });
		Primary = MakeNativeDesignAction(MoveTemp(Continue));
		FNativeDesignAction Later; Later.Label = FText::FromString(TEXT("Not now"));
		Secondary = MakeNativeDesignAction(MoveTemp(Later));
		FNativeDesignAction Theme; Theme.Label = FText::FromString(TEXT("Use editor theme")); Theme.Icon = ENativeDesignIcon::Settings;
		ThemeAction = MakeNativeDesignAction(MoveTemp(Theme));
		FNativeDesignSwitch Notifications; Notifications.Label = FText::FromString(TEXT("Completion notifications"));
		Notifications.IsEnabled = TAttribute<bool>::CreateLambda([Owned] { return Owned->Enabled; });
		Notifications.IsChecked = TAttribute<ECheckBoxState>::CreateLambda([Owned] { return Owned->Checked; });
		Notifications.OnChanged = FOnCheckStateChanged::CreateLambda([Owned](ECheckBoxState Value) { Owned->Checked = Value; ++Owned->Changes; });
		Switch = MakeNativeDesignSwitch(MoveTemp(Notifications));
		ThemeControl = SNew(SBox)[ThemeAction.ToSharedRef()];
		ThemeRow = MakeNativeDesignSettingRow(FText::FromString(TEXT("Appearance")), FText::FromString(TEXT("Keep NeoStack in step with the editor's colors, using the same appearance for every project.")), ThemeControl.ToSharedRef(), ENativeDesignIcon::Settings);
		SwitchRow = MakeNativeDesignSettingRow(FText::FromString(TEXT("Completion notifications")), FText::FromString(TEXT("Let me know when a task finishes.")), Switch.ToSharedRef(), ENativeDesignIcon::Bell, ENativeDesignSettingLayout::CompactHorizontal);
		Group = MakeNativeDesignGroup({ThemeRow.ToSharedRef(), SwitchRow.ToSharedRef()});
		FNativeDesignAction Watch; Watch.Label = FText::FromString(TEXT("Watch the getting started guide"));
		Watch.IsEnabled = TAttribute<bool>::CreateLambda([Owned] { return Owned->Enabled; });
		Watch.OnClicked = FOnClicked::CreateLambda([Owned] { ++Owned->Cards; return FReply::Handled(); });
		Card = MakeNativeDesignCardAction(SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,12,0)
			[SNew(SBox).WidthOverride(24).HeightOverride(24)[SNew(SImage).Image(NativeDesignIconBrush(ENativeDesignIcon::Play)).ColorAndOpacity(D.Text)]]
			+ SHorizontalBox::Slot().FillWidth(1)
			[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(TEXT("A quick tour"))).Font(D.LabelFont).ColorAndOpacity(D.Text)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,4,0,0)[SNew(STextBlock).Text(FText::FromString(TEXT("See the first steps at your own pace."))).Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(true)]], MoveTemp(Watch));
		auto Icons = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(10,10));
		for (int32 I = 1; I < static_cast<int32>(ENativeDesignIcon::Count); ++I)
			Icons->AddSlot()[SNew(SBox).WidthOverride(20).HeightOverride(20)
				[SNew(SImage).Image(NativeDesignIconBrush(static_cast<ENativeDesignIcon>(I))).ColorAndOpacity(D.MutedText)]];
		Content = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(20)
		[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignHeading(FText::FromString(TEXT("Make it yours")), FText::FromString(TEXT("A few preferences before your first project.")), ENativeDesignIcon::Sparkles)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,24,0,8)[SNew(STextBlock).Text(FText::FromString(TEXT("Preferences"))).Font(D.SectionFont).ColorAndOpacity(D.Text)]
		+ SVerticalBox::Slot().AutoHeight()[Group.ToSharedRef()]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0,20,0,0)
		[SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()[Primary.ToSharedRef()]
		+ SHorizontalBox::Slot().AutoWidth().Padding(8,0,0,0).VAlign(VAlign_Center)[Secondary.ToSharedRef()]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,20,0,0)[Card.ToSharedRef()]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,20,0,0)[Icons]];
		Root = SNew(SDPIScaler).DPIScale(1.f)[Content.ToSharedRef()];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned native design system"))).ClientSize(FVector2D(960,740))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
	}
	~FRendering() override { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 20)
		{ Test->AddError(FString::Printf(TEXT("Design rendering timed out at stage %d, root %.1f x %.1f."), Stage,
			Root->GetCachedGeometry().GetLocalSize().X, Root->GetCachedGeometry().GetLocalSize().Y)); Capture(TEXT("failure")); return Finish(); }
		if (GFrameCounter < SettleAfter) return false;
		switch (Stage)
		{
		case -1:
			if (!SizeReady(FVector2D(960,740))) return false;
			Test->TestTrue(TEXT("Initial caller bindings disable the actual action, card and switch before any setters"),
				!Primary->IsEnabled() && !Card->IsEnabled() && !Switch->IsEnabled());
			Test->TestTrue(TEXT("Initially disabled primary selects the disabled surface that is actually painted"),
				Primary->GetBorderImage() == &FNativeChatDesign::Get().PrimaryButton.Disabled);
			CheckLayout(true); Capture(TEXT("960-initial-disabled"));
			DisabledPrimarySurface = PrimarySurface();
			State->Enabled = true; // Let Slate evaluate the original binding during the next real frames.
			break;
		case 0:
			if (!SizeReady(FVector2D(960,740))) return false;
			Test->TestTrue(TEXT("Slate frames reevaluate all three construction-time enabled bindings"),
				Primary->IsEnabled() && Card->IsEnabled() && Switch->IsEnabled());
			Test->TestTrue(TEXT("Enabled primary has retired the disabled paint brush"),
				Primary->GetBorderImage() != &FNativeChatDesign::Get().PrimaryButton.Disabled);
			Test->TestTrue(TEXT("Actual primary surface pixels change between disabled and enabled states"),
				FMath::Abs(PrimarySurface() - DisabledPrimarySurface) > .05f);
			CheckLayout(true); Capture(TEXT("960"));
			if (!Focus(Primary)) return Finish();
			Key(EKeys::Enter, true); Key(EKeys::Enter, true, true);
			Test->TestEqual(TEXT("Press and held-key repeat do not activate before release"), State->Actions, 0);
			Test->TestTrue(TEXT("Native primary action paints its actual pressed state"), Primary->IsPressed());
			Capture(TEXT("960-pressed"));
			Key(EKeys::Enter, false); Test->TestEqual(TEXT("One native release activates once"), State->Actions, 1);
			if (!Focus(Switch)) return Finish();
			Key(EKeys::SpaceBar, true); Key(EKeys::SpaceBar, false);
			Test->TestTrue(TEXT("Native switch Space changes the bound setting once"), State->Checked == ECheckBoxState::Checked && State->Changes == 1);
			break;
		case 1:
			Test->TestTrue(TEXT("Painted switch reads the caller's checked state"), Switch->GetCheckedState() == ECheckBoxState::Checked);
			CheckLayout(true); Capture(TEXT("960-checked-focus"));
			Resize(FVector2D(464,740)); // 424-unit settings body after fixture page inset.
			break;
		case 2:
		{
			if (!SizeReady(FVector2D(464,740))) return false;
			Test->TestTrue(TEXT("Whole-settings 640 case has its actual 424-unit body"), FMath::IsNearlyEqual(Group->GetCachedGeometry().GetLocalSize().X, 424, 3));
			CheckLayout(true); const auto Copy = FindCopy(SwitchRow.ToSharedRef());
			if (!Test->TestTrue(TEXT("Compact setting copy remains available for resize comparison"), Copy.IsValid())) return Finish();
			CopyWidth424 = Copy->GetCachedGeometry().GetLocalSize().X;
			Capture(TEXT("body424")); Resize(FVector2D(624,740));
			break;
		}
		case 3:
		{
			if (!SizeReady(FVector2D(624,740))) return false;
			Test->TestTrue(TEXT("Whole-settings 800 case has its actual 584-unit body"), FMath::IsNearlyEqual(Group->GetCachedGeometry().GetLocalSize().X, 584, 3));
			CheckLayout(true); const auto Copy = FindCopy(SwitchRow.ToSharedRef());
			if (!Test->TestTrue(TEXT("Expanded setting copy remains available for resize comparison"), Copy.IsValid())) return Finish();
			Test->TestTrue(TEXT("Expanding the settings body gives all 160 spare units to its copy"), FMath::IsNearlyEqual(
				Copy->GetCachedGeometry().GetLocalSize().X - CopyWidth424, 160, 3));
			Test->TestTrue(TEXT("Wide settings copy uses the space beyond the old 180-unit fixed column"),
				Copy->GetCachedGeometry().GetLocalSize().X > 450);
			Capture(TEXT("body584")); Resize(FVector2D(320,740));
			break;
		}
		case 4:
			if (!SizeReady(FVector2D(320,740))) return false;
			CheckLayout(); Capture(TEXT("320"));
			State->Checked = ECheckBoxState::Undetermined;
			break;
		case 5:
			Test->TestTrue(TEXT("External mixed setting is represented without coercing the model"), Switch->GetCheckedState() == ECheckBoxState::Undetermined);
			Capture(TEXT("320-mixed"));
			if (!Focus(Switch)) return Finish();
			Key(EKeys::SpaceBar, true); Key(EKeys::SpaceBar, false);
			Test->TestTrue(TEXT("Native mixed-state activation follows checkbox semantics"), State->Checked == ECheckBoxState::Unchecked && State->Changes == 2);
			if (!Focus(Card)) return Finish();
			Key(EKeys::Enter, true); Key(EKeys::Enter, true, true);
			Test->TestEqual(TEXT("Whole-card repeat does not launch repeatedly"), State->Cards, 0);
			Key(EKeys::Enter, false); Test->TestEqual(TEXT("One whole-card release invokes one explicit action"), State->Cards, 1);
			State->Enabled = false;
			NeoStackNativeChat::UpdateAllAttributes(*Primary); NeoStackNativeChat::UpdateAllAttributes(*Card); NeoStackNativeChat::UpdateAllAttributes(*Switch);
			Primary->SimulateClick(); Card->SimulateClick();
			Test->TestTrue(TEXT("Retained disabled primary/card controls block callbacks"), State->Actions == 1 && State->Cards == 1);
			Switch->OnKeyDown(Switch->GetCachedGeometry(), FKeyEvent(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0));
			Switch->OnKeyUp(Switch->GetCachedGeometry(), FKeyEvent(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0));
			Test->TestTrue(TEXT("Disabled retained switch cannot mutate the caller's bound setting"), State->Checked == ECheckBoxState::Unchecked && State->Changes == 2);
			break;
		case 6:
			Test->TestTrue(TEXT("All retained controls repaint disabled from the same source binding"),
				!Primary->IsEnabled() && !Card->IsEnabled() && !Switch->IsEnabled()
				&& Primary->GetBorderImage() == &FNativeChatDesign::Get().PrimaryButton.Disabled);
			CheckLayout(); Capture(TEXT("320-disabled"));
			State->Enabled = true;
			Root->SetDPIScale(1.25f); Resize(FVector2D(480,740));
			break;
		case 7:
			if (!SizeReady(FVector2D(480,740))) return false;
			Test->TestTrue(TEXT("The original binding remains live after disable and re-enable"), Primary->IsEnabled() && Card->IsEnabled() && Switch->IsEnabled());
			CheckLayout(); Capture(TEXT("480-dpi125"));
			Test->TestTrue(TEXT("Primitives do not own active timers while idle"), !HasTimer(Content.ToSharedRef()));
#if WITH_ACCESSIBILITY
			Test->TestTrue(TEXT("Switch and whole-card action expose meaningful native accessibility names"),
				Switch->GetAccessibleText().ToString() == TEXT("Completion notifications") && Card->GetAccessibleText().ToString() == TEXT("Watch the getting started guide"));
#endif
			if (!Focus(ThemeAction)) return Finish();
			ThemeControl->SetWidthOverride(280);
			Group->SetFlowDirectionPreference(EFlowDirectionPreference::RightToLeft);
			Root->SetDPIScale(1.f); Resize(FVector2D(624,740));
			break;
		case 8:
			if (!SizeReady(FVector2D(624,740))) return false;
			CheckLayout(true, true); Capture(TEXT("body584-wide-rtl"));
			Test->TestTrue(TEXT("Width and flow changes retain the actual focused control"), FSlateApplication::Get().GetKeyboardFocusedWidget() == ThemeAction);
			Resize(FVector2D(464,740));
			break;
		case 9:
			if (!SizeReady(FVector2D(464,740))) return false;
			CheckLayout(false, true); Capture(TEXT("body424-wide-rtl"));
			Test->TestTrue(TEXT("A wide control keeps its desired width when the row stacks"), FMath::IsNearlyEqual(ThemeAction->GetCachedGeometry().GetLocalSize().X, 280, 2));
			Group->SetFlowDirectionPreference(EFlowDirectionPreference::LeftToRight); Resize(FVector2D(624,740));
			break;
		case 10:
			if (!SizeReady(FVector2D(624,740))) return false;
			CheckLayout(true); Capture(TEXT("body584-wide"));
			StableRowHeights = FVector2D(ThemeRow->GetCachedGeometry().GetLocalSize().Y, SwitchRow->GetCachedGeometry().GetLocalSize().Y);
			break;
		case 11:
			CheckLayout(true);
			Test->TestTrue(TEXT("Wrapped settings row heights converge and stay stable across idle frames"), StableRowHeights.Equals(
				FVector2D(ThemeRow->GetCachedGeometry().GetLocalSize().Y, SwitchRow->GetCachedGeometry().GetLocalSize().Y), .1));
			for (const auto& Row : {ThemeRow, SwitchRow})
			{
				const auto Copy = FindCopy(Row.ToSharedRef()); const auto Layout = Copy ? Copy->GetParentWidget() : TSharedPtr<SWidget>();
				if (!Test->TestTrue(TEXT("Responsive layout retains its two actual native children"), Layout && Layout->GetChildren()->Num() == 2)) continue;
				const auto Geometry = Layout->GetCachedGeometry();
				Layout->SlatePrepass(Geometry.GetAccumulatedLayoutTransform().GetScale());
				Test->TestFalse(TEXT("A completed row prepass starts clean"), Layout->NeedsPrepass());
				for (int32 Idle = 0; Idle < 4; ++Idle) Layout->Tick(Geometry, FPlatformTime::Seconds(), 0.f);
				Test->TestFalse(TEXT("Unchanged-width native ticks do not invalidate layout again"), Layout->NeedsPrepass());
			}
			Test->TestTrue(TEXT("Responsive layout does not replace focused widgets or add idle active timers"),
				FSlateApplication::Get().GetKeyboardFocusedWidget() == ThemeAction && !HasTimer(Content.ToSharedRef()));
			return Finish();
		}
		++Stage; SettleAfter = GFrameCounter + 3; return false;
	}
private:
	bool Focus(const TSharedPtr<SWidget>& Widget)
	{
		FSlateApplication::Get().SetKeyboardFocus(Widget, EFocusCause::SetDirectly);
		return Test->TestTrue(TEXT("Exact enabled control owns keyboard focus"), Widget && Widget->IsEnabled() && FSlateApplication::Get().GetKeyboardFocusedWidget() == Widget);
	}
	void Key(FKey Code, bool Down, bool Repeat = false)
	{
		const FKeyEvent Event(Code, FModifierKeysState(), 0, Repeat, 0, 0);
		Test->TestTrue(TEXT("Native control handles the real key event"), Down ? FSlateApplication::Get().ProcessKeyDownEvent(Event) : FSlateApplication::Get().ProcessKeyUpEvent(Event));
	}
	void Resize(FVector2D Target)
	{
		Window->Resize(Window->GetClientSizeInScreen() + (Target - Root->GetCachedGeometry().GetLocalSize()) * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale());
		bAdjusted = true;
	}
	bool SizeReady(FVector2D Target)
	{
		const auto Size = Root->GetCachedGeometry().GetLocalSize();
		if (Size.Equals(Target, 3)) { bAdjusted = false; return true; }
		if (!bAdjusted && Size.X > 0) Resize(Target);
		return false;
	}
	TSharedPtr<SWidget> FindCopy(const TSharedRef<SWidget>& Widget, int32 Depth = 0) const
	{
		if (Widget->GetTag() == FName("NativeChat.Design.SettingCopy")) return Widget;
		if (Depth >= 16) return {};
		const auto Children = Widget->GetChildren();
		for (int32 I = 0; I < Children->Num(); ++I) if (const auto Found = FindCopy(Children->GetChildAt(I), Depth + 1)) return Found;
		return {};
	}
	void CheckLayout(bool RequireInline = false, bool RTL = false)
	{
		const auto& Outer = Content->GetCachedGeometry();
		for (const TSharedPtr<SWidget>& Widget : TArray<TSharedPtr<SWidget>>{Group, ThemeAction, Switch, Primary, Secondary, Card})
		{
			const auto& G = Widget->GetCachedGeometry();
			const auto Start = Outer.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector));
			const auto End = Outer.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
			Test->TestTrue(TEXT("Visible group and controls fit the current viewport"), Start.X >= -1 && Start.Y >= -1
				&& End.X <= Outer.GetLocalSize().X + 1 && End.Y <= Outer.GetLocalSize().Y + 1 && G.GetLocalSize().X > 0 && G.GetLocalSize().Y > 0);
		}
		Test->TestTrue(TEXT("Primary and secondary preserve compact consistent heights at every DPI"),
			FMath::IsNearlyEqual(Primary->GetCachedGeometry().GetLocalSize().Y, 32, 1) && FMath::IsNearlyEqual(Secondary->GetCachedGeometry().GetLocalSize().Y, 28, 1));
		for (const auto& Pair : {TPair<TSharedPtr<SWidget>,TSharedPtr<SWidget>>(ThemeRow, ThemeAction), TPair<TSharedPtr<SWidget>,TSharedPtr<SWidget>>(SwitchRow, Switch)})
		{
			const auto& Row = Pair.Key->GetCachedGeometry(); const auto& Control = Pair.Value->GetCachedGeometry();
			const auto Start = Row.AbsoluteToLocal(Control.LocalToAbsolute(FVector2D::ZeroVector));
			const auto End = Row.AbsoluteToLocal(Control.LocalToAbsolute(Control.GetLocalSize()));
			Test->TestTrue(TEXT("Settings controls share the logical trailing card inset"), RTL
				? FMath::IsNearlyEqual(Start.X, 16, 2) : FMath::IsNearlyEqual(End.X, Row.GetLocalSize().X - 16, 2));
			const auto CopyWidget = FindCopy(Pair.Key.ToSharedRef());
			if (!Test->TestTrue(TEXT("Production row exposes its actual copy layout"), CopyWidget.IsValid())) continue;
			const auto& Copy = CopyWidget->GetCachedGeometry();
			const auto CopyStart = Row.AbsoluteToLocal(Copy.LocalToAbsolute(FVector2D::ZeroVector));
			const auto CopyEnd = Row.AbsoluteToLocal(Copy.LocalToAbsolute(Copy.GetLocalSize()));
			const float InnerWidth = Row.GetLocalSize().X - 32;
			const bool Stacked = Pair.Key == ThemeRow && (InnerWidth < 280 || 180 + 16 + Control.GetLocalSize().X > InnerWidth + .5f);
			Test->TestTrue(TEXT("Row follows actual control width and preserves separation from copy"), Stacked
				? Start.Y >= CopyEnd.Y + 9 : (RTL ? CopyStart.X >= End.X + 15 : Start.X >= CopyEnd.X + 15) && Start.Y < CopyEnd.Y && End.Y > CopyStart.Y);
			Test->TestTrue(TEXT("Copy receives the entire remaining row width, or the full line when stacked"), FMath::IsNearlyEqual(
				Copy.GetLocalSize().X, Stacked ? InnerWidth : InnerWidth - Control.GetLocalSize().X - 16, 2));
			Test->TestTrue(TEXT("Copy starts at the logical leading inset and remains contained"),
				(RTL ? FMath::IsNearlyEqual(CopyEnd.X, Row.GetLocalSize().X - 16, 2) : FMath::IsNearlyEqual(CopyStart.X, 16, 2))
				&& CopyStart.X >= 15 && CopyEnd.X <= Row.GetLocalSize().X - 15 && CopyStart.Y >= 11 && CopyEnd.Y <= Row.GetLocalSize().Y - 11);
			if (RequireInline) Test->TestFalse(TEXT("Small settings controls remain beside labels at the actual 424/584 body widths"), Stacked);
		}
	}
	bool HasTimer(const TSharedRef<SWidget>& Widget, int32 Depth = 0) const
	{
		if (Widget->HasActiveTimers() || Depth > 32) return true;
		const auto Children = Widget->GetChildren();
		for (int32 I = 0; I < Children->Num(); ++I) if (HasTimer(Children->GetChildAt(I), Depth + 1)) return true;
		return false;
	}
	float PrimarySurface()
	{
		TArray<FColor> Pixels; FIntVector Size;
		if (!Test->TestTrue(TEXT("Primary state comparison reads actual RHI pixels"),
			FSlateApplication::Get().TakeScreenshot(Primary.ToSharedRef(), Pixels, Size) && Size.X >= 16 && Size.Y >= 16
			&& Pixels.Num() == Size.X * Size.Y)) return 0.f;
		// Top-center interior: clear of rounded corners, icon and label. Compare
		// the same control at the same size, without assuming exact renderer gamma.
		float Sum = 0;
		const int32 CenterX = Size.X / 2, CenterY = FMath::Max(2, Size.Y / 8);
		for (int32 Y = CenterY - 1; Y <= CenterY + 1; ++Y)
			for (int32 X = CenterX - 2; X <= CenterX + 2; ++X)
			{
				const FColor& Pixel = Pixels[Y * Size.X + X];
				Sum += (Pixel.R + Pixel.G + Pixel.B) / (3.f * 255.f);
			}
		return Sum / 15.f;
	}
	void Capture(const TCHAR* Name)
	{
		TArray<FColor> Pixels; FIntVector Size;
		if (!Test->TestTrue(TEXT("Design screenshot contains actual RHI pixels"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size) && Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty())) return;
		const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / (FString(TEXT("design-settings-")) + Name + TEXT(".png"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(TEXT("Design comparison capture saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	bool Finish() { Cleanup(); return true; }
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true;
		if (Window) Window->SetContent(SNullWidget::NullWidget);
		Primary.Reset(); Secondary.Reset(); Card.Reset(); ThemeAction.Reset(); Switch.Reset();
		Group.Reset(); ThemeRow.Reset(); SwitchRow.Reset(); ThemeControl.Reset(); Content.Reset(); Root.Reset();
		if (FSlateApplication::IsInitialized())
		{
			if (Window) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
			if (auto Previous = SavedFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Previous.ToSharedRef()))
				FSlateApplication::Get().SetKeyboardFocus(Previous, EFocusCause::SetDirectly);
		}
		Window.Reset();
	}
	FAutomationTestBase* Test;
	TSharedRef<FState> State;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SDPIScaler> Root;
	TSharedPtr<SBox> ThemeControl;
	TSharedPtr<SWidget> Content, Group, ThemeRow, SwitchRow;
	TSharedPtr<SButton> Primary, Secondary, ThemeAction, Card;
	TSharedPtr<SCheckBox> Switch;
	TWeakPtr<SWidget> SavedFocus;
	double Started = FPlatformTime::Seconds();
	uint64 SettleAfter = GFrameCounter + 3;
	int32 Stage = -1;
	float DisabledPrimarySurface = 0;
	float CopyWidth424 = 0;
	FVector2D StableRowHeights = FVector2D::ZeroVector;
	bool bCleaned = false, bAdjusted = false;
};
// Capture the first paint allocation before any screenshot or latent settling;
// cached geometry after several frames would hide first-frame layout changes.
struct FInitialPaint
{
	bool bSeen = false;
	uint64 Frame = 0;
	FVector2D Size = FVector2D::ZeroVector;
};
class SInitialPaintProbe final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SInitialPaintProbe) {} SLATE_DEFAULT_SLOT(FArguments, Content) SLATE_END_ARGS()
	void Construct(const FArguments& Args, TSharedRef<FInitialPaint> InFirst)
	{ First = InFirst; ChildSlot[Args._Content.Widget]; }
	int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool Enabled) const override
	{
		if (!First->bSeen && Geometry.GetLocalSize().X > 0 && Geometry.GetLocalSize().Y > 0)
		{ First->bSeen = true; First->Frame = GFrameCounter; First->Size = Geometry.GetLocalSize(); }
		return SCompoundWidget::OnPaint(Args, Geometry, Culling, Elements, Layer, Style, Enabled);
	}
private:
	TSharedPtr<FInitialPaint> First;
};
class FInitialLayoutRendering final : public IAutomationLatentCommand
{
public:
	explicit FInitialLayoutRendering(FAutomationTestBase* InTest) : Test(InTest)
	{
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned initial settings layout"))).ClientSize(FVector2D(900,760));
		FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
		BuildCase();
	}
	~FInitialLayoutRendering() override { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 20)
		{ Test->AddError(FString::Printf(TEXT("Initial settings layout timed out at case %d, stage %d."), Case, Stage)); SaveEvidence(TEXT("failure")); Cleanup(); return true; }
		if (!RowFirst->bSeen || !CardFirst->bSeen || GFrameCounter < FMath::Max(RowFirst->Frame, CardFirst->Frame) + 3) return false;
		if (Stage == 0)
		{
			const auto RowSize = Row->GetCachedGeometry().GetLocalSize(), CardSize = Card->GetCachedGeometry().GetLocalSize();
			Test->TestTrue(TEXT("Initial row was painted at the intended actual logical width"), FMath::IsNearlyEqual(RowFirst->Size.X, Width(), .5));
			Test->TestTrue(TEXT("Observed compact notification row has identical first and settled allocation"), RowFirst->Size.Equals(RowSize, .1));
			Test->TestTrue(TEXT("Account action card has identical first and settled allocation at this width"), CardFirst->Size.Equals(CardSize, .1));
			Test->TestTrue(TEXT("Compact row height is content-derived without the obsolete stack gap"), FMath::IsNearlyEqual(RowSize.Y, 52, .5));
			CheckControls(); SaveEvidence(TEXT("settled"));
			FSlateApplication::Get().SetKeyboardFocus(Switch, EFocusCause::SetDirectly);
			Test->TestTrue(TEXT("Original compact switch receives exact native keyboard focus"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Switch);
			Key(EKeys::SpaceBar, true); Key(EKeys::SpaceBar, false);
			Test->TestEqual(TEXT("One actual Space release changes the original switch once"), *Changes, 1);
			FSlateApplication::Get().SetKeyboardFocus(FirstAction, EFocusCause::SetDirectly);
			Test->TestTrue(TEXT("Original grouped action receives exact native keyboard focus"), FSlateApplication::Get().GetKeyboardFocusedWidget() == FirstAction);
			Key(EKeys::Enter, true); Key(EKeys::Enter, true, true); Key(EKeys::Enter, false);
			Test->TestEqual(TEXT("Action grouping preserves one native release despite key repeat"), *Actions, 1);
			const auto Original = FirstAction;
			DynamicLabel->SetText(FText::FromString(TEXT("Prepare project setup")));
			Test->TestTrue(TEXT("Custom-content action retains its original label and button objects"), FirstAction == Original && Find(FirstAction.ToSharedRef(), "NativeDesign.Initial.DynamicLabel") == DynamicLabel);
			*Enabled = false; NeoStackNativeChat::UpdateAllAttributes(*FirstAction); FirstAction->SimulateClick();
			Test->TestTrue(TEXT("Custom-content action keeps disabled admission and standard disabled surface"), *Actions == 1 && !FirstAction->IsEnabled()
				&& FirstAction->GetBorderImage() == &FNativeChatDesign::Get().PrimaryButton.Disabled);
			Settle = GFrameCounter + 3; Stage = 1; return false;
		}
		if (GFrameCounter < Settle) return false;
		Test->TestTrue(TEXT("Changing retained action text does not change stable card orientation or height"), CardFirst->Size.Equals(Card->GetCachedGeometry().GetLocalSize(), .1));
		CheckControls(); SaveEvidence(TEXT("dynamic-disabled"));
		if (++Case < 3) { BuildCase(); return false; }
		Cleanup(); return true;
	}
private:
	float Width() const { return Case == 1 ? 640.f : 320.f; }
	float Scale() const { return Case == 2 ? 1.25f : 1.f; }
	void BuildCase()
	{
		Stage = 0; RowFirst = MakeShared<FInitialPaint>(); CardFirst = MakeShared<FInitialPaint>();
		Changes = MakeShared<int32>(0); Actions = MakeShared<int32>(0); Enabled = MakeShared<bool>(true);
		const auto C = Changes, A = Actions; const auto E = Enabled;
		FNativeDesignSwitch Toggle; Toggle.Label = FText::FromString(TEXT("Only when Unreal is unfocused"));
		Toggle.OnChanged = FOnCheckStateChanged::CreateLambda([C](ECheckBoxState) { ++*C; }); Switch = MakeNativeDesignSwitch(MoveTemp(Toggle));
		Row = MakeNativeDesignSettingRow(FText::FromString(TEXT("Only when Unreal is unfocused")), {}, Switch.ToSharedRef(),
			ENativeDesignIcon::None, ENativeDesignSettingLayout::CompactHorizontal);
		FNativeDesignAction SignIn; SignIn.Label = FText::FromString(TEXT("Sign in")); SignIn.Emphasis = ENativeDesignEmphasis::Primary;
		SignIn.IsEnabled = TAttribute<bool>::CreateLambda([E] { return *E; });
		SignIn.OnClicked = FOnClicked::CreateLambda([A] { ++*A; return FReply::Handled(); });
		DynamicLabel = SNew(STextBlock).Tag("NativeDesign.Initial.DynamicLabel").Text(SignIn.Label)
			.Font(FNativeChatDesign::Get().LabelFont).ColorAndOpacity(FSlateColor::UseForeground()).OverflowPolicy(ETextOverflowPolicy::Ellipsis);
		FirstAction = MakeNativeDesignAction(MoveTemp(SignIn), DynamicLabel.ToSharedRef());
		FNativeDesignAction SignOut; SignOut.Label = FText::FromString(TEXT("Sign out")); SignOut.Emphasis = ENativeDesignEmphasis::Quiet;
		SecondAction = MakeNativeDesignAction(MoveTemp(SignOut));
		FNativeDesignAction Refresh; Refresh.Label = FText::FromString(TEXT("Refresh access")); Followup = MakeNativeDesignAction(MoveTemp(Refresh));
		Card = MakeNativeDesignCard(MakeNativeDesignActionGroup(FirstAction.ToSharedRef(), SecondAction.ToSharedRef(), Followup.ToSharedRef()));
		FNativeDesignSwitch LongToggle; LongToggle.Label = FText::FromString(TEXT("Long localized setting")); LongSwitch = MakeNativeDesignSwitch(MoveTemp(LongToggle));
		LongRow = MakeNativeDesignSettingRow(FText::FromString(TEXT("Benachrichtigungen nach Abschluss einer umfangreichen Aufgabe anzeigen")),
			FText::FromString(TEXT("Diese Einstellung gilt für lange lokalisierte Beschreibungen. Der Schalter bleibt neben dem Text erreichbar, auch wenn mehrere Zeilen benötigt werden.")),
			LongSwitch.ToSharedRef(), ENativeDesignIcon::Bell, ENativeDesignSettingLayout::CompactHorizontal);
		// The viewport owns these real dimensions; no width is injected into the
		// production row. Long AutoWrap text is intentionally checked after normal
		// paint invalidation, not claimed to have a pre-allocation wrapping width.
		Viewport = SNew(SBox).WidthOverride(Width())
		[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SNew(SInitialPaintProbe, RowFirst.ToSharedRef())[Row.ToSharedRef()]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,16,0,0)[SNew(SInitialPaintProbe, CardFirst.ToSharedRef())[Card.ToSharedRef()]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,16,0,0)[LongRow.ToSharedRef()]];
		Window->SetContent(SNew(SBox).HAlign(HAlign_Left).VAlign(VAlign_Top)
			[SNew(SDPIScaler).DPIScale(Scale())[Viewport.ToSharedRef()]]);
	}
	TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Widget, FName Wanted, int32 Depth = 0) const
	{
		if (Widget->GetTag() == Wanted) return Widget;
		if (Depth > 20) return {};
		const auto Children = Widget->GetChildren();
		for (int32 I = 0; I < Children->Num(); ++I) if (const auto Found = Find(Children->GetChildAt(I), Wanted, Depth + 1)) return Found;
		return {};
	}
	void CheckControls()
	{
		const auto Outer = Viewport->GetCachedGeometry();
		for (const TSharedPtr<SWidget>& Control : TArray<TSharedPtr<SWidget>>{Switch, FirstAction, SecondAction, Followup, LongSwitch})
		{
			const auto G = Control->GetCachedGeometry();
			const auto Start = Outer.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector)), End = Outer.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
			Test->TestTrue(TEXT("Actual compact/grouped controls fit inside the narrow or wide logical viewport"), G.GetLocalSize().X > 0 && G.GetLocalSize().Y >= 28
				&& Start.X >= -.5 && Start.Y >= -.5 && End.X <= Outer.GetLocalSize().X + .5 && End.Y <= Outer.GetLocalSize().Y + .5);
		}
		const auto LongCopy = Find(LongRow.ToSharedRef(), "NativeChat.Design.SettingCopy");
		if (Test->TestTrue(TEXT("Long localized row retains its original copy container"), LongCopy.IsValid()))
		{
			const auto G = LongRow->GetCachedGeometry(), Copy = LongCopy->GetCachedGeometry(), Control = LongSwitch->GetCachedGeometry();
			const auto CopyEnd = G.AbsoluteToLocal(Copy.LocalToAbsolute(Copy.GetLocalSize()));
			const auto ControlStart = G.AbsoluteToLocal(Control.LocalToAbsolute(FVector2D::ZeroVector));
			Test->TestTrue(TEXT("Multiline localized copy wraps while its original compact switch remains separated"),
				Copy.GetLocalSize().Y > 28 && ControlStart.X >= CopyEnd.X + 15 && FMath::IsNearlyEqual(Control.GetLocalSize().Y, 28, .5));
			Test->TestTrue(TEXT("Compact orientation does not run a width-discovery tick"), !LongCopy->GetParentWidget()->GetCanTick());
		}
		const auto One = FirstAction->GetCachedGeometry(), Two = SecondAction->GetCachedGeometry(), Three = Followup->GetCachedGeometry();
		Test->TestTrue(TEXT("Grouped actions remain on one row at every tested width"),
			FMath::IsNearlyEqual(One.GetAbsolutePosition().Y, Two.GetAbsolutePosition().Y, .5)
			&& FMath::IsNearlyEqual(One.GetAbsolutePosition().Y, Three.GetAbsolutePosition().Y, .5));
	}
	void Key(FKey Code, bool Down, bool Repeat = false)
	{
		const FKeyEvent Event(Code, FModifierKeysState(), 0, Repeat, 0, 0);
		Test->TestTrue(TEXT("Real grouped-control keyboard event is handled"), Down ? FSlateApplication::Get().ProcessKeyDownEvent(Event) : FSlateApplication::Get().ProcessKeyUpEvent(Event));
	}
	void SaveEvidence(const TCHAR* Phase)
	{
		if (!Viewport) return;
		const FString Stem = FString::Printf(TEXT("design-initial-%d-%s"), Case, Phase);
		const FString Directory = FPaths::ProjectSavedDir() / TEXT("NativeChat"); IFileManager::Get().MakeDirectory(*Directory, true);
		TArray<FColor> Pixels; FIntVector Size;
		if (Test->TestTrue(TEXT("Initial layout evidence contains actual RHI pixels"), FSlateApplication::Get().TakeScreenshot(Viewport.ToSharedRef(), Pixels, Size)
			&& Size.X > 0 && Size.Y > 0 && Pixels.Num() == Size.X * Size.Y))
			Test->TestTrue(TEXT("Initial layout capture saved"), FImageUtils::SaveImageByExtension(*(Directory / (Stem + TEXT(".png"))), FImageView(Pixels.GetData(), Size.X, Size.Y)));
		const FString Metrics = FString::Printf(TEXT("case=%d width=%.1f dpi=%.2f row_first_frame=%llu row_first=%.2fx%.2f row_current=%.2fx%.2f card_first_frame=%llu card_first=%.2fx%.2f card_current=%.2fx%.2f\n"),
			Case, Width(), Scale(), static_cast<unsigned long long>(RowFirst->Frame), RowFirst->Size.X, RowFirst->Size.Y,
			Row->GetCachedGeometry().GetLocalSize().X, Row->GetCachedGeometry().GetLocalSize().Y,
			static_cast<unsigned long long>(CardFirst->Frame), CardFirst->Size.X, CardFirst->Size.Y, Card->GetCachedGeometry().GetLocalSize().X, Card->GetCachedGeometry().GetLocalSize().Y);
		Test->TestTrue(TEXT("Actual first-paint and current geometry receipt saved"), FFileHelper::SaveStringToFile(Metrics, *(Directory / (Stem + TEXT(".txt"))), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	}
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true;
		if (FSlateApplication::IsInitialized())
		{
			if (Window) { Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); }
			if (const auto Previous = SavedFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Previous.ToSharedRef()))
				FSlateApplication::Get().SetKeyboardFocus(Previous, EFocusCause::SetDirectly);
		}
		Window.Reset(); Viewport.Reset();
	}
	FAutomationTestBase* Test;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SBox> Viewport;
	TSharedPtr<SWidget> Row, Card, LongRow;
	TSharedPtr<SCheckBox> Switch, LongSwitch;
	TSharedPtr<SButton> FirstAction, SecondAction, Followup;
	TSharedPtr<STextBlock> DynamicLabel;
	TSharedPtr<FInitialPaint> RowFirst, CardFirst;
	TSharedPtr<int32> Actions, Changes;
	TSharedPtr<bool> Enabled;
	TWeakPtr<SWidget> SavedFocus;
	uint64 Settle = 0;
	double Started = FPlatformTime::Seconds();
	int32 Case = 0, Stage = 0;
	bool bCleaned = false;
};

}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDesignRendering, "NeoStack.NativeChat.Design.ComponentsRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeDesignRendering::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(NeoStackNativeChat::DesignTests::FRendering(this)); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDesignInitialLayoutRendering, "NeoStack.NativeChat.Design.InitialLayoutRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeDesignInitialLayoutRendering::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(NeoStackNativeChat::DesignTests::FInitialLayoutRendering(this)); return true;
}

#endif
