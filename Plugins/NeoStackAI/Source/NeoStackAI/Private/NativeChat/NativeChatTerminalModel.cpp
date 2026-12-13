// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatTerminalModel.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatTerminalModel"

namespace NeoStackNativeChat::Terminal
{
namespace
{
FColor Palette(int32 Index)
{
	static const FColor Colors[] = {
		{26,26,26},{205,49,49},{13,188,121},{229,229,16},{36,114,200},{188,63,188},{17,168,205},{229,229,229},
		{102,102,102},{241,76,76},{35,209,139},{245,245,67},{59,142,234},{214,112,214},{41,184,219},{255,255,255}};
	Index = FMath::Clamp(Index, 0, 255);
	if (Index < 16) return Colors[Index];
	if (Index >= 232) { const uint8 V = 8 + (Index - 232) * 10; return FColor(V,V,V); }
	Index -= 16;
	auto Cube = [](int32 V) -> uint8 { return V ? 55 + V * 40 : 0; };
	return FColor(Cube(Index / 36), Cube((Index / 6) % 6), Cube(Index % 6));
}
bool Combining(uint32 C)
{
	return (C >= 0x300 && C <= 0x36f) || (C >= 0x1ab0 && C <= 0x1aff)
		|| (C >= 0x1dc0 && C <= 0x1dff) || (C >= 0xfe00 && C <= 0xfe0f) || C == 0x200d;
}
int32 Width(uint32 C)
{
	return C >= 0x1100 && (C <= 0x115f || C == 0x2329 || C == 0x232a || (C >= 0x2e80 && C <= 0xa4cf)
		|| (C >= 0xac00 && C <= 0xd7a3) || (C >= 0xf900 && C <= 0xfaff) || (C >= 0xfe10 && C <= 0xfe6f)
		|| (C >= 0xff01 && C <= 0xff60) || (C >= 0xffe0 && C <= 0xffe6) || (C >= 0x1f300 && C <= 0x1faff)
		|| (C >= 0x20000 && C <= 0x3ffff)) ? 2 : 1;
}
}
FScreen::FScreen(int32 InColumns, int32 InRows)
{
	Columns = FMath::Clamp(InColumns, 2, MaxColumns); Rows = FMath::Clamp(InRows, 2, MaxRows); Reset();
}
FCell FScreen::Blank() const { FCell C = Style; C.Glyph = ' '; C.Combining = 0; C.Width = 1; return C; }
FLine FScreen::BlankLine() const { FLine Line; Line.Init(Blank(), Columns); return Line; }
void FScreen::Reset()
{
	Style = FCell(); SavedStyle = Style; X = Y = SavedX = SavedY = Top = 0; Bottom = Rows - 1;
	Primary.Reset(); History.Reset(); HistoryHead = HistoryCells = 0;
	bAlternate = bPendingWrap = bOrigin = bInsert = bApplicationCursor = bBracketedPaste = false;
	bWrap = bCursorVisible = true; Parse = EParse::Ground; UtfRemaining = 0; Params.Reset();
	Title.Reset(); StringValue.Reset(); Replies.Reset(); Grid.Reset();
	for (int32 R = 0; R < Rows; ++R) Grid.Add(BlankLine()); ++Revision;
}
void FScreen::Repair(FLine& Line)
{
	for (int32 C = 0; C < Line.Num(); ++C)
	{
		if ((Line[C].Width == 0 && (C == 0 || Line[C-1].Width != 2))
			|| (Line[C].Width == 2 && (C+1 >= Line.Num() || Line[C+1].Width != 0))) Line[C] = Blank();
	}
}
void FScreen::Resize(int32 InColumns, int32 InRows)
{
	InColumns = FMath::Clamp(InColumns, 2, MaxColumns); InRows = FMath::Clamp(InRows, 2, MaxRows);
	if (InColumns == Columns && InRows == Rows) return;
	Columns = InColumns; Rows = InRows;
	auto Fit = [&](TArray<FLine>& Lines,int32& CursorRow,bool bHistory)
	{
		const int32 Shift=FMath::Min(Lines.Num(),FMath::Max(0,CursorRow-Rows+1));
		for(int32 I=0;I<Shift;++I)if(bHistory)Remember(MoveTemp(Lines[I]));
		if(Shift){Lines.RemoveAt(0,Shift,EAllowShrinking::No);CursorRow-=Shift;}
		for (auto& Line : Lines) { const int32 Previous = Line.Num(); Line.SetNum(Columns); for (int32 C=Previous; C<Columns; ++C) Line[C]=Blank(); Repair(Line); }
		if (Lines.Num() > Rows) Lines.SetNum(Rows);
		while (Lines.Num() < Rows) Lines.Add(BlankLine());
	};
	Fit(Grid,Y,!bAlternate); if (bAlternate) Fit(Primary,PrimaryY,true);
	X = FMath::Clamp(X,0,Columns-1); Y = FMath::Clamp(Y,0,Rows-1);
	PrimaryX = FMath::Clamp(PrimaryX,0,Columns-1); PrimaryY = FMath::Clamp(PrimaryY,0,Rows-1);
	Top = 0; Bottom = Rows-1; bPendingWrap = false; ++Revision;
}
void FScreen::Feed(TConstArrayView<uint8> Bytes) { for (const uint8 Value : Bytes) Byte(Value); ++Revision; }
void FScreen::Byte(uint8 Value)
{
	if (Parse == EParse::String || Parse == EParse::StringEscape)
	{
		if (Value == 0x18 || Value == 0x1a) { Parse = EParse::Ground; StringValue.Reset(); return; }
		if (Value == 7 || (Parse == EParse::StringEscape && Value == '\\')) { FinishString(); return; }
		Parse = Value == 0x1b ? EParse::StringEscape : EParse::String;
		if (bOsc && Value >= 32 && Value < 127 && StringValue.Len() < 256) StringValue.AppendChar(Value);
		return;
	}
	if (Value < 32 || Value == 127)
	{
		if (UtfRemaining) { UtfRemaining = 0; Put(0xfffd); }
		if (Value == 0x1b) { Parse = EParse::Escape; return; }
		if (Value == 0x18 || Value == 0x1a) { Parse = EParse::Ground; return; }
		Control(Value); return;
	}
	if (Parse == EParse::Charset) { Parse = EParse::Ground; return; }
	if (Parse == EParse::Escape)
	{
		Parse = EParse::Ground;
		if (Value == '[') { Parse=EParse::Csi; Params.Reset(); Number=SequenceLength=0; bPrivate=bSecondary=bSequenceInvalid=false; }
		else if (Value == ']' || Value == 'P' || Value == '^' || Value == '_') { Parse=EParse::String; bOsc=Value==']'; StringValue.Reset(); }
		else if (Value == '(' || Value == ')' || Value == '*' || Value == '+') Parse=EParse::Charset;
		else if (Value == '7') { SavedX=X; SavedY=Y; SavedStyle=Style; }
		else if (Value == '8') { X=FMath::Clamp(SavedX,0,Columns-1); Y=FMath::Clamp(SavedY,0,Rows-1); Style=SavedStyle; bPendingWrap=false; }
		else if (Value == 'D') Index(); else if (Value == 'M') Index(true);
		else if (Value == 'E') { X=0; Index(); } else if (Value == 'c') Reset();
		return;
	}
	if (Parse == EParse::Csi)
	{
		if (++SequenceLength > 256) bSequenceInvalid=true;
		if (Value >= '0' && Value <= '9') Number=FMath::Min(9999, Number*10+Value-'0');
		else if (Value == ';' || Value == ':') { if (Params.Num()<31) Params.Add(Number); else bSequenceInvalid=true; Number=0; }
		else if (Value == '?' && SequenceLength==1) bPrivate=true;
		else if (Value == '>' && SequenceLength==1) bSecondary=true;
		else if (Value >= 0x40 && Value <= 0x7e) { Params.Add(Number); if (!bSequenceInvalid) Execute(Value); Parse=EParse::Ground; }
		else bSequenceInvalid=true;
		return;
	}
	if (UtfRemaining)
	{
		if ((Value & 0xc0) == 0x80)
		{
			UtfValue=(UtfValue<<6)|(Value&0x3f);
			if (--UtfRemaining == 0) Put(UtfValue < UtfMinimum || UtfValue > 0x10ffff || (UtfValue>=0xd800 && UtfValue<=0xdfff) ? 0xfffd : UtfValue);
			return;
		}
		UtfRemaining=0; Put(0xfffd);
	}
	if (Value < 128) Put(Value);
	else if (Value>=0xc2 && Value<=0xdf) { UtfRemaining=1; UtfValue=Value&31; UtfMinimum=0x80; }
	else if (Value>=0xe0 && Value<=0xef) { UtfRemaining=2; UtfValue=Value&15; UtfMinimum=0x800; }
	else if (Value>=0xf0 && Value<=0xf4) { UtfRemaining=3; UtfValue=Value&7; UtfMinimum=0x10000; }
	else Put(0xfffd);
}
void FScreen::Control(uint8 Value)
{
	if (Value == '\r') { X=0; bPendingWrap=false; }
	else if (Value == '\n' || Value == 11 || Value == 12) { Index(); bPendingWrap=false; }
	else if (Value == '\b') { X=FMath::Max(0,X-1); bPendingWrap=false; }
	else if (Value == '\t') { X=FMath::Min(Columns-1,(X/8+1)*8); bPendingWrap=false; }
}
void FScreen::Put(uint32 Value)
{
	if (Combining(Value)) { int32 C=bPendingWrap?X:X-1; if(C>=0 && Grid[Y][C].Width==0) --C; if(C>=0) Grid[Y][C].Combining=Value; return; }
	const int32 W=Width(Value);
	if (bPendingWrap || (W==2 && X==Columns-1)) { if(bWrap) { X=0; Index(); } bPendingWrap=false; }
	if (W==2 && X==Columns-1) return;
	FLine& Line=Grid[Y];
	if (bInsert) { for(int32 C=Columns-1; C>=X+W; --C) Line[C]=Line[C-W]; }
	if (Line[X].Width==0 && X>0) Line[X-1]=Blank();
	if (Line[X].Width==2 && X+1<Columns) Line[X+1]=Blank();
	FCell Cell=Style; Cell.Glyph=Value; Cell.Combining=0; Cell.Width=W; Line[X]=Cell;
	if (W==2) { Line[X+1]=Blank(); Line[X+1].Width=0; }
	Repair(Line);
	X+=W; if(X>=Columns) { X=Columns-1; bPendingWrap=bWrap; }
}
void FScreen::Clear(int32 Row, int32 Start, int32 End)
{
	for(int32 C=FMath::Max(0,Start); C<FMath::Min(Columns,End); ++C) Grid[Row][C]=Blank(); Repair(Grid[Row]);
}
void FScreen::Remember(FLine&& Line)
{
	HistoryCells+=Line.Num();History.Add(MoveTemp(Line));
	while(HistoryCount()>MaxHistoryLines || HistoryCells>MaxHistoryCells){HistoryCells-=History[HistoryHead].Num();History[HistoryHead++].Empty();}
	if(HistoryHead>=256){History.RemoveAt(0,HistoryHead,EAllowShrinking::No);HistoryHead=0;}
}
void FScreen::Scroll(int32 Count, bool bDown)
{
	Count=FMath::Clamp(Count,1,Bottom-Top+1);
	for(int32 I=0; I<Count; ++I)
	{
		if (!bDown && !bAlternate && Top==0 && Bottom==Rows-1)
		{
			Remember(MoveTemp(Grid[Top]));
		}
		if (bDown) { for(int32 R=Bottom; R>Top; --R) Grid[R]=MoveTemp(Grid[R-1]); Grid[Top]=BlankLine(); }
		else { for(int32 R=Top; R<Bottom; ++R) Grid[R]=MoveTemp(Grid[R+1]); Grid[Bottom]=BlankLine(); }
	}
}
void FScreen::Index(bool bReverse)
{
	if(bReverse) { if(Y==Top) Scroll(1,true); else Y=FMath::Max(0,Y-1); }
	else { if(Y==Bottom) Scroll(1); else Y=FMath::Min(Rows-1,Y+1); }
}
int32 FScreen::Param(int32 I,int32 Default) const { return Params.IsValidIndex(I) && Params[I]!=0 ? Params[I] : Default; }
void FScreen::Alternate(bool bEnable, bool bSave)
{
	if(bEnable==bAlternate) return;
	if(bEnable) { Primary=MoveTemp(Grid); PrimaryX=X; PrimaryY=Y;PrimaryStyle=Style; Grid.Reset(); for(int32 R=0;R<Rows;++R) Grid.Add(BlankLine()); X=Y=0; }
	else { Grid=MoveTemp(Primary); if(bSave) { X=PrimaryX;Y=PrimaryY;Style=PrimaryStyle; } }
	bAlternate=bEnable; Top=0;Bottom=Rows-1;bPendingWrap=false;
}
void FScreen::Reply(const FString& Value) { if(Replies.Len()+Value.Len()<=4096) Replies+=Value; }
FString FScreen::TakeReplies() { FString Result=MoveTemp(Replies); Replies.Reset(); return Result; }
void FScreen::FinishString()
{
	if(bOsc && (StringValue.StartsWith(TEXT("0;")) || StringValue.StartsWith(TEXT("2;")))) Title=StringValue.Mid(2,128);
	StringValue.Reset(); Parse=EParse::Ground;
}
void FScreen::Execute(uint8 Final)
{
	const int32 N=Param(0), MinY=bOrigin?Top:0, MaxY=bOrigin?Bottom:Rows-1;
	if(Final!='m') bPendingWrap=false;
	switch(Final)
	{
	case 'A': Y=FMath::Max(MinY,Y-N); break;
	case 'B': case 'e': Y=FMath::Min(MaxY,Y+N); break;
	case 'C': case 'a': X=FMath::Min(Columns-1,X+N); break;
	case 'D': X=FMath::Max(0,X-N); break;
	case 'E': X=0;Y=FMath::Min(MaxY,Y+N);break;
	case 'F': X=0;Y=FMath::Max(MinY,Y-N);break;
	case 'G': case '`': X=FMath::Clamp(N-1,0,Columns-1);break;
	case 'd': Y=FMath::Clamp(N-1+MinY,MinY,MaxY);break;
	case 'H': case 'f': Y=FMath::Clamp(N-1+MinY,MinY,MaxY);X=FMath::Clamp(Param(1)-1,0,Columns-1);break;
	case 'J':
		if(Param(0,0)==3) { History.Reset();HistoryHead=HistoryCells=0; }
		else if(Param(0,0)==2) for(int32 R=0;R<Rows;++R) Clear(R,0,Columns);
		else if(Param(0,0)==1) { for(int32 R=0;R<Y;++R) Clear(R,0,Columns); Clear(Y,0,X+1); }
		else { Clear(Y,X,Columns);for(int32 R=Y+1;R<Rows;++R) Clear(R,0,Columns); } break;
	case 'K': if(Param(0,0)==2) Clear(Y,0,Columns);else if(Param(0,0)==1) Clear(Y,0,X+1);else Clear(Y,X,Columns);break;
	case 'X': Clear(Y,X,FMath::Min(Columns,X+N));break;
	case '@': { auto& L=Grid[Y];const int32 K=FMath::Min(N,Columns-X);for(int32 C=Columns-1;C>=X+K;--C)L[C]=L[C-K];Clear(Y,X,X+K);Repair(L);break; }
	case 'P': { auto& L=Grid[Y];const int32 K=FMath::Min(N,Columns-X);for(int32 C=X;C<Columns-K;++C)L[C]=L[C+K];Clear(Y,Columns-K,Columns);Repair(L);break; }
	case 'L': case 'M': if(Y>=Top && Y<=Bottom) { const int32 Old=Top;Top=Y;Scroll(N,Final=='L');Top=Old; }break;
	case 'S': Scroll(N);break;
	case 'T': Scroll(N,true);break;
	case 'r': { const int32 T=Param(0)-1,B=Param(1,Rows)-1;if(T>=0 && B<Rows && T<B) {Top=T;Bottom=B;X=0;Y=bOrigin?Top:0;}break; }
	case 's': SavedX=X;SavedY=Y;SavedStyle=Style;break;
	case 'u': X=FMath::Clamp(SavedX,0,Columns-1);Y=FMath::Clamp(SavedY,0,Rows-1);Style=SavedStyle;break;
	case 'm': Rendition();break;
	case 'h': case 'l': for(int32 P:Params)
		{
			const bool V=Final=='h';
			if(!bPrivate) { if(P==4)bInsert=V;continue; }
			if(P==1)bApplicationCursor=V;else if(P==6){bOrigin=V;X=0;Y=V?Top:0;}else if(P==7)bWrap=V;
			else if(P==25)bCursorVisible=V;else if(P==2004)bBracketedPaste=V;
			else if(P==47 || P==1047 || P==1049)Alternate(V,P==1049);
		}break;
	case 'n': if(!bPrivate && N==5) Reply(TEXT("\x1b[0n"));else if(N==6) Reply(FString::Printf(TEXT("\x1b[%s%d;%dR"),bPrivate?TEXT("?"):TEXT(""),Y-MinY+1,X+1));break;
	case 'c': Reply(bSecondary?TEXT("\x1b[>0;0;0c"):TEXT("\x1b[?1;2c"));break;
	case 't': if(N==18)Reply(FString::Printf(TEXT("\x1b[8;%d;%dt"),Rows,Columns));break;
	default: break;
	}
}
void FScreen::Rendition()
{
	for(int32 I=0;I<Params.Num();++I)
	{
		const int32 P=Params[I];
		if(P==0)Style=FCell();else if(P==1)Style.bBold=true;else if(P==22)Style.bBold=false;
		else if(P==4)Style.bUnderline=true;else if(P==24)Style.bUnderline=false;
		else if(P==7)Style.bInverse=true;else if(P==27)Style.bInverse=false;
		else if(P>=30 && P<=37)Style.Foreground=Palette(P-30);else if(P>=90 && P<=97)Style.Foreground=Palette(P-90+8);
		else if(P>=40 && P<=47)Style.Background=Palette(P-40);else if(P>=100 && P<=107)Style.Background=Palette(P-100+8);
		else if(P==39)Style.Foreground=FCell().Foreground;else if(P==49)Style.Background=FCell().Background;
		else if((P==38 || P==48) && I+1<Params.Num())
		{
			FColor Color=FColor::Black;bool bValid=false;const int32 Mode=Params[++I];
			if(Mode==5 && I+1<Params.Num()){Color=Palette(Params[++I]);bValid=true;}
			else if(Mode==2 && I+3<Params.Num()){Color=FColor(FMath::Clamp(Params[I+1],0,255),FMath::Clamp(Params[I+2],0,255),FMath::Clamp(Params[I+3],0,255));I+=3;bValid=true;}
			if(bValid){if(P==38)Style.Foreground=Color;else Style.Background=Color;}
		}
	}
}
FSnapshot FScreen::Snapshot(int32 Offset) const
{
	FSnapshot S;S.Columns=Columns;S.Rows=Rows;S.Revision=Revision;S.Title=Title;
	S.HistoryLines=bAlternate?0:HistoryCount();S.ScrollOffset=FMath::Clamp(Offset,0,S.HistoryLines);
	S.Cursor=FIntPoint(X,Y+S.ScrollOffset);S.bCursorVisible=bCursorVisible && S.ScrollOffset==0;
	S.bAlternate=bAlternate;S.bApplicationCursor=bApplicationCursor;S.bBracketedPaste=bBracketedPaste;
	const int32 First=S.HistoryLines-S.ScrollOffset;
	for(int32 R=0;R<Rows;++R)
	{
		const int32 Index=First+R;
		FLine Line=Index<S.HistoryLines?History[HistoryHead+Index]:Grid[Index-S.HistoryLines];
		const int32 Old=Line.Num();Line.SetNum(Columns);for(int32 C=Old;C<Columns;++C)Line[C]=FCell();
		S.Lines.Add(MoveTemp(Line));
	}
	return S;
}
int32 FScreen::RetainedCells() const { return HistoryCells+Grid.Num()*Columns+Primary.Num()*Columns; }
void FScreen::AppendCodepoint(FString& Text,uint32 C)
{
	if(sizeof(TCHAR)==2 && C>0xffff){C-=0x10000;Text.AppendChar(static_cast<TCHAR>(0xd800+(C>>10)));Text.AppendChar(static_cast<TCHAR>(0xdc00+(C&1023)));}
	else Text.AppendChar(static_cast<TCHAR>(C));
}
FString FScreen::Text(const FLine& Line,int32 Start,int32 End)
{
	FString Out;for(int32 C=FMath::Max(0,Start);C<FMath::Min(Line.Num(),End);++C)if(Line[C].Width){AppendCodepoint(Out,Line[C].Glyph);if(Line[C].Combining)AppendCodepoint(Out,Line[C].Combining);}return Out;
}
FPaste PreparePaste(const FString& Clipboard)
{
	FPaste Result;
	if(Clipboard.Len()>32768){Result.Error=LOCTEXT("PasteIsLimitedTo32768Charactersfe2ff7", "Paste is limited to 32,768 characters.");return Result;}
	for(int32 I=0;I<Clipboard.Len();++I)
	{
		const TCHAR C=Clipboard[I];
		if(C=='\r'){if(I+1<Clipboard.Len() && Clipboard[I+1]=='\n')++I;Result.Text.AppendChar('\n');Result.bMultiline=true;}
		else if(C=='\n'){Result.Text.AppendChar(C);Result.bMultiline=true;}
		else if(C=='\t' || (C>=32 && C!=127 && !(C>=0x80 && C<=0x9f)))Result.Text.AppendChar(C);
	}
	return Result;
}
FString EncodePaste(const FPaste& Paste,bool bBracketed)
{
	if(!Paste.Error.IsEmpty())return FString();
	const FString Body=Paste.Text.Replace(TEXT("\n"),TEXT("\r"));
	return bBracketed?TEXT("\x1b[200~")+Body+TEXT("\x1b[201~"):Body;
}
bool ValidateCommand(const FString& Command)
{
	if(Command.IsEmpty() || Command.Len()>32768)return false;
	for(TCHAR C:Command)if(C<32 || C==127 || (C>=0x80 && C<=0x9f))return false;
	return true;
}
FString EncodeKey(const FName& Key,bool Ctrl,bool Alt,bool Shift,bool Application)
{
	const FString K=Key.ToString();
	if(K==TEXT("Enter"))return TEXT("\r");if(K==TEXT("BackSpace"))return Ctrl?FString::Chr(8):FString::Chr(127);
	if(K==TEXT("Tab"))return Shift?TEXT("\x1b[Z"):TEXT("\t");if(K==TEXT("Escape"))return FString::Chr(27);
	if(Ctrl && K.Len()==1 && K[0]>='A' && K[0]<='Z')return FString::Chr(K[0]-'A'+1);
	if(Ctrl && K==TEXT("SpaceBar"))return FString::Chr(0);
	FString Final;
	if(K==TEXT("Up"))Final=TEXT("A");else if(K==TEXT("Down"))Final=TEXT("B");else if(K==TEXT("Right"))Final=TEXT("C");else if(K==TEXT("Left"))Final=TEXT("D");
	else if(K==TEXT("Home"))Final=TEXT("H");else if(K==TEXT("End"))Final=TEXT("F");
	const int32 Modifier=1+(Shift?1:0)+(Alt?2:0)+(Ctrl?4:0);
	if(!Final.IsEmpty())return Modifier>1?FString::Printf(TEXT("\x1b[1;%d%s"),Modifier,*Final):(Application?TEXT("\x1bO"):TEXT("\x1b["))+Final;
	int32 Code=0;
	if(K==TEXT("Insert"))Code=2;else if(K==TEXT("Delete"))Code=3;else if(K==TEXT("PageUp"))Code=5;else if(K==TEXT("PageDown"))Code=6;
	else if(K.StartsWith(TEXT("F")) && K.Len()<=3)
	{
		const int32 N=FCString::Atoi(*K.Mid(1));static const int32 Codes[]={0,0,0,0,15,17,18,19,20,21,23,24};
		if(N>=1 && N<=4)return Modifier>1?FString::Printf(TEXT("\x1b[1;%d%c"),Modifier,'P'+N-1):FString::Printf(TEXT("\x1bO%c"),'P'+N-1);
		if(N>=5 && N<=12)Code=Codes[N-1];
	}
	if(Code)return Modifier>1?FString::Printf(TEXT("\x1b[%d;%d~"),Code,Modifier):FString::Printf(TEXT("\x1b[%d~"),Code);
	return FString();
}
}

#undef LOCTEXT_NAMESPACE
