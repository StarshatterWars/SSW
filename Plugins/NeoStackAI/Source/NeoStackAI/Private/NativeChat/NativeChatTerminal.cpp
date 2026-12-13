// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatTerminal.h"
#include "NativeChat/NativeChatTerminalService.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Fonts/FontCache.h"
#include "Styling/CoreStyle.h"
#include "HAL/PlatformApplicationMisc.h"
#include "InputCoreTypes.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElementTypes.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatTerminal"

namespace NeoStackNativeChat
{
namespace
{
FSlateFontInfo TerminalFont(bool bCombining=false)
{
	// The Mono face retains Unreal's composite fallback. A legacy filename
	// has none. A combining cell uses Regular so its base and mark share a
	// face with combining coverage; its following grid origin never moves.
	return FCoreStyle::GetDefaultFontStyle(bCombining?FName("Regular"):FName("Mono"),9);
}
class STerminalScreen final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(STerminalScreen){}
		SLATE_ARGUMENT(TFunction<void(const FString&)>, Input)
		SLATE_ARGUMENT(TFunction<void(int32,int32)>, Resize)
		SLATE_ARGUMENT(TFunction<void(int32)>, Scroll)
		SLATE_ARGUMENT(TFunction<void()>, Paste)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		Input=Args._Input;Resize=Args._Resize;Scroll=Args._Scroll;Paste=Args._Paste;
		SetCanTick(true);SetClipping(EWidgetClipping::ClipToBounds);SetTag(TEXT("NativeTerminal.Screen"));
		Font=TerminalFont();CombiningFont=TerminalFont(true);
		const auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		Cell=FVector2D(FMath::Max(1.0f,Measure->Measure(TEXT("M"),Font).X),FMath::Max(1.0f,float(Measure->GetMaxCharacterHeight(Font))+2.0f));
		View=MakeShared<Terminal::FView,ESPMode::ThreadSafe>();
	}
	void SetView(TSharedRef<const Terminal::FView,ESPMode::ThreadSafe> Value)
	{
		if(View && View->Screen.Revision!=Value->Screen.Revision)SelectionStart=SelectionEnd=-1;
		View=Value;Runs.Reset();
		// Cache only the visible grid on output/scroll events. OnPaint consumes
		// these runs and never reads a PTY, parses text or lays out scrollback.
		for(int32 R=0;R<Value->Screen.Lines.Num();++R)
		{
			const Terminal::FLine& Line=Value->Screen.Lines[R];
			for(int32 C=0;C<Line.Num();)
			{
				if(Line[C].Width==0){++C;continue;}
				FRun Run;Run.Row=R;Run.Column=C;Run.Style=Line[C];
				const int32 Start=C;
				do
				{
					Terminal::FScreen::AppendCodepoint(Run.Text,Line[C].Glyph);if(Line[C].Combining)Terminal::FScreen::AppendCodepoint(Run.Text,Line[C].Combining);
					const int32 Width=FMath::Max(1,int32(Line[C].Width));C+=Width;
					// Wide/combining glyphs get an independent fixed-cell origin;
					// fallback-font advance must not move the following columns.
					if(Width!=1 || Line[C-Width].Combining || Line[C-Width].Glyph>0x7e)break;
				}while(C<Line.Num() && Line[C].Width==1 && !Line[C].Combining && Line[C].Glyph<=0x7e && SameStyle(Run.Style,Line[C]));
				Run.Columns=C-Start;Runs.Add(MoveTemp(Run));
			}
		}
		ShapeCombiningRuns();Invalidate(EInvalidateWidgetReason::Paint);
	}
	void ForgetSize(){LastSize=FIntPoint::ZeroValue;}
	void Copy()
	{
		if(!View || SelectionStart<0 || SelectionStart==SelectionEnd)return;
		const int32 A=FMath::Min(SelectionStart,SelectionEnd),B=FMath::Max(SelectionStart,SelectionEnd),Cols=View->Screen.Columns;
		FString Text;bool bFirst=true;
		for(int32 R=A/Cols;R<View->Screen.Lines.Num() && R<=(B-1)/Cols;++R)
		{
			FString Line=Terminal::FScreen::Text(View->Screen.Lines[R],R==A/Cols?A%Cols:0,R==(B-1)/Cols?(B-1)%Cols+1:Cols);
			Line.TrimEndInline();if(!bFirst)Text+=TEXT("\n");Text+=Line;bFirst=false;
		}
		FPlatformApplicationMisc::ClipboardCopy(*Text);
	}
	virtual bool SupportsKeyboardFocus()const override{return true;}
	virtual FReply OnFocusReceived(const FGeometry&,const FFocusEvent&)override{Invalidate(EInvalidateWidgetReason::Paint);return FReply::Handled();}
	virtual void OnFocusLost(const FFocusEvent&)override{HighSurrogate=0;Invalidate(EInvalidateWidgetReason::Paint);}
	virtual FVector2D ComputeDesiredSize(float)const override{return FVector2D(320,180);}
	virtual void Tick(const FGeometry& Geometry,double,float)override
	{
		const float Scale=Geometry.GetAccumulatedLayoutTransform().GetScale();
		if(!FMath::IsNearlyEqual(Scale,ShapeScale)){ShapeScale=Scale;ShapeCombiningRuns();Invalidate(EInvalidateWidgetReason::Paint);}
		// Geometry change detection does not install an active timer or wake an
		// idle editor. Only changed cell dimensions send a resize request.
		const auto Size=Geometry.GetLocalSize();if(Size.X<Cell.X*2 || Size.Y<Cell.Y*2)return;
		const FIntPoint Dimensions(FMath::Clamp(FMath::FloorToInt(Size.X/Cell.X),2,Terminal::FScreen::MaxColumns),FMath::Clamp(FMath::FloorToInt(Size.Y/Cell.Y),2,Terminal::FScreen::MaxRows));
		if(Dimensions!=LastSize){LastSize=Dimensions;if(Resize)Resize(Dimensions.X,Dimensions.Y);}
	}
	virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent& Event)override
	{
		const FKey Key=Event.GetKey();
		if((Event.IsControlDown() && Key==EKeys::V) || (Event.IsShiftDown() && Key==EKeys::Insert)){if(Paste)Paste();return FReply::Handled();}
		if(Event.IsControlDown() && Key==EKeys::C && (Event.IsShiftDown() || SelectionStart!=SelectionEnd)){Copy();return FReply::Handled();}
		if(Event.IsShiftDown() && (Key==EKeys::PageUp || Key==EKeys::PageDown)){if(Scroll && View)Scroll(View->Screen.ScrollOffset+(Key==EKeys::PageUp?1:-1)*View->Screen.Rows);return FReply::Handled();}
		const FString Encoded=Terminal::EncodeKey(Key.GetFName(),Event.IsControlDown(),Event.IsAltDown(),Event.IsShiftDown(),View && View->Screen.bApplicationCursor);
		if(!Encoded.IsEmpty()){Send(Encoded);return FReply::Handled();}return FReply::Unhandled();
	}
	virtual FReply OnKeyChar(const FGeometry&,const FCharacterEvent& Event)override
	{
		if(Event.IsControlDown() || Event.IsCommandDown())return FReply::Handled();
		const TCHAR C=Event.GetCharacter();if(C<32 || C==127)return FReply::Handled();
		FString Text;
		if(sizeof(TCHAR)==2 && C>=0xd800 && C<=0xdbff){HighSurrogate=C;return FReply::Handled();}
		if(HighSurrogate){if(C>=0xdc00 && C<=0xdfff)Text.AppendChar(HighSurrogate);else Text.AppendChar(0xfffd);HighSurrogate=0;}
		Text.AppendChar(C);if(Event.IsAltDown())Text=FString::Chr(27)+Text;Send(Text);return FReply::Handled();
	}
	virtual FReply OnMouseButtonDown(const FGeometry& G,const FPointerEvent& E)override
	{
		if(E.GetEffectingButton()!=EKeys::LeftMouseButton)return FReply::Unhandled();
		SelectionStart=SelectionEnd=At(G,E);Invalidate(EInvalidateWidgetReason::Paint);
		return FReply::Handled().SetUserFocus(SharedThis(this),EFocusCause::Mouse).CaptureMouse(SharedThis(this));
	}
	virtual FReply OnMouseMove(const FGeometry& G,const FPointerEvent& E)override
	{
		if(!HasMouseCapture())return FReply::Unhandled();const int32 Position=At(G,E);SelectionEnd=Position>=SelectionStart?Position+1:Position;
		Invalidate(EInvalidateWidgetReason::Paint);return FReply::Handled();
	}
	virtual FReply OnMouseButtonUp(const FGeometry&,const FPointerEvent& E)override
	{
		return E.GetEffectingButton()==EKeys::LeftMouseButton && HasMouseCapture()?FReply::Handled().ReleaseMouseCapture():FReply::Unhandled();
	}
	virtual FReply OnMouseWheel(const FGeometry&,const FPointerEvent& E)override
	{
		if(!View)return FReply::Unhandled();const int32 Steps=FMath::RoundToInt(E.GetWheelDelta()*3);
		if(View->Screen.bAlternate && !E.IsShiftDown())for(int32 I=0;I<FMath::Min(12,FMath::Abs(Steps));++I)Send(Terminal::EncodeKey(Steps>0?FName("Up"):FName("Down"),false,false,false,View->Screen.bApplicationCursor));
		else if(Scroll)Scroll(View->Screen.ScrollOffset+Steps);return FReply::Handled();
	}
	virtual int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle&,bool)const override
	{
		const auto* Brush=FAppStyle::GetBrush("WhiteBrush");
		FSlateDrawElement::MakeBox(Out,Layer,G.ToPaintGeometry(),Brush,ESlateDrawEffect::None,FLinearColor(FColor(26,26,26)));
		for(const FRun& Run:Runs)
		{
			const FColor FG=Run.Style.bInverse?Run.Style.Background:Run.Style.Foreground,BG=Run.Style.bInverse?Run.Style.Foreground:Run.Style.Background;
			const FVector2D Pos(Run.Column*Cell.X,Run.Row*Cell.Y),Size(Run.Columns*Cell.X,Cell.Y);
			FSlateDrawElement::MakeBox(Out,Layer+1,G.ToPaintGeometry(Size,FSlateLayoutTransform(Pos)),Brush,ESlateDrawEffect::None,FLinearColor(BG));
			const auto DrawText=[&](const FVector2D& Origin)
			{
				if(Run.Shaped)FSlateDrawElement::MakeShapedText(Out,Layer+2,G.ToPaintGeometry(Size,FSlateLayoutTransform(Origin)),Run.Shaped.ToSharedRef(),ESlateDrawEffect::None,FLinearColor(FG),FLinearColor::Black);
				else FSlateDrawElement::MakeText(Out,Layer+2,G.ToPaintGeometry(Size,FSlateLayoutTransform(Origin)),Run.Text,Font,ESlateDrawEffect::None,FLinearColor(FG));
			};
			DrawText(Pos);if(Run.Style.bBold)DrawText(Pos+FVector2D(.5f,0));
			if(Run.Style.bUnderline)FSlateDrawElement::MakeBox(Out,Layer+2,G.ToPaintGeometry(FVector2D(Size.X,1),FSlateLayoutTransform(Pos+FVector2D(0,Cell.Y-2))),Brush,ESlateDrawEffect::None,FLinearColor(FG));
		}
		if(View)
		{
			const int32 Cols=View->Screen.Columns,A=FMath::Min(SelectionStart,SelectionEnd),B=FMath::Max(SelectionStart,SelectionEnd);
			if(A>=0 && B>A)for(int32 R=A/Cols;R<View->Screen.Rows && R<=(B-1)/Cols;++R)
			{
				const int32 Start=R==A/Cols?A%Cols:0,End=R==(B-1)/Cols?(B-1)%Cols+1:Cols;
				FSlateDrawElement::MakeBox(Out,Layer+3,G.ToPaintGeometry(FVector2D((End-Start)*Cell.X,Cell.Y),FSlateLayoutTransform(FVector2D(Start*Cell.X,R*Cell.Y))),Brush,ESlateDrawEffect::None,FLinearColor(.15f,.35f,.65f,.4f));
			}
			if(View->Status==Terminal::EStatus::Running && View->Screen.bCursorVisible && HasKeyboardFocus())
				FSlateDrawElement::MakeBox(Out,Layer+4,G.ToPaintGeometry(FVector2D(2,Cell.Y),FSlateLayoutTransform(FVector2D(View->Screen.Cursor.X*Cell.X,View->Screen.Cursor.Y*Cell.Y))),Brush,ESlateDrawEffect::None,FLinearColor::White);
		}
		return Layer+4;
	}
private:
	struct FRun{int32 Row=0,Column=0,Columns=0;FString Text;Terminal::FCell Style;FShapedGlyphSequencePtr Shaped;};
	TArray<FRun> Runs;
	FSlateFontInfo Font,CombiningFont;
	float ShapeScale=1.0f;
	void ShapeCombiningRuns()
	{
		// Event/scale-change work only. Paint consumes cached glyph sequences;
		// cluster advances never position the next terminal grid cell.
		const auto Cache=FSlateApplication::Get().GetRenderer()->GetFontCache();
		for(FRun& Run:Runs)if(Run.Style.Combining)
			Run.Shaped=Cache->ShapeUnidirectionalText(Run.Text,CombiningFont,ShapeScale,TextBiDi::ETextDirection::LeftToRight,ETextShapingMethod::FullShaping);
	}
	FVector2D Cell{8,16};FIntPoint LastSize=FIntPoint::ZeroValue;
	TSharedPtr<const Terminal::FView,ESPMode::ThreadSafe> View;
	TFunction<void(const FString&)> Input;
	TFunction<void(int32,int32)> Resize;
	TFunction<void(int32)> Scroll;
	TFunction<void()> Paste;
	int32 SelectionStart=-1,SelectionEnd=-1;TCHAR HighSurrogate=0;
	static bool SameStyle(const Terminal::FCell&A,const Terminal::FCell&B){return A.Foreground==B.Foreground && A.Background==B.Background && A.bBold==B.bBold && A.bUnderline==B.bUnderline && A.bInverse==B.bInverse;}
	void Send(const FString& Text){if(View && View->Status==Terminal::EStatus::Running && Input){SelectionStart=SelectionEnd=-1;Input(Text);}}
	int32 At(const FGeometry& G,const FPointerEvent& E)const
	{
		const auto P=G.AbsoluteToLocal(E.GetScreenSpacePosition());const int32 Cols=View?View->Screen.Columns:80,Rows=View?View->Screen.Rows:24;
		return FMath::Clamp(FMath::FloorToInt(P.Y/Cell.Y),0,Rows-1)*Cols+FMath::Clamp(FMath::FloorToInt(P.X/Cell.X),0,Cols-1);
	}
};

class STerminalPanel final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STerminalPanel):_StartInitialTerminal(true){} SLATE_ARGUMENT(bool,StartInitialTerminal) SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		const auto& Style=FNativeChatStyle::Get();SetTag(TEXT("NativeTerminal.Panel"));
		ChildSlot
		[SNew(SBorder).BorderImage(&Style.Panel).Padding(0)
		[SNew(SVerticalBox)
		+SVerticalBox::Slot().AutoHeight()
		[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1)[SNew(SScrollBox).Orientation(Orient_Horizontal)+SScrollBox::Slot()[SAssignNew(TabBar,SHorizontalBox)]]
		+SHorizontalBox::Slot().AutoWidth()[Button(LOCTEXT("TerminalControl0", "New terminal"),TEXT("NativeTerminal.New"),[this]{Add();})]
		+SHorizontalBox::Slot().AutoWidth()[Button(LOCTEXT("TerminalControl1", "Copy"),TEXT("NativeTerminal.Copy"),[this]{Screen->Copy();})]
		+SHorizontalBox::Slot().AutoWidth()[Button(LOCTEXT("TerminalControl2", "Paste"),TEXT("NativeTerminal.Paste"),[this]{RequestPaste();})]]
		+SVerticalBox::Slot().AutoHeight()
		[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(8,3)[SAssignNew(Status,STextBlock).Font(Style.LabelFont).AutoWrapText(true)]
		+SHorizontalBox::Slot().AutoWidth()[SAssignNew(RestartButton,SButton).Tag(TEXT("NativeTerminal.Restart")).ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(8,4)).Text(LOCTEXT("Restartb134bd", "Restart")).OnClicked_Lambda([this]{Restart();return FReply::Handled();})]]
		+SVerticalBox::Slot().FillHeight(1)
		[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1).Padding(4)
		[SAssignNew(Screen,STerminalScreen)
		.Input([this](const FString& Value){if(!Terminal::Service().Input(Active,Value))SetMessage(LOCTEXT("TerminalControl3", "Input queue is full or the terminal is closed. Try again."));})
		.Resize([this](int32 C,int32 R){if(!Active.IsEmpty())Terminal::Service().Resize(Active,C,R);})
		.Scroll([this](int32 Offset){Terminal::Service().Scroll(Active,Offset);})
		.Paste([this]{RequestPaste();})]
		+SHorizontalBox::Slot().AutoWidth()[SAssignNew(ScrollBar,SScrollBar).OnUserScrolled_Lambda([this](float Fraction)
			{if(auto View=Terminal::Service().View(Active)){const int32 Total=View->Screen.HistoryLines+View->Screen.Rows;Terminal::Service().Scroll(Active,FMath::Clamp(View->Screen.HistoryLines-FMath::RoundToInt(Fraction*Total),0,View->Screen.HistoryLines));}})]]
		+SVerticalBox::Slot().AutoHeight()[SAssignNew(PasteBar,SVerticalBox)]
		]];
		ViewHandle=Terminal::Service().OnView.AddSP(this,&STerminalPanel::Changed);if(Args._StartInitialTerminal)Add();else Refresh();
	}
	virtual ~STerminalPanel()override{Shutdown();}
	void Shutdown()
	{
		if(bShutdown)return;bShutdown=true;Terminal::Service().OnView.Remove(ViewHandle);
		for(const auto& Tab:Tabs)Terminal::Service().Close(Tab.Id);Tabs.Reset();Active.Reset();PendingPaste=Terminal::FPaste();
	}
	void SetActive(bool Value){bActive=Value;if(Value){Refresh();Screen->ForgetSize();}}
	void Focus(){if(!bShutdown && bActive)FSlateApplication::Get().SetKeyboardFocus(Screen,EFocusCause::SetDirectly);}
	bool QueueCommand(const FString& Command,bool bExecute,const FString& Directory){if(!Terminal::ValidateCommand(Command))return false;return Add(Command,bExecute,Directory);}
#if WITH_DEV_AUTOMATION_TESTS
	FNativeTerminalReadbackForTest Readback()const{return {Active,Tabs.Num(),Terminal::Service().View(Active)};}
#endif
	virtual FReply OnPreviewKeyDown(const FGeometry&,const FKeyEvent& E)override
	{
		if(E.IsControlDown() && E.IsShiftDown() && E.GetKey()==EKeys::T){Add();return FReply::Handled();}
		if(E.IsControlDown() && E.IsShiftDown() && E.GetKey()==EKeys::W){Close(Active);return FReply::Handled();}
		if(E.IsControlDown() && E.GetKey()==EKeys::Tab && Tabs.Num())
		{
			const int32 I=Tabs.IndexOfByPredicate([this](const FTab& T){return T.Id==Active;});
			Select(Tabs[(I+Tabs.Num()+(E.IsShiftDown()?-1:1))%Tabs.Num()].Id);return FReply::Handled();
		}
		return FReply::Unhandled();
	}
private:
	struct FTab{FString Id;int32 Number=0;FString Directory;};
	TArray<FTab> Tabs;FString Active,PasteTarget;int32 NextNumber=1;bool bActive=true,bShutdown=false;
	TSharedPtr<SHorizontalBox> TabBar;TSharedPtr<STerminalScreen> Screen;TSharedPtr<STextBlock> Status;
	TSharedPtr<SScrollBar> ScrollBar;TSharedPtr<SButton> RestartButton;TSharedPtr<SVerticalBox> PasteBar;
	Terminal::FPaste PendingPaste;FDelegateHandle ViewHandle;
	TSharedRef<SWidget> Button(const FText& Text,const TCHAR* ControlTag,TFunction<void()> Action)
	{
		return SNew(SButton).Tag(FName(ControlTag)).ButtonStyle(&FNativeChatStyle::Get().QuietButton).ContentPadding(FMargin(8,5))
			.Text(Text).OnClicked_Lambda([Action=MoveTemp(Action)]{Action();return FReply::Handled();});
	}
	void SetMessage(const FText& Text){Status->SetText(Text);}
	bool Add(const FString& Command=FString(),bool bExecute=false,const FString& Directory=FString())
	{
		if(bShutdown)return false;
		const FString Cwd=Directory.IsEmpty()?FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()):Directory;
		const FString Id=Terminal::Service().Open(Cwd,Command,bExecute);
		if(Id.IsEmpty()){SetMessage(LOCTEXT("TerminalControl4", "Could not open a terminal. Up to eight sessions can run at once."));return false;}
		Tabs.Add({Id,NextNumber++,Cwd});Select(Id);return true;
	}
	void Select(const FString& Id){Active=Id;CancelPaste();RebuildTabs();Refresh();Screen->ForgetSize();Focus();}
	void Close(const FString& Id)
	{
		const int32 I=Tabs.IndexOfByPredicate([&](const FTab& T){return T.Id==Id;});if(I==INDEX_NONE)return;
		Terminal::Service().Close(Id);Tabs.RemoveAt(I);if(Active==Id)Active=Tabs.Num()?Tabs[FMath::Min(I,Tabs.Num()-1)].Id:FString();
		CancelPaste();RebuildTabs();Refresh();Screen->ForgetSize();Focus();
	}
	void Restart()
	{
		const auto View=Terminal::Service().View(Active);if(View && (View->Status==Terminal::EStatus::Exited || View->Status==Terminal::EStatus::Failed))
		{
			const auto* Tab=Tabs.FindByPredicate([this](const FTab& Value){return Value.Id==Active;});const FString Directory=Tab?Tab->Directory:FString();
			Close(Active);Add(FString(),false,Directory);
		}
	}
	void RebuildTabs()
	{
		TabBar->ClearChildren();
		for(const auto& Tab:Tabs)
		{
			const FString Id=Tab.Id;const bool Selected=Id==Active;
			TabBar->AddSlot().AutoWidth().Padding(2)
			[SNew(SBorder).Padding(1).BorderImage(FAppStyle::GetBrush("WhiteBrush")).BorderBackgroundColor(Selected?FStyleColors::Header:FStyleColors::Panel)
			[SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth()[SNew(SButton).ButtonStyle(&FNativeChatStyle::Get().QuietButton).ContentPadding(FMargin(8,5))
			.Text(FText::Format(LOCTEXT("TerminalNumber", "Terminal {Number}"), FFormatNamedArguments{{TEXT("Number"), Tab.Number}})).OnClicked_Lambda([this,Id]{Select(Id);return FReply::Handled();})]
			+SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Tag(FName(*(TEXT("NativeTerminal.Close.")+Id))).ButtonStyle(&FNativeChatStyle::Get().QuietButton).ContentPadding(FMargin(5,4)).Text(FText::FromString(TEXT("×")))
			.ToolTipText(LOCTEXT("CloseTerminalAndStopItsShellc063f2", "Close terminal and stop its shell")).OnClicked_Lambda([this,Id]{Close(Id);return FReply::Handled();})]]];
		}
	}
	void Changed(const FString& Id,TSharedRef<const Terminal::FView,ESPMode::ThreadSafe>){if(bActive && !bShutdown && Id==Active)Refresh();}
	void Refresh()
	{
		if(!bActive || bShutdown)return;
		const auto View=Terminal::Service().View(Active);
		if(!View){Screen->SetView(MakeShared<Terminal::FView,ESPMode::ThreadSafe>());SetMessage(LOCTEXT("TerminalControl5", "Open a terminal to use the project shell."));RestartButton->SetEnabled(false);ScrollBar->SetState(0,1);return;}
		Screen->SetView(View.ToSharedRef());
		const int32 History=View->Screen.HistoryLines,Total=History+View->Screen.Rows;
		ScrollBar->SetState(Total?float(History-View->Screen.ScrollOffset)/Total:0,Total?float(View->Screen.Rows)/Total:1);
		RestartButton->SetEnabled(View->Status==Terminal::EStatus::Exited || View->Status==Terminal::EStatus::Failed);
		if(View->Status==Terminal::EStatus::Starting)SetMessage(LOCTEXT("TerminalControl6", "Starting project shell…"));
		else if(View->Status==Terminal::EStatus::Running)
		{
			const FText Detail=View->Screen.ScrollOffset?LOCTEXT("Scrollback", "Scrollback · typing returns to the prompt"):(View->Screen.Title.IsEmpty()?LOCTEXT("Shortcuts", "Ctrl+Shift+C to copy · Ctrl+V to paste"):FText::FromString(View->Screen.Title));
			SetMessage(FText::Format(LOCTEXT("ShellStatus", "{Shell} · {Detail}"), FFormatNamedArguments{{TEXT("Shell"), FText::FromString(View->ShellLabel)}, {TEXT("Detail"), Detail}}));
		}
		else SetMessage(View->ShellLabel.IsEmpty()?View->Message:FText::Format(LOCTEXT("ShellStatus", "{Shell} · {Detail}"), FFormatNamedArguments{{TEXT("Shell"), FText::FromString(View->ShellLabel)}, {TEXT("Detail"), View->Message}}));
	}
	void RequestPaste()
	{
		const auto View=Terminal::Service().View(Active);if(!View || View->Status!=Terminal::EStatus::Running){SetMessage(LOCTEXT("TerminalControl7", "Wait for a running terminal before pasting."));return;}
		FString Clipboard;FPlatformApplicationMisc::ClipboardPaste(Clipboard);PendingPaste=Terminal::PreparePaste(Clipboard);
		if(!PendingPaste.Error.IsEmpty()){SetMessage(PendingPaste.Error);return;}
		if(PendingPaste.Text.IsEmpty())return;PasteTarget=Active;
		if(!PendingPaste.bMultiline){SendPaste();return;}
		PasteBar->ClearChildren();
		PasteBar->AddSlot().AutoHeight().Padding(8,6)[SNew(STextBlock).Font(FNativeChatStyle::Get().LabelFont).AutoWrapText(true)
			.Text(LOCTEXT("PasteMultipleLinesLineBreaksAreSentToTheShellAndMayRunCommandsNoe9df9b", "Paste multiple lines? Line breaks are sent to the shell and may run commands. No extra Enter is added."))];
		PasteBar->AddSlot().AutoHeight().Padding(8,2)[SNew(STextBlock).Font(FNativeChatStyle::Get().CodeFont).AutoWrapText(true).Text(FText::FromString(PendingPaste.Text.Left(512)))];
		PasteBar->AddSlot().AutoHeight()[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().AutoWidth()[Button(LOCTEXT("TerminalControl8", "Paste lines"),TEXT("NativeTerminal.ConfirmPaste"),[this]{SendPaste();})]
		+SHorizontalBox::Slot().AutoWidth()[Button(LOCTEXT("TerminalControl9", "Cancel"),TEXT("NativeTerminal.CancelPaste"),[this]{CancelPaste();Focus();})]];
	}
	void SendPaste()
	{
		const auto View=Terminal::Service().View(PasteTarget);
		if(PasteTarget!=Active || !View || View->Status!=Terminal::EStatus::Running){CancelPaste();SetMessage(LOCTEXT("TerminalControl10", "The target terminal changed. Paste again to choose the current terminal."));return;}
		const bool Accepted=Terminal::Service().Input(PasteTarget,Terminal::EncodePaste(PendingPaste,View->Screen.bBracketedPaste));CancelPaste();if(!Accepted)SetMessage(LOCTEXT("TerminalControl11", "Paste could not be queued. Try again."));Focus();
	}
	void CancelPaste(){PendingPaste=Terminal::FPaste();PasteTarget.Reset();if(PasteBar)PasteBar->ClearChildren();}
};
}
TSharedRef<SWidget> BuildNativeTerminalPanel(bool bStartInitialTerminal){return SNew(STerminalPanel).StartInitialTerminal(bStartInitialTerminal);}
void ShutdownNativeTerminalPanel(const TSharedRef<SWidget>& Panel){StaticCastSharedRef<STerminalPanel>(Panel)->Shutdown();}
void SetNativeTerminalPanelActive(const TSharedRef<SWidget>& Panel,bool bActive){StaticCastSharedRef<STerminalPanel>(Panel)->SetActive(bActive);}
void FocusNativeTerminalPanel(const TSharedRef<SWidget>& Panel){StaticCastSharedRef<STerminalPanel>(Panel)->Focus();}
bool QueueNativeTerminalCommand(const TSharedRef<SWidget>& Panel,const FString& Command,bool bExecute,const FString& WorkingDirectory){return StaticCastSharedRef<STerminalPanel>(Panel)->QueueCommand(Command,bExecute,WorkingDirectory);}
#if WITH_DEV_AUTOMATION_TESTS
FSlateFontInfo NativeTerminalFontForTest(bool bCombining){return TerminalFont(bCombining);}
FNativeTerminalReadbackForTest ReadNativeTerminalPanelForTest(const TSharedRef<SWidget>& Panel)
{
	check(IsInGameThread());return StaticCastSharedRef<STerminalPanel>(Panel)->Readback();
}
TSharedRef<SWidget> BuildNativeTerminalScreenForTest(const Terminal::FSnapshot& Snapshot,TFunction<void(const FString&)> Input)
{
	const auto Screen=SNew(STerminalScreen).Input(MoveTemp(Input));
	auto View=MakeShared<Terminal::FView,ESPMode::ThreadSafe>();View->Screen=Snapshot;View->Status=Terminal::EStatus::Running;Screen->SetView(View);return Screen;
}
#endif
}

#undef LOCTEXT_NAMESPACE
