// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

namespace NeoStackNativeChat::Terminal
{
// A terminal grid, not a transcript. The parser is incremental across arbitrary
// UTF-8/VT packet boundaries. No OSC command can open a URL or write a clipboard.
struct FCell
{
	uint32 Glyph = ' ';
	uint32 Combining = 0;
	FColor Foreground{212, 212, 212};
	FColor Background{26, 26, 26};
	uint8 Width = 1;
	bool bBold = false, bUnderline = false, bInverse = false;
};
using FLine = TArray<FCell>;

struct FSnapshot
{
	TArray<FLine> Lines;
	FIntPoint Cursor{0, 0};
	int32 Columns = 80, Rows = 24, HistoryLines = 0, ScrollOffset = 0;
	uint64 Revision = 0;
	bool bCursorVisible = true, bAlternate = false, bApplicationCursor = false, bBracketedPaste = false;
	FString Title;
};

class FScreen
{
public:
	static constexpr int32 MaxColumns = 240, MaxRows = 100;
	static constexpr int32 MaxHistoryLines = 2000, MaxHistoryCells = 160000;
	FScreen(int32 Columns = 80, int32 Rows = 24);
	void Reset();
	void Resize(int32 Columns, int32 Rows);
	void Feed(TConstArrayView<uint8> Bytes);
	FSnapshot Snapshot(int32 ScrollOffset = 0) const;
	FString TakeReplies();
	int32 HistoryCount() const { return History.Num() - HistoryHead; }
	int32 RetainedCells() const;
	static FString Text(const FLine& Line, int32 Start = 0, int32 End = MAX_int32);
	static void AppendCodepoint(FString& Text, uint32 Codepoint);

private:
	enum class EParse : uint8 { Ground, Escape, Csi, String, StringEscape, Charset };
	int32 Columns = 80, Rows = 24, X = 0, Y = 0, SavedX = 0, SavedY = 0, Top = 0, Bottom = 23;
	TArray<FLine> Grid, Primary, History;
	int32 PrimaryX = 0, PrimaryY = 0, HistoryHead = 0, HistoryCells = 0;
	FCell Style, SavedStyle, PrimaryStyle;
	bool bAlternate = false, bWrap = true, bPendingWrap = false, bOrigin = false;
	bool bInsert = false, bCursorVisible = true, bApplicationCursor = false, bBracketedPaste = false;
	EParse Parse = EParse::Ground;
	TArray<int32, TInlineAllocator<32>> Params;
	int32 Number = 0, SequenceLength = 0;
	bool bPrivate = false, bSecondary = false, bSequenceInvalid = false, bOsc = false;
	FString StringValue, Title, Replies;
	uint32 UtfValue = 0, UtfMinimum = 0;
	int32 UtfRemaining = 0;
	uint64 Revision = 0;
	FLine BlankLine() const;
	FCell Blank() const;
	void Byte(uint8 Value);
	void Control(uint8 Value);
	void Put(uint32 Value);
	void Execute(uint8 Final);
	void Rendition();
	void Scroll(int32 Count, bool bDown = false);
	void Remember(FLine&& Line);
	void Index(bool bReverse = false);
	void Clear(int32 Row, int32 Start, int32 End);
	void Repair(FLine& Line);
	void Alternate(bool bEnable, bool bSave);
	void FinishString();
	void Reply(const FString& Value);
	int32 Param(int32 Index, int32 Default = 1) const;
};

struct FPaste
{
	FString Text;
	bool bMultiline = false;
	FText Error;
};
FPaste PreparePaste(const FString& Clipboard);
FString EncodePaste(const FPaste& Paste, bool bBracketed);
FString EncodeKey(const FName& Key, bool bControl, bool bAlt, bool bShift, bool bApplicationCursor);
bool ValidateCommand(const FString& Command);
}
