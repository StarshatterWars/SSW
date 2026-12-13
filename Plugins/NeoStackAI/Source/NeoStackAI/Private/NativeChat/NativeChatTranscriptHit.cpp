// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatTranscriptHit.h"
#include "Misc/EngineVersionComparison.h"
#include "NativeChat/NativeSettingsWake.h"
#include "Framework/Text/ISlateLineHighlighter.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/SCompoundWidget.h"

namespace NeoStackNativeChat
{
FNativeTranscriptHitState::~FNativeTranscriptHitState()
{
	if (Expiry.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Expiry);
}
bool FNativeTranscriptHitState::Show(FNativeTranscriptHitIdentity Identity, const FTranscriptBlockPtr& Row, FString InLiteral)
{
	const auto KeepAlive = AsShared();
	const uint64 ClearedGeneration = Generation + 1;
	Clear();
	// Clear/validation listeners may retire this owner or show a newer target.
	// Such an action owns the new generation; this request must not overwrite it.
	if (bStopped || Generation != ClearedGeneration || !Row || Identity.SessionId.IsEmpty() || Identity.SessionId.Len() > 256
		|| !Identity.RowId.MessageId.IsValid() || !(Identity.RowId == Row->Id)
		|| Identity.TextRevision != Row->TextRevision || InLiteral.Len() > 128 || !Validate) return false;
	const auto ValidateCurrent = Validate;
	if (!ValidateCurrent(Identity) || bStopped || Generation != ClearedGeneration
		|| !(Identity.RowId == Row->Id) || Identity.TextRevision != Row->TextRevision) return false;
	Current = MoveTemp(Identity); Target = Row; Literal = MoveTemp(InLiteral);
	const uint64 Expected = ++Generation;
	Expiry = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
		[Weak = TWeakPtr<FNativeTranscriptHitState>(AsShared()), Expected](float)
		{
			if (auto Self = Weak.Pin(); Self && Self->Generation == Expected)
			{ Self->Expiry.Reset(); Self->Clear(); }
			return false;
		}), static_cast<float>(TranscriptHitSeconds));
	Changed.Broadcast();
	return !bStopped && Generation == Expected && Current.IsSet() && Target.Pin() == Row;
}
void FNativeTranscriptHitState::Clear()
{
	const auto KeepAlive = AsShared();
	if (Expiry.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Expiry);
	Expiry.Reset();
	const bool bHadTarget = Current.IsSet();
	++Generation; Current.Reset(); Target.Reset(); Literal.Reset();
	if (bHadTarget) Changed.Broadcast();
}
void FNativeTranscriptHitState::ClearForOwner(const FGuid& Owner)
{
	// An invalid/stale search token has no authority over another surface's
	// current hint. View/page retirement still uses unconditional Clear.
	if (Owner.IsValid() && Current && Current->RevealOwner == Owner) Clear();
}
void FNativeTranscriptHitState::Shutdown()
{ const auto KeepAlive = AsShared(); bStopped = true; Clear(); Validate = {}; }
bool FNativeTranscriptHitState::Matches(const FTranscriptBlockPtr& Row) const
{
	const auto KeepAlive = AsShared();
	if (bStopped || !Current || !Row || Target.Pin() != Row || Row->TextRevision != Current->TextRevision
		|| !(Row->Id == Current->RowId) || !Validate) return false;
	const auto Identity = Current.GetValue(); const uint64 Expected = Generation;
	const auto ValidateCurrent = Validate;
	return ValidateCurrent(Identity) && !bStopped && Generation == Expected && Current.IsSet()
		&& Target.Pin() == Row && Row->TextRevision == Identity.TextRevision && Row->Id == Identity.RowId;
}
FCreateSlateTextLayout FNativeTranscriptHitLayout::Factory()
{
	return FCreateSlateTextLayout::CreateLambda([Self = AsShared()](SWidget* Owner, const FTextBlockStyle& Style)
	{
		const auto Result = FSlateTextLayout::Create(Owner, Style); Self->Layout = Result; return Result;
	});
}
bool NativeTranscriptHitSourceMatches(const FTranscriptDocument::FPart& Part, int32 Offset, const FString& Literal)
{
	return !Literal.IsEmpty() && Literal.Len() <= 128 && Offset >= 0 && Offset <= Part.Source.Len()
		&& Literal.Len() <= Part.Source.Len() - Offset
		&& FStringView(Part.Source).SubStr(Offset, Literal.Len()).Equals(Literal, ESearchCase::CaseSensitive);
}
bool NativeTranscriptHitCanHighlight(const FTranscriptBlock& Row, const FString& Literal)
{
	if (Literal.IsEmpty() || Literal.Len() > 128 || Row.NumCharacters() > TranscriptBlockCharacters) return false;
	const FString& Raw = Row.CopyBlockText();
	const int32 First = Raw.Find(Literal, ESearchCase::CaseSensitive);
	return First != INDEX_NONE && Raw.Find(Literal, ESearchCase::CaseSensitive, ESearchDir::FromStart, First + 1) == INDEX_NONE;
}
TOptional<FNativeTranscriptHitRange> FindNativeTranscriptHitRange(const FSlateTextLayout& Layout, const FString& Literal)
{
	if (Literal.IsEmpty() || Literal.Len() > 128 || Literal.Contains(TEXT("\n")) || Literal.Contains(TEXT("\r"))) return {};
	TOptional<FNativeTranscriptHitRange> Found;
	int32 Characters = 0, LineIndex = 0;
	for (const auto& Line : Layout.GetLineModels())
	{
		Characters += Line.Text->Len() + 1;
		if (Characters > TranscriptBlockCharacters + 1) return {};
		const int32 Offset = Line.Text->Find(Literal, ESearchCase::CaseSensitive);
		if (Offset != INDEX_NONE)
		{
			if (Found || Line.Text->Find(Literal, ESearchCase::CaseSensitive, ESearchDir::FromStart, Offset + 1) != INDEX_NONE) return {};
			Found = FNativeTranscriptHitRange{LineIndex, FTextRange(Offset, Offset + Literal.Len())};
		}
		++LineIndex;
	}
	return Found;
}
namespace
{
class FTranscriptHitHighlighter final : public ISlateLineHighlighter
{
public:
	FTranscriptHitHighlighter(const TSharedRef<FNativeTranscriptHitState>& InState, const FTranscriptBlockPtr& InRow)
		: State(InState), Row(InRow), Generation(InState->GetGeneration()) {}
#if UE_VERSION_OLDER_THAN(5, 6, 0)
	// UE 5.5 line highlighters receive only a horizontal offset.
	int32 OnPaint(const FPaintArgs& Args, const FTextLayout::FLineView& Line, const float OffsetX, const float Width,
		const FTextBlockStyle& TextStyle, const FGeometry& Geometry, const FSlateRect& Culling, FSlateWindowElementList& Elements,
		int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override
	{ return PaintHighlight(Args, Line, FVector2D(OffsetX, 0), Width, TextStyle, Geometry, Culling, Elements, Layer, Style, bEnabled); }
#else
	int32 OnPaint(const FPaintArgs& Args, const FTextLayout::FLineView& Line, const FVector2D Offset, const float Width,
		const FTextBlockStyle& TextStyle, const FGeometry& Geometry, const FSlateRect& Culling, FSlateWindowElementList& Elements,
		int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override
	{ return PaintHighlight(Args, Line, Offset, Width, TextStyle, Geometry, Culling, Elements, Layer, Style, bEnabled); }
#endif
	int32 PaintHighlight(const FPaintArgs&, const FTextLayout::FLineView& Line, const FVector2D Offset, const float Width,
		const FTextBlockStyle&, const FGeometry& Geometry, const FSlateRect&, FSlateWindowElementList& Elements,
		int32 Layer, const FWidgetStyle& Style, bool bEnabled) const
	{
		const auto Owner = State.Pin();
		if (!Owner || Owner->GetGeneration() != Generation || !Owner->Matches(Row.Pin()) || Width <= 0 || Geometry.Scale <= 0) return Layer;
		const FVector2D Location(Line.Offset.X + Offset.X, Line.Offset.Y + Offset.Y);
		FLinearColor Color = FStyleColors::Primary.GetSpecifiedColor() * Style.GetColorAndOpacityTint(); Color.A *= 0.28f;
		FSlateDrawElement::MakeBox(Elements, ++Layer,
			Geometry.ToPaintGeometry(FVector2D(Width, FMath::Max(Line.Size.Y, Line.TextHeight)) / Geometry.Scale,
				FSlateLayoutTransform(Location / Geometry.Scale)), FAppStyle::GetBrush("WhiteBrush"),
			bEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect, Color);
		return Layer;
	}
private:
	TWeakPtr<FNativeTranscriptHitState> State;
	TWeakPtr<FTranscriptBlock> Row;
	uint64 Generation;
};
class SNativeTranscriptHit final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeTranscriptHit) {} SLATE_END_ARGS()
	void Construct(const FArguments&, const TSharedRef<SWidget>& Content, const FTranscriptBlockPtr& InRow,
		const TSharedRef<FNativeTranscriptHitState>& InState, const TSharedRef<FNativeTranscriptHitLayout>& InLayout)
	{
		SetTag(TEXT("NativeChat.Transcript.Hit")); SetVisibility(EVisibility::SelfHitTestInvisible);
		Row = InRow; State = InState; Layout = InLayout; ChildSlot[Content];
		State->Changed.AddSP(this, &SNativeTranscriptHit::Refresh); Refresh();
	}
	~SNativeTranscriptHit() override
	{ Wake.Stop(); if (State) State->Changed.RemoveAll(this); RemoveOwnHighlight(); }
	bool IsActive() const { return State && State->Matches(Row.Pin()); }
	int32 RangeCount() const { return IsActive() && OwnHighlight ? 1 : 0; }
#if WITH_DEV_AUTOMATION_TESTS
	FGuid MessageForTest() const { const auto Pinned = Row.Pin(); return Pinned ? Pinned->Id.MessageId : FGuid(); }
#endif
	int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override
	{
		const int32 ContentLayer = SCompoundWidget::OnPaint(Args, Geometry, Culling, Elements, Layer, Style, bEnabled);
		if (!IsActive() || Geometry.GetLocalSize().Y <= 0) return ContentLayer;
		FLinearColor Color = FStyleColors::Primary.GetSpecifiedColor() * Style.GetColorAndOpacityTint();
		// Static left accent has no layout footprint or input surface, and remains
		// visible beside opaque user/code panels. No animation or focus movement.
		FSlateDrawElement::MakeBox(Elements, ContentLayer + 1,
			Geometry.ToPaintGeometry(FVector2D(3, Geometry.GetLocalSize().Y), FSlateLayoutTransform()),
			FAppStyle::GetBrush("WhiteBrush"), ESlateDrawEffect::None, Color);
		return ContentLayer + 1;
	}
private:
	void RemoveOwnHighlight()
	{
		if (OwnHighlight) if (auto Pinned = HighlightLayout.Pin())
			if (Pinned->GetLineModels().IsValidIndex(OwnHighlight->LineIndex)) Pinned->RemoveLineHighlight(OwnHighlight.GetValue());
		OwnHighlight.Reset(); HighlightLayout.Reset();
	}
	void Refresh()
	{
		const bool bWasActive = bDisplayedActive;
		RemoveOwnHighlight();
		const auto Block = Row.Pin(); const auto TextLayout = Layout->Layout.Pin();
		if (IsActive() && TextLayout && Block && Layout->DisplayedRevision == Block->TextRevision && NativeTranscriptHitCanHighlight(*Block, State->GetLiteral()))
		{
			if (const auto Range = FindNativeTranscriptHitRange(*TextLayout, State->GetLiteral()))
			{
				// A distinct highlighter identity permits removal of exactly our run,
				// leaving selection, search, underline and other layout highlights intact.
				OwnHighlight.Emplace(Range->Line, Range->Range, -20, MakeShared<FTranscriptHitHighlighter>(State.ToSharedRef(), Block));
				HighlightLayout = TextLayout; TextLayout->AddLineHighlight(OwnHighlight.GetValue());
			}
		}
		bDisplayedActive = IsActive();
		if (bWasActive || bDisplayedActive) { Invalidate(EInvalidateWidgetReason::Paint); Wake.Request(); }
	}
	TWeakPtr<FTranscriptBlock> Row;
	TSharedPtr<FNativeTranscriptHitState> State;
	TSharedPtr<FNativeTranscriptHitLayout> Layout;
	TWeakPtr<FSlateTextLayout> HighlightLayout;
	TOptional<FTextLineHighlight> OwnHighlight;
	bool bDisplayedActive = false;
	FNativeSettingsWake Wake{*this};
};
}
TSharedRef<SWidget> DecorateNativeTranscriptHit(const TSharedRef<SWidget>& Content, const FTranscriptBlockPtr& Row,
	const TSharedRef<FNativeTranscriptHitState>& State, const TSharedRef<FNativeTranscriptHitLayout>& Layout)
{ return SNew(SNativeTranscriptHit, Content, Row, State, Layout); }
#if WITH_DEV_AUTOMATION_TESTS
bool IsNativeTranscriptHitActiveForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeTranscriptHit>(Widget)->IsActive(); }
int32 NativeTranscriptHitRangeCountForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeTranscriptHit>(Widget)->RangeCount(); }
FGuid NativeTranscriptHitMessageForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeTranscriptHit>(Widget)->MessageForTest(); }
#endif
}
