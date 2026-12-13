// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Runtime/Launch/Resources/Version.h"
// UE 5.8 introduced declarative attribute initialization; earlier engines
// update Slate attributes on construction without an explicit request. Every
// design widget, and any control whose enabled state a test or a hit-test may
// read before its first tick, must opt in.
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 8
#define NSAI_DESIGN_UPDATE_ATTRIBUTES .UpdateAttributes(ESlateAttributeInitialization::AfterConstruct)
#else
#define NSAI_DESIGN_UPDATE_ATTRIBUTES
#endif
#include "NativeChat/NativeChatStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SCheckBox.h"

namespace NeoStackNativeChat
{
// Design tokens for the settings/onboarding surfaces; transcript sizing is
// separate. All dimensions are logical Slate units / font points.
enum class ENativeDesignEmphasis : uint8 { Primary, Secondary, Quiet, Danger };
// CompactHorizontal is explicit for small controls such as an authored switch.
// It never changes row orientation after the first allocation; copy still wraps.
enum class ENativeDesignSettingLayout : uint8 { Responsive, CompactHorizontal, SingleLineHorizontal };
// Supporting copy keeps the compact muted presentation independently of whether
// its caller supplies an exact wrap width. Default preserves existing callers.
enum class ENativeDesignDescriptionRole : uint8 { Default, Supporting };
enum class ENativeDesignIcon : uint8
{
	None, ArrowLeft, ArrowRight, Check, Connect, Help, External, Play, Sparkles,
	Settings, Terminal, Desktop, Video, Person, Bell, Globe, Search, Book, Puzzle, Warning, Info, Count
};
struct FNativeChatDesign
{
	static constexpr float PrimaryHeight = 32, SecondaryHeight = 28;
	static constexpr float IconSize = 16, LargeIconSize = 18;
	static constexpr float CardPadding = 16, SectionGap = 24, HeadingGap = 6;
	static constexpr float JourneyWidth = 420;
	static constexpr float SettingRowGap = 12, GroupRadius = 10, CardRadius = 12;
	FSlateFontInfo TitleFont, SectionFont, LabelFont, BodyFont, HelperFont;
	FSlateColor Text, MutedText;
	FSlateRoundedBoxBrush Group, Card, Inset, FocusRing, CardFocusRing;
	FSlateColorBrush Divider;
	FButtonStyle PrimaryButton, SecondaryButton, QuietButton, DangerButton, CardButton;
	FTableRowStyle NavigationRow;
	FCheckBoxStyle SwitchStyle, ChoiceCardStyle;
	FSlateRoundedBoxBrush SwitchTrack, SwitchOn, SwitchThumb, SwitchFocus, SwitchHover;
	static const FNativeChatDesign& Get();
private:
	FNativeChatDesign();
};
struct FNativeDesignAction
{
	FText Label, ToolTip;
	FOnClicked OnClicked;
	TAttribute<bool> IsEnabled = true;
	ENativeDesignEmphasis Emphasis = ENativeDesignEmphasis::Secondary;
	ENativeDesignIcon Icon = ENativeDesignIcon::None;
	FName Tag;
};

// Generic authored vector symbols; client brand identities remain the owning
// client's real app assets. None returns a no-resource brush, never a glyph.
const FSlateBrush* NativeDesignIconBrush(ENativeDesignIcon Icon);
// Canonical repository-owned brand assets. Callers map exact supported identities;
// unknown providers keep their own neutral semantic fallback.
enum class ENativeDesignBrand : uint8 { Claude, OpenAI, Copilot };
const FSlateBrush* NativeDesignBrandBrush(ENativeDesignBrand Brand);
TSharedRef<SWidget> MakeNativeDesignHeading(FText Title, FText Description = {}, ENativeDesignIcon Icon = ENativeDesignIcon::None, TAttribute<float> ContentWidth = 0.f,
	ENativeDesignDescriptionRole DescriptionRole = ENativeDesignDescriptionRole::Default);
TSharedRef<SWidget> MakeNativeDesignGroup(TArray<TSharedRef<SWidget>> Rows);
// Standalone content uses an explicit inset; grouped setting rows own their own.
TSharedRef<SWidget> MakeNativeDesignCard(TSharedRef<SWidget> Content, FMargin Padding = FMargin(16));
// A single disclosure owns the screen's supporting context and diagnostics.
TSharedRef<SWidget> MakeNativeDesignDetails(TSharedRef<SWidget> Content, FName DetailsTag = NAME_None);
// Read-only progress presentations selected during arrangement, without a
// resize tick or a second-frame layout correction. Both use one stable row.
TSharedRef<SWidget> MakeNativeDesignProgress(TSharedRef<SWidget> Full, TAttribute<FText> Summary, FName ProgressTag);
TSharedRef<SWidget> MakeNativeDesignOptionCopy(FText Title, FText Description, const FSlateBrush* Icon);
TSharedRef<SWidget> MakeNativeDesignContentColumn(TSharedRef<SWidget> Content);
// Value-only presentation state, resolved from the current viewport before arrangement.
struct FNativeDesignResponsiveState { bool bCompact = false; };
TSharedRef<SWidget> MakeNativeDesignResponsiveViewport(TSharedRef<SWidget> Content,
	TSharedRef<FNativeDesignResponsiveState> State, float CompactBelow = 600.f);

TSharedRef<SWidget> MakeNativeDesignSettingRow(FText Title, FText Description, TSharedRef<SWidget> Control,
	ENativeDesignIcon Icon = ENativeDesignIcon::None,
	ENativeDesignSettingLayout Layout = ENativeDesignSettingLayout::Responsive, TAttribute<float> ContentWidth = 0.f,
	ENativeDesignDescriptionRole DescriptionRole = ENativeDesignDescriptionRole::Default);
// One bounded navigation row; controls retain their keyboard identity and
// use their existing ellipsis/tooltip behavior at narrow widths.
// Retains all controls; null/hidden/collapsed members consume neither width nor
// gaps. Arrangement resolves visibility directly without rebuilding or ticking.
TSharedRef<SWidget> MakeNativeDesignActionGroup(TSharedRef<SWidget> First, TSharedRef<SWidget> Second, TSharedRef<SWidget> Followup);
// Use one Primary action in a step. Labels are short verbs; callers retain their
// exact-owner/cancellation guards in the supplied delegate (prefer weak Slate delegates).
TSharedRef<SButton> MakeNativeDesignAction(FNativeDesignAction Args);
// Same ordinary action surface, padding, height and focus ring. The caller owns
// content/icon layout and dynamic labels; Args.Label supplies accessible text.
TSharedRef<SButton> MakeNativeDesignAction(FNativeDesignAction Args, TSharedRef<SWidget> Content);
// Read-only state badge: bounded label with full-text tooltip and a semantic icon.
TSharedRef<SWidget> MakeNativeDesignStatusChip(TSharedRef<SWidget> Label, TAttribute<ENativeDesignIcon> Icon);
// Compact secondary menu trigger for constrained settings rows. Menu content is built on demand.
TSharedRef<SComboButton> MakeNativeDesignIconMenu(FText Label, ENativeDesignIcon Icon, FName ControlTag, FOnGetContent Menu);
// A neutral whole-card action with the same native keyboard/focus semantics.
// Content owns its layout; Label supplies accessibility text. Emphasis and Icon
// are intentionally not applied to this custom-content surface.
TSharedRef<SButton> MakeNativeDesignCardAction(TSharedRef<SWidget> Content, FNativeDesignAction Args, FMargin Padding = FMargin(12));
struct FNativeDesignSwitch
{
	FText Label, ToolTip;
	TAttribute<ECheckBoxState> IsChecked = ECheckBoxState::Unchecked;
	FOnCheckStateChanged OnChanged;
	TAttribute<bool> IsEnabled = true;
	FName Tag;
};
// Native SCheckBox state/accessibility/keyboard semantics; custom switch paint.
// State remains bound to the caller's setting, including Undetermined.
TSharedRef<SCheckBox> MakeNativeDesignSwitch(FNativeDesignSwitch Args);
}
