// Copyright 2026 Betide Studio. All Rights Reserved.
// Opt-in real Windows shell diagnostic. Deliberately outside NativeChat.* so
// ordinary synthetic CPU/render selectors never start an operating-system shell.
#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "NativeChat/NativeChatTerminal.h"
#include "NativeChat/NativeChatTerminalService.h"
#include "NativeChat/NativeChatSessionExport.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "TerminalManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

namespace NeoStackNativeChat
{
namespace
{
FString AbsoluteTerminalPath(FString Value)
{
	Value=FPaths::ConvertRelativePathToFull(Value);FPaths::NormalizeFilename(Value);
	FPaths::CollapseRelativeDirectories(Value);FPaths::RemoveDuplicateSlashes(Value);
	while(Value.Len()>3 && Value.EndsWith(TEXT("/")))Value.LeftChopInline(1);
	return Value;
}
bool NoTerminalReparseAncestor(FString Path)
{
	while(Path.Len()>3)
	{
		const DWORD Attributes=GetFileAttributesW(*Path);
		if(Attributes==INVALID_FILE_ATTRIBUTES || (Attributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;
		const FString Parent=FPaths::GetPath(Path);if(Parent==Path)return false;Path=Parent;
	}
	return true;
}
bool TerminalAcceptancePreflight(FString& Root,FString& Error)
{
	if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackAllowRealTerminalAcceptance")) ||
		!FParse::Value(FCommandLine::Get(),TEXT("NeoStackTerminalAcceptanceRoot="),Root))
	{Error=TEXT("Requires both explicit real-terminal flag and an owned acceptance root.");return false;}
	if(FPaths::IsRelative(Root)){Error=TEXT("Acceptance root must be absolute.");return false;}
	Root=AbsoluteTerminalPath(Root);
	const FString Parent=AbsoluteTerminalPath(FPaths::ProjectSavedDir()/TEXT("Automation/NativeTerminalAcceptance"));
	FGuid Owner;
	if(!FPaths::GetPath(Root).Equals(Parent,ESearchCase::IgnoreCase) || !FGuid::ParseExact(FPaths::GetCleanFilename(Root),EGuidFormats::Digits,Owner))
	{Error=TEXT("Acceptance root must be a GUID child of this project's Saved/Automation/NativeTerminalAcceptance.");return false;}
	const FString Cwd=Root/TEXT("working directory");
	if(!IFileManager::Get().DirectoryExists(*Cwd) || !NoTerminalReparseAncestor(Cwd))
	{Error=TEXT("Owned working directory is missing or a path ancestor is a reparse point.");return false;}
	const FString Marker=Root/TEXT("owner.txt");FString Text;
	if(!NoTerminalReparseAncestor(Marker) || !FFileHelper::LoadFileToString(Text,*Marker) || Text!=TEXT("neostack-conpty-acceptance-v1\n")+Root+TEXT("\n"))
	{Error=TEXT("Exact owned real-terminal acceptance marker is missing.");return false;}
	if(FTerminalManager::Get().SessionCountForTest()!=0)
	{Error=TEXT("Run in an owned editor with no existing terminal sessions.");return false;}
	return true;
}
TSharedPtr<SWidget> FindTerminalControl(const TSharedRef<SWidget>& Root,FName ControlTag)
{
	if(!Root->GetVisibility().IsVisible())return nullptr;if(Root->GetTag()==ControlTag)return Root;
	FChildren* Children=Root->GetChildren();for(int32 I=0;I<Children->Num();++I)
		if(auto Found=FindTerminalControl(Children->GetChildAt(I),ControlTag))return Found;
	return nullptr;
}
class FRealConPTYCheck final : public IAutomationLatentCommand
{
public:
	FRealConPTYCheck(FAutomationTestBase* InTest,FString InRoot):Test(InTest),Root(MoveTemp(InRoot))
	{
		Cwd=Root/TEXT("working directory");Token=FPaths::GetCleanFilename(Root).Left(8);
		StageOutput=TEXT("NS_STAGE_")+Token;Literal=TEXT("NS_LITERAL_")+Token+TEXT("_'$x;`\"&|%()");
		FString Error;
		if(!BuildNativeTerminalCommand(TEXT("codex-acp"),FString(),Literal,Resume,Error)){Fail(Error);return;}
		// Never execute Resume. A separate terminal will evaluate only its literal
		// argument as data to Console.WriteLine, using the production quoting.
		LiteralCommand=TEXT("[Console]::WriteLine(")+Resume.RightChop(FString(TEXT("codex resume ")).Len())+TEXT(")");
		// PSReadLine accepts/persists its first line before executing it. This
		// benign setup line may therefore enter normal shell history. Further
		// fixture commands are memory-only; no user's history file is deleted.
		HistorySetup=TEXT("if(Get-Module PSReadLine){Set-PSReadLineOption -HistorySaveStyle SaveNothing}");
		HistoryCheck=TEXT("[Console]::WriteLine('NS_HISTORY_'+$(if(Get-Module PSReadLine){(Get-PSReadLineOption).HistorySaveStyle}else{'absent'}))");
		Staged=HistorySetup+TEXT(";[Console]::WriteLine('")+StageOutput+TEXT("')");
		PreviousFocus=FSlateApplication::Get().GetKeyboardFocusedWidget();
		Panel=BuildNativeTerminalPanel(false);
		Window=SNew(SWindow).Title(FText::FromString(TEXT("Owned native ConPTY acceptance"))).ClientSize(FVector2D(1280,720))[Panel.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
		if(!QueueNativeTerminalCommand(Panel.ToSharedRef(),Resume,false,Cwd))Fail(TEXT("Production panel did not queue the staged resume command."));
		else ArmDiagnostics();
	}
	~FRealConPTYCheck(){Cleanup();}
	bool Update()override
	{
		if(bFailed){Save(false);Cleanup();return true;}
		const double Now=FPlatformTime::Seconds();
		if(Now-Started>100 || Now-Changed>12){Fail(FString::Printf(TEXT("Real ConPTY timeout at step %d."),Step));return false;}
		if(Now-Changed<.25)return false;
		const auto Read=ReadNativeTerminalPanelForTest(Panel.ToSharedRef());
		if(Read.View && Read.View->Status==Terminal::EStatus::Failed){Fail(Read.View->Message.ToString());return false;}
		if(Step==0)
		{
			if(!Running(Read) || !HasText(Read,Resume))return false;
			if(!Inspect(Read))return false;Capture(TEXT("staged-resume.png"));
			// Close through the real control, with no Enter ever sent to this tab.
			if(!Press(FName(*(TEXT("NativeTerminal.Close.")+Read.ActiveId))))return false;
			Next(Now);return false;
		}
		if(Step==1)
		{
			if(Read.TabCount || FTerminalManager::Get().SessionCountForTest() || !AllStopped())return false;
			if(!QueueNativeTerminalCommand(Panel.ToSharedRef(),Staged,false,Cwd)){Fail(TEXT("Could not stage benign command."));return false;}
			ArmDiagnostics();
			Next(Now);return false;
		}
		if(Step==2)
		{
			if(!Running(Read) || !HasText(Read,Staged))return false;
			if(HasLine(Read,StageOutput)){Fail(TEXT("bExecute=false executed the staged command before Enter."));return false;}
			if(!Inspect(Read))return false;
			Capture(TEXT("staged-benign.png"));SaveGrid(TEXT("before-enter.json"),Read);
			Key(EKeys::Enter);Next(Now);return false;
		}
		if(Step==3)
		{
			if(!HasLine(Read,StageOutput))return false;
			Type(HistoryCheck);Key(EKeys::Enter);Next(Now);return false;
		}
		if(Step==4)
		{
			if(!HasLine(Read,TEXT("NS_HISTORY_SaveNothing")) && !HasLine(Read,TEXT("NS_HISTORY_absent")))return false;
			if(!bLiteralSent){Type(LiteralCommand);Key(EKeys::Enter);bLiteralSent=true;Changed=Now;return false;}
			if(!HasLine(Read,Literal))return false;
			Type(TEXT("[Console]::WriteLine('NS_EDIT_")+Token+TEXT("OX"));
			Key(EKeys::BackSpace);Key(EKeys::Left);Key(EKeys::Right);Type(TEXT("K')"));Key(EKeys::Enter);Next(Now);return false;
		}
		if(Step==5)
		{
			if(!HasLine(Read,TEXT("NS_EDIT_")+Token+TEXT("OK")))return false;
			Type(TEXT("[Console]::WriteLine((Get-Location).Path)"));Key(EKeys::Enter);Next(Now);return false;
		}
		if(Step==6)
		{
			FString NativeCwd=Cwd;NativeCwd.ReplaceInline(TEXT("/"),TEXT("\\"));
			if(!HasText(Read,NativeCwd))return false;
			Type(TEXT("[Console]::WriteLine('NS_UTF_")+Token+TEXT("_é界');[Console]::WriteLine('NS_CP_'+[Console]::InputEncoding.CodePage+'_'+[Console]::OutputEncoding.CodePage+'_'+$OutputEncoding.CodePage);[Console]::Write([char]27+'[31mNS_RED_")+Token+TEXT("'+[char]27+'[0m'+[Environment]::NewLine)"));Key(EKeys::Enter);Next(Now);return false;
		}
		if(Step==7)
		{
			if(!HasLine(Read,TEXT("NS_UTF_")+Token+TEXT("_é界")) || !HasLine(Read,TEXT("NS_CP_65001_65001_65001")) || !HasLine(Read,TEXT("NS_RED_")+Token))return false;
			bool Red=false;for(const auto& Line:Read.View->Screen.Lines)
				if(Terminal::FScreen::Text(Line).TrimEnd()==TEXT("NS_RED_")+Token)
					for(const auto& Cell:Line)if(Cell.Glyph==uint32('N') && Cell.Foreground==FColor(205,49,49))Red=true;
			if(!Red){Fail(TEXT("Real ANSI output did not produce red grid cells."));return false;}
			Capture(TEXT("real-output.png"));OldSize=FIntPoint(Read.View->Screen.Columns,Read.View->Screen.Rows);
			Window->Resize(FVector2D(1000,600)*FSlateApplication::Get().GetApplicationScale()*Window->GetDPIScaleFactor());Next(Now);return false;
		}
		if(Step==8)
		{
			if(!Running(Read) || FIntPoint(Read.View->Screen.Columns,Read.View->Screen.Rows)==OldSize)return false;
			ExpectedSize=FIntPoint(Read.View->Screen.Columns,Read.View->Screen.Rows);
			Type(TEXT("[Console]::WriteLine(('NS_SIZE_{0}x{1}' -f [Console]::WindowWidth,[Console]::WindowHeight))"));Key(EKeys::Enter);Next(Now);return false;
		}
		if(Step==9)
		{
			if(!HasLine(Read,FString::Printf(TEXT("NS_SIZE_%dx%d"),ExpectedSize.X,ExpectedSize.Y)))return false;
			Type(TEXT("exit 23"));Key(EKeys::Enter);Next(Now);return false;
		}
		if(Step==10)
		{
			if(!Read.View || Read.View->Status!=Terminal::EStatus::Exited || !AllStopped())return false;
			if(Read.View->ExitCode!=23){Fail(TEXT("Real shell exit code was not 23."));return false;}
			ExitedId=Read.ActiveId;Capture(TEXT("exited.png"));
			if(!Press(TEXT("NativeTerminal.Restart")))return false;ArmDiagnostics();Next(Now);return false;
		}
		if(Step==11)
		{
			if(!Running(Read) || Read.ActiveId==ExitedId)return false;
			if(!Inspect(Read))return false;
			if(HasText(Read,Staged)){Fail(TEXT("Restart replayed the initial command."));return false;}
			Type(HistorySetup+TEXT(";[Console]::WriteLine((Get-Location).Path)"));Key(EKeys::Enter);Next(Now);return false;
		}
		if(Step==12)
		{
			FString NativeCwd=Cwd;NativeCwd.ReplaceInline(TEXT("/"),TEXT("\\"));if(!HasText(Read,NativeCwd))return false;
			if(!bRestartHistoryChecked){Type(HistoryCheck);Key(EKeys::Enter);bRestartHistoryChecked=true;Changed=Now;return false;}
			if(!HasLine(Read,TEXT("NS_HISTORY_SaveNothing")) && !HasLine(Read,TEXT("NS_HISTORY_absent")))return false;
			// Keep this owned shell busy so Close must end a live process.
			Type(TEXT("[Console]::WriteLine('NS_BUSY_")+Token+TEXT("');Start-Sleep -Seconds 30"));Key(EKeys::Enter);Next(Now);return false;
		}
		if(Step==13)
		{
			if(!HasLine(Read,TEXT("NS_BUSY_")+Token))return false;
			if(!Press(FName(*(TEXT("NativeTerminal.Close.")+Read.ActiveId))))return false;Next(Now);return false;
		}
		if(Step==14)
		{
			if(Read.TabCount || FTerminalManager::Get().SessionCountForTest() || !AllStopped())return false;
			Save(true);Cleanup();return true;
		}
		return false;
	}
private:
	FAutomationTestBase* Test;
	FString Root,Cwd,Token,Literal,Resume,LiteralCommand,Staged,StageOutput,ExitedId,HistorySetup,HistoryCheck;
	TSharedPtr<SWidget> Panel;TSharedPtr<SWindow> Window;TWeakPtr<SWidget> PreviousFocus;
	TArray<FProcHandle> Processes;TArray<TSharedPtr<FJsonValue>> Inspections;
	FString Failure,LastRoutedKey;int32 FailureStep=INDEX_NONE,TypedCharacters=0;bool bLastKeyHandled=false,bFailureCapture=false;
	int32 Step=0;FIntPoint OldSize,ExpectedSize;bool bFailed=false,bClosed=false,bLiteralSent=false,bRestartHistoryChecked=false;
	double Started=FPlatformTime::Seconds(),Changed=Started;
	void Fail(const FString& Error)
	{
		if(bFailed)return;bFailed=true;Failure=Error;FailureStep=Step;Test->AddError(Error);
		if(Panel)bFailureCapture=TryCapture(TEXT("failure.png"));
	}
	void ArmDiagnostics()
	{
		const auto Read=ReadNativeTerminalPanelForTest(Panel.ToSharedRef());
		if(!Terminal::Service().EnableDiagnosticsForTest(Read.ActiveId))Fail(TEXT("Cannot enable bounded diagnostics for the owned terminal."));
	}
	void Next(double Now){++Step;Changed=Now;Test->AddInfo(FString::Printf(TEXT("Real ConPTY acceptance completed step %d"),Step-1));}
	bool Running(const FNativeTerminalReadbackForTest& R)const{return R.View && R.View->Status==Terminal::EStatus::Running;}
	bool HasLine(const FNativeTerminalReadbackForTest& R,const FString& Text)const
	{
		if(!R.View)return false;for(const auto& Line:R.View->Screen.Lines)if(Terminal::FScreen::Text(Line).TrimEnd()==Text)return true;return false;
	}
	bool HasText(const FNativeTerminalReadbackForTest& R,const FString& Text)const
	{
		if(!R.View)return false;FString Visible;for(const auto& Line:R.View->Screen.Lines)Visible+=Terminal::FScreen::Text(Line);return Visible.Contains(Text);
	}
	bool Inspect(const FNativeTerminalReadbackForTest& R)
	{
		FTerminalInspectionForTest Info;FProcHandle Process;
		if(!FTerminalManager::Get().InspectForTest(R.View->BridgeIdForTest,Info,Process))
		{if(Process.IsValid())FPlatformProcess::CloseProc(Process);Fail(TEXT("Could not duplicate the production shell's exact process handle."));return false;}
		Processes.Add(Process);
		WCHAR System[MAX_PATH+1]={};const UINT Length=GetSystemDirectoryW(System,UE_ARRAY_COUNT(System));
		if(!Length || Length>=UE_ARRAY_COUNT(System)){Fail(TEXT("Cannot resolve the OS system directory."));return false;}
		// Compare the complete fixed bootstrap: no staged session/command may enter shell argv.
		const FString Expected=TEXT("\"")+FPaths::Combine(FString(System),TEXT("WindowsPowerShell/v1.0/powershell.exe"))+TEXT("\" -NoLogo -NoProfile -NoExit -Command \"try { [Console]::InputEncoding = [Text.UTF8Encoding]::new($false); [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false); $global:OutputEncoding = [Console]::OutputEncoding } catch { [Console]::Error.WriteLine('Could not initialize UTF-8 for this terminal.'); exit 1 }\"");
		if(Info.Shell!=Expected || R.View->ShellLabel!=TEXT("Windows PowerShell") || AbsoluteTerminalPath(Info.WorkingDirectory)!=Cwd)
		{Fail(TEXT("The actual production shell, visible label or original runtime working directory differs from the contract."));return false;}
		auto Json=MakeShared<FJsonObject>();Json->SetStringField(TEXT("localId"),R.ActiveId);Json->SetStringField(TEXT("bridgeId"),R.View->BridgeIdForTest);
		Json->SetNumberField(TEXT("processId"),Info.ProcessId);Json->SetStringField(TEXT("shell"),Info.Shell);Json->SetStringField(TEXT("workingDirectory"),Info.WorkingDirectory);
		Inspections.Add(MakeShared<FJsonValueObject>(Json));return true;
	}
	bool AllStopped()const{for(const auto& P:Processes)if(WaitForSingleObject(P.Get(),0)!=WAIT_OBJECT_0)return false;return true;}
	bool FocusScreen()
	{
		const auto Screen=FindTerminalControl(Panel.ToSharedRef(),TEXT("NativeTerminal.Screen"));if(!Screen){Fail(TEXT("Production screen missing."));return false;}
		FocusNativeTerminalPanel(Panel.ToSharedRef());
		if(FSlateApplication::Get().GetKeyboardFocusedWidget()!=Screen){Fail(TEXT("Refusing to send fixture input outside the owned terminal screen."));return false;}return true;
	}
	void Type(const FString& Text)
	{
		if(bFailed || !FocusScreen())return;for(TCHAR C:Text)
		{
			if(!FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(C,FModifierKeysState(),0,false))){Fail(TEXT("Owned screen did not handle a routed fixture character."));return;}
			++TypedCharacters;
		}
	}
	void Key(FKey KeyValue)
	{
		if(bFailed || !FocusScreen())return;const FKeyEvent E(KeyValue,FModifierKeysState(),0,false,0,0);
		LastRoutedKey=KeyValue.ToString();bLastKeyHandled=FSlateApplication::Get().ProcessKeyDownEvent(E);FSlateApplication::Get().ProcessKeyUpEvent(E);
		if(!bLastKeyHandled)Fail(TEXT("Owned screen did not handle routed key: ")+LastRoutedKey);
	}
	bool Press(FName ControlTag)
	{
		const auto Button=FindTerminalControl(Panel.ToSharedRef(),ControlTag);
		if(!Button || !Button->IsEnabled()){Fail(TEXT("Production terminal control missing or disabled: ")+ControlTag.ToString());return false;}
		FSlateApplication::Get().SetKeyboardFocus(Button,EFocusCause::SetDirectly);
		if(FSlateApplication::Get().GetKeyboardFocusedWidget()!=Button){Fail(TEXT("Cannot focus owned terminal control."));return false;}
		const FKeyEvent E(EKeys::Enter,FModifierKeysState(),0,false,0,0);FSlateApplication::Get().ProcessKeyDownEvent(E);FSlateApplication::Get().ProcessKeyUpEvent(E);return true;
	}
	bool TryCapture(const TCHAR* Name)
	{
		if(!Panel)return false;
		TArray<FColor> Pixels;FIntVector Size;
		return FSlateApplication::Get().TakeScreenshot(Panel.ToSharedRef(),Pixels,Size) && !Pixels.IsEmpty() &&
			FImageUtils::SaveImageByExtension(*(Root/Name),FImageView(Pixels.GetData(),Size.X,Size.Y));
	}
	void Capture(const TCHAR* Name){if(!TryCapture(Name))Fail(TEXT("Could not save owned real-terminal pixels."));}
	TSharedRef<FJsonObject> GridDiagnostic(const FNativeTerminalReadbackForTest& Read)const
	{
		auto Json=MakeShared<FJsonObject>();Json->SetStringField(TEXT("activeId"),Read.ActiveId);Json->SetNumberField(TEXT("tabCount"),Read.TabCount);
		Json->SetStringField(TEXT("lastRoutedKey"),LastRoutedKey);Json->SetBoolField(TEXT("lastKeyHandled"),bLastKeyHandled);Json->SetNumberField(TEXT("typedCharacters"),TypedCharacters);
		Json->SetBoolField(TEXT("hasView"),Read.View.IsValid());if(!Read.View)return Json;
		const auto& View=*Read.View;const auto& Screen=View.Screen;const auto& D=View.DiagnosticsForTest;
		Json->SetNumberField(TEXT("status"),int32(View.Status));Json->SetStringField(TEXT("message"),View.Message.ToString());Json->SetStringField(TEXT("shellLabel"),View.ShellLabel);
		Json->SetNumberField(TEXT("columns"),Screen.Columns);Json->SetNumberField(TEXT("rows"),Screen.Rows);Json->SetNumberField(TEXT("cursorX"),Screen.Cursor.X);Json->SetNumberField(TEXT("cursorY"),Screen.Cursor.Y);
		Json->SetNumberField(TEXT("revision"),Screen.Revision);Json->SetNumberField(TEXT("historyLines"),Screen.HistoryLines);Json->SetNumberField(TEXT("scrollOffset"),Screen.ScrollOffset);
		Json->SetBoolField(TEXT("alternate"),Screen.bAlternate);Json->SetBoolField(TEXT("applicationCursor"),Screen.bApplicationCursor);Json->SetBoolField(TEXT("bracketedPaste"),Screen.bBracketedPaste);
		FString NativeCwd=Cwd;NativeCwd.ReplaceInline(TEXT("/"),TEXT("\\"));Json->SetBoolField(TEXT("defaultPowerShellPromptVisible"),HasText(Read,TEXT("PS ")+NativeCwd+TEXT(">")));
		Json->SetBoolField(TEXT("expectedStageOutputLineVisible"),HasLine(Read,StageOutput));Json->SetStringField(TEXT("expectedStageOutput"),StageOutput);
		TArray<TSharedPtr<FJsonValue>> Lines;for(int32 I=0;I<FMath::Min(Screen.Lines.Num(),Terminal::FScreen::MaxRows);++I)
			Lines.Add(MakeShared<FJsonValueString>(Terminal::FScreen::Text(Screen.Lines[I]).Left(Terminal::FScreen::MaxColumns*4)));
		Json->SetArrayField(TEXT("visibleGrid"),Lines);Json->SetBoolField(TEXT("traceEnabled"),D.bEnabled);
		Json->SetNumberField(TEXT("rawOutputBytesTotal"),D.OutputBytes);Json->SetNumberField(TEXT("userWriteAttempts"),D.UserWriteAttempts);Json->SetNumberField(TEXT("userWriteSuccesses"),D.UserWriteSuccesses);
		Json->SetNumberField(TEXT("userWrittenCharacters"),D.UserWrittenCharacters);Json->SetNumberField(TEXT("replyWriteSuccesses"),D.ReplyWriteSuccesses);
		Json->SetStringField(TEXT("lastUserInputHex"),D.LastUserInputHex);Json->SetStringField(TEXT("rawOutputTailBase64"),FBase64::Encode(D.OutputTail));
		return Json;
	}
	void SaveGrid(const TCHAR* Name,const FNativeTerminalReadbackForTest& Read)
	{
		FString Text;FJsonSerializer::Serialize(GridDiagnostic(Read),TJsonWriterFactory<>::Create(&Text));
		if(!FFileHelper::SaveStringToFile(Text,*(Root/Name),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))Fail(TEXT("Cannot write bounded terminal grid evidence."));
	}
	void Save(bool Passed)
	{
		auto Json=MakeShared<FJsonObject>();Json->SetStringField(TEXT("kind"),TEXT("real-native-conpty-acceptance-v1"));Json->SetBoolField(TEXT("passed"),Passed && !bFailed);
		Json->SetNumberField(TEXT("completedStep"),Step);Json->SetArrayField(TEXT("actualProcesses"),Inspections);Json->SetBoolField(TEXT("providerCommandExecuted"),false);
		Json->SetStringField(TEXT("failure"),Failure);Json->SetNumberField(TEXT("failureStep"),FailureStep);Json->SetBoolField(TEXT("failureScreenshotSaved"),bFailureCapture);
		if(Panel)Json->SetObjectField(TEXT("terminalDiagnostic"),GridDiagnostic(ReadNativeTerminalPanelForTest(Panel.ToSharedRef())));
		Json->SetBoolField(TEXT("allObservedProcessHandlesSignaled"),AllStopped());Json->SetNumberField(TEXT("remainingManagerSessions"),FTerminalManager::Get().SessionCountForTest());
		Json->SetStringField(TEXT("historyScope"),TEXT("Initial benign SaveNothing setup line may persist for each executing shell; subsequent SaveNothing or absent-module readback required. No user history is deleted."));
		FString Text;FJsonSerializer::Serialize(Json,TJsonWriterFactory<>::Create(&Text));
		if(!FFileHelper::SaveStringToFile(Text,*(Root/TEXT("receipt.json")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))Test->AddError(TEXT("Cannot write real-terminal acceptance receipt."));
	}
	void Cleanup()
	{
		if(bClosed)return;bClosed=true;if(Panel)ShutdownNativeTerminalPanel(Panel.ToSharedRef());
		if(Window){Window->SetContent(SNullWidget::NullWidget);Window->RequestDestroyWindow();Window.Reset();}Panel.Reset();
		for(auto& Process:Processes)FPlatformProcess::CloseProc(Process);Processes.Reset();
		if(const auto Previous=PreviousFocus.Pin())if(FSlateApplication::Get().FindWidgetWindow(Previous.ToSharedRef()))FSlateApplication::Get().SetKeyboardFocus(Previous);
	}
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalRealConPTYAcceptance,"NeoStack.Diagnostics.Terminal.ConPTYAcceptance",
	EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter|EAutomationTestFlags::NonNullRHI)
bool FNativeTerminalRealConPTYAcceptance::RunTest(const FString&)
{
	if(!RequireNativeChatRendering(*this))return false;
	FString Root,Error;if(!TerminalAcceptancePreflight(Root,Error)){AddError(Error);return false;}
	ADD_LATENT_AUTOMATION_COMMAND(FRealConPTYCheck(this,Root));return true;
}
}
#endif
