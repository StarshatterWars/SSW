// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatTerminalModel.h"
#include "NativeChat/NativeChatTerminalDispatch.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace TerminalTestsPrivate
{
void Feed(NeoStackNativeChat::Terminal::FScreen& Screen,const FString& Text)
{
	const FTCHARToUTF8 Bytes(*Text,Text.Len());Screen.Feed(MakeArrayView(reinterpret_cast<const uint8*>(Bytes.Get()),Bytes.Length()));
}
FString Line(const NeoStackNativeChat::Terminal::FScreen& S,int32 Row){return NeoStackNativeChat::Terminal::FScreen::Text(S.Snapshot().Lines[Row]).TrimEnd();}
constexpr EAutomationTestFlags Flags=EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalEditing,"NeoStack.NativeChat.Terminal.Editing",TerminalTestsPrivate::Flags)
bool FNativeTerminalEditing::RunTest(const FString&)
{
	using namespace NeoStackNativeChat::Terminal;
	using namespace TerminalTestsPrivate;
	FScreen S(12,4);Feed(S,TEXT("progress 12%\r\x1b[2Kready"));
	TestEqual(TEXT("CR and erase overwrite the screen instead of appending a log"),Line(S,0),FString(TEXT("ready")));
	Feed(S,TEXT("\x1b[2;3Habc\x1b[2D\x1b[@Z"));TestEqual(TEXT("Insert and absolute cursor movement"),Line(S,1),FString(TEXT("  aZbc")));
	Feed(S,TEXT("\x1b[2;4H\x1b[2P"));TestEqual(TEXT("Delete cells shifts the suffix"),Line(S,1),FString(TEXT("  ac")));
	Feed(S,TEXT("\x1b[3;1Hsaved\x1b[s\x1b[Htop\x1b[u!"));TestEqual(TEXT("Saved cursor restored"),Line(S,2),FString(TEXT("saved!")));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalSplit,"NeoStack.NativeChat.Terminal.SplitPackets",TerminalTestsPrivate::Flags)
bool FNativeTerminalSplit::RunTest(const FString&)
{
	using namespace NeoStackNativeChat::Terminal;
	using namespace TerminalTestsPrivate;
	const FString Sequence=TEXT("\x1b[2J\x1b[2;3H\x1b[38;2;12;34;56mwide:界\x1b[0m\x1b[?2004h");
	FTCHARToUTF8 U(*Sequence);TArray<uint8> Bytes;Bytes.Append(reinterpret_cast<const uint8*>(U.Get()),U.Length());
	FScreen Whole(30,4),Split(30,4);Whole.Feed(Bytes);for(uint8 B:Bytes)Split.Feed(MakeArrayView(&B,1));
	for(int32 R=0;R<4;++R)TestEqual(TEXT("Byte-by-byte UTF-8 and CSI agree with a single packet"),Line(Whole,R),Line(Split,R));
	const auto V=Split.Snapshot();TestEqual(TEXT("True color"),V.Lines[1][2].Foreground,FColor(12,34,56));
	TestTrue(TEXT("Bracketed paste mode survives fragmentation"),V.bBracketedPaste);
	TestEqual(TEXT("CJK occupies two columns"),V.Lines[1][7].Width,uint8(2));TestEqual(TEXT("Wide continuation is not a second glyph"),V.Lines[1][8].Width,uint8(0));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalAlternate,"NeoStack.NativeChat.Terminal.AlternateScreen",TerminalTestsPrivate::Flags)
bool FNativeTerminalAlternate::RunTest(const FString&)
{
	using namespace NeoStackNativeChat::Terminal;
	using namespace TerminalTestsPrivate;
	FScreen S(10,3);Feed(S,TEXT("prompt> \x1b[?1049h\x1b[2Jfull\r\nview\r\nmore\r\nlast\x1b[?1h\x1b[?25l"));
	const auto A=S.Snapshot();TestTrue(TEXT("Alternate screen active"),A.bAlternate);TestEqual(TEXT("Full-screen scrolling never enters history"),A.HistoryLines,0);
	TestTrue(TEXT("Application cursor mode"),A.bApplicationCursor);TestFalse(TEXT("Cursor hidden"),A.bCursorVisible);
	Feed(S,TEXT("\x1b[?1049l!"));TestEqual(TEXT("Normal prompt and cursor are restored"),Line(S,0),FString(TEXT("prompt> !")));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalScroll,"NeoStack.NativeChat.Terminal.ScrollAndResize",TerminalTestsPrivate::Flags)
bool FNativeTerminalScroll::RunTest(const FString&)
{
	using namespace NeoStackNativeChat::Terminal;
	using namespace TerminalTestsPrivate;
	FScreen S(8,4);Feed(S,TEXT("one\r\ntwo\r\nthree\r\nprompt"));S.Resize(8,2);
	TestEqual(TEXT("Shrinking keeps the cursor line instead of deleting the prompt"),Line(S,1),FString(TEXT("prompt")));
	TestEqual(TEXT("Displaced primary rows enter history"),S.HistoryCount(),2);
	TestEqual(TEXT("Scrollback gives the oldest visible row"),FScreen::Text(S.Snapshot(2).Lines[0]).TrimEnd(),FString(TEXT("one")));
	Feed(S,TEXT("\x1b[3J"));TestEqual(TEXT("Erase saved lines"),S.HistoryCount(),0);
	S.Resize(8,4);Feed(S,TEXT("\x1b[Hfixed\x1b[2;4r\x1b[4;1Hend\nnext"));TestEqual(TEXT("Scrolling region preserves rows above it"),Line(S,0),FString(TEXT("fixed")));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalBounded,"NeoStack.NativeChat.Terminal.BoundedHistoryAndEscapes",TerminalTestsPrivate::Flags)
bool FNativeTerminalBounded::RunTest(const FString&)
{
	using namespace NeoStackNativeChat::Terminal;
	using namespace TerminalTestsPrivate;
	FScreen S(FScreen::MaxColumns,FScreen::MaxRows);
	for(int32 I=0;I<3000;++I)Feed(S,TEXT("line\r\n"));
	TestTrue(TEXT("History cell budget bounds retained memory"),S.RetainedCells()<=FScreen::MaxHistoryCells+FScreen::MaxRows*FScreen::MaxColumns);
	TestTrue(TEXT("History row cap"),S.HistoryCount()<=FScreen::MaxHistoryLines);
	Feed(S,TEXT("\x1b]52;c;"));for(int32 I=0;I<5000;++I)Feed(S,TEXT("ignored"));Feed(S,TEXT("\x1b\\\x1b[Hsafe"));
	TestTrue(TEXT("OSC payload is discarded and parser recovers at ST"),Line(S,0).StartsWith(TEXT("safe")));
	Feed(S,TEXT("\x1b["));for(int32 I=0;I<400;++I)Feed(S,TEXT("9;"));Feed(S,TEXT("H\rOK"));TestTrue(TEXT("Oversized CSI is discarded through its final byte"),Line(S,0).StartsWith(TEXT("OK")));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalUnicode,"NeoStack.NativeChat.Terminal.UnicodeRecovery",TerminalTestsPrivate::Flags)
bool FNativeTerminalUnicode::RunTest(const FString&)
{
	using namespace NeoStackNativeChat::Terminal;
	using namespace TerminalTestsPrivate;
	FScreen S(8,3);const uint8 Invalid[]={0xe0,0x80,0x80,'A',0xff,'B'};S.Feed(Invalid);
	const auto V=S.Snapshot();TestEqual(TEXT("Overlong UTF-8 replaced"),V.Lines[0][0].Glyph,uint32(0xfffd));TestEqual(TEXT("ASCII after malformed UTF-8 retained"),V.Lines[0][1].Glyph,uint32('A'));
	S.Reset();Feed(S,TEXT("界X\rQ"));TestEqual(TEXT("Writing over wide lead removes the continuation"),Line(S,0),FString(TEXT("Q X")));
	S.Reset();Feed(S,TEXT("e\u0301"));TestEqual(TEXT("Combining mark stays on prior cell"),S.Snapshot().Lines[0][0].Combining,uint32(0x301));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalInput,"NeoStack.NativeChat.Terminal.InputAndPaste",TerminalTestsPrivate::Flags)
bool FNativeTerminalInput::RunTest(const FString&)
{
	using namespace NeoStackNativeChat::Terminal;
	TestEqual(TEXT("Arrows use application mode"),EncodeKey("Up",false,false,false,true),FString(TEXT("\x1bOA")));
	TestEqual(TEXT("Control modifier encoded"),EncodeKey("Left",true,false,false,false),FString(TEXT("\x1b[1;5D")));
	TestEqual(TEXT("Ctrl-C reaches the shell when nothing is selected"),EncodeKey("C",true,false,false,false),FString::Chr(3));
	TestEqual(TEXT("Shift Tab"),EncodeKey("Tab",false,false,true,false),FString(TEXT("\x1b[Z")));
	const auto Paste=PreparePaste(TEXT("one\r\ntwo\n\x1b[201~\x03"));
	TestTrue(TEXT("Multiline detected before encoding"),Paste.bMultiline);TestFalse(TEXT("Pasted escape/control cannot terminate bracketed paste"),Paste.Text.Contains(FString::Chr(27)));
	TestEqual(TEXT("Pasted line breaks preserved; no extra Enter appended"),EncodePaste(PreparePaste(TEXT("one\r\ntwo")),false),FString(TEXT("one\rtwo")));
	TestEqual(TEXT("Bracketed mode only when advertised"),EncodePaste(PreparePaste(TEXT("hello")),true),FString(TEXT("\x1b[200~hello\x1b[201~")));
	TestTrue(TEXT("Continuation accepts one explicit command"),ValidateCommand(TEXT("codex resume abc")));TestFalse(TEXT("Continuation cannot inject a second line"),ValidateCommand(TEXT("one\ntwo")));
	TestFalse(TEXT("Oversized paste refused"),PreparePaste(FString::ChrN(32769,'x')).Error.IsEmpty());
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalReplies,"NeoStack.NativeChat.Terminal.DeviceReplies",TerminalTestsPrivate::Flags)
bool FNativeTerminalReplies::RunTest(const FString&)
{
	using namespace NeoStackNativeChat::Terminal;
	using namespace TerminalTestsPrivate;
	FScreen S(20,5);Feed(S,TEXT("\x1b[3;7H\x1b[6n\x1b[5n\x1b[c"));
	TestEqual(TEXT("Cursor/status/device reports return to the PTY"),S.TakeReplies(),FString(TEXT("\x1b[3;7R\x1b[0n\x1b[?1;2c")));
	TestTrue(TEXT("Replies are consumed once"),S.TakeReplies().IsEmpty());return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalDelivery,"NeoStack.NativeChat.Terminal.OwnedDelivery",TerminalTestsPrivate::Flags)
bool FNativeTerminalDelivery::RunTest(const FString&)
{
	FTSTicker Ticker;FOnTerminalOutput Output;FOnTerminalExit Exit;TArray<FString> Events;
	Output.AddLambda([&](const FString& Id,const FString& Data){TArray<uint8> Bytes;FBase64::Decode(Data,Bytes);Events.Add(Id+FString::Printf(TEXT(":%d"),Bytes.Num()));});
	Exit.AddLambda([&](const FString&,int32 Code){Events.Add(FString::Printf(TEXT("exit:%d"),Code));});
	TSharedPtr<FTerminalDispatchState,ESPMode::ThreadSafe> Owner=MakeShared<FTerminalDispatchState,ESPMode::ThreadSafe>(TEXT("owned"),Output,Exit,Ticker);
	const uint8 Bytes[]={'a','b'};Owner->Output(Bytes);Owner->Exit(7);Ticker.Tick(0);
	TestEqual(TEXT("Output delivered before exit"),Events.Num(),2);if(Events.Num()==2){TestEqual(TEXT("Raw byte count"),Events[0],FString(TEXT("owned:2")));TestEqual(TEXT("Exit value"),Events[1],FString(TEXT("exit:7")));}
	Ticker.Tick(0);TestEqual(TEXT("Idle has no repeated callbacks"),Events.Num(),2);
	Owner->Output(Bytes);Owner->Deactivate();Owner.Reset();Ticker.Tick(0);TestEqual(TEXT("Close cancels pending delivery even after reader ownership ends"),Events.Num(),2);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalDeliveryLimit,"NeoStack.NativeChat.Terminal.DeliveryLimit",TerminalTestsPrivate::Flags)
bool FNativeTerminalDeliveryLimit::RunTest(const FString&)
{
	FTSTicker Ticker;FOnTerminalOutput Output;FOnTerminalExit Exit;int32 OutputBytes=0,Code=0;
	Output.AddLambda([&](const FString&,const FString& Data){TArray<uint8> Bytes;FBase64::Decode(Data,Bytes);OutputBytes+=Bytes.Num();});
	Exit.AddLambda([&](const FString&,int32 Value){Code=Value;});
	auto Owner=MakeShared<FTerminalDispatchState,ESPMode::ThreadSafe>(TEXT("owned"),Output,Exit,Ticker);
	TArray<uint8> Bytes;Bytes.Init('x',FTerminalDispatchState::MaxDeliveryBytes+1);TestTrue(TEXT("Accept bounded burst"),Owner->Output(Bytes));Owner->Exit(9);
	Ticker.Tick(0);TestEqual(TEXT("Per-frame delivery cap"),OutputBytes,FTerminalDispatchState::MaxDeliveryBytes);TestEqual(TEXT("Exit waits for remaining output"),Code,0);
	Ticker.Tick(0);TestEqual(TEXT("Remainder delivered"),OutputBytes,Bytes.Num());TestEqual(TEXT("Ordered final exit"),Code,9);
	Bytes.Init('x',FTerminalDispatchState::MaxQueuedBytes+1);TestFalse(TEXT("Oversized output refused"),Owner->Output(Bytes));Owner->Exit(0);Ticker.Tick(0);
	TestEqual(TEXT("Overflow remains an explicit failure, not a successful exit"),Code,-2);Owner->Deactivate();return true;
}
#endif
