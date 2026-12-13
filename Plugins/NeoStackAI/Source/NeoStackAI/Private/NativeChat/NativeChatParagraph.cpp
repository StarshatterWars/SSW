// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatParagraph.h"

namespace NeoStackNativeChat
{
namespace
{
enum class ELineKind : uint8 { Plain, Block, Container };
bool Space(TCHAR Value) { return Value == TEXT(' ') || Value == TEXT('\t') || Value == TEXT('\r'); }
int32 Indentation(FStringView Line)
{
	int32 Index = 0;
	while (Index < Line.Len() && Line[Index] == TEXT(' ')) ++Index;
	return Index;
}
bool Blank(FStringView Line)
{
	for (TCHAR Character : Line) if (!Space(Character)) return false;
	return true;
}
ELineKind Kind(FStringView Line)
{
	if (Blank(Line)) return ELineKind::Block;
	const int32 Indent = Indentation(Line);
	if (Indent >= 4 || (Indent < Line.Len() && Line[Indent] == TEXT('\t'))) return ELineKind::Container;
	Line = Line.Mid(Indent);
	const auto SpaceAfter = [Line](int32 Index) { return Index >= Line.Len() || Space(Line[Index]); };
	if (Line[0] == TEXT('>')) return ELineKind::Container;
	if ((Line[0] == TEXT('-') || Line[0] == TEXT('+') || Line[0] == TEXT('*')) && SpaceAfter(1)) return ELineKind::Container;
	int32 Digits = 0;
	while (Digits < Line.Len() && Line[Digits] >= TEXT('0') && Line[Digits] <= TEXT('9') && Digits < 9) ++Digits;
	if (Digits > 0 && Digits < Line.Len() && (Line[Digits] == TEXT('.') || Line[Digits] == TEXT(')')) && SpaceAfter(Digits + 1)) return ELineKind::Container;
	int32 Heading = 0;
	while (Heading < Line.Len() && Line[Heading] == TEXT('#') && Heading < 6) ++Heading;
	if (Heading > 0 && SpaceAfter(Heading)) return ELineKind::Block;
	if (Line[0] == TEXT('<')) return ELineKind::Block;
	for (TCHAR Character : Line) if (Character == TEXT('|')) return ELineKind::Block;
	if (Line.Len() >= 3 && ((Line[0] == TEXT('`') && Line[1] == TEXT('`') && Line[2] == TEXT('`'))
		|| (Line[0] == TEXT('~') && Line[1] == TEXT('~') && Line[2] == TEXT('~')))) return ELineKind::Block;
	if (Line[0] == TEXT('-') || Line[0] == TEXT('=') || Line[0] == TEXT('*') || Line[0] == TEXT('_'))
	{
		int32 Markers = 0; bool OnlyMarkers = true;
		for (TCHAR Character : Line)
		{
			if (Character == Line[0]) ++Markers;
			else if (!Space(Character)) { OnlyMarkers = false; break; }
		}
		if (OnlyMarkers && (Markers >= 3 || Line[0] == TEXT('-') || Line[0] == TEXT('='))) return ELineKind::Block;
	}
	return ELineKind::Plain;
}
void BeginLine(FNativeParagraphState& State, FStringView Line)
{
	const int32 Indent = Indentation(Line);
	const FStringView Text = Line.Mid(Indent);
	int32 Markers = 0;
	const TCHAR Marker = !Text.IsEmpty() && (Text[0] == TEXT('`') || Text[0] == TEXT('~')) ? Text[0] : 0;
	while (Marker && Markers < Text.Len() && Text[Markers] == Marker) ++Markers;
	if (State.Fence)
	{
		if (Indent <= 3 && Marker == State.Fence && Markers >= State.FenceLength && Blank(Text.Mid(Markers)))
		{ State.Fence = 0; State.FenceLength = 0; }
		State.bPlain = false; State.bContainer = false; return;
	}
	if (Indent <= 3 && Markers >= 3)
	{
		State.Fence = Marker; State.FenceLength = Markers; State.bPlain = false; State.bContainer = false; return;
	}
	if (Blank(Line)) { State.bPlain = false; State.bContainer = false; return; }
	const ELineKind Type = Kind(Line);
	if (Type != ELineKind::Plain) State.bContainer = Type == ELineKind::Container;
	State.bPlain = Type == ELineKind::Plain && !State.bContainer;
}
int32 LineEnd(FStringView Source, int32 Start)
{
	int32 End = Start;
	while (End < Source.Len() && Source[End] != TEXT('\n')) ++End;
	return End;
}
bool StartsContinuation(FNativeParagraphState State, FStringView Line)
{
	const bool PreviousPlain = State.bPlain && !State.Fence;
	if (State.bLineStart) BeginLine(State, Line);
	// A structural-looking fragment is intentionally left separate even when
	// its raw line began in an earlier segment: this does not invent inline or
	// container parsing across independently shaped Slate widgets.
	else if (Kind(Line) != ELineKind::Plain) State.bPlain = false;
	return PreviousPlain && State.bPlain && !State.Fence && !Line.IsEmpty();
}
}

FNativeParagraphSegment InspectNativeParagraphSegment(FStringView Source, FNativeParagraphState Before)
{
	FNativeParagraphSegment Result; Result.End = Before;
	Result.InspectedCharacters = Source.Len();
	int32 Start = 0;
	while (Start < Source.Len())
	{
		const int32 End = LineEnd(Source, Start);
		const auto Line = Source.Mid(Start, End - Start);
		if (Start == 0) Result.bContinuesBefore = StartsContinuation(Result.End, Line);
		if (Result.End.bLineStart) BeginLine(Result.End, Line);
		else if (Kind(Line) != ELineKind::Plain) Result.End.bPlain = false;
		Result.End.bLineStart = End < Source.Len();
		Start = End + 1;
	}
	return Result;
}
}
