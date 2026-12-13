// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatTerminalService.h"
#include "NativeChat/NativeChatTerminal.h"
#include "TerminalManager.h"
#include "Containers/Ticker.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Misc/Base64.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include <atomic>

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatTerminalService"

namespace NeoStackNativeChat::Terminal
{
namespace
{
bool ResolveNativeShell(FString& CommandLine,FString& Label)
{
#if PLATFORM_WINDOWS
	// Resume commands use PowerShell literal quoting. Resolve the OS-owned
	// executable directly, without PATH, COMSPEC or user PowerShell profiles.
	WCHAR Directory[MAX_PATH + 1] = {};
	const UINT Length=GetSystemDirectoryW(Directory,UE_ARRAY_COUNT(Directory));
	if(!Length || Length>=UE_ARRAY_COUNT(Directory))return false;
	const FString Executable=FPaths::Combine(FString(Directory),TEXT("WindowsPowerShell/v1.0/powershell.exe"));
	if(!IFileManager::Get().FileExists(*Executable))return false;
	// ConPTY transports UTF-8, but Windows PowerShell otherwise encodes .NET
	// console output with the legacy code page before ConPTY can translate it.
	// Configure only this new shell and its console; profiles and machine/user
	// settings are unchanged. The startup code never includes a staged command.
	const TCHAR* Initialization = TEXT("try { [Console]::InputEncoding = [Text.UTF8Encoding]::new($false); [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false); $global:OutputEncoding = [Console]::OutputEncoding } catch { [Console]::Error.WriteLine('Could not initialize UTF-8 for this terminal.'); exit 1 }");
	CommandLine=TEXT("\"")+Executable+TEXT("\" -NoLogo -NoProfile -NoExit -Command \"")+Initialization+TEXT("\"");
	Label=TEXT("Windows PowerShell");
#else
	CommandLine.Reset();Label=TEXT("Project shell");
#endif
	return true;
}
}
struct FService::FImpl final : FRunnable
{
	enum class EWork : uint8 { Open, Input, Resize, Scroll, Output, Exit, Close
#if WITH_DEV_AUTOMATION_TESTS
		, EnableDiagnostics
#endif
	};
	struct FWork { EWork Kind; FString Id, Data, Directory; FIntPoint Size{80,24}; int32 Value=0; bool bExecute=false; };
	struct FSession
	{
		FString Bridge;
		FScreen Screen;
		EStatus Status=EStatus::Starting;
		FText Message; FString ShellLabel;
		int32 Offset=0, ExitCode=0;
#if WITH_DEV_AUTOMATION_TESTS
		FDiagnosticsForTest Diagnostics;
#endif
	};
	FService& Owner;
	FRunnableThread* Thread=nullptr;
	FEvent* Event=nullptr;
	std::atomic<bool> Stopping{false};
	FCriticalSection QueueLock, WakeLock;
	TArray<FWork> Queue;
	TSet<FString> Overflow;
	int32 QueuedBytes=0;
	TMap<FString,FSession> Sessions; // worker only
	TMap<FString,TSharedPtr<const FView,ESPMode::ThreadSafe>> Latest; // game thread only
	TMap<FString,TSharedPtr<const FView,ESPMode::ThreadSafe>> Pending; // WakeLock
	FTSTicker::FDelegateHandle WakeHandle;
	bool bWakeQueued=false;
	FDelegateHandle OutputHandle, ExitHandle;
	explicit FImpl(FService& InOwner):Owner(InOwner){}
	bool Enqueue(FWork Work)
	{
		if(!Thread || Stopping.load())return false;
		FScopeLock Lock(&QueueLock);
		const int32 Bytes=(Work.Data.Len()+Work.Directory.Len())*sizeof(TCHAR);
		if(Work.Kind==EWork::Close || Work.Kind==EWork::Exit) { /* Terminal lifecycle messages must not be dropped behind output. */ }
		else if(Queue.Num()>=256 || Bytes>256*1024 || QueuedBytes+Bytes>2*1024*1024)
		{
			// Never silently drop VT bytes and keep displaying a corrupt screen.
			if(Work.Kind==EWork::Output)Overflow.Add(Work.Id);
			Event->Trigger();return false;
		}
		// Geometry and scroll bursts need only their most recent request.
		if(Work.Kind==EWork::Resize || Work.Kind==EWork::Scroll)
			for(int32 I=Queue.Num()-1;I>=0;--I)if(Queue[I].Kind==Work.Kind && Queue[I].Id==Work.Id){Queue[I]=MoveTemp(Work);Event->Trigger();return true;}
		QueuedBytes+=Bytes;Queue.Add(MoveTemp(Work));Event->Trigger();return true;
	}
	void Publish(const FString& Id,const FSession& Session)
	{
		auto Value=MakeShared<FView,ESPMode::ThreadSafe>();Value->Screen=Session.Screen.Snapshot(Session.Offset);
		Value->Status=Session.Status;Value->Message=Session.Message;Value->ExitCode=Session.ExitCode;
		Value->ShellLabel=Session.ShellLabel;
#if WITH_DEV_AUTOMATION_TESTS
		Value->BridgeIdForTest=Session.Bridge;
		Value->DiagnosticsForTest=Session.Diagnostics;
#endif
		FScopeLock Lock(&WakeLock);if(Stopping.load())return;Pending.Add(Id,Value);
		if(bWakeQueued)return;
		bWakeQueued=true;
		WakeHandle=FTSTicker::GetCoreTicker().AddTicker(TEXT("NeoStack.NativeTerminal.Output"),0,
			[this](float)
			{
				TMap<FString,TSharedPtr<const FView,ESPMode::ThreadSafe>> Completed;
				{FScopeLock Guard(&WakeLock);Completed=MoveTemp(Pending);Pending.Reset();bWakeQueued=false;WakeHandle.Reset();}
				if(Stopping.load())return false;
				for(auto& Pair:Completed)if(Latest.Contains(Pair.Key)){Latest[Pair.Key]=Pair.Value;Owner.OnView.Broadcast(Pair.Key,Pair.Value.ToSharedRef());}
				return false;
			});
	}
	void Fail(FSession& S,const FText& Message)
	{
		S.Status=EStatus::Failed;S.Message=Message;
		if(!S.Bridge.IsEmpty()){FTerminalManager::Get().CloseTerminal(S.Bridge);S.Bridge.Reset();}
	}
	FString FindBridge(const FString& Bridge) const
	{
		for(const auto& Pair:Sessions)if(Pair.Value.Bridge==Bridge)return Pair.Key;return FString();
	}
	bool WriteInput(FSession& S,const FString& Text,bool bReply=false)
	{
		const bool Written=FTerminalManager::Get().WriteTerminal(S.Bridge,Text);
#if WITH_DEV_AUTOMATION_TESTS
		auto& D=S.Diagnostics;
		if(bReply){if(Written)++D.ReplyWriteSuccesses;}
		else
		{
			++D.UserWriteAttempts;if(Written){++D.UserWriteSuccesses;D.UserWrittenCharacters+=Text.Len();}
			if(D.bEnabled)
			{
				const FTCHARToUTF8 Bytes(*Text,Text.Len());D.LastUserInputHex.Reset();
				for(int32 I=0;I<FMath::Min(Bytes.Length(),128);++I)D.LastUserInputHex+=FString::Printf(TEXT("%02x"),uint32(uint8(Bytes.Get()[I])));
			}
		}
#endif
		return Written;
	}
	void Process(FWork& W)
	{
		if(W.Kind==EWork::Open)
		{
			FSession& S=Sessions.Add(W.Id);
			if(W.Directory.IsEmpty() || W.Directory.Len()>32768 || FPaths::IsRelative(W.Directory) || !IFileManager::Get().DirectoryExists(*W.Directory))
			{
				S.Status=EStatus::Failed;S.Message=LOCTEXT("TerminalStatus0", "The terminal working directory must be an existing absolute directory.");Publish(W.Id,S);return;
			}
			FString ShellCommand;
			if(!ResolveNativeShell(ShellCommand,S.ShellLabel))
			{
				S.Status=EStatus::Failed;S.Message=LOCTEXT("TerminalStatus1", "Windows PowerShell is unavailable in the system directory. The terminal could not start.");Publish(W.Id,S);return;
			}
			S.Bridge=FTerminalManager::Get().StartTerminal(W.Directory,ShellCommand);
			if(S.Bridge.IsEmpty()){S.Status=EStatus::Failed;S.Message=LOCTEXT("TerminalStatus2", "Could not start the project shell. Check the terminal limit and system shell.");}
			else
			{
				S.Status=EStatus::Running;
				if(!W.Data.IsEmpty() && !WriteInput(S,W.Data+(W.bExecute?TEXT("\r"):TEXT(""))))Fail(S,LOCTEXT("TerminalStatus3", "The command could not be sent to the new terminal."));
			}
			Publish(W.Id,S);return;
		}
		const FString Id=(W.Kind==EWork::Output || W.Kind==EWork::Exit)?FindBridge(W.Id):W.Id;
		FSession* S=Sessions.Find(Id);if(!S)return;
#if WITH_DEV_AUTOMATION_TESTS
		if(W.Kind==EWork::EnableDiagnostics){S->Diagnostics.bEnabled=true;Publish(Id,*S);return;}
#endif
		if(W.Kind==EWork::Close){if(!S->Bridge.IsEmpty())FTerminalManager::Get().CloseTerminal(S->Bridge);Sessions.Remove(Id);return;}
		if(W.Kind==EWork::Output && S->Status==EStatus::Running)
		{
			TArray<uint8> Bytes;
			if(!FBase64::Decode(W.Data,Bytes)){Fail(*S,LOCTEXT("TerminalStatus4", "Invalid terminal output packet."));}
			else
			{
#if WITH_DEV_AUTOMATION_TESTS
				auto& D=S->Diagnostics;D.OutputBytes+=Bytes.Num();
				if(D.bEnabled)
				{
					constexpr int32 Limit=16*1024;const int32 Keep=FMath::Min(Bytes.Num(),Limit);
					const int32 Remove=FMath::Max(0,D.OutputTail.Num()+Keep-Limit);
					if(Remove)D.OutputTail.RemoveAt(0,Remove,EAllowShrinking::No);
					if(Keep)D.OutputTail.Append(Bytes.GetData()+Bytes.Num()-Keep,Keep);
				}
#endif
				const int32 Before=S->Screen.HistoryCount();S->Screen.Feed(Bytes);
				if(S->Offset>0)S->Offset=FMath::Min(S->Screen.HistoryCount(),S->Offset+FMath::Max(0,S->Screen.HistoryCount()-Before));
				const FString Reply=S->Screen.TakeReplies();
				if(!Reply.IsEmpty() && !WriteInput(*S,Reply,true))Fail(*S,LOCTEXT("TerminalStatus5", "The shell stopped accepting terminal responses."));
			}
		}
		else if(W.Kind==EWork::Exit)
		{
			S->Status=W.Value==-2?EStatus::Failed:EStatus::Exited;S->ExitCode=W.Value;
			S->Message=W.Value==-2?LOCTEXT("TerminalStatus8", "Terminal output exceeded its queue limit. Restart to continue."):FText::Format(LOCTEXT("ExitCode", "Process exited with code {Code}."), FFormatNamedArguments{{TEXT("Code"), W.Value}});
			if(!S->Bridge.IsEmpty()){FTerminalManager::Get().CloseTerminal(S->Bridge);S->Bridge.Reset();}
		}
		else if(W.Kind==EWork::Input && S->Status==EStatus::Running)
		{
			S->Offset=0;if(!WriteInput(*S,W.Data))Fail(*S,LOCTEXT("TerminalStatus6", "The shell stopped accepting input."));
		}
		else if(W.Kind==EWork::Resize)
		{
			S->Screen.Resize(W.Size.X,W.Size.Y);
			if(S->Status==EStatus::Running && !FTerminalManager::Get().ResizeTerminal(S->Bridge,W.Size.X,W.Size.Y))Fail(*S,LOCTEXT("TerminalStatus7", "The terminal could not resize its PTY."));
		}
		else if(W.Kind==EWork::Scroll)S->Offset=FMath::Clamp(W.Value,0,S->Screen.HistoryCount());
		Publish(Id,*S);
	}
	virtual uint32 Run() override
	{
		while(!Stopping.load())
		{
			Event->Wait();if(Stopping.load())break;
			TArray<FWork> Work;TSet<FString> Lost;
			{FScopeLock Lock(&QueueLock);Work=MoveTemp(Queue);Queue.Reset();QueuedBytes=0;Lost=MoveTemp(Overflow);Overflow.Reset();}
			for(const FString& Bridge:Lost){const FString Id=FindBridge(Bridge);if(FSession* S=Sessions.Find(Id)){Fail(*S,LOCTEXT("TerminalStatus8", "Terminal output exceeded its queue limit. Restart to continue."));Publish(Id,*S);}}
			for(auto& W:Work){if(Stopping.load())break;Process(W);}
		}
		for(auto& Pair:Sessions)if(!Pair.Value.Bridge.IsEmpty())FTerminalManager::Get().CloseTerminal(Pair.Value.Bridge);
		Sessions.Reset();return 0;
	}
};
FService::FService():Impl(MakeUnique<FImpl>(*this)){}
FService::~FService(){Shutdown();}
bool FService::Start()
{
	check(IsInGameThread());if(Impl->Thread)return true;
	Impl->Stopping.store(false);Impl->Event=FPlatformProcess::GetSynchEventFromPool(false);
	Impl->Thread=FRunnableThread::Create(Impl.Get(),TEXT("NeoStackNativeTerminal"),256*1024,TPri_BelowNormal);
	if(!Impl->Thread){FPlatformProcess::ReturnSynchEventToPool(Impl->Event);Impl->Event=nullptr;return false;}
	Impl->OutputHandle=FTerminalManager::Get().OnTerminalOutput.AddLambda([this](const FString& Id,const FString& Bytes)
		{FImpl::FWork W;W.Kind=FImpl::EWork::Output;W.Id=Id;W.Data=Bytes;Impl->Enqueue(MoveTemp(W));});
	Impl->ExitHandle=FTerminalManager::Get().OnTerminalExit.AddLambda([this](const FString& Id,int32 Code)
		{FImpl::FWork W;W.Kind=FImpl::EWork::Exit;W.Id=Id;W.Value=Code;Impl->Enqueue(MoveTemp(W));});
	return true;
}
void FService::Shutdown()
{
	if(!Impl->Thread)return;check(IsInGameThread());
	FTerminalManager::Get().OnTerminalOutput.Remove(Impl->OutputHandle);FTerminalManager::Get().OnTerminalExit.Remove(Impl->ExitHandle);
	Impl->Stopping.store(true);Impl->Event->Trigger();Impl->Thread->WaitForCompletion();delete Impl->Thread;Impl->Thread=nullptr;
	FTSTicker::RemoveTicker(Impl->WakeHandle);Impl->WakeHandle.Reset();Impl->bWakeQueued=false;
	Impl->Pending.Reset();Impl->Latest.Reset();Impl->Queue.Reset();Impl->Overflow.Reset();Impl->QueuedBytes=0;
	FPlatformProcess::ReturnSynchEventToPool(Impl->Event);Impl->Event=nullptr;OnView.Clear();
}
FString FService::Open(const FString& Directory,const FString& Command,bool bExecute)
{
	check(IsInGameThread());if(!Impl->Thread || Impl->Latest.Num()>=FTerminalManager::MaxTerminals || (!Command.IsEmpty() && !ValidateCommand(Command)))return FString();
	FImpl::FWork W;W.Kind=FImpl::EWork::Open;W.Id=FGuid::NewGuid().ToString();W.Directory=Directory;W.Data=Command;W.bExecute=bExecute;
	const FString Id=W.Id;if(!Impl->Enqueue(MoveTemp(W)))return FString();
	Impl->Latest.Add(Id,MakeShared<FView,ESPMode::ThreadSafe>());return Id;
}
bool FService::Input(const FString& Id,const FString& Text)
{
	check(IsInGameThread());if(Text.IsEmpty() || Text.Len()>65536 || !Impl->Latest.Contains(Id))return false;
	FImpl::FWork W;W.Kind=FImpl::EWork::Input;W.Id=Id;W.Data=Text;return Impl->Enqueue(MoveTemp(W));
}
void FService::Resize(const FString& Id,int32 Columns,int32 Rows)
{
	check(IsInGameThread());FImpl::FWork W;W.Kind=FImpl::EWork::Resize;W.Id=Id;W.Size=FIntPoint(FMath::Clamp(Columns,2,FScreen::MaxColumns),FMath::Clamp(Rows,2,FScreen::MaxRows));Impl->Enqueue(MoveTemp(W));
}
void FService::Scroll(const FString& Id,int32 Offset)
{
	check(IsInGameThread());FImpl::FWork W;W.Kind=FImpl::EWork::Scroll;W.Id=Id;W.Value=Offset;Impl->Enqueue(MoveTemp(W));
}
void FService::Close(const FString& Id)
{
	check(IsInGameThread());if(!Impl->Latest.Remove(Id))return;FImpl::FWork W;W.Kind=FImpl::EWork::Close;W.Id=Id;Impl->Enqueue(MoveTemp(W));
}
TSharedPtr<const FView,ESPMode::ThreadSafe> FService::View(const FString& Id)const
{
	check(IsInGameThread());const auto* V=Impl->Latest.Find(Id);return V?*V:nullptr;
}
#if WITH_DEV_AUTOMATION_TESTS
bool FService::EnableDiagnosticsForTest(const FString& Id)
{
	check(IsInGameThread());if(!Impl->Latest.Contains(Id))return false;
	FImpl::FWork W;W.Kind=FImpl::EWork::EnableDiagnostics;W.Id=Id;return Impl->Enqueue(MoveTemp(W));
}
#endif
FService& Service(){static FService Instance;return Instance;}
}
namespace NeoStackNativeChat
{
bool StartNativeTerminalService(){return Terminal::Service().Start();}
void ShutdownNativeTerminalService(){Terminal::Service().Shutdown();}
}

#undef LOCTEXT_NAMESPACE
