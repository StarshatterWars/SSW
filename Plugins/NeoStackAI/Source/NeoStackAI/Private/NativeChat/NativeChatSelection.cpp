// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatSelection.h"
#include "NativeChat/NativeChatDocument.h"
#include "NativeChat/NativeChatEngineCompat.h"
#include "NativeChat/NativeChatPresentation.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Text/SlateTextLayout.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
// Public in every supported engine, but only 5.8's SMultiLineEditableText.h
// includes it; 5.5-5.7 forward-declare the layout, so HasActiveContextMenu
// needs the full type here.
#include "Widgets/Text/SlateEditableTextLayout.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatSelection"

namespace NeoStackNativeChat
{
namespace
{
// FSlateEditableTextLayout::UpdateCursorHighlight tags its selection highlight
// with this z-order (UE 5.5-5.8); the transcript hit highlight uses -20.
constexpr int32 SelectionHighlightZOrder = -10;
}

void SNativeSelectableText::Construct(const FArguments& Args)
{
	FArguments Wrapped = Args;
	const FCreateSlateTextLayout Inner = Args._CreateSlateTextLayout;
	Wrapped._CreateSlateTextLayout = FCreateSlateTextLayout::CreateLambda([Weak = TWeakPtr<SNativeSelectableText>(SharedThis(this)), Inner](SWidget* Owner, const FTextBlockStyle& Style)
	{
		const TSharedRef<FSlateTextLayout> Result = Inner.IsBound() ? Inner.Execute(Owner, Style) : FSlateTextLayout::Create(Owner, Style);
		if (const auto Self = Weak.Pin()) Self->Layout = Result;
		return Result;
	});
	SMultiLineEditableText::Construct(Wrapped);
}

SNativeSelectableText::~SNativeSelectableText()
{
	if (const auto Current = Group.Pin()) Current->Unregister(this);
}

void SNativeSelectableText::JoinSelectionGroup(const TSharedPtr<FNativeTextSelectionGroup>& InGroup, const TSharedPtr<FTranscriptBlock>& InRow, int32 InCell)
{
	if (const auto Previous = Group.Pin()) Previous->Unregister(this);
	Group = InGroup; Row = InRow; Cell = InCell;
	if (!InGroup) return;
	// Focus moving to a sibling in the group must not drop this widget's share
	// of the selection; the group clears when focus leaves it altogether.
	SetClearTextSelectionOnFocusLoss(false);
	InGroup->Register(SharedThis(this));
}

FTextLocation SNativeSelectableText::LocationAt(const FVector2D& ScreenPosition) const
{
	const auto Current = Layout.Pin();
	if (!Current) return FTextLocation(0, 0);
	const FGeometry& Geometry = GetCachedGeometry();
	const FVector2D Size = Geometry.GetLocalSize();
	FVector2D Local = Geometry.AbsoluteToLocal(ScreenPosition);
	Local.X = FMath::Clamp(Local.X, 0.0, FMath::Max(0.0, Size.X));
	Local.Y = FMath::Clamp(Local.Y, 0.0, FMath::Max(0.0, Size.Y));
	return Current->GetTextLocationAt(Local * Geometry.Scale);
}

FTextLocation SNativeSelectableText::EndLocation()
{
	const int32 Lines = static_cast<const SMultiLineEditableText&>(*this).GetTextLineCount();
	if (Lines <= 0) return FTextLocation(0, 0);
	FString Last; GetTextLine(Lines - 1, Last);
	return FTextLocation(Lines - 1, Last.Len());
}

void SNativeSelectableText::DropSelection()
{
	// GoTo clears the range and runs the engine's highlight refresh, which a
	// bare ClearSelection never does. It declines an out-of-range cursor, so
	// the range is dropped explicitly as well.
	GoTo(GetCursorLocation());
	ClearSelection();
}

int32 SNativeSelectableText::SelectionHighlightCount() const
{
	const auto Current = Layout.Pin();
	if (!Current) return 0;
	int32 Count = 0;
	for (const FTextLayout::FLineModel& Line : Current->GetLineModels())
		for (const FTextLineHighlight& Highlight : Line.LineHighlights)
			if (Highlight.ZOrder == SelectionHighlightZOrder) ++Count;
	return Count;
}

bool SNativeSelectableText::HasActiveContextMenu() const
{
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 8
	return SlateEditableTextLayout.HasActiveContextMenu();
#else
	return EditableTextLayout->HasActiveContextMenu();
#endif
}

void SNativeSelectableText::OnFocusLost(const FFocusEvent& Event)
{
	// The engine keeps its selection while its own context menu is up (Copy
	// needs it) and hands focus back to this widget when the menu closes; the
	// group follows the same rule. Otherwise the group clears before the base
	// handler repaints, so the repaint finds nothing left to draw.
	if (const auto Current = Group.Pin(); Current && !HasActiveContextMenu())
	{
		const auto Next = FSlateApplication::Get().GetUserFocusedWidget(Event.GetUser());
		if (!Next || !Current->Contains(Next.Get())) Current->Clear();
	}
	SMultiLineEditableText::OnFocusLost(Event);
	OnSelectionInteraction.ExecuteIfBound();
}

FReply SNativeSelectableText::OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	const auto Current = Group.Pin();
	if (Current && Current->SpansWidgets() && Event.GetKey() == EKeys::C && (Event.IsControlDown() || Event.IsCommandDown()))
	{
		Current->CopyToClipboard();
		OnSelectionInteraction.ExecuteIfBound();
		return FReply::Handled();
	}
	const FReply Reply = SMultiLineEditableText::OnKeyDown(Geometry, Event);
	OnSelectionInteraction.ExecuteIfBound();
	return Reply;
}

FReply SNativeSelectableText::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
	const auto Current = Group.Pin();
	if (Event.GetEffectingButton() == EKeys::LeftMouseButton && Event.IsShiftDown() && Current && Current->HasAnchor())
	{
		const FReply Reply = SMultiLineEditableText::OnMouseButtonDown(Geometry, Event);
		Current->Extend(Event.GetScreenSpacePosition());
		return Reply;
	}
	const FReply Reply = SMultiLineEditableText::OnMouseButtonDown(Geometry, Event);
	if (!Current) return Reply;
	if (Event.GetEffectingButton() == EKeys::LeftMouseButton) Current->Begin(*this, GetCursorLocation());
	// A right click outside the highlighted text drops the whole selection,
	// the way a browser does; inside it the menu offers Copy.
	else if (Event.GetEffectingButton() == EKeys::RightMouseButton && !AnyTextSelected()) Current->Clear();
	return Reply;
}

FReply SNativeSelectableText::OnMouseButtonDoubleClick(const FGeometry& Geometry, const FPointerEvent& Event)
{
	const FReply Reply = SMultiLineEditableText::OnMouseButtonDoubleClick(Geometry, Event);
	if (const auto Current = Group.Pin()) Current->Isolate(*this);
	return Reply;
}

FReply SNativeSelectableText::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
	const FReply Reply = SMultiLineEditableText::OnMouseMove(Geometry, Event);
	const auto Current = Group.Pin();
	if (Current && Current->IsSelecting() && Event.IsMouseButtonDown(EKeys::LeftMouseButton) && HasMouseCapture())
		Current->Extend(Event.GetScreenSpacePosition());
	return Reply;
}

FReply SNativeSelectableText::OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event)
{
	const FReply Reply = SMultiLineEditableText::OnMouseButtonUp(Geometry, Event);
	const auto Current = Group.Pin();
	if (Current && Current->IsSelecting() && Event.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		Current->Extend(Event.GetScreenSpacePosition());
		Current->End();
	}
	OnSelectionInteraction.ExecuteIfBound();
	return Reply;
}

TSharedPtr<SWidget> SNativeSelectableText::BuildContextMenuContent() const
{
	const auto Current = Group.Pin();
	if (!Current || !Current->SpansWidgets()) return SMultiLineEditableText::BuildContextMenuContent();
	FMenuBuilder Menu(true, nullptr);
	Menu.AddMenuEntry(LOCTEXT("CopySelection", "Copy"), LOCTEXT("CopySelectionTip", "Copy the selected text from every paragraph it covers"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
		FUIAction(FExecuteAction::CreateLambda([Weak = TWeakPtr<FNativeTextSelectionGroup>(Current)] { if (const auto Live = Weak.Pin()) Live->CopyToClipboard(); })));
	return Menu.MakeWidget();
}

void FNativeTextSelectionGroup::Register(const TSharedRef<SNativeSelectableText>& Widget)
{
	Members.RemoveAll([](const TWeakPtr<SNativeSelectableText>& Member) { return !Member.IsValid(); });
	Members.AddUnique(TWeakPtr<SNativeSelectableText>(Widget));
	// A row scrolled back into view gets its share of the selection again.
	for (FEntry& Entry : Entries)
	{
		if (!Matches(Entry, *Widget)) continue;
		if (Entry.bAll) Widget->SelectAllText(); else Widget->SelectText(Entry.Start, Entry.End);
		Entry.Text = Widget->GetSelectedText().ToString();
		break;
	}
}

void FNativeTextSelectionGroup::Unregister(const SNativeSelectableText* Widget)
{
	Members.RemoveAll([Widget](const TWeakPtr<SNativeSelectableText>& Member) { return !Member.IsValid() || Member.Pin().Get() == Widget; });
	if (Anchor.IsValid() && Anchor.Pin().Get() == Widget) { Anchor.Reset(); bSelecting = false; }
	if (LastTarget.IsValid() && LastTarget.Pin().Get() == Widget) LastTarget.Reset();
}

bool FNativeTextSelectionGroup::Contains(const SWidget* Widget) const
{
	return Widget && Members.ContainsByPredicate([Widget](const TWeakPtr<SNativeSelectableText>& Member) { return Member.IsValid() && Member.Pin().Get() == Widget; });
}

TArray<TSharedRef<SNativeSelectableText>> FNativeTextSelectionGroup::LiveInOrder()
{
	TArray<TSharedRef<SNativeSelectableText>> Live;
	for (int32 Index = Members.Num() - 1; Index >= 0; --Index)
	{
		if (const auto Member = Members[Index].Pin()) Live.Add(Member.ToSharedRef()); else Members.RemoveAt(Index);
	}
	Live.Sort([](const TSharedRef<SNativeSelectableText>& Left, const TSharedRef<SNativeSelectableText>& Right)
	{
		const FVector2D A = FVector2D(Left->GetCachedGeometry().GetAbsolutePosition()), B = FVector2D(Right->GetCachedGeometry().GetAbsolutePosition());
		return FMath::IsNearlyEqual(A.Y, B.Y, 2.0) ? A.X < B.X : A.Y < B.Y;
	});
	return Live;
}

TSharedPtr<SNativeSelectableText> FNativeTextSelectionGroup::FindLive(const FEntry& Entry) const
{
	for (const auto& Member : Members)
	{
		const auto Widget = Member.Pin();
		if (Widget && Matches(Entry, *Widget)) return Widget;
	}
	return nullptr;
}

bool FNativeTextSelectionGroup::Matches(const FEntry& Entry, const SNativeSelectableText& Widget)
{
	const auto Row = Widget.GetRow();
	return Row.IsValid() && Entry.Row.HasSameObject(Row.Get()) && Entry.Cell == Widget.GetCell();
}

void FNativeTextSelectionGroup::Clear()
{
	for (const auto& Member : Members) if (const auto Widget = Member.Pin()) Widget->DropSelection();
	Entries.Reset(); Anchor.Reset(); LastTarget.Reset(); bSelecting = false;
}

void FNativeTextSelectionGroup::Begin(SNativeSelectableText& Widget, const FTextLocation& Location)
{
	Clear();
	Anchor = StaticCastSharedRef<SNativeSelectableText>(Widget.AsShared());
	AnchorLocation = Location; bSelecting = true;
	FEntry Entry; Entry.Row = Widget.GetRow(); Entry.Cell = Widget.GetCell(); Entry.Start = Entry.End = Location;
	Entries.Add(MoveTemp(Entry));
}

void FNativeTextSelectionGroup::Extend(const FVector2D& ScreenPosition)
{
	const auto AnchorWidget = Anchor.Pin();
	if (!AnchorWidget) return;
	TArray<TSharedRef<SNativeSelectableText>> Live = LiveInOrder();
	const int32 AnchorIndex = Live.IndexOfByPredicate([&](const TSharedRef<SNativeSelectableText>& Widget) { return &Widget.Get() == AnchorWidget.Get(); });
	if (AnchorIndex == INDEX_NONE) return;
	int32 TargetIndex = INDEX_NONE; double Closest = TNumericLimits<double>::Max();
	for (int32 Index = 0; Index < Live.Num(); ++Index)
	{
		const FGeometry& Geometry = Live[Index]->GetCachedGeometry();
		const FVector2D TopLeft = FVector2D(Geometry.GetAbsolutePosition()), BottomRight = TopLeft + FVector2D(Geometry.GetAbsoluteSize());
		const FVector2D Nearest(FMath::Clamp(ScreenPosition.X, TopLeft.X, BottomRight.X), FMath::Clamp(ScreenPosition.Y, TopLeft.Y, BottomRight.Y));
		// Rows stack vertically: the row level with the pointer wins even when a
		// narrow paragraph sits farther away horizontally.
		const double Distance = FMath::Square(Nearest.Y - ScreenPosition.Y) * 16.0 + FMath::Square(Nearest.X - ScreenPosition.X);
		if (Distance < Closest) { Closest = Distance; TargetIndex = Index; }
	}
	if (TargetIndex == INDEX_NONE) return;
	const TSharedRef<SNativeSelectableText> Target = Live[TargetIndex];
	const FTextLocation TargetLocation = Target->LocationAt(ScreenPosition);
	if (LastTarget.IsValid() && LastTarget.Pin() == Target && LastTargetLocation == TargetLocation) return;
	LastTarget = Target; LastTargetLocation = TargetLocation;
	const bool bForward = AnchorIndex <= TargetIndex;
	const int32 First = FMath::Min(AnchorIndex, TargetIndex), Last = FMath::Max(AnchorIndex, TargetIndex);
	Entries.Reset();
	for (int32 Index = 0; Index < Live.Num(); ++Index)
	{
		SNativeSelectableText& Widget = Live[Index].Get();
		if (Index < First || Index > Last) { if (Widget.AnyTextSelected()) Widget.DropSelection(); continue; }
		FEntry Entry; Entry.Row = Widget.GetRow(); Entry.Cell = Widget.GetCell();
		if (AnchorIndex == TargetIndex) { Entry.Start = AnchorLocation; Entry.End = TargetLocation; }
		else if (Index == AnchorIndex) { Entry.Start = AnchorLocation; Entry.End = bForward ? Widget.EndLocation() : FTextLocation(0, 0); }
		else if (Index == TargetIndex) { Entry.Start = bForward ? FTextLocation(0, 0) : Widget.EndLocation(); Entry.End = TargetLocation; }
		else Entry.bAll = true;
		if (Entry.bAll) Widget.SelectAllText(); else Widget.SelectText(Entry.Start, Entry.End);
		Entries.Add(MoveTemp(Entry));
	}
}

void FNativeTextSelectionGroup::End()
{
	bSelecting = false;
	for (FEntry& Entry : Entries)
		if (const auto Widget = FindLive(Entry)) Entry.Text = Widget->GetSelectedText().ToString();
}

void FNativeTextSelectionGroup::Isolate(SNativeSelectableText& Widget)
{
	for (const auto& Member : Members)
	{
		const auto Other = Member.Pin();
		if (Other && Other.Get() != &Widget) Other->DropSelection();
	}
	Entries.Reset(); LastTarget.Reset(); bSelecting = false;
	Anchor = StaticCastSharedRef<SNativeSelectableText>(Widget.AsShared());
	const FTextSelection Selection = Widget.GetSelection();
	AnchorLocation = Selection.GetBeginning();
	FEntry Entry; Entry.Row = Widget.GetRow(); Entry.Cell = Widget.GetCell();
	Entry.Start = Selection.GetBeginning(); Entry.End = Selection.GetEnd(); Entry.Text = Widget.GetSelectedText().ToString();
	Entries.Add(MoveTemp(Entry));
}

bool FNativeTextSelectionGroup::SpansWidgets() const
{
	int32 Count = 0;
	for (const FEntry& Entry : Entries) if (Entry.HasText() && ++Count > 1) return true;
	return false;
}

FString FNativeTextSelectionGroup::Separator(const FEntry& Previous, const FEntry& Next)
{
	const auto PreviousRow = Previous.Row.Pin(), NextRow = Next.Row.Pin();
	if (PreviousRow && PreviousRow == NextRow)
	{
		const bool bCells = Previous.Cell != INDEX_NONE && Next.Cell != INDEX_NONE;
		return bCells && Previous.Cell / MaxRichTableColumns == Next.Cell / MaxRichTableColumns ? TEXT("\t") : TEXT("\n");
	}
	if (!PreviousRow || !NextRow) return TEXT("\n");
	if (NextRow->HasParagraphContinuation(true)) return TEXT("\n");
	const bool bSamePart = PreviousRow->Id.MessageId == NextRow->Id.MessageId && PreviousRow->Id.PartIndex == NextRow->Id.PartIndex;
	if (bSamePart && NextRow->Presentation && NextRow->Presentation->bCode) return TEXT("\n");
	return TEXT("\n\n");
}

FString FNativeTextSelectionGroup::SelectedText() const
{
	FString Combined; const FEntry* Previous = nullptr;
	for (const FEntry& Entry : Entries)
	{
		FString Text = Entry.Text;
		if (const auto Widget = FindLive(Entry)) Text = Widget->GetSelectedText().ToString();
		if (Text.IsEmpty()) continue;
		if (Previous) Combined += Separator(*Previous, Entry);
		Combined += Text; Previous = &Entry;
	}
	return Combined;
}

bool FNativeTextSelectionGroup::CopyToClipboard() const
{
	const FString Text = SelectedText();
	if (Text.IsEmpty()) return false;
	FPlatformApplicationMisc::ClipboardCopy(*Text);
	return true;
}
}

#undef LOCTEXT_NAMESPACE
