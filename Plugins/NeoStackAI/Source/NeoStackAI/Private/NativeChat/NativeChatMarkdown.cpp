// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatMarkdown.h"
#include "NeoStackUrl.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Text/SlateTextRun.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Framework/Text/SlateHyperlinkRun.h"
#include "Framework/Text/SlateWidgetRun.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"
#include "HAL/PlatformProcess.h"

namespace NeoStackNativeChat
{
namespace
{
struct FSpan { FString Text, Link; FTextBlockStyle Style; uint8 ChecklistState = 0; };

enum class ELineBoundary : uint8 { Prose, Block, Container };

ELineBoundary LineBoundary(const FString& Line)
{
	int32 Indent = 0;
	while (Line.IsValidIndex(Indent) && Line[Indent] == TEXT(' ')) ++Indent;
	// Indented/list/quote continuations stay literal. Only ordinary prose lines
	// are joined; this is not a container parser.
	if (Indent >= 4 || (Line.IsValidIndex(Indent) && Line[Indent] == TEXT('\t'))) return ELineBoundary::Container;
	const FString Text = Line.Mid(Indent);
	if (Text.IsEmpty()) return ELineBoundary::Block;
	if (Text[0] == TEXT('>')) return ELineBoundary::Container;
	const auto SpaceAfter = [&Text](int32 Index) { return !Text.IsValidIndex(Index) || Text[Index] == TEXT(' ') || Text[Index] == TEXT('\t'); };
	if ((Text[0] == TEXT('-') || Text[0] == TEXT('+') || Text[0] == TEXT('*')) && SpaceAfter(1)) return ELineBoundary::Container;
	int32 Digits = 0;
	while (Text.IsValidIndex(Digits) && Text[Digits] >= TEXT('0') && Text[Digits] <= TEXT('9') && Digits < 9) ++Digits;
	if (Digits > 0 && Text.IsValidIndex(Digits) && (Text[Digits] == TEXT('.') || Text[Digits] == TEXT(')')) && SpaceAfter(Digits + 1)) return ELineBoundary::Container;
	int32 Heading = 0;
	while (Text.IsValidIndex(Heading) && Text[Heading] == TEXT('#') && Heading < 6) ++Heading;
	if (Heading > 0 && SpaceAfter(Heading)) return ELineBoundary::Block;
	if (Text.StartsWith(TEXT("```")) || Text.StartsWith(TEXT("~~~")) || Text[0] == TEXT('<') || Text.Contains(TEXT("|"))) return ELineBoundary::Block;
	// Preserve setext/thematic boundaries even when the renderer leaves
	// an unsupported form literal. A paragraph join must not swallow its syntax.
	if (Text[0] == TEXT('-') || Text[0] == TEXT('=') || Text[0] == TEXT('*') || Text[0] == TEXT('_'))
	{
		int32 Markers = 0; bool OnlyMarkers = true;
		for (TCHAR Character : Text)
		{
			if (Character == Text[0]) ++Markers;
			else if (Character != TEXT(' ') && Character != TEXT('\t')) { OnlyMarkers = false; break; }
		}
		if (OnlyMarkers && (Markers >= 3 || Text[0] == TEXT('-') || Text[0] == TEXT('='))) return ELineBoundary::Block;
	}
	return ELineBoundary::Prose;
}

TArray<uint8> ClosedCodeSpanMask(const FString& Source, const TArray<FTextRange>& Ranges)
{
	TArray<uint8> Mask;
	if (!Source.Contains(TEXT("`"))) return Mask;
	Mask.SetNumZeroed(Source.Len() + 1);
	// Block boundaries take precedence over inline code. A delimiter on a
	// heading/list/blank/etc. line cannot close an earlier paragraph's span.
	// Ordinary prose lines still share one span limit, including soft breaks.
	TArray<int32> SpanLimits; SpanLimits.SetNumUninitialized(Ranges.Num());
	bool bNextProse = false;
	for (int32 Line = Ranges.Num() - 1; Line >= 0; --Line)
	{
		const FTextRange& Range = Ranges[Line];
		const bool bProse = LineBoundary(Source.Mid(Range.BeginIndex, Range.Len())) == ELineBoundary::Prose;
		SpanLimits[Line] = bProse && bNextProse ? SpanLimits[Line + 1] : Range.EndIndex;
		bNextProse = bProse;
	}
	int32 LineIndex = 0;
	for (int32 Index = 0; Index < Source.Len();)
	{
		if (Source[Index] == TEXT('\\') && Source.IsValidIndex(Index + 1)) { Index += 2; continue; }
		if (Source[Index] != TEXT('`')) { ++Index; continue; }
		int32 Count = 1;
		while (Source.IsValidIndex(Index + Count) && Source[Index + Count] == TEXT('`')) ++Count;
		while (Ranges.IsValidIndex(LineIndex + 1) && Index >= Ranges[LineIndex + 1].BeginIndex) ++LineIndex;
		const int32 SpanLimit = SpanLimits.IsValidIndex(LineIndex) ? SpanLimits[LineIndex] : Source.Len();
		int32 End = Index + Count;
		for (; End < SpanLimit; ++End)
		{
			if (Source[End] != TEXT('`')) continue;
			int32 Closing = 1;
			while (Source.IsValidIndex(End + Closing) && Source[End + Closing] == TEXT('`')) ++Closing;
			if (Closing == Count) break;
			End += Closing - 1;
		}
		if (End < SpanLimit)
		{
			for (int32 Content = Index + Count; Content < End; ++Content) Mask[Content] = 1;
			Index = End + Count;
		}
		else Index += Count;
	}
	return Mask;
}

TArray<FString> DisplayLines(const FString& Source, bool bCode)
{
	TArray<FTextRange> Ranges; FTextRange::CalculateLineRangesFromString(Source, Ranges);
	const TArray<uint8> CodeMask = bCode ? TArray<uint8>() : ClosedCodeSpanMask(Source, Ranges);
	const auto InCode = [&CodeMask](int32 Offset) { return CodeMask.IsValidIndex(Offset) && CodeMask[Offset] != 0; };
	TArray<FString> Result;
	FString Paragraph;
	bool bContainer = false;
	auto Flush = [&] { if (!Paragraph.IsEmpty()) { Result.Add(MoveTemp(Paragraph)); Paragraph.Reset(); } };
	for (int32 LineIndex = 0; LineIndex < Ranges.Num(); ++LineIndex)
	{
		const FTextRange& Range = Ranges[LineIndex];
		FString Line = Source.Mid(Range.BeginIndex, Range.Len());
		if (bCode) { Result.Add(MoveTemp(Line)); continue; }
		const bool bStartsInsideCode = InCode(Range.BeginIndex), bCodeBreak = InCode(Range.EndIndex);
		if (!bStartsInsideCode && Line.TrimStartAndEnd().IsEmpty())
		{
			Flush(); bContainer = false; Result.Add(MoveTemp(Line)); continue;
		}
		const ELineBoundary Boundary = bStartsInsideCode ? ELineBoundary::Prose : LineBoundary(Line);
		if (Boundary != ELineBoundary::Prose || bContainer)
		{
			Flush();
			if (Boundary != ELineBoundary::Prose) bContainer = Boundary == ELineBoundary::Container;
			Result.Add(MoveTemp(Line)); continue;
		}
		// CommonMark prose soft breaks become one display space. The raw Source
		// remains the marshaller/copy value; no canonical text or offsets change.
		bool bProseContinues = false;
		if (Ranges.IsValidIndex(LineIndex + 1))
		{
			const auto& Next = Ranges[LineIndex + 1];
			const FString NextLine = Source.Mid(Next.BeginIndex, Next.Len());
			bProseContinues = bCodeBreak || (!NextLine.TrimStartAndEnd().IsEmpty() && LineBoundary(NextLine) == ELineBoundary::Prose);
		}
		int32 Spaces = 0, Slashes = 0;
		for (int32 Index = Line.Len() - 1; Index >= 0 && Line[Index] == TEXT(' '); --Index) ++Spaces;
		for (int32 Index = Line.Len() - 1; Index >= 0 && Line[Index] == TEXT('\\'); --Index) ++Slashes;
		// A backslash at paragraph/block end is literal (CommonMark 6.7).
		// Only consume a hard-break marker when another prose line follows.
		const bool bHardBreak = bProseContinues && !bCodeBreak && (Spaces >= 2 || (Slashes % 2) != 0);
		if (bProseContinues && !bCodeBreak && (Slashes % 2) != 0) Line.LeftChopInline(1);
		int32 Begin = 0, End = Line.Len();
		while (!bStartsInsideCode && Begin < End && (Line[Begin] == TEXT(' ') || Line[Begin] == TEXT('\t'))) ++Begin;
		while (!bCodeBreak && End > Begin && (Line[End - 1] == TEXT(' ') || Line[End - 1] == TEXT('\t'))) --End;
		Line = Line.Mid(Begin, End - Begin);
		if (!Paragraph.IsEmpty()) Paragraph.AppendChar(TEXT(' '));
		Paragraph += Line;
		if (bHardBreak) Flush();
	}
	Flush();
	return Result;
}

class FNativeChecklistRun final : public FSlateWidgetRun
{
public:
	FNativeChecklistRun(const TSharedRef<FTextLayout>& Layout, const FRunInfo& Info, const TSharedRef<const FString>& Text,
		const FWidgetRunInfo& Widget, const FTextRange& Range, TCHAR InMarker)
		: FSlateWidgetRun(Layout, Info, Text, Widget, Range), Marker(InMarker) {}
	FNativeChecklistRun(const FNativeChecklistRun&) = default;
	virtual void AppendTextTo(FString& AppendedText) const override { AppendedText.AppendChar(Marker); }
	virtual void AppendTextTo(FString& AppendedText, const FTextRange& PartialRange) const override
	{
		check(GetTextRange().BeginIndex <= PartialRange.BeginIndex && GetTextRange().EndIndex >= PartialRange.EndIndex);
		if (!PartialRange.IsEmpty()) AppendedText.AppendChar(Marker);
	}
	virtual TSharedRef<IRun> Clone() const override { return MakeShared<FNativeChecklistRun>(*this); }
private:
	TCHAR Marker;
};

bool IsMarkdownEscape(TCHAR Character)
{
	// CommonMark only escapes ASCII punctuation. Treating every backslash as
	// markup corrupts ordinary Windows paths, even in otherwise plain prose.
	return (Character >= TEXT('!') && Character <= TEXT('/'))
		|| (Character >= TEXT(':') && Character <= TEXT('@'))
		|| (Character >= TEXT('[') && Character <= TEXT('`'))
		|| (Character >= TEXT('{') && Character <= TEXT('~'));
}

int32 MarkerEnd(const FString& Source, int32 Start, const FString& Marker)
{
	for (int32 Index = Start; Index + Marker.Len() <= Source.Len(); ++Index)
	{
		if (Source[Index] == TEXT('\\') && Source.IsValidIndex(Index + 1) && IsMarkdownEscape(Source[Index + 1])) { ++Index; continue; }
		if (Source.Mid(Index, Marker.Len()) == Marker && Index > Start && !FChar::IsWhitespace(Source[Index - 1]))
		{
			if (Marker[0] == TEXT('_') && Source.IsValidIndex(Index + Marker.Len()) && FChar::IsAlnum(Source[Index + Marker.Len()])) continue;
			return Index;
		}
	}
	return INDEX_NONE;
}

bool ReadLink(const FString& Source, int32 Start, int32& LabelEnd, int32& End, FString& Url)
{
	int32 Brackets = 1; LabelEnd = INDEX_NONE;
	for (int32 Index = Start + 1; Index < Source.Len(); ++Index)
	{
		if (Source[Index] == TEXT('\\') && Source.IsValidIndex(Index + 1) && IsMarkdownEscape(Source[Index + 1])) { ++Index; continue; }
		if (Source[Index] == TEXT('[')) ++Brackets;
		if (Source[Index] == TEXT(']') && --Brackets == 0) { LabelEnd = Index; break; }
	}
	if (LabelEnd == INDEX_NONE || !Source.IsValidIndex(LabelEnd + 1) || Source[LabelEnd + 1] != TEXT('(')) return false;
	int32 Parens = 1;
	for (int32 Index = LabelEnd + 2; Index < Source.Len(); ++Index)
	{
		const TCHAR Character = Source[Index];
		if (Character == TEXT('\\') && Source.IsValidIndex(Index + 1) && IsMarkdownEscape(Source[Index + 1])) { Url.AppendChar(Source[++Index]); continue; }
		if (FChar::IsWhitespace(Character)) return false; // Optional titles are kept literally, not partially consumed.
		if (Character == TEXT('(')) ++Parens;
		if (Character == TEXT(')') && --Parens == 0) { End = Index; return !Url.IsEmpty(); }
		Url.AppendChar(Character);
	}
	return false;
}

void Inline(const FString& Source, const FTextBlockStyle& Style, TArray<FSpan>& Spans, int32 CodeSize, int32 Depth = 0)
{
	if (Depth > 8) { Spans.Add({Source, {}, Style}); return; }
	FString Plain;
	auto Flush = [&] { if (!Plain.IsEmpty()) { Spans.Add({MoveTemp(Plain), {}, Style}); Plain.Reset(); } };
	for (int32 Index = 0; Index < Source.Len();)
	{
		if (Source[Index] == TEXT('\\') && Index + 1 < Source.Len() && IsMarkdownEscape(Source[Index + 1])) { Plain.AppendChar(Source[Index + 1]); Index += 2; continue; }
		if (Source[Index] == TEXT('['))
		{
			int32 LabelEnd, LinkEnd; FString Url;
			if (ReadLink(Source, Index, LabelEnd, LinkEnd, Url))
			{
				// Unsupported destinations stay visible in full, with no external action.
				if (!Url.StartsWith(TEXT("https://")) && !Url.StartsWith(TEXT("http://"))) { Plain += Source.Mid(Index, LinkEnd + 1 - Index); Index = LinkEnd + 1; continue; }
				Flush(); auto LinkStyle = Style; LinkStyle.SetColorAndOpacity(FStyleColors::Primary);
				TArray<FSpan> Label; Inline(Source.Mid(Index + 1, LabelEnd - Index - 1), LinkStyle, Label, CodeSize, Depth + 1);
				for (auto& Span : Label) { Span.Link = Url; Spans.Add(MoveTemp(Span)); }
				Index = LinkEnd + 1; continue;
			}
		}
		if (Source[Index] == TEXT('`'))
		{
			int32 Count = 1; while (Source.IsValidIndex(Index + Count) && Source[Index + Count] == TEXT('`')) ++Count;
			int32 End = Index + Count;
			for (; End < Source.Len(); ++End)
			{
				if (Source[End] != TEXT('`')) continue;
				int32 Closing = 1; while (Source.IsValidIndex(End + Closing) && Source[End + Closing] == TEXT('`')) ++Closing;
				if (Closing == Count) break;
				End += Closing - 1;
			}
			if (End < Source.Len())
			{
				Flush(); auto CodeStyle = Style; CodeStyle.SetFont(FNativeChatStyle::MonospaceFont(CodeSize)); CodeStyle.SetColorAndOpacity(FStyleColors::AccentOrange);
				FString Text = Source.Mid(Index + Count, End - Index - Count);
				if (Text.Len() > 1 && Text.StartsWith(TEXT(" ")) && Text.EndsWith(TEXT(" ")) && !Text.TrimStartAndEnd().IsEmpty()) Text = Text.Mid(1, Text.Len() - 2);
				Spans.Add({MoveTemp(Text), {}, CodeStyle}); Index = End + Count; continue;
			}
			Plain += Source.Mid(Index, Count); Index += Count; continue;
		}
		FString Marker;
		if (Source.Mid(Index, 2) == TEXT("**")) Marker = TEXT("**");
		else if (Source[Index] == TEXT('*')) Marker = TEXT("*");
		else if (Source[Index] == TEXT('_') && (Index == 0 || !FChar::IsAlnum(Source[Index - 1]))) Marker = Source.Mid(Index, 2) == TEXT("__") ? TEXT("__") : TEXT("_");
		if (!Marker.IsEmpty() && Source.IsValidIndex(Index + Marker.Len()) && !FChar::IsWhitespace(Source[Index + Marker.Len()]))
		{
			const int32 End = MarkerEnd(Source, Index + Marker.Len(), Marker);
			if (End > Index + Marker.Len())
			{
				Flush(); auto Emphasis = Style;
				const FString Text = Source.Mid(Index + Marker.Len(), End - Index - Marker.Len());
				Emphasis.Font.TypefaceFontName = Marker.Len() == 2 ? FName("Bold") : FName("Italic");
				Inline(Text, Emphasis, Spans, CodeSize, Depth + 1);
				Index = End + Marker.Len(); continue;
			}
		}
		Plain.AppendChar(Source[Index++]);
	}
	Flush();
}

void CodeLine(const FString& Line, const FTextBlockStyle& Style, TArray<FSpan>& Spans)
{
	static const TSet<FString> Keywords = {TEXT("if"),TEXT("else"),TEXT("return"),TEXT("class"),TEXT("struct"),TEXT("const"),TEXT("void"),TEXT("int"),TEXT("float"),TEXT("bool"),TEXT("auto"),TEXT("for"),TEXT("while"),TEXT("switch"),TEXT("case"),TEXT("public"),TEXT("private"),TEXT("static"),TEXT("new"),TEXT("true"),TEXT("false"),TEXT("nullptr"),TEXT("null"),TEXT("def"),TEXT("import"),TEXT("from"),TEXT("fn"),TEXT("let"),TEXT("mut"),TEXT("pub"),TEXT("use"),TEXT("function"),TEXT("local"),TEXT("end"),TEXT("then"),TEXT("export"),TEXT("async"),TEXT("await")};
	for (int32 Index = 0; Index < Line.Len();)
	{
		int32 End = Index + 1; auto TokenStyle = Style;
		if (Line.Mid(Index, 2) == TEXT("//") || Line.Mid(Index, 2) == TEXT("--") || Line[Index] == TEXT('#'))
		{ End = Line.Len(); TokenStyle.SetColorAndOpacity(FSlateColor::UseSubduedForeground()); }
		else if (Line[Index] == TEXT('"') || Line[Index] == TEXT('\''))
		{
			const TCHAR Quote = Line[Index];
			while (End < Line.Len()) { if (Line[End] == TEXT('\\')) { End = FMath::Min(End + 2, Line.Len()); continue; } if (Line[End++] == Quote) break; }
			TokenStyle.SetColorAndOpacity(FStyleColors::AccentGreen);
		}
		else if (FChar::IsAlnum(Line[Index]) || Line[Index] == TEXT('_'))
		{
			while (End < Line.Len() && (FChar::IsAlnum(Line[End]) || Line[End] == TEXT('_') || Line[End] == TEXT('.'))) ++End;
			if (FChar::IsDigit(Line[Index])) TokenStyle.SetColorAndOpacity(FStyleColors::AccentOrange);
			else if (Keywords.Contains(Line.Mid(Index, End - Index))) TokenStyle.SetColorAndOpacity(FStyleColors::AccentBlue);
		}
		Spans.Add({Line.Mid(Index, End - Index), {}, TokenStyle}); Index = End;
	}
}
}

void FNativeMarkdownMarshaller::SetText(const FString& Source, FTextLayout& Layout)
{
	Original = Source;
	const FTextBlockStyle Default = static_cast<FSlateTextLayout&>(Layout).GetDefaultTextStyle();
	const TArray<FString> SourceLines = DisplayLines(Source, bCode);
	TArray<FTextLayout::FNewLineData> Lines;
	for (const FString& SourceLine : SourceLines)
	{
		FString Line = SourceLine;
		FTextBlockStyle Style = Default;
		TArray<FSpan> Spans;
		if (bCode) { Style.SetFont(FNativeChatStyle::MonospaceFont(CodeSize)); CodeLine(Line, Style, Spans); }
		else
		{
			int32 Heading = 0; while (Heading < Line.Len() && Line[Heading] == TEXT('#') && Heading < 6) ++Heading;
			if (Heading > 0 && Line.IsValidIndex(Heading) && Line[Heading] == TEXT(' '))
			{
				static const int32 Sizes[] = {13, 12, 11, 10, 10, 10};
				Style.Font = FNativeChatStyle::Font(Sizes[Heading - 1] + ReadingSize - 10, true); Line.RightChopInline(Heading + 1);
			}
			else
			{
				int32 Indent = 0; while (Line.IsValidIndex(Indent) && (Line[Indent] == TEXT(' ') || Line[Indent] == TEXT('\t'))) ++Indent;
				if (Line.IsValidIndex(Indent + 1) && (Line[Indent] == TEXT('-') || Line[Indent] == TEXT('*') || Line[Indent] == TEXT('+')) && Line[Indent + 1] == TEXT(' '))
				{
					FString Body = Line.Mid(Indent + 2), Bullet = TEXT("•  ");
					const uint8 Checklist = Body.StartsWith(TEXT("[ ] ")) ? 1 : Body.StartsWith(TEXT("[x] "), ESearchCase::IgnoreCase) ? 2 : 0;
					if (Checklist)
					{
						if (Indent) Spans.Add({Line.Left(Indent), {}, Style});
						Spans.Add({Checklist == 2 ? TEXT("☑") : TEXT("☐"), {}, Style, Checklist});
						Line = TEXT("  ") + Body.Mid(4);
					}
					else Line = Line.Left(Indent) + Bullet + Body;
				}
				else if (Line.Mid(Indent, 2) == TEXT("> ")) { Line = Line.Left(Indent) + TEXT("│  ") + Line.Mid(Indent + 2); Style.SetColorAndOpacity(FSlateColor::UseSubduedForeground()); }
			}
			Inline(Line, Style, Spans, CodeSize);
		}
		TSharedRef<FString> Model = MakeShared<FString>();
		TArray<TSharedRef<IRun>> Runs;
		for (const FSpan& Span : Spans)
		{
			const int32 Begin = Model->Len();
			// UE widget decorators use a non-breaking-space model placeholder so
			// paragraph shaping never asks a font to resolve the embedded artwork.
			if (Span.ChecklistState) Model->AppendChar(TEXT('\u00a0')); else *Model += Span.Text;
			const FTextRange TextRange(Begin, Model->Len());
			if (Span.ChecklistState)
			{
				// Use Slate's vector checkbox artwork, independent of platform glyph
				// coverage. This is recorded Markdown, so the marker cannot be edited.
				const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
				const auto& CheckStyle = FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("Checkbox");
				const float Side = float(Span.Style.Font.Size) + 2.0f;
				const auto Marker = SNew(SBox).WidthOverride(Side).HeightOverride(Measure->GetMaxCharacterHeight(Span.Style.Font))
					.VAlign(VAlign_Center).Visibility(EVisibility::HitTestInvisible)
					[SNew(SOverlay)
						+ SOverlay::Slot()[SNew(SImage).Image(&CheckStyle.BackgroundImage).DesiredSizeOverride(FVector2D(Side, Side))]
						+ SOverlay::Slot()[SNew(SImage).Image(Span.ChecklistState == 2 ? &CheckStyle.CheckedImage : &CheckStyle.UncheckedImage)
							.DesiredSizeOverride(FVector2D(Side, Side))]];
				FRunInfo Info(TEXT("checklist")); Info.MetaData.Add(TEXT("checked"), Span.ChecklistState == 2 ? TEXT("true") : TEXT("false"));
				Runs.Add(MakeShared<FNativeChecklistRun>(Layout.AsShared(), Info, Model,
					FSlateWidgetRun::FWidgetRunInfo(Marker, Measure->GetBaseline(Span.Style.Font)), TextRange, Span.Text[0]));
			}
			else if (Span.Link.StartsWith(TEXT("https://")) || Span.Link.StartsWith(TEXT("http://")))
			{
				FRunInfo Info(TEXT("a")); Info.MetaData.Add(TEXT("href"), Span.Link);
				FHyperlinkStyle LinkStyle = FAppStyle::Get().GetWidgetStyle<FHyperlinkStyle>("Hyperlink");
				LinkStyle.SetTextStyle(Span.Style);
				Runs.Add(FSlateHyperlinkRun::Create(Info, Model, LinkStyle,
					FSlateHyperlinkRun::FOnClick::CreateLambda([](const FSlateHyperlinkRun::FMetadata& Data)
					{ if (const FString* Url = Data.Find(TEXT("href"))) NeoStackUrl::Open(*Url); }),
					FSlateHyperlinkRun::FOnGenerateTooltip(), FSlateHyperlinkRun::FOnGetTooltipText(), TextRange));
			}
			else Runs.Add(FSlateTextRun::Create(FRunInfo(), Model, Span.Style, TextRange));
		}
		if (Runs.IsEmpty()) Runs.Add(FSlateTextRun::Create(FRunInfo(), Model, Style));
		Lines.Emplace(Model, MoveTemp(Runs));
	}
	Layout.AddLines(Lines);
}
}
