// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateImageBrush.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Misc/Paths.h"
#include "Interfaces/IPluginManager.h"
#include "Fonts/CompositeFont.h"

namespace NeoStackNativeChat
{
// Slate units, so editor DPI scaling remains authoritative. Compact desktop
// control sizing, not touch sizing.
struct FNativeChatStyle
{
	static constexpr float ControlHeight = 26.0f;
	static constexpr float IconSize = 14.0f;
	static constexpr float SidebarWidth = 176.0f;
	static constexpr float NarrowWidth = 620.0f;
	// 8-unit row and content insets on each side, plus the native scrollbar.
	static constexpr float TranscriptInset = 44.0f;
	static constexpr float ActivityHeight = 24.0f;
	static constexpr float TableCellInset = 8.0f;

	FSlateFontInfo BodyFont = Font(9);
	FSlateFontInfo LabelFont = Font(9);
	FSlateFontInfo CaptionFont = Font(8);
	FSlateFontInfo StrongFont = Font(9, true);
	// Prose 14px, labels 13px, mono 12px as the reference sizes; Slate fonts use points.
	FSlateFontInfo ProseFont = Font(10);
	FSlateFontInfo CodeFont = FSlateFontInfo(FPaths::EngineContentDir() / TEXT("Slate/Fonts/DroidSansMono.ttf"), 9);
	static FSlateFontInfo ReadingFont(int32 Size, bool bBold = false) { return Font(FMath::Clamp(Size, 9, 12), bBold); }
	static FSlateFontInfo MonospaceFont(int32 Size)
	{
		auto Result = Get().CodeFont; Result.Size = FMath::Clamp(Size, 8, 11); return Result;
	}
	FSlateRoundedBoxBrush MessageBubble{FStyleColors::Header, 12.0f};
	FSlateRoundedBoxBrush CodePanel{FStyleColors::Recessed, 6.0f, FStyleColors::InputOutline, 1.0f};
	// Button styles add their own padding on top of ContentPadding. Clear that
	// inherited inset so 26-unit controls do not clip labels or grow unexpectedly.
	FButtonStyle QuietButton = FButtonStyle(FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
		.SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0));
	// Floating navigation must obscure the transcript behind its label, without
	// inserting/removing a layout row when the user leaves the latest message.
	FButtonStyle FloatingButton = FButtonStyle(QuietButton)
		.SetNormal(FSlateRoundedBoxBrush(FStyleColors::Header, 13.0f, FStyleColors::InputOutline, 1.0f))
		.SetHovered(FSlateRoundedBoxBrush(FStyleColors::Dropdown, 13.0f, FStyleColors::Hover, 1.0f))
		.SetPressed(FSlateRoundedBoxBrush(FStyleColors::Recessed, 13.0f, FStyleColors::InputOutline, 1.0f))
		.SetDisabled(FSlateRoundedBoxBrush(FStyleColors::Header, 13.0f, FStyleColors::InputOutline, 1.0f));
	FButtonStyle SendButton = FButtonStyle(QuietButton)
		.SetNormal(FSlateRoundedBoxBrush(FStyleColors::Foreground, 15.0f))
		.SetHovered(FSlateRoundedBoxBrush(FStyleColors::ForegroundHover, 15.0f))
		.SetPressed(FSlateRoundedBoxBrush(FStyleColors::Foreground, 15.0f))
		.SetDisabled(FSlateRoundedBoxBrush(FStyleColors::Header, 15.0f))
		.SetNormalForeground(FStyleColors::ForegroundInverted).SetHoveredForeground(FStyleColors::ForegroundInverted)
		.SetPressedForeground(FStyleColors::ForegroundInverted).SetDisabledForeground(FSlateColor::UseSubduedForeground());
	// Status colours are fixed, not themed: allow and decline, working and finished
	// have to read the same in every editor theme and from across the room.
	static FLinearColor Signal(uint8 R, uint8 G, uint8 B, float Opacity) { return FLinearColor(FColor(R, G, B)).CopyWithNewOpacity(Opacity); }
	static FLinearColor Allow(float Opacity = 1.0f) { return Signal(0x10, 0xb9, 0x81, Opacity); }
	static FLinearColor Reject(float Opacity = 1.0f) { return Signal(0xef, 0x44, 0x44, Opacity); }
	static FLinearColor Attention(float Opacity = 1.0f) { return Signal(0xf5, 0x9e, 0x0b, Opacity); }
	static FLinearColor Working(float Opacity = 1.0f) { return Signal(0x3b, 0x82, 0xf6, Opacity); }
	static FLinearColor Neutral(float Opacity = 1.0f) { return Signal(0xa1, 0xa1, 0xaa, Opacity); }
	// A tinted fill keeps the theme's own text colour legible on light and dark panels.
	static FButtonStyle DecisionButton(const FButtonStyle& Base, const FLinearColor& Color)
	{
		return FButtonStyle(Base)
			.SetNormal(FSlateRoundedBoxBrush(Color.CopyWithNewOpacity(0.22f), 6.0f, Color.CopyWithNewOpacity(0.75f), 1.0f))
			.SetHovered(FSlateRoundedBoxBrush(Color.CopyWithNewOpacity(0.36f), 6.0f, Color, 1.0f))
			.SetPressed(FSlateRoundedBoxBrush(Color.CopyWithNewOpacity(0.5f), 6.0f, Color, 1.0f))
			.SetDisabled(FSlateRoundedBoxBrush(Color.CopyWithNewOpacity(0.08f), 6.0f, Color.CopyWithNewOpacity(0.25f), 1.0f));
	}
	FButtonStyle AllowButton = DecisionButton(QuietButton, Allow());
	FButtonStyle RejectButton = DecisionButton(QuietButton, Reject());
	FButtonStyle NeutralDecisionButton = DecisionButton(QuietButton, Neutral());
	FSlateRoundedBoxBrush PermissionCard{Attention(0.07f), 8.0f, Attention(0.5f), 1.0f};
	FSlateRoundedBoxBrush PlanReadyCard{Allow(0.07f), 8.0f, Allow(0.5f), 1.0f};
	FSlateRoundedBoxBrush SignalDot{FLinearColor::White, 4.0f};
	FComboButtonStyle ComboButton = FComboButtonStyle(FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
		.SetButtonStyle(QuietButton);
	FSlateColorBrush Panel{FStyleColors::Panel};
	// The bounded command/attachment area shares the composer's flat surface.
	// A narrow scrollbar supplies the overflow cue without a black shadow seam.
	FScrollBoxStyle ComposerScroll = FScrollBoxStyle(FAppStyle::Get().GetWidgetStyle<FScrollBoxStyle>("ScrollBox"))
		.SetTopShadowBrush(FSlateNoResource()).SetBottomShadowBrush(FSlateNoResource())
		.SetLeftShadowBrush(FSlateNoResource()).SetRightShadowBrush(FSlateNoResource());
	// SListView otherwise paints the engine's recessed background over the
	// parent panel. Match the transcript and composer surround explicitly.
	FTableViewStyle TranscriptList = FTableViewStyle().SetBackgroundBrush(FSlateColorBrush(FStyleColors::Panel));
	// Selection belongs to the text, not the transcript row. Default table rows
	// paint recessed stripes, leaving a seam wherever the final message ends.
	FTableRowStyle TranscriptRow = FTableRowStyle(FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row"))
		.SetEvenRowBackgroundBrush(FSlateNoResource()).SetOddRowBackgroundBrush(FSlateNoResource())
		.SetEvenRowBackgroundHoveredBrush(FSlateNoResource()).SetOddRowBackgroundHoveredBrush(FSlateNoResource())
		.SetParentRowBackgroundBrush(FSlateNoResource()).SetParentRowBackgroundHoveredBrush(FSlateNoResource());
	FSlateColorBrush Sidebar{FStyleColors::Recessed};
	FTableViewStyle HistoryList = FTableViewStyle().SetBackgroundBrush(FSlateColorBrush(FStyleColors::Recessed));
	FSlateColorBrush UserMessage{FStyleColors::Header};
	// Raised neutral surface.
	// Linked theme colors preserve editor theme switching and accessibility.
	FSlateRoundedBoxBrush Composer{FStyleColors::Header, 12.0f, FStyleColors::InputOutline, 1.0f};
	FSlateRoundedBoxBrush ComposerFocused{FStyleColors::Header, 12.0f, FStyleColors::Primary, 1.0f};
	FSlateRoundedBoxBrush Chip{FStyleColors::Header, 4.0f};
	static const FSlateBrush* ComposerActionIcon(bool bStop, bool bResume)
	{
		// Static brushes retain their resources for the lifetime of Slate widgets.
		static const auto Icons = []
		{
			TArray<TUniquePtr<FSlateVectorImageBrush>> Result;
			const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
			for (const TCHAR* Name : {TEXT("send"), TEXT("stop"), TEXT("resume")})
			{
				const FString Path = Plugin ? Plugin->GetBaseDir() / TEXT("Resources/NativeChat/Icons") / (FString(Name) + TEXT(".svg")) : FString();
				Result.Add(FPaths::FileExists(Path) ? MakeUnique<FSlateVectorImageBrush>(Path, FVector2D(18, 18)) : nullptr);
			}
			return Result;
		}();
		const int32 Index = bStop ? 1 : bResume ? 2 : 0;
		return Icons[Index] ? Icons[Index].Get() : FAppStyle::GetBrush("Icons.Play");
	}

	static const FSlateBrush* CopyIcon()
	{
		static const TUniquePtr<FSlateVectorImageBrush> Icon = []() -> TUniquePtr<FSlateVectorImageBrush>
		{
			const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
			if (!Plugin) return nullptr;
			const FString Path = Plugin->GetBaseDir() / TEXT("Resources/NativeChat/Icons/copy.svg");
			if (!FPaths::FileExists(Path)) return nullptr;
			return MakeUnique<FSlateVectorImageBrush>(Path, FVector2D(14, 14));
		}();
		return Icon ? Icon.Get() : FAppStyle::GetBrush("GenericCommands.Copy");
	}

	static const FNativeChatStyle& Get()
	{
		// Brushes outlive every widget referencing them; theme colors remain
		// linked to the editor palette rather than being resolved to RGB here.
		static const FNativeChatStyle Style;
		return Style;
	}

	static FSlateFontInfo Font(int32 Size, bool bBold = false)
	{
		FSlateFontInfo Result = FAppStyle::GetFontStyle(bBold ? "BoldFont" : "NormalFont");
		static const TSharedPtr<const FCompositeFont> DesktopFont = []() -> TSharedPtr<const FCompositeFont>
		{
			const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
			if (!Plugin) return nullptr;
			// Retain Unreal's fallback faces and scripts; replace just the Desktop UI faces.
			const auto Base = FAppStyle::GetFontStyle("NormalFont");
			if (!Base.GetCompositeFont()) return nullptr;
			auto Composite = MakeShared<FCompositeFont>(*Base.GetCompositeFont());
			const FString Root = Plugin->GetBaseDir() / TEXT("Resources/NativeChat/Fonts");
			for (const auto& Pair : {TPair<FName, FString>("Regular", "Inter-Regular.otf"), TPair<FName, FString>("Medium", "Inter-Medium.otf"), TPair<FName, FString>("Bold", "Inter-SemiBold.otf")})
			{
				Composite->DefaultTypeface.Fonts.RemoveAll([&](const FTypefaceEntry& Entry) { return Entry.Name == Pair.Key; });
				Composite->DefaultTypeface.Fonts.Emplace(Pair.Key, Root / Pair.Value, EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
			}
			return Composite;
		}();
		if (DesktopFont) { Result.CompositeFont = DesktopFont; Result.TypefaceFontName = bBold ? FName("Bold") : FName("Regular"); }
		Result.Size = Size;
		return Result;
	}
};
}
