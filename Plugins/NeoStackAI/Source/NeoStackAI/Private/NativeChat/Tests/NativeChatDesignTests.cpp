// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatEngineCompat.h"
#include "Widgets/Layout/SBox.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "InputCoreTypes.h"
#include "Layout/ArrangedChildren.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SToolTip.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDesignResources, "NeoStack.NativeChat.Design.ResourcesAndRoles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDesignResources::RunTest(const FString&)
{
	const auto OriginalBody = FNativeChatStyle::Get().BodyFont;
	const auto OriginalButton = FNativeChatStyle::Get().QuietButton;
	const auto& Design = FNativeChatDesign::Get();
	TestTrue(TEXT("Adoption leaves existing transcript font and button tokens unchanged"),
		OriginalBody == FNativeChatStyle::Get().BodyFont && OriginalButton.Normal == FNativeChatStyle::Get().QuietButton.Normal);
	TestTrue(TEXT("Heading, section, label and helper hierarchy is distinct without oversized controls"),
		Design.TitleFont.Size > Design.SectionFont.Size && Design.SectionFont.Size > Design.BodyFont.Size
		&& Design.BodyFont.Size > Design.HelperFont.Size && Design.PrimaryHeight == 32 && Design.SecondaryHeight == 28);
	TestTrue(TEXT("Destructive foreground is confined to destructive controls"),
		Design.DangerButton.NormalForeground == FSlateColor(FStyleColors::Error)
		&& Design.SecondaryButton.NormalForeground == FSlateColor(FStyleColors::Foreground));
	TestTrue(TEXT("Primary and secondary roles retain different surfaces"), Design.PrimaryButton.Normal.TintColor != Design.SecondaryButton.Normal.TintColor);
	TestTrue(TEXT("Sidebar selection is a neutral rounded surface instead of default blue selection"),
		Design.NavigationRow.ActiveBrush.DrawAs == ESlateBrushDrawType::RoundedBox
		&& Design.NavigationRow.ActiveBrush.TintColor == FSlateColor(FStyleColors::Header));
	TSet<FName> Resources;
	const auto& Choice = Design.ChoiceCardStyle;
	for (const FSlateBrush* Brush : {&Choice.UncheckedImage, &Choice.UncheckedHoveredImage, &Choice.UncheckedPressedImage,
		&Choice.CheckedImage, &Choice.CheckedHoveredImage, &Choice.CheckedPressedImage,
		&Choice.UndeterminedImage, &Choice.UndeterminedHoveredImage, &Choice.UndeterminedPressedImage})
	{
		TestTrue(TEXT("Every choice state retains the same rounded card silhouette"),
			Brush->DrawAs == ESlateBrushDrawType::RoundedBox && Brush->OutlineSettings.CornerRadii == Design.Card.OutlineSettings.CornerRadii);
		TestTrue(TEXT("Choice states never substitute the dark recessed field surface"), Brush->TintColor != Design.Inset.TintColor);
	}
	TestTrue(TEXT("Choice hover is visible without a second rectangular background layer"),
		Choice.UncheckedImage.TintColor != Choice.UncheckedHoveredImage.TintColor
		&& Choice.BackgroundImage.DrawAs == ESlateBrushDrawType::NoDrawType
		&& Choice.BackgroundHoveredImage.DrawAs == ESlateBrushDrawType::NoDrawType
		&& Choice.BackgroundPressedImage.DrawAs == ESlateBrushDrawType::NoDrawType);
	for (int32 Index = 1; Index < static_cast<int32>(ENativeDesignIcon::Count); ++Index)
	{
		const auto Icon = static_cast<ENativeDesignIcon>(Index);
		const auto* Brush = NativeDesignIconBrush(Icon);
		const FString Path = Brush->GetResourceName().ToString();
		FString Svg;
		TestTrue(FString::Printf(TEXT("Authored symbol %d has a stable real packaged resource"), Index),
			Brush == NativeDesignIconBrush(Icon) && !Brush->GetResourceName().IsNone()
			&& FFileHelper::LoadFileToString(Svg, *Path) && Svg.Contains(TEXT("viewBox=\"0 0 20 20\"")));
		TestFalse(TEXT("Distinct generic actions do not silently reuse one placeholder icon"), Resources.Contains(Brush->GetResourceName()));
		Resources.Add(Brush->GetResourceName());
	}
	TestTrue(TEXT("No icon and invalid values are explicit no-resource states"), NativeDesignIconBrush(ENativeDesignIcon::None)->DrawAs == ESlateBrushDrawType::NoDrawType
		&& NativeDesignIconBrush(static_cast<ENativeDesignIcon>(255))->DrawAs == ESlateBrushDrawType::NoDrawType);
	const auto CheckTooltip = [this](const TSharedRef<SWidget>& Widget, const FText& Expected)
	{
		const auto Tooltip = Widget->GetToolTip();
		if (!TestTrue(TEXT("Constructed control retains its text tooltip"), Tooltip.IsValid())) return;
		const auto Content = Tooltip->AsWidget(); // Real deferred Slate text tooltip; no window is opened.
		if (TestTrue(TEXT("Text tooltip resolves to the native tooltip widget"), Content->GetType() == FName("SToolTip")))
			TestEqual(TEXT("Explicit tooltip or label fallback is preserved exactly"),
				StaticCastSharedRef<SToolTip>(Content)->GetTextTooltip().ToString(), Expected.ToString());
	};
	struct FControlState { bool Enabled = false; int32 Actions = 0, Cards = 0, Changes = 0; };
	for (const bool Bound : {false, true})
	{
		const auto State = MakeShared<FControlState>();
		const TAttribute<bool> Enabled = Bound ? TAttribute<bool>::CreateLambda([State] { return State->Enabled; }) : TAttribute<bool>(false);
		FNativeDesignAction Args; Args.Label = FText::FromString(TEXT("Continue")); Args.IsEnabled = Enabled;
		Args.OnClicked = FOnClicked::CreateLambda([State] { ++State->Actions; return FReply::Handled(); });
		const auto Action = MakeNativeDesignAction(Args);
		FNativeDesignAction CardArgs; CardArgs.Label = FText::FromString(TEXT("Quick tour")); CardArgs.IsEnabled = Enabled;
		CardArgs.ToolTip = Bound ? FText::FromString(TEXT("Open the introduction")) : FText();
		CardArgs.OnClicked = FOnClicked::CreateLambda([State] { ++State->Cards; return FReply::Handled(); });
		const auto Card = MakeNativeDesignCardAction(SNullWidget::NullWidget, CardArgs);
		FNativeDesignSwitch SwitchArgs; SwitchArgs.Label = FText::FromString(TEXT("Completion notifications")); SwitchArgs.IsEnabled = Enabled;
		SwitchArgs.ToolTip = Bound ? FText::FromString(TEXT("Notify when a task completes")) : FText();
		SwitchArgs.OnChanged = FOnCheckStateChanged::CreateLambda([State](ECheckBoxState) { ++State->Changes; });
		const auto Switch = MakeNativeDesignSwitch(SwitchArgs);
		const auto Exercise = [&]
		{
			Action->SimulateClick(); Card->SimulateClick();
			const FKeyEvent Space(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0);
			Switch->OnKeyDown(FGeometry(), Space); Switch->OnKeyUp(FGeometry(), Space);
		};
		TestTrue(TEXT("Static and bound disabled values apply during construction before any setters"),
			!Action->IsEnabled() && !Card->IsEnabled() && !Switch->IsEnabled());
		Exercise();
		TestTrue(TEXT("Initially disabled action, card and retained switch cannot invoke callbacks"), State->Actions == 0 && State->Cards == 0 && State->Changes == 0);
		CheckTooltip(Action, Args.Label);
		CheckTooltip(Card, CardArgs.ToolTip.IsEmpty() ? CardArgs.Label : CardArgs.ToolTip);
		CheckTooltip(Switch, SwitchArgs.ToolTip.IsEmpty() ? SwitchArgs.Label : SwitchArgs.ToolTip);
		if (Bound)
		{
			State->Enabled = true;
			for (const TSharedRef<SWidget>& Widget : TArray<TSharedRef<SWidget>>{Action, Card, Switch}) NeoStackNativeChat::UpdateAllAttributes(*Widget);
			TestTrue(TEXT("All constructed controls keep their enabled binding"), Action->IsEnabled() && Card->IsEnabled() && Switch->IsEnabled());
			Exercise();
			TestTrue(TEXT("Enabling the source permits exactly one callback per control"), State->Actions == 1 && State->Cards == 1 && State->Changes == 1);
			State->Enabled = false;
			for (const TSharedRef<SWidget>& Widget : TArray<TSharedRef<SWidget>>{Action, Card, Switch}) NeoStackNativeChat::UpdateAllAttributes(*Widget);
			TestTrue(TEXT("The same source binding disables every retained control again"), !Action->IsEnabled() && !Card->IsEnabled() && !Switch->IsEnabled());
			Exercise();
			TestTrue(TEXT("Retired enabled state blocks all later callbacks"), State->Actions == 1 && State->Cards == 1 && State->Changes == 1);
		}
	}
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDesignActionGroupLayout, "NeoStack.NativeChat.Design.ActionGroupLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDesignActionGroupLayout::RunTest(const FString&)
{
	FNativeDesignAction A; A.Label=FText::FromString(TEXT("Refresh"));
	const auto First=MakeNativeDesignAction(A), Second=MakeNativeDesignAction(A), Third=MakeNativeDesignAction(A);
	const auto Exercise=[this,&First,&Second](TSharedRef<SWidget> Group,int32 Expected)
	{
		Group->SlatePrepass(1.f);
		const auto Layout=Group->GetChildren()->GetChildAt(0);
		for (const float Width : {248.f,292.f,360.f})
		{
			FArrangedChildren Children(EVisibility::Visible);
			Layout->ArrangeChildren(FGeometry::MakeRoot(FVector2D(Width,32),FSlateLayoutTransform()),Children);
			TestEqual(TEXT("Only present actions consume layout slots"),Children.Num(),Expected);
			if (!Children.Num()) continue;
			TestTrue(TEXT("Existing first action identity is preserved"),Children[0].Widget==First);
			for (int32 I=0;I<Children.Num();++I)
				TestTrue(TEXT("Width is shared only among present actions"),FMath::IsNearlyEqual(Children[I].Geometry.GetLocalSize().X,(Width-4.f*(Expected-1))/Expected,.01));
		}
	};
	Exercise(MakeNativeDesignActionGroup(First,Second,SNullWidget::NullWidget),2);
	const auto Dynamic=MakeNativeDesignActionGroup(First,Second,Third);
	Exercise(Dynamic,3); Third->SetVisibility(EVisibility::Collapsed); Exercise(Dynamic,2);
	Third->SetVisibility(EVisibility::Hidden); Exercise(Dynamic,2);
	Third->SetVisibility(EVisibility::Visible); Exercise(Dynamic,3);
	Second->SetVisibility(EVisibility::Collapsed); Third->SetVisibility(EVisibility::Collapsed); Exercise(Dynamic,1);
	const auto Short=SNew(SBox).WidthOverride(60).HeightOverride(28), Long=SNew(SBox).WidthOverride(140).HeightOverride(28);
	const auto Mixed=MakeNativeDesignActionGroup(Short,Long,SNullWidget::NullWidget); Mixed->SlatePrepass(1.f);
	const auto MixedLayout=Mixed->GetChildren()->GetChildAt(0);
	for (const float Width : {204.f,144.f,84.f})
	{
		FArrangedChildren Children(EVisibility::Visible);
		MixedLayout->ArrangeChildren(FGeometry::MakeRoot(FVector2D(Width,28),FSlateLayoutTransform()),Children);
		TestEqual(TEXT("Unequal actions preserve both owners"),Children.Num(),2);
		if (Children.Num()!=2) continue;
		const float ExpectedShort=Width==84.f ? 40.f : 60.f;
		TestTrue(TEXT("Short action retains desired width until genuinely constrained"),FMath::IsNearlyEqual(Children[0].Geometry.GetLocalSize().X,ExpectedShort));
		TestTrue(TEXT("Long action receives remaining budget rather than an artificial equal half"),FMath::IsNearlyEqual(Children[1].Geometry.GetLocalSize().X,Width-4.f-ExpectedShort));
	}

	return true;
}
}
#endif
