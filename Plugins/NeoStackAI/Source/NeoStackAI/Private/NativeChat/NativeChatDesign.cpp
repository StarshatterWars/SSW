// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatDesign.h"
#include "Runtime/Launch/Resources/Version.h"
#include "Brushes/SlateImageBrush.h"
#include "Interfaces/IPluginManager.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/Children.h"
#include "Layout/FlowDirection.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace NeoStackNativeChat
{
namespace
{
FButtonStyle NeutralButton(const FSlateBrush& Normal, const FSlateBrush& Hovered, const FSlateBrush& Pressed)
{
	return FButtonStyle(FNativeChatStyle::Get().QuietButton)
		.SetNormal(Normal).SetHovered(Hovered).SetPressed(Pressed).SetDisabled(Normal)
		.SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0))
		.SetNormalForeground(FStyleColors::Foreground).SetHoveredForeground(FStyleColors::ForegroundHover)
		.SetPressedForeground(FStyleColors::Foreground).SetDisabledForeground(FSlateColor::UseSubduedForeground());
}
const FButtonStyle& ActionStyle(ENativeDesignEmphasis Emphasis)
{
	const auto& Style = FNativeChatDesign::Get();
	switch (Emphasis)
	{
	case ENativeDesignEmphasis::Primary: return Style.PrimaryButton;
	case ENativeDesignEmphasis::Quiet: return Style.QuietButton;
	case ENativeDesignEmphasis::Danger: return Style.DangerButton;
	default: return Style.SecondaryButton;
	}
}
TSharedRef<SWidget> IconImage(ENativeDesignIcon Icon, float Size)
{
	return SNew(SBox).WidthOverride(Size).HeightOverride(Size)
		[SNew(SImage).Image(NativeDesignIconBrush(Icon)).ColorAndOpacity(FSlateColor::UseForeground())];
}

// A settings row has two stable children, not a general wrapping collection.
// Give spare width to the copy; SWrapBox only expands the final slot. As in
// SWrapBox's allotted-size mode, native Tick caches width for the next prepass.
// Compact controls explicitly bypass that width-dependent orientation and Tick.
// There is no active timer, child rebuilding, IO, or unchanged-width invalidation.
class SNativeDesignResponsiveViewport final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeDesignResponsiveViewport) {} SLATE_END_ARGS()
	void Construct(const FArguments&, TSharedRef<SWidget> Content, TSharedRef<FNativeDesignResponsiveState> InState, float InCompactBelow)
	{ SetCanTick(false); State = InState; CompactBelow = InCompactBelow; ChildSlot[Content]; }
	FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	void OnArrangeChildren(const FGeometry& Geometry, FArrangedChildren& Arranged) const override
	{
		const bool Compact = Geometry.GetLocalSize().X < CompactBelow;
		if (State->bCompact != Compact)
		{
			State->bCompact = Compact;
			const auto Content = ChildSlot.GetWidget();
			Content->MarkPrepassAsDirty(); Content->SlatePrepass(Geometry.GetAccumulatedLayoutTransform().GetScale());
		}
		SCompoundWidget::OnArrangeChildren(Geometry, Arranged);
	}
private:
	TSharedPtr<FNativeDesignResponsiveState> State;
	float CompactBelow = 600.f;
};

class SNativeDesignSettingLayout final : public SPanel
{
	struct FSlot : public TSlotBase<FSlot> {};
public:
	SLATE_BEGIN_ARGS(SNativeDesignSettingLayout) {} SLATE_END_ARGS()
	SNativeDesignSettingLayout() : Slots(this) {}
	void Construct(const FArguments&, TSharedRef<SWidget> Copy, TSharedRef<SWidget> Control, ENativeDesignSettingLayout InLayout, TAttribute<float> InContentWidth)
	{
		ContentWidth = MoveTemp(InContentWidth);
		bKnownWidth = ContentWidth.IsBound() || ContentWidth.Get(0.f) > 0;
		bHasCustomPrepass = bKnownWidth;
		Layout = InLayout; SetCanTick(!bKnownWidth && Layout == ENativeDesignSettingLayout::Responsive);
		for (const auto& Child : {Copy, Control})
		{
			FSlot::FSlotArguments Slot(MakeUnique<FSlot>());
			Slot.AttachWidget(Child); Slots.AddSlot(MoveTemp(Slot));
		}
	}
	FChildren* GetChildren() override { return &Slots; }
	bool CustomPrepass(float Scale) override
	{
		// The copy width depends on this bounded trailing control. Measure it
		// first so the text's explicit wrap never sees an unmeasured zero width.
		Slots[1].GetWidget()->SlatePrepass(Scale);
		return true;
	}
	static float BoundedControlWidth(float Width, float DesiredWidth, ENativeDesignSettingLayout Mode, float DesiredCopyWidth = MAX_flt)
	{
		// Keep the usual copy/control balance for long labels, but do not truncate
		// a short control while its neighbouring copy leaves usable space empty.
		const float SpareWidth = Width - FMath::Min(DesiredCopyWidth, Width * .55f) - HorizontalGap;
		const float ControlLimit = Mode == ENativeDesignSettingLayout::SingleLineHorizontal
			? FMath::Max(Width * .45f, SpareWidth) : Width;
		return FMath::Min(ControlLimit, DesiredWidth);
	}
	static bool ShouldStack(float Width, float ControlWidth, bool bHasControl, ENativeDesignSettingLayout Mode)
	{ return Mode == ENativeDesignSettingLayout::Responsive && bHasControl && (Width < 280.f || Width < MinCopyWidth + HorizontalGap + ControlWidth); }
	void Tick(const FGeometry& Geometry, double, float) override
	{
		if (bKnownWidth || Layout != ENativeDesignSettingLayout::Responsive) return;
		const float Width = FMath::Max(0.f, static_cast<float>(Geometry.GetLocalSize().X));
		if (!FMath::IsNearlyEqual(Width, AllottedWidth, .01f))
		{ AllottedWidth = Width; Invalidate(EInvalidateWidgetReason::Layout); }
	}
	FVector2D ComputeDesiredSize(float) const override
	{
		const FVector2D Copy = Desired(0), Control = Desired(1);
		const float PreferredWidth = HasControl() ? MinCopyWidth + HorizontalGap + static_cast<float>(Control.X) : static_cast<float>(Copy.X);
		const float Width = bKnownWidth ? FMath::Max(1.f, ContentWidth.Get(0.f)) : AllottedWidth > 0 ? AllottedWidth : PreferredWidth;
		const float Height = static_cast<float>(Stacks(Width, Control.X) ? Copy.Y + VerticalGap + Control.Y : FMath::Max(Copy.Y, Control.Y));
		return FVector2D(PreferredWidth, Height);
	}
	void OnArrangeChildren(const FGeometry& Geometry, FArrangedChildren& Arranged) const override
	{
		const float Width = FMath::Max(0.f, static_cast<float>(Geometry.GetLocalSize().X));
		const FVector2D Copy = Desired(0), Control = Desired(1);
		const float ControlWidth = BoundedControlWidth(Width, static_cast<float>(Control.X), Layout, static_cast<float>(Copy.X));
		const bool Stacked = Stacks(Width, ControlWidth);
		const float CopyWidth = Stacked || !HasControl() ? Width : FMath::Max(0.f, Width - ControlWidth - HorizontalGap);
		const float CopyY = Stacked ? 0.f : FMath::Max(0.f, static_cast<float>((Geometry.GetLocalSize().Y - Copy.Y) * .5));
		const float ControlY = Stacked ? static_cast<float>(Copy.Y) + VerticalGap : FMath::Max(0.f, static_cast<float>((Geometry.GetLocalSize().Y - Control.Y) * .5));
		const bool RTL = GSlateFlowDirection == EFlowDirection::RightToLeft;
		Arranged.AddWidget(Slots[0].GetWidget()->GetVisibility(), Geometry.MakeChild(Slots[0].GetWidget(),
			FVector2D(RTL ? Width - CopyWidth : 0, CopyY), FVector2D(CopyWidth, Copy.Y)));
		Arranged.AddWidget(Slots[1].GetWidget()->GetVisibility(), Geometry.MakeChild(Slots[1].GetWidget(),
			FVector2D(RTL ? 0 : Width - ControlWidth, ControlY), FVector2D(ControlWidth, Control.Y)));
	}
private:
	FVector2D Desired(int32 Index) const
	{ return Slots[Index].GetWidget()->GetVisibility() == EVisibility::Collapsed ? FVector2D::ZeroVector : Slots[Index].GetWidget()->GetDesiredSize(); }
	bool HasControl() const { return Slots[1].GetWidget()->GetVisibility() != EVisibility::Collapsed; }
	bool Stacks(float Width, float ControlWidth) const
	{ return ShouldStack(Width, ControlWidth, HasControl(), Layout); }
	static constexpr float MinCopyWidth = 180.f, HorizontalGap = 16.f, VerticalGap = 10.f;
	TPanelChildren<FSlot> Slots;
	float AllottedWidth = 0;
	TAttribute<float> ContentWidth;
	bool bKnownWidth = false;
	ENativeDesignSettingLayout Layout = ENativeDesignSettingLayout::Responsive;
};

// Retains Slate's real button keyboard/capture/disabled semantics. The custom
// focus ring changes only paint; it never starts a timer or shifts layout.
class SNativeDesignActionLayout final : public SPanel
{
	struct FSlot : public TSlotBase<FSlot> {};
public:
	SLATE_BEGIN_ARGS(SNativeDesignActionLayout) {} SLATE_END_ARGS()
	SNativeDesignActionLayout() : Slots(this) {}
	void Construct(const FArguments&, TSharedRef<SWidget> First, TSharedRef<SWidget> Second, TSharedRef<SWidget> Followup)
	{
		SetCanTick(false);
		for (const auto& Child : {First, Second, Followup})
		{
			FSlot::FSlotArguments Slot(MakeUnique<FSlot>()); Slot.AttachWidget(Child); Slots.AddSlot(MoveTemp(Slot));
		}
	}
	FChildren* GetChildren() override { return &Slots; }
	FVector2D ComputeDesiredSize(float) const override
	{
		FVector2D Size = FVector2D::ZeroVector; int32 Count = 0;
		for (int32 I = 0; I < Slots.Num(); ++I) if (Participates(I))
		{
			const auto Desired = Slots[I].GetWidget()->GetDesiredSize();
			Size.X += Desired.X + (Count++ ? Gap : 0); Size.Y = FMath::Max(Size.Y, Desired.Y);
		}
		return Size;
	}
	void OnArrangeChildren(const FGeometry& Geometry, FArrangedChildren& Arranged) const override
	{
		int32 Count = 0; for (int32 I = 0; I < Slots.Num(); ++I) Count += Participates(I) ? 1 : 0;
		if (!Count) return;
		const float Available = FMath::Max(0.f, static_cast<float>(Geometry.GetLocalSize().X - Gap * (Count - 1)));
		float Widths[3] = {}, Desired[3] = {}; float Total = 0;
		for (int32 I = 0; I < Slots.Num(); ++I) if (Participates(I))
		{ Desired[I] = FMath::Max(0.f, static_cast<float>(Slots[I].GetWidget()->GetDesiredSize().X)); Total += Desired[I]; }
		if (Total <= Available)
		{
			// Preserve each label's measured width before sharing any extra room.
			for (int32 I = 0; I < Slots.Num(); ++I) if (Participates(I)) Widths[I] = Desired[I] + (Available - Total) / Count;
		}
		else
		{
			// Water-fill a constrained row: short actions keep their natural size;
			// remaining actions share the remaining budget without exceeding it.
			bool Assigned[3] = {}; float Remaining = Available; int32 Pending = Count;
			for (int32 Pass = 0; Pass < Count && Pending; ++Pass)
			{
				const float Share = Remaining / Pending; bool Progress = false;
				for (int32 I = 0; I < Slots.Num(); ++I) if (Participates(I) && !Assigned[I] && Desired[I] <= Share)
				{ Widths[I] = Desired[I]; Remaining -= Widths[I]; --Pending; Assigned[I] = true; Progress = true; }
				if (!Progress) break;
			}
			for (int32 I = 0; I < Slots.Num(); ++I) if (Participates(I) && !Assigned[I]) Widths[I] = Pending ? Remaining / Pending : 0;
		}
		float Position = 0;
		for (int32 I = 0; I < Slots.Num(); ++I) if (Participates(I))
		{
			const auto Child = Slots[I].GetWidget(); const float Width = Widths[I];
			Arranged.AddWidget(Child->GetVisibility(), Geometry.MakeChild(Child,
				FVector2D(GSlateFlowDirection == EFlowDirection::RightToLeft ? Geometry.GetLocalSize().X - Width - Position : Position, 0),
				FVector2D(Width, Geometry.GetLocalSize().Y)));
			Position += Width + Gap;
		}
	}
private:
	bool Participates(int32 I) const
	{ const auto Child = Slots[I].GetWidget(); return Child != SNullWidget::NullWidget && Child->GetVisibility().IsVisible(); }
	static constexpr float Gap = 4.f;
	TPanelChildren<FSlot> Slots;
};

class SNativeDesignProgress final : public SPanel
{
	struct FSlot : public TSlotBase<FSlot> {};
public:
	SLATE_BEGIN_ARGS(SNativeDesignProgress) {} SLATE_END_ARGS()
	SNativeDesignProgress() : Slots(this) {}
	void Construct(const FArguments&, TSharedRef<SWidget> Full, TSharedRef<SWidget> Compact)
	{
		SetCanTick(false);
		for (const auto& Child : {Full, Compact})
		{
			FSlot::FSlotArguments Slot(MakeUnique<FSlot>());
			Slot.AttachWidget(Child); Slots.AddSlot(MoveTemp(Slot));
		}
	}
	FChildren* GetChildren() override { return &Slots; }
	FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(Slots[0].GetWidget()->GetDesiredSize().X,
			FMath::Max(Slots[0].GetWidget()->GetDesiredSize().Y, Slots[1].GetWidget()->GetDesiredSize().Y));
	}
	void OnArrangeChildren(const FGeometry& Geometry, FArrangedChildren& Arranged) const override
	{
		const int32 Index = Geometry.GetLocalSize().X < Slots[0].GetWidget()->GetDesiredSize().X ? 1 : 0;
		const auto Child = Slots[Index].GetWidget();
		Arranged.AddWidget(Geometry.MakeChild(Child, FVector2D::ZeroVector, Geometry.GetLocalSize()));
	}
private:
	TPanelChildren<FSlot> Slots;
};

class SNativeDesignButton final : public SButton
{
public:
	SLATE_BEGIN_ARGS(SNativeDesignButton) {} SLATE_END_ARGS()
	void Construct(const FArguments&, FNativeDesignAction Args)
	{
		const auto& Design = FNativeChatDesign::Get();
		auto Content = SNew(SHorizontalBox);
		if (Args.Icon != ENativeDesignIcon::None)
			Content->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 7, 0)[IconImage(Args.Icon, Design.IconSize)];
		Content->AddSlot().FillWidth(1).VAlign(VAlign_Center).HAlign(HAlign_Center)
			[SNew(STextBlock).Tag("NativeChat.Design.ActionLabel").Text(Args.Label).Font(Design.LabelFont).ColorAndOpacity(FSlateColor::UseForeground()).OverflowPolicy(ETextOverflowPolicy::Ellipsis)];
		InitializeAction(MoveTemp(Args), Content);
	}
	void Construct(const FArguments&, FNativeDesignAction Args, TSharedRef<SWidget> Content)
	{
		InitializeAction(MoveTemp(Args), Content);
	}
	void Construct(const FArguments&, FNativeDesignAction Args, TSharedRef<SWidget> Content, FMargin Padding)
	{
		const auto& Design = FNativeChatDesign::Get();
		Initialize(MoveTemp(Args), Content, &Design.CardButton, &Design.CardFocusRing, Padding, HAlign_Fill);
	}
	int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& PaintStyle, bool ParentEnabled) const override
	{
		const int32 Last = SButton::OnPaint(Args, Geometry, Culling, Elements, Layer, PaintStyle, ParentEnabled);
		if (!HasKeyboardFocus() || !ShouldBeEnabled(ParentEnabled)) return Last;
		FSlateDrawElement::MakeBox(Elements, Last + 1, Geometry.ToPaintGeometry(), Focus,
			ESlateDrawEffect::None, Focus->GetTint(PaintStyle) * PaintStyle.GetColorAndOpacityTint());
		return Last + 1;
	}
private:
	void InitializeAction(FNativeDesignAction Args, TSharedRef<SWidget> Content)
	{
		const auto& Design = FNativeChatDesign::Get();
		const float Height = Args.Emphasis == ENativeDesignEmphasis::Primary ? Design.PrimaryHeight : Design.SecondaryHeight;
		const FButtonStyle* ButtonAppearance = &ActionStyle(Args.Emphasis);
		Initialize(MoveTemp(Args), SNew(SBox).MinDesiredHeight(Height).VAlign(VAlign_Center).Clipping(EWidgetClipping::ClipToBounds)[Content],
			ButtonAppearance, &Design.FocusRing, FMargin(12, 0), HAlign_Center);
	}
	void Initialize(FNativeDesignAction Args, TSharedRef<SWidget> Content, const FButtonStyle* ButtonAppearance,
		const FSlateBrush* FocusBrush, FMargin Padding, EHorizontalAlignment Alignment)
	{
		Focus = FocusBrush;
		const FOnClicked Click = MoveTemp(Args.OnClicked);
		SButton::Construct(SButton::FArguments().ButtonStyle(ButtonAppearance)
			.IsFocusable(true).PressMethod(EButtonPressMethod::DownAndUp).HAlign(Alignment).VAlign(VAlign_Center).ContentPadding(Padding)
			.OnClicked(FOnClicked::CreateSPLambda(this, [this, Click] { return IsEnabled() && Click.IsBound() ? Click.Execute() : FReply::Handled(); }))
			[Content]);
		// SNew applies SWidget arguments before our Construct. A direct base
		// Construct does not apply those fields; preserve the caller's binding here.
		SetEnabled(Args.IsEnabled);
		SetToolTipText(Args.ToolTip.IsEmpty() ? Args.Label : Args.ToolTip);
		SetTag(Args.Tag);
#if WITH_ACCESSIBILITY
		SetAccessibleBehavior(EAccessibleBehavior::Custom, Args.Label);
#endif
	}
	const FSlateBrush* Focus = nullptr; // Static design token, outlives every button.
};

class SNativeDesignSwitch final : public SCheckBox
{
public:
	SLATE_BEGIN_ARGS(SNativeDesignSwitch) {} SLATE_END_ARGS()
	void Construct(const FArguments&, FNativeDesignSwitch Args)
	{
		const FOnCheckStateChanged Changed = MoveTemp(Args.OnChanged);
		SCheckBox::Construct(SCheckBox::FArguments().Style(&FNativeChatDesign::Get().SwitchStyle)
			.IsChecked(Args.IsChecked)
			.OnCheckStateChanged(FOnCheckStateChanged::CreateSPLambda(this, [this, Changed](ECheckBoxState State) { if (IsEnabled()) Changed.ExecuteIfBound(State); }))
			.IsFocusable(true).HAlign(HAlign_Left)
			[SNew(SBox).WidthOverride(0).HeightOverride(28)]);
		SetEnabled(Args.IsEnabled);
		SetToolTipText(Args.ToolTip.IsEmpty() ? Args.Label : Args.ToolTip);
		SetTag(Args.Tag);
#if WITH_ACCESSIBILITY
		SetAccessibleBehavior(EAccessibleBehavior::Custom, Args.Label);
#endif
	}
	int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& PaintStyle, bool ParentEnabled) const override
	{
		const int32 Last = SCheckBox::OnPaint(Args, Geometry, Culling, Elements, Layer, PaintStyle, ParentEnabled);
		const auto& Design = FNativeChatDesign::Get();
		const ECheckBoxState State = GetCheckedState();
		const bool Enabled = ShouldBeEnabled(ParentEnabled);
		const FVector2D Offset((Geometry.GetLocalSize().X - 34) * .5f, (Geometry.GetLocalSize().Y - 20) * .5f);
		FLinearColor Tint = PaintStyle.GetColorAndOpacityTint();
		if (!Enabled) Tint.A *= .45f;
		auto Draw = [&](const FSlateBrush& Brush, FVector2D Size, FVector2D Position, int32 AtLayer)
		{
			FSlateDrawElement::MakeBox(Elements, AtLayer, Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(Position)),
				&Brush, ESlateDrawEffect::None, Brush.GetTint(PaintStyle) * Tint);
		};
		Draw(State == ECheckBoxState::Checked ? Design.SwitchOn : Design.SwitchTrack, FVector2D(34, 20), Offset, Last + 1);
		const float X = State == ECheckBoxState::Checked ? 17 : State == ECheckBoxState::Undetermined ? 10 : 3;
		Draw(Design.SwitchThumb, FVector2D(14, 14), Offset + FVector2D(X, 3), Last + 2);
		if (Enabled && (HasKeyboardFocus() || IsHovered()))
			Draw(HasKeyboardFocus() ? Design.SwitchFocus : Design.SwitchHover, FVector2D(38, 24), Offset - FVector2D(2, 2), Last + 3);
		return Last + 3;
	}
};
}

FNativeChatDesign::FNativeChatDesign()
	: TitleFont(FNativeChatStyle::Font(16, true)), SectionFont(FNativeChatStyle::Font(12, true)),
	  LabelFont(FNativeChatStyle::Font(10, true)), BodyFont(FNativeChatStyle::Font(10)), HelperFont(FNativeChatStyle::Font(9)),
	  Text(FStyleColors::Foreground), MutedText(FSlateColor::UseSubduedForeground()),
	  Group(FStyleColors::Header, GroupRadius),
	  Card(FStyleColors::Header, CardRadius),
	  Inset(FStyleColors::Recessed, 7.0f),
	  FocusRing(FLinearColor::Transparent, 16.0f, FStyleColors::Primary, 1.5f),
	  CardFocusRing(FLinearColor::Transparent, CardRadius, FStyleColors::Primary, 1.5f), Divider(FStyleColors::InputOutline),
	  SwitchTrack(FStyleColors::Dropdown, 10.0f, FStyleColors::InputOutline, 1.0f),
	  SwitchOn(FStyleColors::Primary, 10.0f), SwitchThumb(FStyleColors::Foreground, 7.0f),
	  SwitchFocus(FLinearColor::Transparent, 12.0f, FStyleColors::Primary, 1.0f),
	  SwitchHover(FLinearColor::Transparent, 12.0f, FStyleColors::InputOutline, 1.0f)
{
	const FSlateRoundedBoxBrush Raised(FLinearColor::Transparent, 16.0f, FStyleColors::InputOutline, 1.0f);
	const FSlateRoundedBoxBrush Hovered(FStyleColors::Hover, 16.0f, FStyleColors::InputOutline, 1.0f);
	const FSlateRoundedBoxBrush Pressed(FStyleColors::Recessed, 16.0f, FStyleColors::InputOutline, 1.0f);
	SecondaryButton = NeutralButton(Raised, Hovered, Pressed);
	QuietButton = NeutralButton(FSlateNoResource(), FSlateRoundedBoxBrush(FStyleColors::Dropdown, 7.0f), FSlateRoundedBoxBrush(FStyleColors::Recessed, 7.0f));
	PrimaryButton = NeutralButton(FSlateRoundedBoxBrush(FStyleColors::Primary, 16.0f),
		FSlateRoundedBoxBrush(FStyleColors::PrimaryHover, 16.0f), FSlateRoundedBoxBrush(FStyleColors::PrimaryPress, 16.0f))
		.SetNormalForeground(FLinearColor::White).SetHoveredForeground(FLinearColor::White)
		.SetPressedForeground(FLinearColor::White)
		.SetDisabled(FSlateRoundedBoxBrush(FStyleColors::Dropdown, 16.0f));
	DangerButton = FButtonStyle(SecondaryButton).SetNormalForeground(FStyleColors::Error).SetHoveredForeground(FStyleColors::Error).SetPressedForeground(FStyleColors::Error);
	CardButton = NeutralButton(Card, FSlateRoundedBoxBrush(FStyleColors::Dropdown, CardRadius, FStyleColors::InputOutline, 1.0f),
		FSlateRoundedBoxBrush(FStyleColors::Recessed, CardRadius, FStyleColors::InputOutline, 1.0f));
	// Choice surfaces keep the same outline in every pointer/selection state.
	// Do not inherit editor toggle brushes or substitute the smaller recessed inset.
	const FSlateRoundedBoxBrush ChoiceHover(FStyleColors::Dropdown, CardRadius);
	const FSlateRoundedBoxBrush ChoicePressed(FStyleColors::Hover, CardRadius);
	ChoiceCardStyle = FCheckBoxStyle().SetCheckBoxType(ESlateCheckBoxType::ToggleButton).SetPadding(FMargin(0))
		.SetUncheckedImage(Card).SetUncheckedHoveredImage(ChoiceHover).SetUncheckedPressedImage(ChoicePressed)
		.SetCheckedImage(ChoiceHover).SetCheckedHoveredImage(ChoicePressed).SetCheckedPressedImage(ChoicePressed)
		.SetUndeterminedImage(ChoiceHover).SetUndeterminedHoveredImage(ChoicePressed).SetUndeterminedPressedImage(ChoicePressed)
		.SetBackgroundImage(FSlateNoResource()).SetBackgroundHoveredImage(FSlateNoResource()).SetBackgroundPressedImage(FSlateNoResource())
		.SetBorderBackgroundColor(FLinearColor::White).SetForegroundColor(Text).SetHoveredForegroundColor(Text).SetPressedForegroundColor(Text)
		.SetCheckedForegroundColor(Text).SetCheckedHoveredForegroundColor(Text).SetCheckedPressedForegroundColor(Text);
	const FSlateRoundedBoxBrush Selected(FStyleColors::Header, 7.0f);
	const FSlateRoundedBoxBrush NavHover(FStyleColors::Dropdown, 7.0f);
	NavigationRow = FTableRowStyle(FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row"))
		.SetEvenRowBackgroundBrush(FSlateNoResource()).SetOddRowBackgroundBrush(FSlateNoResource())
		.SetEvenRowBackgroundHoveredBrush(NavHover).SetOddRowBackgroundHoveredBrush(NavHover)
		.SetParentRowBackgroundBrush(FSlateNoResource()).SetParentRowBackgroundHoveredBrush(NavHover)
		.SetActiveBrush(Selected).SetInactiveBrush(Selected).SetActiveHoveredBrush(NavHover).SetInactiveHoveredBrush(NavHover)
		.SetActiveHighlightedBrush(NavHover).SetInactiveHighlightedBrush(NavHover)
		.SetSelectorFocusedBrush(FSlateRoundedBoxBrush(FLinearColor::Transparent, 7.0f, FStyleColors::Primary, 1.0f))
		.SetTextColor(FSlateColor::UseSubduedForeground()).SetSelectedTextColor(FStyleColors::Foreground);
	const FSlateNoResource SwitchSpace(FVector2D(34, 20));
	SwitchStyle = FCheckBoxStyle().SetCheckBoxType(ESlateCheckBoxType::CheckBox).SetPadding(FMargin(0))
		.SetUncheckedImage(SwitchSpace).SetUncheckedHoveredImage(SwitchSpace).SetUncheckedPressedImage(SwitchSpace)
		.SetCheckedImage(SwitchSpace).SetCheckedHoveredImage(SwitchSpace).SetCheckedPressedImage(SwitchSpace)
		.SetUndeterminedImage(SwitchSpace).SetUndeterminedHoveredImage(SwitchSpace).SetUndeterminedPressedImage(SwitchSpace);
}
const FNativeChatDesign& FNativeChatDesign::Get()
{
	// Linked theme colors and brushes outlive every referring widget.
	static const FNativeChatDesign Design;
	return Design;
}
const FSlateBrush* NativeDesignBrandBrush(ENativeDesignBrand Brand)
{
	static const auto Icons = []
	{
		TArray<TUniquePtr<FSlateVectorImageBrush>> Result;
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
		for (const TCHAR* Name : {TEXT("Claude.svg"), TEXT("OpenAI.svg"), TEXT("Copilot.svg")})
			Result.Add(Plugin ? MakeUnique<FSlateVectorImageBrush>(Plugin->GetBaseDir() / TEXT("Resources/Icons") / Name,
				FVector2D(FNativeChatDesign::LargeIconSize)) : nullptr);
		return Result;
	}();
	const int32 Index = static_cast<int32>(Brand);
	return Icons.IsValidIndex(Index) && Icons[Index] ? Icons[Index].Get() : NativeDesignIconBrush(ENativeDesignIcon::Puzzle);
}

const FSlateBrush* NativeDesignIconBrush(ENativeDesignIcon Icon)
{
	static const auto Icons = []
	{
		TArray<TUniquePtr<FSlateVectorImageBrush>> Brushes;
		Brushes.SetNum(static_cast<int32>(ENativeDesignIcon::Count));
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
		const TCHAR* Names[] = {TEXT(""), TEXT("arrow-left"), TEXT("arrow-right"), TEXT("check"), TEXT("connect"), TEXT("help"), TEXT("external"),
			TEXT("play"), TEXT("sparkles"), TEXT("settings"), TEXT("terminal"), TEXT("desktop"), TEXT("video"),
			TEXT("person"), TEXT("bell"), TEXT("globe"), TEXT("search"), TEXT("book"), TEXT("puzzle"), TEXT("warning"), TEXT("info")};
		static_assert(UE_ARRAY_COUNT(Names) == static_cast<int32>(ENativeDesignIcon::Count));
		for (int32 Index = 1; Index < UE_ARRAY_COUNT(Names); ++Index)
		{
			const FString Path = Plugin ? Plugin->GetBaseDir() / TEXT("Resources/NativeChat/Icons") / (FString(TEXT("design-")) + Names[Index] + TEXT(".svg")) : FString();
			if (FPaths::FileExists(Path)) Brushes[Index] = MakeUnique<FSlateVectorImageBrush>(Path, FVector2D(20, 20));
		}
		return Brushes;
	}();
	static const FSlateNoResource Empty;
	const int32 Index = static_cast<int32>(Icon);
	if (Icons.IsValidIndex(Index) && Icons[Index]) return Icons[Index].Get();
	return &Empty;
}
TSharedRef<SWidget> MakeNativeDesignHeading(FText Title, FText Description, ENativeDesignIcon Icon, TAttribute<float> ContentWidth, ENativeDesignDescriptionRole DescriptionRole)
{
	const auto& Design = FNativeChatDesign::Get();
	const bool KnownWidth = ContentWidth.IsBound() || ContentWidth.Get(0.f) > 0;
	const auto Wrap = TAttribute<float>::CreateLambda([ContentWidth, Icon]
	{ const float Width = ContentWidth.Get(0.f); return Width > 0 ? FMath::Max(1.f, Width - (Icon == ENativeDesignIcon::None ? 0.f : 44.f)) : 0.f; });
	const auto Auto = TAttribute<bool>::CreateLambda([ContentWidth] { return ContentWidth.Get(0.f) <= 0; });
	auto Text = SNew(SVerticalBox);
	Text->AddSlot().AutoHeight()[SNew(STextBlock).Tag("NativeChat.Design.Heading.Title").Text(Title).Font(Design.TitleFont).ColorAndOpacity(Design.Text).AutoWrapText(Auto).WrapTextAt(Wrap)];
	if (!Description.IsEmpty())
		Text->AddSlot().AutoHeight().Padding(0, Design.HeadingGap, 0, 0)
			[SNew(STextBlock).Tag("NativeChat.Design.Heading.Description").Text(Description).Font(Design.BodyFont).ColorAndOpacity(KnownWidth && DescriptionRole != ENativeDesignDescriptionRole::Supporting ? Design.Text : Design.MutedText).AutoWrapText(Auto).WrapTextAt(Wrap).LineHeightPercentage(1.25f)];
	if (Icon == ENativeDesignIcon::None) return Text;
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(0, 1, 12, 0)
		[SNew(SBox).WidthOverride(32).HeightOverride(32)[SNew(SBorder).BorderImage(&Design.Inset).Padding(7)[IconImage(Icon, Design.LargeIconSize)]]]
		+ SHorizontalBox::Slot().FillWidth(1)[Text];
}
TSharedRef<SWidget> MakeNativeDesignGroup(TArray<TSharedRef<SWidget>> Rows)
{
	const auto& Design = FNativeChatDesign::Get();
	auto Content = SNew(SVerticalBox);
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		if (Index > 0)
		{
			TArray<TSharedRef<SWidget>> Previous;
			for (int32 Before = 0; Before < Index; ++Before) Previous.Add(Rows[Before]);
			Content->AddSlot().AutoHeight().Padding(Design.CardPadding, 0)
				[SNew(SBox).HeightOverride(1).Visibility_Lambda([Row = Rows[Index], Previous = MoveTemp(Previous)]
				{
					if (!Row->GetVisibility().IsVisible()) return EVisibility::Collapsed;
					for (const auto& Before : Previous) if (Before->GetVisibility().IsVisible()) return EVisibility::Visible;
					return EVisibility::Collapsed;
				})[SNew(SBorder).BorderImage(&Design.Divider).Padding(0)]];
		}
		Content->AddSlot().AutoHeight()[Rows[Index]];
	}
	return SNew(SBorder).Tag("NativeChat.Design.Group").BorderImage(&Design.Group).Padding(0)[Content];
}
TSharedRef<SWidget> MakeNativeDesignCard(TSharedRef<SWidget> Content, FMargin Padding)
{
	return SNew(SBorder).Tag("NativeChat.Design.Card").BorderImage(&FNativeChatDesign::Get().Group).Padding(Padding)[Content];
}
TSharedRef<SWidget> MakeNativeDesignResponsiveViewport(TSharedRef<SWidget> Content,
	TSharedRef<FNativeDesignResponsiveState> State, float CompactBelow)
{
	return SNew(SNativeDesignResponsiveViewport, MoveTemp(Content), MoveTemp(State), CompactBelow);
}
TSharedRef<SWidget> MakeNativeDesignSettingRow(FText Title, FText Description, TSharedRef<SWidget> Control, ENativeDesignIcon Icon, ENativeDesignSettingLayout Layout, TAttribute<float> ContentWidth, ENativeDesignDescriptionRole DescriptionRole)
{
	const auto& Design = FNativeChatDesign::Get();
	const bool KnownWidth = ContentWidth.IsBound() || ContentWidth.Get(0.f) > 0;
	const bool SingleLine = Layout == ENativeDesignSettingLayout::SingleLineHorizontal;
	const bool ProminentDescription = !SingleLine && KnownWidth && DescriptionRole != ENativeDesignDescriptionRole::Supporting;
	// Wide single-line rows have room for authored endpoints and model IDs;
	// arrangement preserves a copy budget and shares spare short-label space.
	const auto Trailing = SNew(SBox).MaxDesiredWidth(SingleLine ? 420.f : 280.f)[Control];
	const TWeakPtr<SWidget> WeakControl = Trailing;
	const auto InnerWidth = TAttribute<float>::CreateLambda([ContentWidth]
	{ const float Width = ContentWidth.Get(0.f); return Width > 0 ? FMath::Max(1.f, Width - 32.f) : 0.f; });
	const auto CopyWidth = TAttribute<float>::CreateLambda([InnerWidth, WeakControl, Layout, Icon]
	{
		const float Width = InnerWidth.Get(0.f); if (Width <= 0) return 0.f;
		const auto C = WeakControl.Pin(); const bool Has = C && C->GetVisibility() != EVisibility::Collapsed;
		const float ControlWidth = Has ? SNativeDesignSettingLayout::BoundedControlWidth(Width, static_cast<float>(C->GetDesiredSize().X), Layout) : 0.f;
		const bool Stacked = SNativeDesignSettingLayout::ShouldStack(Width, ControlWidth, Has, Layout);
		// Leave two logical pixels for Slate border/control rounding before wrapping.
		return FMath::Max(1.f, Width - 2.f - ((!Has || Stacked) ? 0.f : ControlWidth + 16.f) - (Icon == ENativeDesignIcon::None ? 0.f : 25.f));
	});
	const auto Auto = TAttribute<bool>::CreateLambda([ContentWidth] { return ContentWidth.Get(0.f) <= 0; });
	auto Copy = SNew(SVerticalBox);
	Copy->AddSlot().AutoHeight()[SNew(STextBlock).Text(Title).ToolTipText(Title).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Font(Design.LabelFont).ColorAndOpacity(Design.Text).AutoWrapText(SingleLine ? TAttribute<bool>(false) : Auto).WrapTextAt(SingleLine ? TAttribute<float>(0.f) : CopyWidth)];
	if (!Description.IsEmpty())
		Copy->AddSlot().AutoHeight().Padding(0, 4, 0, 0)
			[SNew(STextBlock).Text(Description).ToolTipText(Description).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Font(ProminentDescription ? Design.BodyFont : Design.HelperFont).ColorAndOpacity(ProminentDescription ? Design.Text : Design.MutedText).AutoWrapText(SingleLine ? TAttribute<bool>(false) : Auto).WrapTextAt(SingleLine ? TAttribute<float>(0.f) : CopyWidth).LineHeightPercentage(1.25f)];
	auto Leading = SNew(SHorizontalBox);
	if (Icon != ENativeDesignIcon::None)
		Leading->AddSlot().AutoWidth().VAlign(VAlign_Top).Padding(0, 2, 9, 0)[IconImage(Icon, Design.IconSize)];
	Leading->AddSlot().FillWidth(1)[Copy];
	return SNew(SBorder).Tag("NativeChat.Design.SettingRow").BorderImage(FAppStyle::GetBrush("NoBorder"))
		.Padding(FMargin(Design.CardPadding, Design.SettingRowGap))
		[SNew(SNativeDesignSettingLayout,
			SNew(SBox).Tag("NativeChat.Design.SettingCopy")[Leading],
			Trailing, Layout, KnownWidth ? InnerWidth : TAttribute<float>(0.f))];
}
TSharedRef<SWidget> MakeNativeDesignActionGroup(TSharedRef<SWidget> First, TSharedRef<SWidget> Second, TSharedRef<SWidget> Followup)
{
	return SNew(SBox).MaxDesiredWidth(360)
		[SNew(SNativeDesignActionLayout, First, Second, Followup).Tag("NativeChat.Design.ActionGroup")];
}
TSharedRef<SWidget> MakeNativeDesignDetails(TSharedRef<SWidget> Content, FName DetailsTag)
{
	const auto& Design = FNativeChatDesign::Get();
	return SNew(SExpandableArea).InitiallyCollapsed(true).Tag(DetailsTag)
		.HeaderContent()[SNew(STextBlock).Text(NSLOCTEXT("NeoStackNativeDesign", "Details", "Details"))
			.Font(Design.LabelFont).ColorAndOpacity(Design.Text)]
		.BodyContent()[SNew(SBox).Padding(0, 8, 0, 0)[Content]];
}
TSharedRef<SWidget> MakeNativeDesignProgress(TSharedRef<SWidget> Full, TAttribute<FText> Summary, FName ProgressTag)
{
	return SNew(SNativeDesignProgress, Full,
		SNew(STextBlock).Text(Summary).ToolTipText(Summary).Font(FNativeChatDesign::Get().HelperFont)
			.ColorAndOpacity(FNativeChatDesign::Get().Text).OverflowPolicy(ETextOverflowPolicy::Ellipsis))
		.Tag(ProgressTag);
}
TSharedRef<SWidget> MakeNativeDesignOptionCopy(FText Title, FText Description, const FSlateBrush* Icon)
{
	const auto& Design = FNativeChatDesign::Get();
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,12,0)
			[SNew(SBox).WidthOverride(18).HeightOverride(18)[SNew(SImage).Image(Icon)]]
		+ SHorizontalBox::Slot().FillWidth(1)[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(Title).ToolTipText(Title).Font(Design.LabelFont)
				.ColorAndOpacity(Design.Text).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,4,0,0)[SNew(STextBlock).Text(Description).ToolTipText(Description)
				.Font(Design.HelperFont).ColorAndOpacity(Design.MutedText).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]];
}
TSharedRef<SWidget> MakeNativeDesignContentColumn(TSharedRef<SWidget> Content)
{
	// SBox's non-fill alignment clamps its child to the allotted width before
	// centering. The desired width remains stable across short and long steps.
	return SNew(SBox).HAlign(HAlign_Center)
		[SNew(SBox).WidthOverride(FNativeChatDesign::JourneyWidth).Tag("NativeChat.Design.ContentColumn")[Content]];
}
TSharedRef<SWidget> MakeNativeDesignStatusChip(TSharedRef<SWidget> Label, TAttribute<ENativeDesignIcon> Icon)
{
	const auto& D = FNativeChatDesign::Get();
	return SNew(SBorder).BorderImage(&D.Inset).Padding(FMargin(8,4))
		[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,6,0)
			[SNew(SBox).WidthOverride(D.IconSize).HeightOverride(D.IconSize)
				[SNew(SImage).Image_Lambda([Icon] { return NativeDesignIconBrush(Icon.Get()); }).ColorAndOpacity(D.MutedText)]]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Label]];
}

TSharedRef<SComboButton> MakeNativeDesignIconMenu(FText Label, ENativeDesignIcon Icon, FName ControlTag, FOnGetContent Menu)
{
	const auto& D = FNativeChatDesign::Get();
	return SNew(SComboButton).Tag(ControlTag).ToolTipText(Label)
		.ButtonStyle(&D.SecondaryButton).HasDownArrow(false).ContentPadding(FMargin(8,0))
		.OnGetMenuContent(MoveTemp(Menu))
		.ButtonContent()[SNew(SBox).WidthOverride(D.IconSize).HeightOverride(D.SecondaryHeight).VAlign(VAlign_Center)
			[SNew(SImage).Image(NativeDesignIconBrush(Icon)).ColorAndOpacity(FSlateColor::UseForeground())]];
}

TSharedRef<SButton> MakeNativeDesignAction(FNativeDesignAction Args)
{
	return SNew(SNativeDesignButton, MoveTemp(Args)) NSAI_DESIGN_UPDATE_ATTRIBUTES;
}
TSharedRef<SButton> MakeNativeDesignAction(FNativeDesignAction Args, TSharedRef<SWidget> Content)
{
	return SNew(SNativeDesignButton, MoveTemp(Args), Content) NSAI_DESIGN_UPDATE_ATTRIBUTES;
}
TSharedRef<SButton> MakeNativeDesignCardAction(TSharedRef<SWidget> Content, FNativeDesignAction Args, FMargin Padding)
{
	return SNew(SNativeDesignButton, MoveTemp(Args), Content, Padding) NSAI_DESIGN_UPDATE_ATTRIBUTES;
}
TSharedRef<SCheckBox> MakeNativeDesignSwitch(FNativeDesignSwitch Args)
{
	return SNew(SNativeDesignSwitch, MoveTemp(Args)) NSAI_DESIGN_UPDATE_ATTRIBUTES;
}
}
