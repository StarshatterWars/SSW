// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatTutorials.h"
#include "NeoStackUrl.h"
#include "NativeChat/NativeChatDesign.h"
#include "Brushes/SlateDynamicImageBrush.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NativeChatTutorials"
namespace NeoStackNativeChat
{
FString FNativeTutorialInfo::WatchUrl() const
{
	// The source-controlled catalog owns the only URLs. No remote metadata,
	// user-supplied schemes, tracking queries or filesystem paths are launched.
	return TEXT("https://www.youtube.com/watch?v=") + VideoId;
}

TConstArrayView<FNativeTutorialInfo> NativeTutorialCatalog()
{
	static const FNativeTutorialInfo Entries[] = {
		{ENativeTutorialTopic::Overview,
			LOCTEXT("OverviewLabel", "Meet NeoStack"),
			LOCTEXT("OverviewTitle", "This AI Can Modify Unreal Engine Projects (NeoStack AI)"),
			LOCTEXT("OverviewDescription", "See NeoStack in action."),
			LOCTEXT("Linxmastudio993b69", "LinxmaStudio"),
			LOCTEXT("OverviewNote", "Earlier interface."),
			TEXT("04GuUbWUgZs"), TEXT("overview.jpg")},
		{ENativeTutorialTopic::ClaudeCode,
			LOCTEXT("ClaudeLabel", "Connect Claude Code"),
			LOCTEXT("ClaudeTitle", "Claude Code Setup For NeoStack AI"),
			LOCTEXT("ClaudeDescription", "Meet Claude Code."),
			LOCTEXT("Linxmastudio993b69", "LinxmaStudio"),
			LOCTEXT("ClaudeNote", "Earlier interface."),
			TEXT("WXhZCylkJJ0"), TEXT("claude-code.jpg")}
	};
	return MakeArrayView(Entries);
}

const FNativeTutorialInfo* FindNativeTutorial(ENativeTutorialTopic Topic)
{
	for (const auto& Entry : NativeTutorialCatalog()) if (Entry.Topic == Topic) return &Entry;
	return nullptr;
}

namespace
{
const FSlateBrush* TutorialThumbnail(ENativeTutorialTopic Topic)
{
	// Two immutable, tiny bundled images. Slate owns the cached GPU resources;
	// these brush addresses outlive every card. A filename-backed dynamic brush
	// asks Slate to load the bundled JPEG; an unregistered static image brush only
	// looks in the style resource map and would paint a white rectangle instead.
	static const auto Brushes = []
	{
		TArray<TUniquePtr<FSlateDynamicImageBrush>> Result;
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
		for (const auto& Entry : NativeTutorialCatalog())
		{
			const FString Path = Plugin ? Plugin->GetBaseDir() / TEXT("Resources/NativeChat/Tutorials") / Entry.ThumbnailFile : FString();
			auto Brush = !Path.IsEmpty() && FPaths::FileExists(Path)
				? MakeUnique<FSlateDynamicImageBrush>(FName(*Path), FVector2D(480, 270)) : nullptr;
			// The verified 480x360 YouTube thumbnails contain 45px black bars above
			// and below the actual 16:9 frame. Only those bars are omitted in display;
			// the bundled originals and the creator's artwork remain unchanged.
			if (Brush) Brush->SetUVRegion(FBox2f(FVector2f(0, .125f), FVector2f(1, .875f)));
			Result.Add(MoveTemp(Brush));
		}
		return Result;
	}();
	const auto Catalog = NativeTutorialCatalog();
	for (int32 I = 0; I < Catalog.Num(); ++I)
		if (Catalog[I].Topic == Topic) return Brushes[I].Get();
	return nullptr;
}
}

void SNativeTutorialCard::Construct(const FArguments& Args)
{
	Info = FindNativeTutorial(Args._Topic);
	Current = Args._IsCurrent;
	SetTag(Args._Topic == ENativeTutorialTopic::Overview ? FName("NativeTutorial.Overview") : FName("NativeTutorial.ClaudeCode"));
	OpenBrowser = [](const FString& Url)
	{
		// UE's registered URL delegates are game-thread APIs. This hands off to
		// the normal browser and never waits for loading, playback or completion.
		FString Error;
		NeoStackUrl::Open(Url, &Error);
		return Error.IsEmpty();
	};
	CopyToClipboard = [](const FString& Url) { FPlatformApplicationMisc::ClipboardCopy(*Url); };
	if (!Info) { bStopped = true; ChildSlot[SNullWidget::NullWidget]; return; }
	const auto& D = FNativeChatDesign::Get();
	const TWeakPtr<SNativeTutorialCard> Weak = SharedThis(this);
	const bool bCompact = Args._Layout == ENativeTutorialLayout::Compact;
	const auto Auto = TAttribute<bool>::CreateLambda([Width = Args._ContentWidth] { return Width.Get(0.f) <= 0.f; });
	const auto Wrap = [Outer = Args._ContentWidth](float Inset)
	{ return TAttribute<float>::CreateLambda([Outer, Inset] { const float Value = Outer.Get(0.f); return Value > 0.f ? FMath::Max(1.f, Value - Inset) : 0.f; }); };
	const float TextInset = bCompact ? 24.f + 96.f + 12.f : 32.f;
	const auto Text = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Tag("NativeTutorial.Title").Text(Info->DisplayTitle)
			.Font(bCompact ? D.LabelFont : D.SectionFont).ColorAndOpacity(D.Text).AutoWrapText(Auto).WrapTextAt(Wrap(TextInset))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)[SNew(STextBlock).Text(Info->Description)
			.Font(D.BodyFont).ColorAndOpacity(D.Text).AutoWrapText(Auto).WrapTextAt(Wrap(TextInset))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
		[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[SNew(SImage).Image(NativeDesignIconBrush(ENativeDesignIcon::External)).DesiredSizeOverride(FVector2D(12, 12)).ColorAndOpacity(D.MutedText)]
			+ SHorizontalBox::Slot().FillWidth(1).Padding(5, 0, 0, 0)
			[SNew(STextBlock).Text(FText::Format(LOCTEXT("Creator", "YouTube · {0}"), Info->Creator))
				.Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(Auto).WrapTextAt(Wrap(TextInset + 17.f))]];
	TSharedRef<SWidget> Content = bCompact
		? StaticCastSharedRef<SWidget>(SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(0, 0, 12, 0)[Thumbnail(true)]
			+ SHorizontalBox::Slot().FillWidth(1)[Text])
		: StaticCastSharedRef<SWidget>(SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Thumbnail(false)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)[Text]);
	FNativeDesignAction WatchAction;
	WatchAction.Label = FText::Format(LOCTEXT("AccessibleWatch", "Watch {0} on YouTube"), Info->Title);
	WatchAction.ToolTip = FText::Format(LOCTEXT("WatchSourceHint", "{0}\nBy {1} on YouTube. Opens in your browser when selected."), Info->Title, Info->Creator);
	WatchAction.Tag = "NativeTutorial.Watch";
	WatchAction.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { const auto P = Weak.Pin(); return P && P->IsAdmitted(); });
	WatchAction.OnClicked = FOnClicked::CreateSP(this, &SNativeTutorialCard::Watch);
	FNativeDesignAction CopyAction;
	CopyAction.Label = LOCTEXT("Copy", "Copy video link");
	CopyAction.Tag = "NativeTutorial.Copy";
	CopyAction.Emphasis = ENativeDesignEmphasis::Quiet;
	CopyAction.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { const auto P = Weak.Pin(); return P && P->bFailed && P->IsAdmitted(); });
	CopyAction.OnClicked = FOnClicked::CreateSP(this, &SNativeTutorialCard::CopyLink);
	ChildSlot
	[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[MakeNativeDesignCardAction(Content, MoveTemp(WatchAction), bCompact ? FMargin(12) : FMargin(16))]
		+ SVerticalBox::Slot().AutoHeight().Padding(2, 6, 2, 0)
		[SNew(STextBlock).Tag("NativeTutorial.Context").Text(Info->ContextNote)
			.Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(Auto).WrapTextAt(Wrap(4.f))]
		+ SVerticalBox::Slot().AutoHeight().Padding(2, 6, 2, 0)
		[SNew(SVerticalBox).Visibility_Lambda([Weak] { const auto P = Weak.Pin(); return P && !P->bStopped && P->bFailed ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SVerticalBox::Slot().AutoHeight()
			[SNew(STextBlock).Tag("NativeTutorial.Error").Text_Lambda([Weak]
				{ const auto P = Weak.Pin(); return P && P->bCopied ? LOCTEXT("Copied", "Video link copied. Paste it into your browser when you're ready.")
					: LOCTEXT("BrowserFailed", "Couldn't open your browser. Try the card again, or copy the video link."); })
				.Font(D.BodyFont).ColorAndOpacity(D.Text).AutoWrapText(Auto).WrapTextAt(Wrap(4.f))]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 6, 0, 0)
			[MakeNativeDesignAction(MoveTemp(CopyAction))]]];
}

TSharedRef<SWidget> SNativeTutorialCard::Thumbnail(bool bCompact)
{
	const auto& D = FNativeChatDesign::Get();
	const auto Brush = TutorialThumbnail(Info->Topic);
	const auto Frame = SNew(SOverlay)
		+ SOverlay::Slot()[SNew(SBorder).BorderImage(&D.Inset).Padding(0)
			[SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
				[SNew(SImage).Tag("NativeTutorial.Thumbnail").Image(Brush ? Brush : NativeDesignIconBrush(ENativeDesignIcon::Video))
					.DesiredSizeOverride(Brush ? FVector2D(480, 270) : FVector2D(32, 32))]]]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[SNew(SBorder).BorderImage(&D.Inset).Padding(bCompact ? 6 : 10)
			[SNew(SImage).Image(NativeDesignIconBrush(ENativeDesignIcon::Play))
				.DesiredSizeOverride(FVector2D(bCompact ? 16 : 22)).ColorAndOpacity(D.Text)]];
	// Fixed thumbnail height gives a stable first paint; ScaleToFit preserves
	// the source aspect at narrow widths without any resize ticker or media work.
	return bCompact ? StaticCastSharedRef<SWidget>(SNew(SBox).WidthOverride(96).HeightOverride(64)[Frame])
		: StaticCastSharedRef<SWidget>(SNew(SBox).HeightOverride(156)[Frame]);
}

SNativeTutorialCard::~SNativeTutorialCard() { Shutdown(); }
void SNativeTutorialCard::Shutdown()
{
	bStopped = true;
	Current = false;
	OpenBrowser = {};
	CopyToClipboard = {};
}
bool SNativeTutorialCard::IsAdmitted() const
{
	if (bStopped || bOpening || !Info) return false;
	const auto Admission = Current; // callback may synchronously Shutdown/reset Current
	const bool bCurrent = Admission.Get();
	return bCurrent && !bStopped && !bOpening;
}
FReply SNativeTutorialCard::Watch()
{
	const auto KeepAlive = SharedThis(this);
	if (!IsAdmitted() || !OpenBrowser) return FReply::Handled();
	const FString Url = Info->WatchUrl();
	const auto Launch = OpenBrowser;
	bOpening = true;
	const bool bRequested = Launch(Url);
	bOpening = false;
	// A registered platform URL handler may synchronously retire this owner.
	if (IsAdmitted()) { bFailed = !bRequested; bCopied = false; }
	return FReply::Handled();
}
FReply SNativeTutorialCard::CopyLink()
{
	const auto KeepAlive = SharedThis(this);
	if (!bFailed || !IsAdmitted() || !CopyToClipboard) return FReply::Handled();
	const auto Copy = CopyToClipboard;
	bOpening = true;
	Copy(Info->WatchUrl());
	bOpening = false;
	if (IsAdmitted()) bCopied = true;
	return FReply::Handled();
}
TSharedRef<SNativeTutorialCard> BuildNativeTutorialCard(ENativeTutorialTopic Topic,
	ENativeTutorialLayout Layout, TAttribute<bool> IsCurrent, TAttribute<float> ContentWidth)
{
	return SNew(SNativeTutorialCard).Topic(Topic).Layout(Layout).IsCurrent(MoveTemp(IsCurrent)).ContentWidth(MoveTemp(ContentWidth));
}

void SNativeTutorialHelp::Construct(const FArguments& Args)
{
	SetTag("NativeSettings.Content.Help");
	const auto Content = SNew(SVerticalBox);
	Content->AddSlot().AutoHeight().Padding(0, 0, 0, FNativeChatDesign::SectionGap)
		[MakeNativeDesignHeading(LOCTEXT("HelpTitle", "Learn with NeoStack"),
			LOCTEXT("HelpDescription", "Optional videos to help you get started. They open on YouTube; your work stays here."), ENativeDesignIcon::Video, Args._ContentWidth)];
	for (const auto& Info : NativeTutorialCatalog())
	{
		const auto Card = BuildNativeTutorialCard(Info.Topic, ENativeTutorialLayout::Compact, Args._IsCurrent, Args._ContentWidth);
		Cards.Add(Card);
		Content->AddSlot().AutoHeight().Padding(0, 0, 0, FNativeChatDesign::SectionGap)[Card];
	}
	ChildSlot[Content];
}
SNativeTutorialHelp::~SNativeTutorialHelp() { Shutdown(); }
void SNativeTutorialHelp::Shutdown() { for (const auto& Card : Cards) Card->Shutdown(); }
TSharedRef<SNativeTutorialHelp> BuildNativeTutorialHelp(TAttribute<bool> IsCurrent, TAttribute<float> ContentWidth)
{ return SNew(SNativeTutorialHelp).IsCurrent(MoveTemp(IsCurrent)).ContentWidth(MoveTemp(ContentWidth)); }
void ShutdownNativeTutorialHelp(const TSharedRef<SNativeTutorialHelp>& Help) { Help->Shutdown(); }
}
#undef LOCTEXT_NAMESPACE
