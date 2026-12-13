// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatRows.h"
#include "NativeChat/NativeChatSelection.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatFilePreview.h"
#include "NativeChat/NativeChatToolDetail.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SNullWidget.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "NativeChat/NativeChatStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "NativeChat/NativeChatMarkdown.h"
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatFold.h"
#include "Styling/StyleColors.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatRows"

namespace NeoStackNativeChat
{
class SNativeActivityClock : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeActivityClock) {} SLATE_ARGUMENT(FTranscriptBlockPtr, Row) SLATE_DEFAULT_SLOT(FArguments, Content) SLATE_END_ARGS()
	void Construct(const FArguments& Args) { Row = Args._Row; ChildSlot[Args._Content.Widget]; }
	virtual void Tick(const FGeometry&, double, float) override
	{
		if (Row->Presentation->bRunning && !Clock.IsValid())
			Clock = RegisterActiveTimer(1.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SNativeActivityClock::Advance));
	}
private:
	FTranscriptBlockPtr Row;
	TWeakPtr<FActiveTimerHandle> Clock;
	EActiveTimerReturnType Advance(double, float)
	{
		if (!Row->Presentation->bRunning) { Clock.Reset(); return EActiveTimerReturnType::Stop; }
		Invalidate(EInvalidateWidgetReason::Layout);
		return EActiveTimerReturnType::Continue;
	}
};

// The type name is what tests and SelectedTranscriptMessage look for.
class SNativeTableText : public SNativeSelectableText {};

class SNativeMarkdownTable : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeMarkdownTable) : _ReadingSize(10), _CodeSize(9), _AllowContextMenu(true) {} SLATE_ARGUMENT(int32, ReadingSize) SLATE_ARGUMENT(int32, CodeSize) SLATE_ARGUMENT(bool, AllowContextMenu) SLATE_ARGUMENT(FTranscriptBlockPtr, Row) SLATE_EVENT(FSimpleDelegate, OnSelectionInteraction) SLATE_EVENT(FSimpleDelegate, OnDisplayedGeometryChanged) SLATE_ARGUMENT(TSharedPtr<FNativeTextSelectionGroup>, SelectionGroup) SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		Row = Args._Row; OnSelectionInteraction = Args._OnSelectionInteraction; ReadingSize = Args._ReadingSize; CodeSize = Args._CodeSize;
		bAllowContextMenu = Args._AllowContextMenu; SelectionGroup = Args._SelectionGroup;
		SAssignNew(Grid, SGridPanel);
		ChildSlot[SNew(SScrollBox).Orientation(Orient_Horizontal).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll)
			+ SScrollBox::Slot()[Grid.ToSharedRef()]];
		Refresh();
		// Construction participates in the list's current generation. Notify only
		// later displayed changes, after that generation has measured this row.
		OnDisplayedGeometryChanged = Args._OnDisplayedGeometryChanged;
	}
	virtual void Tick(const FGeometry&, double, float) override
	{
		if (Revision != Row->TextRevision || bDeferred) Refresh();
	}
#if WITH_DEV_AUTOMATION_TESTS
	void RefreshForTest() { Refresh(); }
#endif
private:
	struct FCellWidget
	{
		int32 Key = 0;
		FString Source;
		float Width = 0;
		TSharedPtr<SBorder> Container;
		TSharedPtr<SBox> Box;
		TSharedPtr<SNativeTableText> Text;
	};
	FTranscriptBlockPtr Row;
	TSharedPtr<SGridPanel> Grid;
	FSimpleDelegate OnSelectionInteraction;
	FSimpleDelegate OnDisplayedGeometryChanged;
	TSharedPtr<FNativeTextSelectionGroup> SelectionGroup;
	FString FallbackSource;
	TArray<FCellWidget> Widgets;
	FMarkdownTableData Data;
	int32 ReadingSize = 10, CodeSize = 9;
	uint64 Revision = 0;
	bool bDeferred = false, bShowingFallback = false;
	bool bAllowContextMenu = true;
	bool IsSelected(const FCellWidget& Cell) const { return Cell.Text->HasKeyboardFocus() && Cell.Text->AnyTextSelected(); }
	void Refresh()
	{
		if (bShowingFallback && Revision == Row->TextRevision) return;
		bool bDisplayedChanged = false;
		if (Revision != Row->TextRevision)
		{
			FMarkdownTableData Next;
			if (ParseMarkdownTable(Row->CopyBlockText(), Next) != EMarkdownTableParseResult::RichTable)
			{
				// The projection normally routes unsupported tables to a plain row.
				// Keep this constructor safe and lossless for direct/future callers too.
				if (Widgets.ContainsByPredicate([this](const FCellWidget& Cell) { return IsSelected(Cell); })) { bDeferred = true; return; }
				const FString& Source = Row->CopyBlockText();
				if (!bShowingFallback || !FallbackSource.Equals(Source, ESearchCase::CaseSensitive))
				{
					Grid->ClearChildren(); Widgets.Reset(); FallbackSource = Source;
					TSharedPtr<SNativeTableText> Fallback;
					Grid->AddSlot(0, 0)[SAssignNew(Fallback, SNativeTableText).Tag("NativeChat.TableFallback")
						.AllowContextMenu(bAllowContextMenu)
						.Text(FText::FromString(Source)).IsReadOnly(true).AutoWrapText(false).Font(FNativeChatStyle::MonospaceFont(CodeSize))];
					Fallback->OnSelectionInteraction = OnSelectionInteraction;
					Fallback->JoinSelectionGroup(SelectionGroup, Row);
					bDisplayedChanged = true;
				}
				Revision = Row->TextRevision; bDeferred = false; bShowingFallback = true;
				if (bDisplayedChanged) OnDisplayedGeometryChanged.ExecuteIfBound();
				return;
			}
			if (bShowingFallback) { Grid->ClearChildren(); FallbackSource.Reset(); bShowingFallback = false; bDisplayedChanged = true; }
			Data = MoveTemp(Next); Revision = Row->TextRevision;
		}
		bDeferred = false;
		const auto& Style = FNativeChatStyle::Get();
		TSet<int32> Retained;
		for (int32 Y = 0; Y < Data.Cells.Num(); ++Y) for (int32 X = 0; X < Data.Cells[Y].Num(); ++X)
		{
			const int32 Key = Y * MaxRichTableColumns + X;
			Retained.Add(Key);
			FCellWidget* Cell = Widgets.FindByPredicate([Key](const FCellWidget& Existing) { return Existing.Key == Key; });
			if (!Cell)
			{
				Cell = &Widgets.AddDefaulted_GetRef(); Cell->Key = Key;
				Cell->Source = Data.Cells[Y][X]; Cell->Width = Data.Widths[X] - FNativeChatStyle::TableCellInset * 2;
				SAssignNew(Cell->Text, SNativeTableText).Tag("NativeChat.TableCell")
					.AllowContextMenu(bAllowContextMenu)
					.Text(FText::FromString(Cell->Source)).IsReadOnly(true)
					.Font(FNativeChatStyle::ReadingFont(ReadingSize, Y == 0))
					.Marshaller(MakeShared<FNativeMarkdownMarshaller>(false, ReadingSize, CodeSize))
					// UE computes AutoWrapText from the previous paint's size. An
					// explicit width makes the first prepass and every paint agree.
					.AutoWrapText(false).WrapTextAt(Cell->Width);
				Cell->Text->OnSelectionInteraction = OnSelectionInteraction;
				Cell->Text->JoinSelectionGroup(SelectionGroup, Row, Key);
				SAssignNew(Cell->Box, SBox).WidthOverride(Cell->Width)[Cell->Text.ToSharedRef()];
				SAssignNew(Cell->Container, SBorder).BorderImage(Y == 0 ? &Style.UserMessage : &Style.Panel)
					.Padding(FMargin(FNativeChatStyle::TableCellInset, 4))[Cell->Box.ToSharedRef()];
				Grid->AddSlot(X, Y).Padding(0, 0, 1, 1)[Cell->Container.ToSharedRef()];
				bDisplayedChanged = true;
			}
			else
			{
				if (Cell->Source != Data.Cells[Y][X])
				{
					if (IsSelected(*Cell)) bDeferred = true;
					else { Cell->Source = Data.Cells[Y][X]; Cell->Text->SetText(FText::FromString(Cell->Source)); bDisplayedChanged = true; }
				}
				const float Width = Data.Widths[X] - FNativeChatStyle::TableCellInset * 2;
				if (!FMath::IsNearlyEqual(Cell->Width, Width))
				{
					Cell->Width = Width; Cell->Box->SetWidthOverride(FOptionalSize(Width)); Cell->Text->SetWrapTextAt(Width);
					bDisplayedChanged = true;
				}
			}
		}
		for (int32 Index = Widgets.Num() - 1; Index >= 0; --Index)
		{
			if (Retained.Contains(Widgets[Index].Key)) continue;
			if (IsSelected(Widgets[Index])) { bDeferred = true; continue; }
			Grid->RemoveSlot(Widgets[Index].Container.ToSharedRef()); Widgets.RemoveAt(Index);
			bDisplayedChanged = true;
		}
		// Multiple changed cells share one owner invalidation. A wholly selected,
		// deferred update (or repeated no-op refresh) produces no layout request.
		if (bDisplayedChanged) OnDisplayedGeometryChanged.ExecuteIfBound();
	}
};

TSharedRef<SWidget> MakeMarkdownTable(const FTranscriptBlockPtr& Row, FSimpleDelegate OnSelectionInteraction, int32 ReadingSize, int32 CodeSize, bool bAllowContextMenu, FSimpleDelegate OnDisplayedGeometryChanged, TSharedPtr<FNativeTextSelectionGroup> SelectionGroup) { return SNew(SNativeMarkdownTable).Row(Row).OnSelectionInteraction(OnSelectionInteraction).OnDisplayedGeometryChanged(OnDisplayedGeometryChanged).ReadingSize(ReadingSize).CodeSize(CodeSize).AllowContextMenu(bAllowContextMenu).SelectionGroup(SelectionGroup); }
#if WITH_DEV_AUTOMATION_TESTS
void RefreshMarkdownTableForTest(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeMarkdownTable>(Widget)->RefreshForTest(); }
#endif

TSharedRef<SWidget> MakeNativeImageMenu(const FTranscriptBlockPtr& Row, FOnNativeToolImage OpenImage, bool bAllowExternalActions, FName Tag)
{
	const auto& Style = FNativeChatStyle::Get();
	return SNew(SComboButton).Tag(Tag).ComboButtonStyle(&Style.ComboButton).ContentPadding(FMargin(4, 2))
			.Visibility_Lambda([Row] { return Row->Presentation->ImageCount > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
			.IsEnabled(bAllowExternalActions && OpenImage.IsBound()).ToolTipText(LOCTEXT("PreviewRecordedImageDataLocallya48d5d", "Preview recorded image data locally"))
			.OnGetMenuContent_Lambda([Row, OpenImage]
			{
				FMenuBuilder Menu(true, nullptr);
				const int32 Count = FMath::Clamp(Row->Presentation->ImageCount, 0, 16);
				for (int32 Index = 0; Index < Count; ++Index)
					Menu.AddMenuEntry(FText::Format(LOCTEXT("ViewImage", "View image {Index}"), FFormatNamedArguments{{TEXT("Index"), Index + 1}}), LOCTEXT("PngJpegUpTo4MibCompressedAnd4Megapixels0c9b87", "PNG/JPEG; up to 4 MiB compressed and 4 megapixels"), FSlateIcon(),
						FUIAction(FExecuteAction::CreateLambda([Row, OpenImage, Index] { OpenImage.ExecuteIfBound(Row->Id.MessageId, Row->Presentation->ImagePartIndex, Index); })));
				if (Row->Presentation->ImageCount > 16) Menu.AddWidget(SNew(STextBlock).Text(LOCTEXT("PreviewMenuIsLimitedToTheFirst16Images9f66cf", "Preview menu is limited to the first 16 images.")).Font(FNativeChatStyle::Get().LabelFont), FText(), true);
				return Menu.MakeWidget();
			})
			.ButtonContent()[SNew(STextBlock).Text_Lambda([Row] { return FText::Format(LOCTEXT("ImageCount", "Images ({Count})"), FFormatNamedArguments{{TEXT("Count"), Row->Presentation->ImageCount}}); }).Font(Style.LabelFont)];
}

namespace
{
// Faint text: the foreground at half strength.
FSlateColor FaintColor()
{
	return FSlateColor(USlateThemeManager::Get().GetColor(EStyleColor::Foreground) * FLinearColor(1.f, 1.f, 1.f, 0.5f));
}
int32 LiveSeconds(const FTranscriptRowPresentation& View)
{
	return FMath::Max(0, static_cast<int32>((FDateTime::Now() - View.LiveStarted).GetTotalSeconds()));
}
}

TSharedRef<SWidget> MakeActivityRow(const FTranscriptBlockPtr& Row, FOnClicked Toggle, int32 CodeSize, FOnNativeToolImage OpenImage, bool bAllowExternalActions, TSharedPtr<SWidget> ToolActions, FOnClicked OpenDetails)
{
	const auto& Style = FNativeChatStyle::Get();
	const bool Tool = Row->Presentation->Kind == ETranscriptRowKind::Tool;
	const bool Activity = Row->Presentation->Kind == ETranscriptRowKind::Activity;
	auto Line = SNew(SHorizontalBox);
	// A receipt with nothing folded under it has nothing to open: a finished
	// one is a plain line, a running one is just the live verb.
	Line->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
	[SNew(SImage).DesiredSizeOverride(FVector2D(12, 12))
		.Visibility_Lambda([Row, Activity] { return !Activity || Row->Presentation->StepCount > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
		.Image_Lambda([Row] { return FAppStyle::GetBrush(Row->Presentation->bExpanded ? "Icons.ChevronDown" : "Icons.ChevronRight"); })
		.ColorAndOpacity_Lambda([Row] { return Row->Presentation->bRunning ? FStyleColors::Primary : FSlateColor::UseSubduedForeground(); })];
	auto Title = SNew(STextBlock).Text_Lambda([Row] { return Row->Presentation->Title; })
		.Font(Tool ? Style.StrongFont : Style.BodyFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
		.ColorAndOpacity_Lambda([Row, Activity]
		{
			const auto& View = *Row->Presentation;
			if (View.bFailed) return FSlateColor(FStyleColors::Error);
			if (Activity && !View.bRunning && View.StepCount == 0) return FaintColor();
			return FSlateColor::UseSubduedForeground();
		});
	if (Tool) Line->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)[Title];
	else Line->AddSlot().FillWidth(1).VAlign(VAlign_Center).Padding(0, 0, 6, 0)[Title];
	auto Header = SNew(SHorizontalBox);
	const TWeakPtr<SWidget> PreviewParent = Header;
	auto Disclosure = SNew(SButton).Tag(Row->Presentation->Kind == ETranscriptRowKind::Activity ? "NativeChat.Activity" : Tool ? "NativeChat.Tool" : "NativeChat.Thought")
		.ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(4, 0)).OnClicked(Toggle)
		.IsEnabled_Lambda([Row, Activity] { return !Activity || Row->Presentation->StepCount > 0; })
		.ToolTipText_Lambda([Row] { const FText Detail = FText::Format(LOCTEXT("ToggleDetails", "{Title} - expand or collapse details"), FFormatNamedArguments{{TEXT("Title"), Row->Presentation->Title}});
			return Row->Presentation->ParentToolId.IsEmpty() ? Detail : FText::Format(LOCTEXT("ChildDetails", "{Detail}\nChild of tool {Parent}"), FFormatNamedArguments{{TEXT("Detail"), Detail}, {TEXT("Parent"), FText::FromString(Row->Presentation->ParentToolId)}}); })[Line];
	if (Tool) Header->AddSlot().AutoWidth().VAlign(VAlign_Center)[Disclosure];
	else Header->AddSlot().FillWidth(1).VAlign(VAlign_Center)[Disclosure];
	auto Label = SNew(SBorder).BorderImage(Tool ? &Style.Chip : FAppStyle::GetBrush("NoBorder"))
		.Padding(Tool ? FMargin(6, 2) : FMargin(0))
		[SNew(STextBlock).Text_Lambda([Row] { return Row->Presentation->Label; }).Font(Style.LabelFont)
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis).ColorAndOpacity(FSlateColor::UseSubduedForeground())];
	if (Tool) Header->AddSlot().FillWidth(1).VAlign(VAlign_Center)
		[SNew(SButton).Tag("NativeChat.ToolFile").ButtonStyle(&Style.QuietButton).ContentPadding(0).HAlign(HAlign_Fill)
			.ToolTipText_Lambda([Row] { return Row->Presentation->FilePath.IsEmpty() ? FText::Format(LOCTEXT("RecordedDetails", "{Label}\nExpand or collapse recorded tool details"), FFormatNamedArguments{{TEXT("Label"), Row->Presentation->Label}}) : FText::Format(LOCTEXT("LocalFilePreview", "Preview current local file (read-only, up to 128 KiB): {Path}"), FFormatNamedArguments{{TEXT("Path"), FText::FromString(Row->Presentation->FilePath)}}); })
			.OnClicked_Lambda([Row, Toggle, PreviewParent, bAllowExternalActions] { if (!bAllowExternalActions || Row->Presentation->FilePath.IsEmpty()) return Toggle.IsBound() ? Toggle.Execute() : FReply::Handled(); OpenNativeFilePreview(Row->Presentation->FilePath, PreviewParent.Pin()); return FReply::Handled(); })[Label]];
	else Header->AddSlot().AutoWidth().VAlign(VAlign_Center)
		[SNew(SButton).ButtonStyle(&Style.QuietButton).ContentPadding(0).OnClicked(Toggle)
			.Visibility_Lambda([Row] { return Row->Presentation->Label.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })[Label]];
	FNativeDesignAction DetailsAction;
	DetailsAction.Label = LOCTEXT("Detailsdc3dec", "Details"); DetailsAction.Tag = TEXT("NativeChat.ToolDetail");
	DetailsAction.Icon = ENativeDesignIcon::Info; DetailsAction.Emphasis = ENativeDesignEmphasis::Secondary;
	DetailsAction.IsEnabled = TAttribute<bool>::CreateLambda([Row, bAllowExternalActions]
		{ return bAllowExternalActions && (Row->Presentation->ToolInput.IsValid() || Row->Presentation->ToolOutput.IsValid()); });
	DetailsAction.OnClicked = FOnClicked::CreateLambda([Row, PreviewParent, OpenDetails, bAllowExternalActions] { if (!bAllowExternalActions) return FReply::Handled(); if (OpenDetails.IsBound()) return OpenDetails.Execute(); OpenNativeToolDetail(Row->Presentation->ToolInput, Row->Presentation->ToolOutput, Row->Presentation->ChildToolCount, PreviewParent.Pin()); return FReply::Handled(); });
	const auto DetailsButton = MakeNativeDesignAction(MoveTemp(DetailsAction));
	DetailsButton->SetVisibility(Tool ? EVisibility::Visible : EVisibility::Collapsed);
	DetailsButton->SetToolTipText(TAttribute<FText>::CreateLambda([Row]
	{
		return (Row->Presentation->ToolInput || Row->Presentation->ToolOutput
			? FText::Format(LOCTEXT("InspectToolChildren", "Inspect recorded input/output (child tools: {Count}); no local files are read"), FFormatNamedArguments{{TEXT("Count"), Row->Presentation->ChildToolCount}}) : LOCTEXT("ThisMessageExceedsTheDetailPreviewBudgetExpandThisToolToba70f8", "This message exceeds the detail-preview budget. Expand this tool to read its recorded input/output."));
	}));
	Header->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0)[MakeNativeImageMenu(Row, OpenImage, bAllowExternalActions, "NativeChat.ToolImages")];
	Header->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 0, 0)
	[SNew(STextBlock).Font(Style.LabelFont).ColorAndOpacity_Lambda([Row] { return Row->Presentation->bFailed ? FSlateColor(FStyleColors::Error) : FSlateColor(FStyleColors::Warning); })
		.Visibility_Lambda([Row] { return Row->Presentation->State.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
		.Text_Lambda([Row] { return Row->Presentation->State; })];
	Header->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 0, 0)
	[SNew(SBox).MinDesiredWidth(30).HAlign(HAlign_Right)
		.Visibility_Lambda([Row] { return Row->Presentation->bRunning ? EVisibility::Visible : EVisibility::Collapsed; })
	[SNew(STextBlock).Font(FNativeChatStyle::MonospaceFont(8)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
		.Text_Lambda([Row]
		{
			return Row->Presentation->bRunning ? FormatTranscriptElapsed(static_cast<int32>((FDateTime::Now() - Row->Presentation->Started).GetTotalSeconds())) : FText();
		})]];
	auto Content = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[SNew(SBox).MinDesiredHeight(Tool ? FNativeChatStyle::ActivityHeight : 20.0f)[Header]]
		+ SVerticalBox::Slot().AutoHeight().Padding(24, 0, 4, 0)
		[SNew(STextBlock).Text_Lambda([Row] { return Row->Presentation->Preview; }).Font(FNativeChatStyle::MonospaceFont(CodeSize))
			.ToolTipText_Lambda([Row] { return Row->Presentation->Preview; })
			.ColorAndOpacity(FSlateColor::UseSubduedForeground()).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			.Visibility_Lambda([Row] { return Row->Presentation->Preview.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })];
	if (Activity)
	{
		// The collapsed running body: older rows are closed
		// over with a count, the newest groups read verb-then-detail, an interim
		// message previews about three lines, and the newest tool's clock rides
		// underneath. Fixed slots update in place, so the row never regenerates.
		Content->AddSlot().AutoHeight().Padding(24, 0, 4, 0)
		[SNew(STextBlock).Font(Style.BodyFont).ColorAndOpacity_Lambda([] { return FaintColor(); })
			.Text_Lambda([Row] { return FText::Format(LOCTEXT("EarlierRows", "{Count} earlier"), FFormatNamedArguments{{TEXT("Count"), Row->Presentation->SkippedActivityRows}}); })
			.Visibility_Lambda([Row] { return Row->Presentation->SkippedActivityRows > 0 ? EVisibility::Visible : EVisibility::Collapsed; })];
		for (int32 Slot = 0; Slot < TranscriptLiveActivityRows; ++Slot)
		{
			auto RowAt = [Row, Slot]() -> const FTranscriptActivityRow*
			{
				const auto& Rows = Row->Presentation->ActivityRows;
				return Rows.IsValidIndex(Slot) ? &Rows[Slot] : nullptr;
			};
			Content->AddSlot().AutoHeight().Padding(24, 1, 4, 1)
			[SNew(SBox).MinDesiredHeight(20.0f).Clipping(EWidgetClipping::ClipToBounds)
				.Visibility_Lambda([RowAt] { const auto* Live = RowAt(); return Live && !Live->bMessage ? EVisibility::Visible : EVisibility::Collapsed; })
				[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
					[SNew(STextBlock).Font(Style.BodyFont).ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Text_Lambda([RowAt] { const auto* Live = RowAt(); return Live ? Live->Verb : FText(); })]
					+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
					[SNew(STextBlock).Font(Style.BodyFont).ColorAndOpacity_Lambda([] { return FaintColor(); }).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.Text_Lambda([RowAt] { const auto* Live = RowAt(); return Live ? Live->Detail : FText(); })]]];
			Content->AddSlot().AutoHeight().Padding(24, 1, 4, 1)
			[SNew(SBox).MaxDesiredHeight(66.0f).Clipping(EWidgetClipping::ClipToBounds)
				.Visibility_Lambda([RowAt] { const auto* Live = RowAt(); return Live && Live->bMessage ? EVisibility::Visible : EVisibility::Collapsed; })
				[SNew(STextBlock).Font(Style.BodyFont).ColorAndOpacity(FSlateColor::UseSubduedForeground()).AutoWrapText(true)
					.Text_Lambda([RowAt] { const auto* Live = RowAt(); return Live ? Live->Detail : FText(); })]];
		}
		Content->AddSlot().AutoHeight().Padding(24, 1, 4, 0)
		[SNew(STextBlock).Font(FNativeChatStyle::MonospaceFont(8)).ColorAndOpacity_Lambda([] { return FaintColor(); }).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			.Visibility_Lambda([Row]
			{
				const auto& View = *Row->Presentation;
				// A quick call needs no clock; one still running after a few
				// seconds is exactly when the reader starts doubting it.
				return View.bRunning && View.bLiveTool && (!View.LiveLine.IsEmpty() || LiveSeconds(View) >= 4) ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.Text_Lambda([Row]
			{
				const auto& View = *Row->Presentation;
				FFormatNamedArguments Arguments; Arguments.Add(TEXT("Elapsed"), FormatTranscriptElapsed(LiveSeconds(View))); Arguments.Add(TEXT("Line"), View.LiveLine);
				return View.LiveLine.IsEmpty() ? FText::Format(LOCTEXT("StillRunning", "still running · {Elapsed}"), Arguments)
					: FText::Format(LOCTEXT("LiveOutputLine", "{Line} · {Elapsed}"), Arguments);
			})];
	}
	// Shared trailing actions keep long tool identities and requested-stop copy
	// from competing for the narrow transcript header's available width.
	if (Tool) Content->AddSlot().AutoHeight().HAlign(HAlign_Right).Padding(0, 4, 4, 0)
		[MakeNativeDesignActionGroup(DetailsButton, ToolActions ? ToolActions.ToSharedRef() : SNullWidget::NullWidget, SNullWidget::NullWidget)];
	// Only visible live activity owns this low-frequency clock. Idle conversations
	// and virtualized-away tool rows have no polling timer.
	return SNew(SNativeActivityClock).Row(Row)[Content];
}

TSharedRef<SWidget> MakeAnswerFooter(const FTranscriptBlockPtr& Row, FOnClicked Copy)
{
	const auto& Style = FNativeChatStyle::Get();
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[SNew(SButton).ButtonStyle(&Style.QuietButton).ContentPadding(4).ToolTipText(LOCTEXT("CopyAnswer054587", "Copy answer")).OnClicked(Copy)
			[SNew(SImage).Image(FNativeChatStyle::CopyIcon()).DesiredSizeOverride(FVector2D(12, 12)).ColorAndOpacity(FSlateColor::UseSubduedForeground())]]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0)
		[SNew(STextBlock).Text(FText::AsTime(Row->Presentation->Started, EDateTimeStyle::Short, FText::GetInvariantTimeZone())).Font(Style.LabelFont).ColorAndOpacity(FSlateColor::UseSubduedForeground())];
}
}

#undef LOCTEXT_NAMESPACE
