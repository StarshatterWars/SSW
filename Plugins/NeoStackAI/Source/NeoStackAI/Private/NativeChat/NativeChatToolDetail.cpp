// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatToolDetail.h"
#include "NativeChat/NativeChatToolNavigation.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatJson.h"
#include "NativeChat/NativeChatPreviewWindow.h"
#include "NativeChat/NativeSettingsWake.h"
#include "NativeChat/NativeChatStyle.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Internationalization/BreakIterator.h"
#include "Internationalization/IBreakIterator.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatToolDetail"

namespace NeoStackNativeChat
{
TSharedPtr<const FNativeToolDetailRecord> MakeNativeToolRecord(const FTranscriptDocument::FPart& Part, FNativeToolRecordBudget& Budget)
{
	if (Budget.Records <= 0 || (Part.Type != EACPContentBlockType::ToolCall && Part.Type != EACPContentBlockType::ToolResult)) return {};
	if (Budget.Blocks <= 0 && !Part.Source.IsEmpty()) return {};
	auto Record = MakeShared<FNativeToolDetailRecord>();
	Record->Name = Part.ToolName.Left(512); Record->Kind = Part.ToolKind.Left(64);
	Record->Id = Part.ToolId.Left(512); Record->ParentId = Part.ParentToolId.Left(512);
	Record->Status = Part.ToolStatus.Left(64); Record->bSuccess = Part.bSuccess;
	Record->bMetadataTruncated = Part.ToolName.Len() > 512 || Part.ToolKind.Len() > 64 || Part.ToolId.Len() > 512 || Part.ParentToolId.Len() > 512;
	Record->PrefixCharacters = Part.Prefix.Len(); Record->SourceCharacters = Part.Source.Len();
	const int64 End = int64(Record->PrefixCharacters) + Record->SourceCharacters;
	// Source begins after the presentation envelope. Skip that prefix without
	// scanning an arbitrarily large ToolName or copying any source characters.
	int32 First = 0, Last = Part.Blocks.Num();
	while (First < Last)
	{
		const int32 Middle = First + (Last - First) / 2;
		const auto& Block = Part.Blocks[Middle];
		if (int64(Block->Id.SourceOffset) + Block->NumCharacters() <= Record->PrefixCharacters) First = Middle + 1;
		else Last = Middle;
	}
	for (int32 Index = First; Index < Part.Blocks.Num(); ++Index)
	{
		const auto& Block = Part.Blocks[Index];
		if (Block->Id.SourceOffset >= End) break;
		if (int64(Block->Id.SourceOffset) + Block->NumCharacters() <= Record->PrefixCharacters) continue;
		if (Record->Blocks.Num() == NativeToolRecordBlockLimit || Budget.Blocks == 0) break;
		Record->Blocks.Add(Block); --Budget.Blocks;
	}
	--Budget.Records;
	return Record;
}

FNativeToolDetailSnapshot SnapshotNativeToolDetail(const TSharedPtr<const FNativeToolDetailRecord>& Input,
	const TSharedPtr<const FNativeToolDetailRecord>& Output, int32 ChildCount)
{
	check(IsInGameThread());
	FNativeToolDetailSnapshot Snapshot;
	const auto Record = Input ? Input : Output;
	if (Record) { Snapshot.Name = Record->Name; Snapshot.Kind = Record->Kind; Snapshot.Id = Record->Id; Snapshot.ParentId = Record->ParentId; Snapshot.bMetadataTruncated = Record->bMetadataTruncated; }
	Snapshot.ChildCount = ChildCount; Snapshot.bInputPresent = Input.IsValid(); Snapshot.bOutputPresent = Output.IsValid();
	const FString Status = Output && !Output->Status.IsEmpty() ? Output->Status : Input ? Input->Status : FString();
	Snapshot.bFailed = Status == TEXT("failed") || (Output && !Output->bSuccess);
	auto Copy = [](const TSharedPtr<const FNativeToolDetailRecord>& From, FString& To, bool& Truncated)
	{
		if (!From) return;
		const int64 SourceEnd = int64(From->PrefixCharacters) + From->SourceCharacters;
		for (const auto& Block : From->Blocks)
		{
			const int32 Begin = FMath::Max(0, From->PrefixCharacters - Block->Id.SourceOffset);
			const int32 End = static_cast<int32>(FMath::Clamp<int64>(SourceEnd - Block->Id.SourceOffset, 0, Block->NumCharacters()));
			if (End > Begin) To.Append(Block->CopyBlockText().Mid(Begin, End - Begin));
		}
		Truncated = To.Len() < From->SourceCharacters;
		if (Truncated && !To.IsEmpty() && uint32(To[To.Len() - 1]) >= 0xd800 && uint32(To[To.Len() - 1]) <= 0xdbff) To.LeftChopInline(1);
	};
	Copy(Input, Snapshot.Input, Snapshot.bInputTruncated); Copy(Output, Snapshot.Output, Snapshot.bOutputTruncated);
	return Snapshot;
}

namespace
{
void AddText(TArray<TSharedPtr<FNativeToolDetailLine>>& Lines, const FString& Text, ENativeToolDetailTone Tone, const FBackgroundJobCancellation& Cancel)
{
	const auto Boundaries = FBreakIterator::CreateCharacterBoundaryIterator(); Boundaries->SetStringRef(Text);
	for (int32 Offset = 0; Offset < Text.Len();)
	{
		if (Cancel.IsCancelled()) break;
		int32 End = FMath::Min(Offset + TranscriptBlockCharacters, Text.Len());
		if (End < Text.Len())
		{
			const int32 Candidate = Boundaries->MoveToCandidateBefore(End + 1);
			if (Candidate > Offset && Candidate <= End) End = Candidate;
			for (int32 Index = End - 1; Index >= Offset + TranscriptBlockCharacters / 2; --Index)
				if (Text[Index] == TEXT('\n')) { End = Index + 1; break; }
			if (uint32(Text[End - 1]) >= 0xd800 && uint32(Text[End - 1]) <= 0xdbff) --End;
		}
		auto Line = MakeShared<FNativeToolDetailLine>(); Line->Text = Text.Mid(Offset, End - Offset); Line->Tone = Tone;
		Lines.Add(MoveTemp(Line)); Offset = End;
	}
	Boundaries->ClearString();
}
void AddText(TArray<TSharedPtr<FNativeToolDetailLine>>& Lines, const FText& Text, ENativeToolDetailTone Tone, const FBackgroundJobCancellation& Cancel)
{
	if (Cancel.IsCancelled()) return;
	auto Line = MakeShared<FNativeToolDetailLine>(); Line->Text = Text.ToString(); Line->DisplayText = Text; Line->Tone = Tone; Lines.Add(MoveTemp(Line));
}
void AddHeading(TArray<TSharedPtr<FNativeToolDetailLine>>& Lines, FText Text)
{
	auto Line = MakeShared<FNativeToolDetailLine>(); Line->Text = Text.ToString(); Line->DisplayText = MoveTemp(Text); Line->Tone = ENativeToolDetailTone::Heading; Lines.Add(MoveTemp(Line));
}
}

FNativeToolDetailPrepared PrepareNativeToolDetail(FNativeToolDetailSnapshot Snapshot, const FBackgroundJobCancellation& Cancel)
{
	FNativeToolDetailPrepared Result;
	if (Cancel.IsCancelled()) return Result;
	auto Bound = [](FString& Text, bool& Truncated)
	{
		constexpr int32 Limit = NativeToolRecordBlockLimit * TranscriptBlockCharacters;
		if (Text.Len() <= Limit) return;
		Text.LeftInline(Limit); Truncated = true;
		if (!Text.IsEmpty() && uint32(Text[Text.Len() - 1]) >= 0xd800 && uint32(Text[Text.Len() - 1]) <= 0xdbff) Text.LeftChopInline(1);
	};
	Bound(Snapshot.Input, Snapshot.bInputTruncated); Bound(Snapshot.Output, Snapshot.bOutputTruncated);
	Result.bFailed = Snapshot.bFailed;
	FText Title = Snapshot.Name.IsEmpty() ? LOCTEXT("RecordedDetails", "Recorded tool details") : FText::FromString(Snapshot.Name);
	if (!Snapshot.Id.IsEmpty()) Title = FText::Format(LOCTEXT("ToolIdentity", "{Name} · {Id}"), FFormatNamedArguments{{TEXT("Name"), Title}, {TEXT("Id"), FText::FromString(Snapshot.Id)}});
	FFormatOrderedArguments Summary{Title};
	if (!Snapshot.ParentId.IsEmpty()) Summary.Add(FText::Format(LOCTEXT("ParentTool", "Child of tool {Id}"), FFormatNamedArguments{{TEXT("Id"), FText::FromString(Snapshot.ParentId)}}));
	if (Snapshot.ChildCount > 0) Summary.Add(FText::Format(LOCTEXT("ChildCount", "Child tools recorded in this message: {Count}"), FFormatNamedArguments{{TEXT("Count"), Snapshot.ChildCount}}));
	Result.Summary = FText::Join(FText::AsCultureInvariant(TEXT("\n")), Summary);
	FFormatOrderedArguments Notices{Snapshot.bFailed ? LOCTEXT("ReportedFailure", "Tool reported failure; changes may not be applied.") : LOCTEXT("RecordedIO", "Recorded input and output.")};
	if (Snapshot.bInputTruncated || Snapshot.bOutputTruncated) Notices.Add(LOCTEXT("Truncated", "Preview truncated. Expand this tool in chat for more."));
	if (Snapshot.bMetadataTruncated) Notices.Add(LOCTEXT("ShortenedIds", "Long IDs shortened."));
	if (!Snapshot.bInputPresent) Notices.Add(LOCTEXT("InputUnavailable", "Input unavailable."));
	if (!Snapshot.bOutputPresent) Notices.Add(LOCTEXT("NoOutput", "No output recorded."));
	Result.Notice = FText::Join(FText::AsCultureInvariant(TEXT("\n")), Notices);
	Result.Input = MoveTemp(Snapshot.Input); Result.Output = MoveTemp(Snapshot.Output);
	AddText(Result.InputLines, Result.Input, ENativeToolDetailTone::Text, Cancel);
	AddText(Result.OutputLines, Result.Output, ENativeToolDetailTone::Text, Cancel);
	TSharedPtr<FJsonObject> Arguments;
	if (Snapshot.Kind == TEXT("edit") && !Snapshot.bInputTruncated && IsNativeJsonArgumentSafe(Result.Input, NativeToolRecordBlockLimit * TranscriptBlockCharacters)
		&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Result.Input), Arguments) && Arguments)
	{
		FString Before, After;
		if (Arguments->TryGetStringField(TEXT("old_string"), Before) && Arguments->TryGetStringField(TEXT("new_string"), After))
		{
			// These are requested replacement fragments, not complete files and
			// not proof that an edit succeeded. No line numbers/context are invented.
			Result.bHasStructuredEdit = true;
			AddHeading(Result.Overview, LOCTEXT("Before", "Before"));
			if (Before.IsEmpty()) AddText(Result.Overview, LOCTEXT("EmptyFragment", "(empty fragment)"), ENativeToolDetailTone::Removed, Cancel);
			else AddText(Result.Overview, Before, ENativeToolDetailTone::Removed, Cancel);
			AddHeading(Result.Overview, LOCTEXT("RequestedChange", "Requested change"));
			if (After.IsEmpty()) AddText(Result.Overview, LOCTEXT("EmptyFragment", "(empty fragment)"), ENativeToolDetailTone::Added, Cancel);
			else AddText(Result.Overview, After, ENativeToolDetailTone::Added, Cancel);
		}
	}
	if (!Result.bHasStructuredEdit)
	{
		AddHeading(Result.Overview, Snapshot.Kind == TEXT("read") ? LOCTEXT("ReadOutput", "Recorded read output") : LOCTEXT("Output", "Recorded output"));
		if (Result.Output.IsEmpty()) AddText(Result.Overview, Snapshot.bOutputPresent ? LOCTEXT("EmptyOutput", "The recorded output is empty.") : LOCTEXT("UnavailableOutput", "No output is available in this preview. Expand the tool in the transcript to inspect its recorded text."), ENativeToolDetailTone::Notice, Cancel);
		else Result.Overview.Append(Result.OutputLines);
	}
	return Result;
}

namespace
{
class SNativeToolDetail;
TArray<TWeakPtr<SWindow>> DetailWindows;
TArray<TWeakPtr<SNativeToolDetail>> DetailPanels;
class SNativeToolDetailText : public SMultiLineEditableText
{
public:
	virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override { return FReply::Unhandled(); }
};
class SNativeToolDetail : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeToolDetail) {} SLATE_ARGUMENT(FNativeToolDetailSnapshot, Snapshot)
		SLATE_ARGUMENT(TSharedPtr<FNativeToolNavigationContext>, Navigation) SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		Snapshot = Args._Snapshot;
		Navigation = Args._Navigation;
		const auto& Style = FNativeChatStyle::Get();
		const TWeakPtr<SNativeToolDetail> WeakPanel = SharedThis(this);
		auto Toolbar = SNew(SHorizontalBox);
		for (int32 Index = 0; Index < (Navigation ? 4 : 3); ++Index)
		{
			const FString Label = Index == 0 ? TEXT("Overview") : Index == 1 ? TEXT("Input") : Index == 2 ? TEXT("Output") : TEXT("Children");
			const FText DisplayLabel = Index == 0 ? LOCTEXT("OverviewTab", "Overview") : Index == 1 ? LOCTEXT("InputTab", "Input") : Index == 2 ? LOCTEXT("OutputTab", "Output") : LOCTEXT("ChildrenTab", "Children");
			const auto Tab = SNew(SButton).Tag(FName(*(TEXT("NativeChat.ToolDetail.") + Label))).ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(6, 3))
				.IsEnabled_Lambda([WeakPanel] { const auto Panel = WeakPanel.Pin(); return Panel && Panel->bReady; })
				.OnClicked_Lambda([WeakPanel, Index] { if (auto Panel = WeakPanel.Pin()) Panel->SetMode(Index); return FReply::Handled(); })
				[SNew(STextBlock).Text(DisplayLabel).Font(Style.LabelFont)
					.ColorAndOpacity_Lambda([WeakPanel, Index] { const auto Panel = WeakPanel.Pin(); return Panel && Panel->Mode == Index ? FSlateColor(FStyleColors::Primary) : FSlateColor::UseForeground(); })];
			Toolbar->AddSlot().AutoWidth().Padding(0, 0, 4, 0)[Tab];
			if (Index == 0) OverviewAction = Tab;
		}
		const auto CopyButton = SNew(SButton).Tag("NativeChat.ToolDetail.Copy").ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(6, 3))
			.IsEnabled_Lambda([WeakPanel] { const auto Panel = WeakPanel.Pin(); return Panel && !Panel->bClosed && Panel->bReady && (Panel->Mode == 1 || Panel->Mode == 2); })
			.ToolTipText(LOCTEXT("CopyTheExactRecordedPreviewIncludingOriginalLineBreaksATruncated5de9e1", "Copy the exact recorded preview, including original line breaks. A truncated preview copies only its displayed prefix."))
			.OnClicked_Lambda([WeakPanel] { if (auto Panel = WeakPanel.Pin()) if (!Panel->bClosed && Panel->bReady && (Panel->Mode == 1 || Panel->Mode == 2)) FPlatformApplicationMisc::ClipboardCopy(Panel->Mode == 1 ? *Panel->Prepared.Input : *Panel->Prepared.Output); return FReply::Handled(); })
			[SNew(STextBlock).Text(LOCTEXT("CopyPreviewbb3b8a", "Copy preview")).Font(Style.LabelFont)];
		TSharedRef<SWidget> ExtraCopy = SNullWidget::NullWidget;
		if (Navigation) ExtraCopy = SNew(SBox).HAlign(HAlign_Right)[CopyButton];
		else { Toolbar->AddSlot().FillWidth(1)[SNew(SSpacer)]; Toolbar->AddSlot().AutoWidth()[CopyButton]; }
		ChildSlot[SNew(SBorder).BorderImage(&Style.Panel).Padding(10)
			[SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Tag("NativeChat.ToolDetailSummary").Font(Style.StrongFont)
					.Text_Lambda([this] { return Prepared.Summary; }).AutoWrapText(false).WrapTextAt_Lambda([this] { return TextWidth; })]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[SNew(STextBlock).Tag("NativeChat.ToolDetailNotice").Font(Style.LabelFont)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.ToolTipText(LOCTEXT("RecordedWhenThisPreviewOpenedBeforeAndRequestedChangeShowReplaceb762bb", "Recorded when this preview opened. Before and Requested change show replacement fragments, not complete files or proof that an edit succeeded."))
					.Text_Lambda([this] { return Status; }).AutoWrapText(false).WrapTextAt_Lambda([this] { return TextWidth; })]
				+ SVerticalBox::Slot().AutoHeight()[BuildBackAction()]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[Toolbar]
				+ SVerticalBox::Slot().AutoHeight()[ExtraCopy]
				+ SVerticalBox::Slot().FillHeight(1)[SAssignNew(ContentSwitcher, SWidgetSwitcher)
				+ SWidgetSwitcher::Slot()[SAssignNew(List, SListView<TSharedPtr<FNativeToolDetailLine>>).Tag("NativeChat.ToolDetailList")
					.ListViewStyle(&Style.TranscriptList).ListItemsSource(&Lines).SelectionMode(ESelectionMode::None)
					.OnGenerateRow_Lambda([WeakPanel](TSharedPtr<FNativeToolDetailLine> Line, const TSharedRef<STableViewBase>& Owner)
					{
						const bool Heading = Line->Tone == ENativeToolDetailTone::Heading;
						const FSlateColor Color = Line->Tone == ENativeToolDetailTone::Added ? FSlateColor(FStyleColors::AccentGreen)
							: Line->Tone == ENativeToolDetailTone::Removed ? FSlateColor(FStyleColors::Error)
							: Line->Tone == ENativeToolDetailTone::Notice ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground();
						FString Display = Line->Text;
						FTextBlockStyle TextStyle = FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText");
						TextStyle.SetColorAndOpacity(Color);
						// A following virtual row supplies the chunk's final line break.
						if (Display.EndsWith(TEXT("\n"))) { Display.LeftChopInline(1); if (Display.EndsWith(TEXT("\r"))) Display.LeftChopInline(1); }
						return SNew(STableRow<TSharedPtr<FNativeToolDetailLine>>, Owner).Style(&FNativeChatStyle::Get().TranscriptRow).Padding(FMargin(2, Heading ? 6 : 0, 2, Heading ? 3 : 0))
							[SNew(SNativeToolDetailText).Tag("NativeChat.ToolDetailText").Text(Line->DisplayText.IsSet() ? Line->DisplayText.GetValue() : FText::FromString(Display)).IsReadOnly(true).AutoWrapText(false)
								.WrapTextAt_Lambda([WeakPanel] { const auto Panel = WeakPanel.Pin(); return Panel ? Panel->TextWidth : 260.0f; })
								.Font(Heading ? FNativeChatStyle::Get().StrongFont : FNativeChatStyle::Get().CodeFont).TextStyle(&TextStyle)];
					})]
				+ SWidgetSwitcher::Slot()[BuildChildren()]]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)[SNew(SButton).Tag("NativeChat.ToolDetailRetry").ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(6, 3))
					.Visibility_Lambda([WeakPanel] { const auto Self = WeakPanel.Pin(); return Self && !Self->bClosed && !Self->bPending && !Self->bReady && (!Self->Navigation || Self->Navigation->Admitted()) && !Self->bClosed ? EVisibility::Visible : EVisibility::Collapsed; })
					.OnClicked_Lambda([this] { Start(); return FReply::Handled(); })[SNew(STextBlock).Text(LOCTEXT("RetryPreview6e5493", "Retry preview")).Font(Style.LabelFont)]]]];
		Start();
	}
	~SNativeToolDetail() { Stop(); }
	virtual void Tick(const FGeometry& Geometry, double Time, float Delta) override
	{
		SCompoundWidget::Tick(Geometry, Time, Delta);
		const float Width = FMath::Max(64.0f, float(Geometry.GetLocalSize().X) - 42.0f);
		if (!bClosed && !FMath::IsNearlyEqual(Width, TextWidth, 0.5f)) { TextWidth = Width; Wake.Request(); }
	}
	void OnClosed(const TSharedRef<SWindow>&) { Stop(); }
	void Stop()
	{
		bClosed = true; bPending = false; Scope.Cancel(); Future = {}; Wake.Stop();
		if (Navigation) Navigation->Stop();
		PendingNavigationFocus.Reset();
		if (Ticker.IsValid()) { FTSTicker::RemoveTicker(Ticker); Ticker.Reset(); }
	}
	void CapacityNotice() { Status = LOCTEXT("Capacity", "Two tool previews are already open. Close one to inspect another tool."); Wake.Request(); }
private:
	bool CanNavigate()
	{
		const auto KeepAlive = SharedThis(this); const auto Nav = Navigation;
		return !bClosed && bReady && !bPending && Nav && Nav->Admitted() && !bClosed && Nav == Navigation;
	}
	TSharedRef<SWidget> BuildBackAction()
	{
		const TWeakPtr<SNativeToolDetail> Weak = SharedThis(this);
		FNativeDesignAction Action; Action.Label = LOCTEXT("BackToParentbd6b1a", "Back to parent"); Action.Icon = ENativeDesignIcon::ArrowLeft;
		Action.Emphasis = ENativeDesignEmphasis::Quiet; Action.Tag = "NativeChat.ToolChildren.Back";
		Action.IsEnabled = TAttribute<bool>::CreateSPLambda(this, [this] { return CanNavigate() && Navigation->CanBack(); });
		Action.OnClicked = FOnClicked::CreateSP(this, &SNativeToolDetail::Back);
		return SNew(SBox).HAlign(HAlign_Left).Padding(0, 0, 0, 4)
			.Visibility_Lambda([Weak] { const auto Self = Weak.Pin(); return !Self || Self->bClosed || !Self->Navigation ? EVisibility::Collapsed : Self->Navigation->CanBack() ? EVisibility::Visible : EVisibility::Hidden; })
			[MakeNativeDesignAction(MoveTemp(Action))];
	}
	TSharedRef<SWidget> BuildChildren()
	{
		const auto& Design = FNativeChatDesign::Get(); const TWeakPtr<SNativeToolDetail> Weak = SharedThis(this);
		auto Body = SNew(SVerticalBox);
		Body->AddSlot().AutoHeight().Padding(0, 4, 0, 8)
		[SNew(STextBlock).Tag("NativeChat.ToolChildren.Notice").Font(Design.HelperFont).ColorAndOpacity(Design.MutedText)
			.AutoWrapText(false).WrapTextAt_Lambda([Weak] { const auto Self = Weak.Pin(); return Self ? Self->TextWidth : 260.f; })
			.Text_Lambda([Weak] { const auto Self = Weak.Pin(); if (!Self) return FText(); return (Self->CanNavigate() ? Self->ChildrenNotice : LOCTEXT("TheChatOrMessageChangedCloseThisPreviewAndOpenDetailsAgabafc5a", "The chat or message changed. Close this preview and open Details again.")); })];
		for (int32 Slot = 0; Slot < NativeToolNavigationPageSize; ++Slot)
		{
			FNativeDesignAction Action; Action.Label = LOCTEXT("InspectRecordedChildToolb4ea1f", "Inspect recorded child tool");
			Action.Tag = FName(*FString::Printf(TEXT("NativeChat.ToolChildren.Child%d"), Slot));
			Action.ToolTip = LOCTEXT("InspectThisChildSRecordedInputAndOutputInThisWindowNoToolIsRun0eb1b1", "Inspect this child's recorded input and output in this window. No tool is run.");
			Action.IsEnabled = TAttribute<bool>::CreateLambda([Weak, Slot]
			{
				const auto Self = Weak.Pin();
				if (!Self || !Self->CanNavigate() || !Self->PageChildren.IsValidIndex(Slot)) return false;
				return Self->Navigation->GetData().Tools[Self->PageChildren[Slot]].Refusal.IsEmpty();
			});
			Action.OnClicked = FOnClicked::CreateSPLambda(this, [this, Slot] { return VisitChild(Slot); });
			auto Content = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Design.SectionFont)
				.Text_Lambda([Weak, Slot] { const auto Self = Weak.Pin(); return Self ? Self->ChildLabel(Slot, false) : FText(); }).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)[SNew(STextBlock).Font(Design.HelperFont).ColorAndOpacity(Design.MutedText)
				.Text_Lambda([Weak, Slot] { const auto Self = Weak.Pin(); return Self ? Self->ChildLabel(Slot, true) : FText(); }).AutoWrapText(false).WrapTextAt_Lambda([Weak] { const auto Self = Weak.Pin(); return Self ? FMath::Max(64.f, Self->TextWidth - 24.f) : 236.f; })];
			const auto CardContent = SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1)[Content]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0)
				[SNew(SImage).Image(NativeDesignIconBrush(ENativeDesignIcon::ArrowRight)).DesiredSizeOverride(FVector2D(16,16)).ColorAndOpacity(Design.MutedText)];
			const auto ChildButton = MakeNativeDesignCardAction(CardContent, MoveTemp(Action), FMargin(10, 7));
			const auto IdentityText = TAttribute<FText>::CreateLambda([Weak, Slot]
			{
				const auto Self = Weak.Pin(); if (!Self || !Self->Navigation || !Self->PageChildren.IsValidIndex(Slot)) return FText();
				const auto& Node = Self->Navigation->GetData().Tools[Self->PageChildren[Slot]];
				return FText::Format(LOCTEXT("ChildIdentity", "{Name} · {Id}\n{Detail}"), FFormatNamedArguments{
					{TEXT("Name"), Node.Name.IsEmpty() ? LOCTEXT("RecordedTool", "Recorded tool") : FText::FromString(Node.Name)}, {TEXT("Id"), FText::FromString(Node.Id)},
					{TEXT("Detail"), Node.Refusal.IsEmpty() ? LOCTEXT("InspectChild", "Inspect recorded input and output; no tool is run.") : Node.Refusal}});
			});
			ChildButton->SetToolTipText(IdentityText);
#if WITH_ACCESSIBILITY
			ChildButton->SetAccessibleBehavior(EAccessibleBehavior::Custom, IdentityText);
#endif
			Body->AddSlot().AutoHeight().Padding(0, 0, 0, 6)
			[SNew(SBox).Visibility_Lambda([Weak, Slot] { const auto Self = Weak.Pin(); return Self && !Self->bClosed && Self->PageChildren.IsValidIndex(Slot) ? EVisibility::Visible : EVisibility::Collapsed; })
				[ChildButton]];
		}
		auto Pager = SNew(SHorizontalBox);
		for (int32 Direction : {-1, 1})
		{
			FNativeDesignAction Action; Action.Label = (Direction < 0 ? LOCTEXT("Previous50f942", "Previous") : LOCTEXT("Nextbc9819", "Next"));
			Action.Icon = Direction < 0 ? ENativeDesignIcon::ArrowLeft : ENativeDesignIcon::ArrowRight;
			Action.Tag = Direction < 0 ? "NativeChat.ToolChildren.Previous" : "NativeChat.ToolChildren.Next";
			Action.IsEnabled = TAttribute<bool>::CreateSPLambda(this, [this, Direction]
			{ return CanNavigate() && (Direction < 0 ? Navigation->PageIndex() > 0 : (Navigation->PageIndex()+1)*NativeToolNavigationPageSize < Navigation->Children().Num()); });
			Action.OnClicked = FOnClicked::CreateSPLambda(this, [this, Direction]
			{ if (CanNavigate() && Navigation->ChangePage(Direction)) RefreshChildren(); return FReply::Handled(); });
			Pager->AddSlot().AutoWidth().Padding(0, 0, 6, 0)[MakeNativeDesignAction(MoveTemp(Action))];
		}
		Body->AddSlot().AutoHeight().Padding(0, 4)[Pager];
		return SNew(SScrollBox).Tag("NativeChat.ToolChildren.Scroll").ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll)
			+ SScrollBox::Slot()[Body];
	}
	FText ChildLabel(int32 Slot, bool bDetail) const
	{
		if (!Navigation || !PageChildren.IsValidIndex(Slot)) return {};
		const auto& Node = Navigation->GetData().Tools[PageChildren[Slot]];
		if (!bDetail) return Node.Name.IsEmpty() ? LOCTEXT("RecordedTool", "Recorded tool") : FText::FromString(Node.Name);
		if (!Node.Refusal.IsEmpty()) return Node.Refusal;
		const FText State = !Node.bSuccess ? LOCTEXT("ChildFailure", "Reported failure") : Node.ResultPart == INDEX_NONE ? LOCTEXT("ChildNoResult", "No result recorded") : LOCTEXT("ChildResult", "Result recorded");
		FString ShortId = Node.Id.Left(64);
		if (!ShortId.IsEmpty() && uint32(ShortId[ShortId.Len()-1]) >= 0xd800 && uint32(ShortId[ShortId.Len()-1]) <= 0xdbff) ShortId.LeftChopInline(1);
		return FText::Format(LOCTEXT("ChildState", "{State} · {Id}"), FFormatNamedArguments{{TEXT("State"), State}, {TEXT("Id"), FText::FromString(ShortId + (Node.Id.Len() > ShortId.Len() ? TEXT("…") : TEXT("")))}});
	}
	void RefreshChildren()
	{
		PageChildren.Reset(); ChildrenNotice = FText();
		if (!Navigation) return;
		const auto Children = Navigation->Children(); const int32 Begin = Navigation->PageIndex()*NativeToolNavigationPageSize;
		for (int32 Index = Begin; Index < FMath::Min(Begin+NativeToolNavigationPageSize, Children.Num()); ++Index) PageChildren.Add(Children[Index]);
		ChildrenNotice = Children.IsEmpty() ? LOCTEXT("NoChildren", "No child tools are recorded in this snapshot.")
			: FText::Format(LOCTEXT("ChildrenPage", "Recorded children · {First}–{Last} of {Total}"), FFormatNamedArguments{{TEXT("First"), Begin+1}, {TEXT("Last"), Begin+PageChildren.Num()}, {TEXT("Total"), Children.Num()}});
		if (!Navigation->GetData().Notice.IsEmpty()) ChildrenNotice = FText::Join(FText::AsCultureInvariant(TEXT("\n")), FFormatOrderedArguments{ChildrenNotice, Navigation->GetData().Notice});
		if (Navigation->GetData().Tools.IsValidIndex(Navigation->CurrentIndex()) && !Navigation->GetData().Tools[Navigation->CurrentIndex()].Refusal.IsEmpty())
			ChildrenNotice = FText::Join(FText::AsCultureInvariant(TEXT("\n")), FFormatOrderedArguments{ChildrenNotice, Navigation->GetData().Tools[Navigation->CurrentIndex()].Refusal});
		if (!Navigation->Admitted()) ChildrenNotice = LOCTEXT("NavigationChanged", "The chat or message changed. Close this preview and open Details again.");
		if (!bClosed) Wake.Request();
	}
	FReply VisitChild(int32 Slot)
	{
		const auto KeepAlive = SharedThis(this); FNativeToolDetailSnapshot Next;
		if (!CanNavigate() || !PageChildren.IsValidIndex(Slot) || !Navigation->Visit(PageChildren[Slot], Next) || bClosed)
		{ NavigationRefused(); return FReply::Handled(); }
		Snapshot = MoveTemp(Next); StartNavigation(); return FReply::Handled();
	}
	FReply Back()
	{
		const auto KeepAlive = SharedThis(this); FNativeToolDetailSnapshot Next;
		if (!CanNavigate() || !Navigation->Back(Next) || bClosed) { NavigationRefused(); return FReply::Handled(); }
		Snapshot = MoveTemp(Next); StartNavigation(); return FReply::Handled();
	}
	void NavigationRefused()
	{
		if (bClosed) return;
		Status = LOCTEXT("NavigationUnavailable", "The recorded tool is unavailable or the chat changed. Close this preview and open Details again."); ChildrenNotice = Status; Wake.Request();
	}
	void StartNavigation()
	{
		PendingNavigationFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		bReady = false; Prepared = {}; Lines.Reset(); List->RequestListRefresh(); ContentSwitcher->SetActiveWidgetIndex(0); Mode = 0;
		Start();
	}
	void SetMode(int32 Next)
	{
		if (bClosed || !bReady || Mode == Next || Next < 0 || Next > (Navigation ? 3 : 2)) return;
		ContentSwitcher->SetActiveWidgetIndex(Next == 3 ? 1 : 0);
		if (Next == 3) { Mode = Next; RefreshChildren(); return; }
		Mode = Next; Lines = Mode == 0 ? Prepared.Overview : Mode == 1 ? Prepared.InputLines : Prepared.OutputLines;
		List->RequestListRefresh(); List->ScrollToTop(); Wake.Request();
	}
	void Start()
	{
		if (bClosed || bPending) return;
		if (Navigation && !Navigation->Admitted()) { NavigationRefused(); return; }
		if (bClosed) return;
		Scope.Reset(); bPending = true; Status = LOCTEXT("Preparing", "Preparing recorded tool preview…"); Wake.Request(); Deadline = FPlatformTime::Seconds() + 15;
		Future = GetBackgroundJobs().Submit<FNativeToolDetailPrepared>(Scope, [Owned = Snapshot](const FBackgroundJobCancellation& Cancel) mutable { return PrepareNativeToolDetail(MoveTemp(Owned), Cancel); });
		Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &SNativeToolDetail::Poll), 0.05f);
	}
	bool Poll(float)
	{
		const auto KeepAlive = SharedThis(this);
		if (bClosed) { Ticker.Reset(); return false; }
		if (!Future.IsReady() && FPlatformTime::Seconds() < Deadline) return true;
		bPending = false; Ticker.Reset();
		if (!Future.IsReady()) { Scope.Cancel(); Future = {}; Status = LOCTEXT("Timeout", "Preview preparation timed out. Retry to inspect this recorded snapshot."); }
		else if (auto Result = Future.Consume(); Result.IsSet())
		{
			if (Navigation && !Navigation->Admitted()) { if (!bClosed) NavigationRefused(); }
			else if (!bClosed) { Prepared = MoveTemp(*Result); Status = Prepared.Notice; bReady = true; Mode = -1; SetMode(0); }
		}
		else Status = LOCTEXT("Cancelled", "Preview preparation was cancelled or unavailable. Retry when ready.");
		if (!bClosed) Wake.Request();
		const auto PriorFocus = PendingNavigationFocus.Pin(); PendingNavigationFocus.Reset();
		// Explicit child/Back only. Do not steal focus if the user moved elsewhere
		// while preparation ran; initial Details opening never reaches this path.
		if (!bClosed && bReady && PriorFocus && FSlateApplication::Get().GetKeyboardFocusedWidget() == PriorFocus)
			if (const auto Action = OverviewAction.Pin()) FSlateApplication::Get().SetKeyboardFocus(Action);
		return false;
	}
	FNativeToolDetailSnapshot Snapshot;
	TSharedPtr<FNativeToolNavigationContext> Navigation;
	TSharedPtr<SWidgetSwitcher> ContentSwitcher;
	TWeakPtr<SWidget> OverviewAction, PendingNavigationFocus;
	TArray<int32> PageChildren;
	FText ChildrenNotice;
	FNativeToolDetailPrepared Prepared;
	TArray<TSharedPtr<FNativeToolDetailLine>> Lines;
	TSharedPtr<SListView<TSharedPtr<FNativeToolDetailLine>>> List;
	FText Status;
	FBackgroundJobScope Scope;
	TFuture<TOptional<FNativeToolDetailPrepared>> Future;
	FTSTicker::FDelegateHandle Ticker;
	FNativeSettingsWake Wake{*this};
	double Deadline = 0;
	float TextWidth = 260;
	int32 Mode = 0;
	bool bReady = false, bPending = false, bClosed = false;
};
}

void OpenNativeToolDetail(const TSharedPtr<const FNativeToolDetailRecord>& Input,
	const TSharedPtr<const FNativeToolDetailRecord>& Output, int32 ChildCount, const TSharedPtr<SWidget>& Parent,
	TSharedPtr<FNativeToolNavigationContext> Navigation)
{
	if (!FSlateApplication::IsInitialized() || (!Input && !Output)) return;
	DetailWindows.RemoveAll([](const auto& Weak) { return !Weak.IsValid(); });
	DetailPanels.RemoveAll([](const auto& Weak) { return !Weak.IsValid(); });
	if (DetailWindows.Num() >= 2)
	{
		if (!DetailPanels.IsEmpty()) if (auto Panel = DetailPanels.Last().Pin()) Panel->CapacityNotice();
		if (auto Window = DetailWindows.Last().Pin()) Window->BringToFront();
		return;
	}
	const auto Window = SNew(SWindow).Title(LOCTEXT("RecordedToolDetails341a05", "Recorded tool details")).ClientSize(FVector2D(680, 480)).MinWidth(320).MinHeight(260).SupportsMaximize(false).SupportsMinimize(false)
		.FocusWhenFirstShown(!Navigation).ActivationPolicy(Navigation ? EWindowActivationPolicy::Never : EWindowActivationPolicy::Always);
	auto Snapshot = SnapshotNativeToolDetail(Input, Output, ChildCount);
	if (Navigation && Navigation->GetData().Tools.IsValidIndex(Navigation->CurrentIndex()))
	{
		FNativeToolDetailSnapshot ExactSnapshot;
		if (Navigation->ReadCurrent(ExactSnapshot)) Snapshot = MoveTemp(ExactSnapshot);
		else return;
	}
	const auto Panel = SNew(SNativeToolDetail).Snapshot(Snapshot).Navigation(Navigation);
	Window->SetContent(Panel); Window->SetOnWindowClosed(FOnWindowClosed::CreateSP(Panel, &SNativeToolDetail::OnClosed));
	DetailWindows.Add(Window); DetailPanels.Add(Panel); ShowNativePreviewWindow(Window, Parent, !Navigation);
}
void ShutdownNativeToolDetails()
{
	for (auto& Weak : DetailPanels) if (auto Panel = Weak.Pin()) Panel->Stop();
	DetailPanels.Reset(); auto Closing = MoveTemp(DetailWindows); DetailWindows.Reset();
	for (auto& Weak : Closing) if (auto Window = Weak.Pin())
	{
		Window->SetOnWindowClosed(FOnWindowClosed()); Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow();
	}
}
#if WITH_DEV_AUTOMATION_TESTS
TArray<TSharedPtr<SWindow>> GetNativeToolDetailWindowsForTest()
{
	TArray<TSharedPtr<SWindow>> Result;
	for (auto& Weak : DetailWindows) if (auto Window = Weak.Pin()) Result.Add(Window);
	return Result;
}
#endif
}

#undef LOCTEXT_NAMESPACE
