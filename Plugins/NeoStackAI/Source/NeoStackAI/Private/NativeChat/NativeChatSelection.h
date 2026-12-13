// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Framework/Text/SlateTextLayoutFactory.h"

class FSlateTextLayout;
namespace NeoStackNativeChat
{
struct FTranscriptBlock;
class FNativeTextSelectionGroup;

// Read-only transcript text. Slate keeps selection inside one text widget; a
// transcript message is many of them (paragraphs, code lines, table cells), so
// widgets that share a selection group let one drag run across all of them.
class SNativeSelectableText : public SMultiLineEditableText
{
public:
	FSimpleDelegate OnSelectionInteraction;
	void Construct(const FArguments& Args);
	virtual ~SNativeSelectableText() override;
	// Cell is INDEX_NONE for a whole row; table cells pass their grid key so
	// copy can keep cells of one table row on one line.
	void JoinSelectionGroup(const TSharedPtr<FNativeTextSelectionGroup>& InGroup, const TSharedPtr<FTranscriptBlock>& InRow, int32 InCell = INDEX_NONE);
	FTextLocation LocationAt(const FVector2D& ScreenPosition) const;
	FTextLocation EndLocation();
	// Slate's ClearSelection forgets the range but leaves the highlight it
	// already added to the layout painted until something moves the cursor;
	// this clears and repaints in one step.
	void DropSelection();
	// Selection highlights the layout is painting right now, so tests can check
	// what is on screen rather than only what is selected.
	int32 SelectionHighlightCount() const;
	TSharedPtr<FTranscriptBlock> GetRow() const { return Row.Pin(); }
	int32 GetCell() const { return Cell; }
	// Wheel events must bubble to the transcript even over a very long response.
	virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override { return FReply::Unhandled(); }
	virtual void OnFocusLost(const FFocusEvent& Event) override;
	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;
protected:
	virtual TSharedPtr<SWidget> BuildContextMenuContent() const override;
private:
	bool HasActiveContextMenu() const;
	TWeakPtr<FSlateTextLayout> Layout;
	TWeakPtr<FNativeTextSelectionGroup> Group;
	TWeakPtr<FTranscriptBlock> Row;
	int32 Cell = INDEX_NONE;
};

// One selection across the members of a transcript. The anchor widget keeps
// the mouse capture Slate gave it; the group follows the pointer over sibling
// widgets by geometry and drives each member's own selection, so highlighting
// and per-widget copy stay native. What was selected is kept per row and cell
// rather than per widget, because the list rebuilds row widgets as they scroll
// into view.
class FNativeTextSelectionGroup : public TSharedFromThis<FNativeTextSelectionGroup>
{
public:
	void Register(const TSharedRef<SNativeSelectableText>& Widget);
	void Unregister(const SNativeSelectableText* Widget);
	bool Contains(const SWidget* Widget) const;
	void Begin(SNativeSelectableText& Widget, const FTextLocation& Location);
	void Extend(const FVector2D& ScreenPosition);
	void End();
	// Keep only this widget's current selection (word or line select).
	void Isolate(SNativeSelectableText& Widget);
	void Clear();
	bool IsSelecting() const { return bSelecting; }
	bool HasAnchor() const { return Anchor.IsValid(); }
	// True when the selection covers text in more than one widget.
	bool SpansWidgets() const;
	FString SelectedText() const;
	bool CopyToClipboard() const;
private:
	struct FEntry
	{
		TWeakPtr<FTranscriptBlock> Row;
		int32 Cell = INDEX_NONE;
		FTextLocation Start, End;
		bool bAll = false;
		FString Text;
		bool HasText() const { return bAll || !(Start == End) || !Text.IsEmpty(); }
	};
	TArray<TWeakPtr<SNativeSelectableText>> Members;
	TArray<FEntry> Entries;
	TWeakPtr<SNativeSelectableText> Anchor, LastTarget;
	FTextLocation AnchorLocation, LastTargetLocation;
	bool bSelecting = false;
	TArray<TSharedRef<SNativeSelectableText>> LiveInOrder();
	TSharedPtr<SNativeSelectableText> FindLive(const FEntry& Entry) const;
	static bool Matches(const FEntry& Entry, const SNativeSelectableText& Widget);
	static FString Separator(const FEntry& Previous, const FEntry& Next);
};
}
