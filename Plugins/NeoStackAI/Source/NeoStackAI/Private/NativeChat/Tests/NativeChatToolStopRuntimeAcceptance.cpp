// Copyright 2026 Betide Studio. All Rights Reserved.
// Explicit diagnostic only: the fixed local ACP adapter runs two benign terminals.
#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatToolActions.h"
#include "NativeChat/NativeChatRows.h"
#include "NativeChat/NativeChatStyle.h"
#include "ACPAgentManager.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "ACPSettings.h"
#include "ACPSessionManager.h"
#include "AgentRuntime/Tests/OwnedDiagnosticSessionRetirement.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Input/SButton.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "ImageUtils.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Windows/WindowsHWrapper.h"
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace NativeToolStopDiagnostic
{
FString Full(FString Path) { Path=FPaths::ConvertRelativePathToFull(Path); FPaths::NormalizeDirectoryName(Path); return Path; }
bool Same(const FString& A,const FString& B) { return Full(A).Equals(Full(B),ESearchCase::IgnoreCase); }
bool NoLinks(FString Path)
{
    Path=Full(Path);
    for (int32 Depth=0; Depth<128; ++Depth)
    {
        const DWORD Attributes=::GetFileAttributesW(*Path);
        if (Attributes!=INVALID_FILE_ATTRIBUTES && (Attributes&FILE_ATTRIBUTE_REPARSE_POINT)) return false;
        if (Attributes==INVALID_FILE_ATTRIBUTES && ::GetLastError()!=ERROR_FILE_NOT_FOUND && ::GetLastError()!=ERROR_PATH_NOT_FOUND) return false;
        const FString Parent=FPaths::GetPath(Path); if (Parent.IsEmpty() || Parent==Path) return true; Path=Parent;
    }
    return false;
}
bool FinalPath(const FString& Path,FString& Out)
{
    HANDLE Handle=::CreateFileW(*Path,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if (Handle==INVALID_HANDLE_VALUE) return false;
    TCHAR Buffer[4096]; const DWORD Count=::GetFinalPathNameByHandleW(Handle,Buffer,UE_ARRAY_COUNT(Buffer),FILE_NAME_NORMALIZED|VOLUME_NAME_DOS); ::CloseHandle(Handle);
    if (!Count || Count>=UE_ARRAY_COUNT(Buffer)) return false;
    Out=Buffer; if (Out.StartsWith(TEXT("\\\\?\\"))) Out.RightChopInline(4);
    return !Out.StartsWith(TEXT("UNC\\")) && !FPaths::IsRelative(Out);
}
bool Read(const FString& Path,int64 Cap,TArray<uint8>& Bytes)
{
    if (!NoLinks(Path)) return false;
    TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Path));
    if (!File || File->TotalSize()<0 || File->TotalSize()>Cap) return false;
    const int64 Size=File->TotalSize(); Bytes.SetNumUninitialized(static_cast<int32>(Size));
    if (Size) File->Serialize(Bytes.GetData(),Size); return !File->IsError() && File->TotalSize()==Size;
}
FString Sha(const TArray<uint8>& Bytes) { uint8 Digest[SHA256_DIGEST_LENGTH]; SHA256(Bytes.GetData(),Bytes.Num(),Digest); return BytesToHex(Digest,SHA256_DIGEST_LENGTH).ToLower(); }
bool Object(const TArray<uint8>& Bytes,TSharedPtr<FJsonObject>& Out)
{ FString Text; FFileHelper::BufferToString(Text,Bytes.GetData(),Bytes.Num()); return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Out) && Out.IsValid(); }
FString Field(const TSharedPtr<FJsonObject>& O,const TCHAR* Name) { FString Value; if (O) O->TryGetStringField(Name,Value); return Value; }
TSharedPtr<FJsonObject> Child(const TSharedPtr<FJsonObject>& O,const TCHAR* Name)
{ const TSharedPtr<FJsonObject>* Value=nullptr; return O && O->TryGetObjectField(Name,Value) ? *Value : nullptr; }
TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Widget,int32& Budget,int32 Depth=0)
{
    if (--Budget<0 || Depth>32) return nullptr;
    if (Widget->GetTag()==TEXT("NativeChat.ToolTerminal.Stop")) return Widget;
    if (auto* Children=Widget->GetChildren()) for (int32 I=0; I<Children->Num(); ++I)
        if (auto Found=Find(Children->GetChildAt(I),Budget,Depth+1)) return Found;
    return nullptr;
}
enum class EWaiterEvidence : uint8 { Pending, Matched, Invalid };
EWaiterEvidence MatchWaiterEvidence(const FString& Text,const FString& Nonce,const FString& ProviderSession,const FString& Tool,const FString& Terminal)
{
    int32 Start=0,Matches=0;
    while (Start<Text.Len())
    {
        const int32 End=Text.Find(TEXT("\n"),ESearchCase::CaseSensitive,ESearchDir::FromStart,Start);
        if (End==INDEX_NONE) break; // An in-progress final append is retried after publication.
        const FString Line=Text.Mid(Start,End-Start); Start=End+1;
        TSharedPtr<FJsonObject> Record;
        if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Line),Record) || !Record) return EWaiterEvidence::Invalid;
        if (!Field(Record,TEXT("event")).Equals(TEXT("wait-exit"),ESearchCase::CaseSensitive) || !Field(Record,TEXT("terminalId")).Equals(Terminal,ESearchCase::CaseSensitive)) continue;
        const auto Result=Child(Record,TEXT("result"));
        if (!Field(Record,TEXT("nonce")).Equals(Nonce,ESearchCase::CaseSensitive) || !Field(Record,TEXT("sessionId")).Equals(ProviderSession,ESearchCase::CaseSensitive)
            || !Field(Record,TEXT("toolCallId")).Equals(Tool,ESearchCase::CaseSensitive) || !Result || !Field(Result,TEXT("signal")).Equals(TEXT("SIGKILL"),ESearchCase::CaseSensitive)
            || (Result->HasField(TEXT("exitCode")) && !Result->HasTypedField<EJson::Null>(TEXT("exitCode")))
            || (Result->HasField(TEXT("exit_code")) && !Result->HasTypedField<EJson::Null>(TEXT("exit_code"))) || ++Matches>1)
            return EWaiterEvidence::Invalid;
    }
    return Matches==1 ? EWaiterEvidence::Matched : EWaiterEvidence::Pending;
}
EWaiterEvidence ReadWaiterEvidence(const FString& Root,const FString& MarkerHash,const FString& Nonce,
    const FString& ProviderSession,const FString& Tool,const FString& Terminal)
{
    TArray<uint8> MarkerBytes,Bytes;
    if (!Read(Root/TEXT("owner.json"),8192,MarkerBytes) || Sha(MarkerBytes)!=MarkerHash) return EWaiterEvidence::Invalid;
    // The cap applies to the actual read, not just an earlier stat. A growing
    // append is retried; no file body or provider payload reaches the log.
    if (!Read(Root/TEXT("adapter-evidence.ndjson"),65536,Bytes)) return EWaiterEvidence::Pending;
    FString Text; FFileHelper::BufferToString(Text,Bytes.GetData(),Bytes.Num());
    return MatchWaiterEvidence(Text,Nonce,ProviderSession,Tool,Terminal);
}
int64 NowMs() { return FDateTime::UtcNow().GetTicks()/ETimespan::TicksPerMillisecond-FDateTime(1970,1,1).GetTicks()/ETimespan::TicksPerMillisecond; }
}

// Friend access only observes bridge ownership, including a connecting client.
class FNativeToolStopRuntimeAcceptance final : public IAutomationLatentCommand
{
    using FClient=FRuntimeHostClient;
    struct FObserved { FString Session,Tool,Terminal,Pending; FRuntimeToolTerminalSnapshot Receipt; FString SnapshotFailure; int32 InitialToolState=-1,InitialToolEvents=0; bool Pulse=false,Exited=false; int64 LatestPulseMs=0; } A,B;
public:
    explicit FNativeToolStopRuntimeAcceptance(FAutomationTestBase* InTest) : Test(InTest) { Started=FPlatformTime::Seconds(); }
    ~FNativeToolStopRuntimeAcceptance() override { if (!Done) Test->AddError(TEXT("Native Stop diagnostic ended before owned session retirement completed.")); Cleanup(); }
    bool Update() override
    {
        using namespace NativeToolStopDiagnostic;
        if (Done) return true;
        if (Finishing) return PollFinish();
        if (Step==0) { if (!Start()) return Finish(false); Step=1; return false; }
        if (FPlatformTime::Seconds()-Started>30) { Test->AddError(FString::Printf(TEXT("Native runtime Stop deadline: step=%d, A pulse=%d exit=%d, B pulse=%d exit=%d, clicks=%d"),Step,A.Pulse,A.Exited,B.Pulse,B.Exited,Clicks)); Test->AddError(FString::Printf(TEXT("Snapshot A: %s; initial tool state=%d count=%d. Snapshot B: %s; initial tool state=%d count=%d."),*A.SnapshotFailure,A.InitialToolState,A.InitialToolEvents,*B.SnapshotFailure,B.InitialToolState,B.InitialToolEvents)); Capture(TEXT("failure.png")); return Finish(false); }
        if (!OnlyOwned() || !MarkerUnchanged()) { Test->AddError(TEXT("Owned diagnostic identity changed; refusing further actions.")); return Finish(false); }
        if (Step==1)
        {
            if (!Client->IsReady() || !Ready(A.Session) || !Ready(B.Session)) return false;
            Event=Client->OnSessionEvent.AddLambda([this](const FString& Session,TSharedPtr<FJsonObject> Record) { Observe(Session,Record); });
            if (!Prompt(A.Session) || !Prompt(B.Session)) return Finish(false); Step=2; return false;
        }
        if (Step==2)
        {
            const bool SnapshotA=Snapshot(A),SnapshotB=Snapshot(B);
            if (!A.Pulse || !B.Pulse || !SnapshotA || !SnapshotB) return false;
            if (!Check(A.Terminal!=B.Terminal && A.Tool!=B.Tool,TEXT("Distinct actual runtime terminal ownership"))) return Finish(false);
            ActionA=NeoStackNativeChat::BuildNativeToolActions(A.Session,A.Receipt.MessageId,A.Tool,[this] { return Current; });
            ActionB=NeoStackNativeChat::BuildNativeToolActions(B.Session,B.Receipt.MessageId,B.Tool,[this] { return Current; });
            int32 Budget=2048; ButtonA=StaticCastSharedPtr<SButton>(Find(ActionA.ToSharedRef(),Budget)); Budget=2048;
            ButtonB=StaticCastSharedPtr<SButton>(Find(ActionB.ToSharedRef(),Budget));
            RootWidget=SNew(SBorder).BorderImage(&NeoStackNativeChat::FNativeChatStyle::Get().Panel).Padding(12)
                [SNew(SVerticalBox)+SVerticalBox::Slot().AutoHeight()[Row(A,ActionA)]+SVerticalBox::Slot().AutoHeight().Padding(0,12)[Row(B,ActionB)]];
            PreviousFocus=FSlateApplication::Get().GetKeyboardFocusedWidget();
            Window=SNew(SWindow).Title(FText::FromString(TEXT("Owned native tool Stop acceptance"))).ClientSize(FVector2D(420,220))[RootWidget.ToSharedRef()];
            FSlateApplication::Get().AddWindow(Window.ToSharedRef()); Step=3; return false;
        }
        if (Step==3)
        {
            if (!ButtonA || !ButtonB || ButtonA->GetCachedGeometry().GetLocalSize().X<=0) return false;
            if (!Check(ButtonA->IsEnabled() && ButtonB->IsEnabled(),TEXT("Both real native Stop controls are actionable")) || !Capture(TEXT("before-stop.png"))) return Finish(false);
            ++Clicks; ButtonA->SimulateClick();
            if (!Check(!ButtonA->IsEnabled(),TEXT("One real button activation immediately disables its Stop"))) return Finish(false);
            Step=4; return false;
        }
        if (Step==4)
        {
            if (B.Exited) { Test->AddError(TEXT("Sibling terminal exited before its explicit session close.")); return Finish(false); }
            if (!A.Exited || B.LatestPulseMs<=ObservedExitMs) return false;
            if (!Check(ActionA->GetVisibility()==EVisibility::Collapsed && ButtonB->IsEnabled(),TEXT("Actual target exit retires only its Stop; sibling remains actionable")) || !Capture(TEXT("after-stop.png"))) return Finish(false);
            SiblingSurvived=true;
            Step=5; return Finish(true);
        }
        return false;
    }
private:
    bool Check(bool Value,const TCHAR* Message) { return Test->TestTrue(Message,Value); }
    bool MarkerUnchanged() const { TArray<uint8> Bytes; return NativeToolStopDiagnostic::Read(Root/TEXT("owner.json"),8192,Bytes) && NativeToolStopDiagnostic::Sha(Bytes)==MarkerHash; }
    bool OnlyOwned() const
    {
        auto& Bridge=FRuntimeHostSessionBridge::Get();
        if (Bridge.Client!=Client || !Client) return false;
        for (const auto& Pair:Bridge.Sessions) if (Pair.Key!=A.Session && Pair.Key!=B.Session) return false;
        for (const FString& Id:FACPSessionManager::Get().GetActiveSessionIds()) if (Id!=A.Session && Id!=B.Session) return false;
        return true;
    }
    bool Start()
    {
        using namespace NativeToolStopDiagnostic;
        FString Requested; Root=FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_OWNED_TERMINAL_CASE"));
        if (!Check(FParse::Param(FCommandLine::Get(),TEXT("NeoStackNativeToolStop")) && FParse::Value(FCommandLine::Get(),TEXT("NeoStackNativeToolStopRoot="),Requested)
            && !Root.IsEmpty() && !FPaths::IsRelative(Root) && Same(Requested,Root) && Same(FPaths::ProjectDir(),Root)
            && Same(FPaths::ProjectSavedDir(),Root/TEXT("Saved")) && NoLinks(Root)
            && FPaths::GetCleanFilename(Full(Root)).StartsWith(TEXT("neostack-native-terminal-"))
            && NoLinks(Root/TEXT(".git")) && IFileManager::Get().DirectoryExists(*(Root/TEXT(".git"))),TEXT("Explicit owned Git project, saved directory and process selector agree"))) return false;
        Root=Full(Root); TArray<uint8> Bytes; TSharedPtr<FJsonObject> Marker;
        if (!Check(Read(Root/TEXT("owner.json"),8192,Bytes) && Object(Bytes,Marker),TEXT("Read bounded owned marker"))) return false;
        MarkerHash=Sha(Bytes); double Pid=0;
        if (!Check(Read(Root/TEXT(".git/HEAD"),1024,Bytes) && Sha(Bytes)==Field(Marker,TEXT("gitHeadSha256"))
            && Read(Root/TEXT(".git/config"),8192,Bytes) && Sha(Bytes)==Field(Marker,TEXT("gitConfigSha256"))
            && NoLinks(Root/TEXT(".git/objects")) && IFileManager::Get().DirectoryExists(*(Root/TEXT(".git/objects")))
            && NoLinks(Root/TEXT(".git/refs")) && IFileManager::Get().DirectoryExists(*(Root/TEXT(".git/refs")))
            && !IFileManager::Get().FileExists(*(Root/TEXT(".git/commondir"))) && !IFileManager::Get().FileExists(*(Root/TEXT(".git/objects/info/alternates")))
            && Same(FPaths::GetProjectFilePath(),Root/TEXT("NativeTerminalAcceptance.uproject"))
            && Read(Root/TEXT("NativeTerminalAcceptance.uproject"),8192,Bytes) && Sha(Bytes)==Field(Marker,TEXT("uprojectSha256")),TEXT("Owned Git initialization and exact project bytes match launch pins"))) return false;
        Host=Field(Marker,TEXT("host")); Nonce=Field(Marker,TEXT("nonce")); DllHash=Field(Marker,TEXT("dllSha256"));
        if (!Check(Field(Marker,TEXT("owner"))==TEXT("neostack-native-tool-stop") && Same(Field(Marker,TEXT("project")),Root) && Same(Field(Marker,TEXT("root")),Root)
            && Marker->TryGetNumberField(TEXT("editorPid"),Pid) && Pid==FPlatformProcess::GetCurrentProcessId() && Nonce.Len()==32
            && Field(Marker,TEXT("expectedAdapter"))==GRHIAdapterName
            && Same(FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_DESKTOP_STATE_DIR")),Root/TEXT("Saved/OwnedRuntime"))
            && Same(FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_HOSTD_PATH")),Host)
            && UACPSettings::Get()->SharedRuntimeSidecarPath.FilePath.IsEmpty()
            && Same(FRuntimeHostSessionBridge::ResolveSidecarExecutablePath(),Host),TEXT("Marker pins this editor, engine adapter and exact isolated runtime overrides"))) return false;
        FString PhysicalDll; TCHAR DllPath[4096];
        const HMODULE Module=::GetModuleHandleW(TEXT("UnrealEditor-NeoStackAI.dll"));
        const DWORD DllPathLength=Module ? ::GetModuleFileNameW(Module,DllPath,UE_ARRAY_COUNT(DllPath)) : 0;
        if (!Check(DllPathLength>0 && DllPathLength<UE_ARRAY_COUNT(DllPath) && FinalPath(DllPath,PhysicalDll) && Same(PhysicalDll,Field(Marker,TEXT("dll")))
            && Read(PhysicalDll,128*1024*1024,Bytes) && Sha(Bytes)==DllHash
            && Read(Host,128*1024*1024,Bytes) && Sha(Bytes)==Field(Marker,TEXT("hostSha256")),TEXT("Loaded plugin and selected fixture executable match exact binary pins"))) return false;
        FACPAgentConfig Existing; auto& Bridge=FRuntimeHostSessionBridge::Get();
        if (!Check(!Bridge.Client && Bridge.Sessions.IsEmpty() && FACPSessionManager::Get().GetActiveSessionCount()==0
            && !FACPAgentManager::Get().GetAgentConfig(TEXT("owned-terminal-fixture"),Existing),TEXT("No existing/background bridge, active chat or colliding configured agent"))) return false;
        if (!Check(!IFileManager::Get().FileExists(*(Root/TEXT("native-stop.json"))) && !IFileManager::Get().FileExists(*(Root/TEXT("sanitized-wire.ndjson")))
            && NoLinks(Root/TEXT("Saved/OwnedRuntime")) && !IFileManager::Get().DirectoryExists(*(Root/TEXT("Saved/OwnedRuntime/agents"))),TEXT("Evidence and runtime fixture are fresh"))) return false;
        A.Session=FACPSessionManager::Get().CreateSession(TEXT("owned-terminal-fixture")); B.Session=FACPSessionManager::Get().CreateSession(TEXT("owned-terminal-fixture"));
        FString Error;
        if (!Check(!A.Session.IsEmpty() && !B.Session.IsEmpty() && A.Session!=B.Session,TEXT("Create two owned manager sessions"))) return false;
        const bool CreatedA=Bridge.CreateSession(A.Session,TEXT("owned-terminal-fixture"),Root,&Error); Client=Bridge.Client;
        if (!Check(CreatedA && Client.IsValid(),TEXT("Production bridge launches the exact fixture runtime"))) return false;
        return Check(Bridge.CreateSession(B.Session,TEXT("owned-terminal-fixture"),Root,&Error),TEXT("Production bridge creates the sibling on the same runtime"));
    }
    bool Ready(const FString& Session) const { const auto State=FRuntimeHostSessionBridge::Get().GetSessionState(Session); return State.IsSet() && State.GetValue()==EACPClientState::InSession; }
    bool Prompt(const FString& Session)
    {
        const auto Params=MakeShared<FJsonObject>(); Params->SetStringField(TEXT("sessionId"),Session); Params->SetStringField(TEXT("commandId"),FGuid::NewGuid().ToString());
        const auto Text=MakeShared<FJsonObject>(); Text->SetStringField(TEXT("type"),TEXT("text")); Text->SetStringField(TEXT("text"),TEXT("OWNED_TERMINAL_")+Nonce);
        Params->SetArrayField(TEXT("content"),{MakeShared<FJsonValueObject>(Text)});
        // Exact benign setup content; no profile system prompt/composer/auth flow.
        return Check(Client->SendRequest(TEXT("session.prompt"),Params,[](bool,TSharedPtr<FJsonObject>) {},10),TEXT("Admit fixed local fixture prompt through production client"));
    }
    void Observe(const FString& Session,const TSharedPtr<FJsonObject>& Record)
    {
        using namespace NativeToolStopDiagnostic;
        FObserved* Target=Session==A.Session ? &A : Session==B.Session ? &B : nullptr;
        if (!Target || Done) return;
        const auto Update=Child(Child(Record,TEXT("payload")),TEXT("update"));
        if (Field(Update,TEXT("sessionUpdate"))==TEXT("tool_call"))
        {
            ++Target->InitialToolEvents;
            const auto State=FRuntimeHostSessionBridge::Get().GetSessionState(Session);
            if (Target->InitialToolState==-1 && State.IsSet()) Target->InitialToolState=static_cast<int32>(State.GetValue());
        }
        const auto Meta=Child(Update,TEXT("_meta"));
        const auto Owner=Child(Meta,TEXT("neostack")); bool Owned=false;
        if (!Owner || !Owner->TryGetBoolField(TEXT("ownedTerminal"),Owned) || !Owned) return;
        const auto Delta=Child(Meta,TEXT("terminal_output_delta")); const auto Exit=Child(Meta,TEXT("terminal_exit"));
        const FString Tool=Field(Update,TEXT("toolCallId")); const FString Terminal=Field(Delta ? Delta : Exit,TEXT("terminal_id"));
        if (Tool.IsEmpty() || Terminal.IsEmpty()) return;
        if (Target->Tool.IsEmpty()) { Target->Tool=Tool; Target->Terminal=Terminal; }
        if (Target->Tool!=Tool || Target->Terminal!=Terminal) { Test->AddError(TEXT("Fixture terminal identity changed.")); return; }
        if (Exit)
        {
            if (Field(Exit,TEXT("signal"))!=TEXT("SIGKILL") || !Exit->HasTypedField<EJson::Null>(TEXT("exit_code"))) { Test->AddError(TEXT("Expected real SIGKILL/null terminal exit.")); return; }
            Target->Exited=true; if (Target==&A && !ObservedExitMs) ObservedExitMs=NowMs(); return;
        }
        const FString Data=Field(Delta,TEXT("data")); if (Data.Len()+Target->Pending.Len()>16384) { Test->AddError(TEXT("Fixture heartbeat buffer cap.")); return; }
        Target->Pending+=Data;
        int32 End=INDEX_NONE;
        while (Target->Pending.FindChar(TEXT('\n'),End))
        {
            const FString Line=Target->Pending.Left(End); Target->Pending.RightChopInline(End+1);
            TSharedPtr<FJsonObject> Pulse; double At=0;
            if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Line),Pulse) && Pulse && Field(Pulse,TEXT("nonce"))==Nonce
                && Same(Field(Pulse,TEXT("cwd")),Root) && Pulse->HasTypedField<EJson::Number>(TEXT("atMs")) && Pulse->TryGetNumberField(TEXT("atMs"),At))
            { Target->Pulse=true; Target->LatestPulseMs=static_cast<int64>(At); }
        }
    }
    bool Snapshot(FObserved& Target)
    {
        auto& Manager=FACPSessionManager::Get(); const auto* Session=Manager.GetActiveSession(Target.Session);
        if (!Session) { Target.SnapshotFailure=TEXT("canonical session absent"); return false; }
        if (Session->CurrentStreamingMessageIndex==INDEX_NONE) { Target.SnapshotFailure=TEXT("canonical streaming message absent"); return false; }
        FACPChatMessage Message;
        if (!Manager.TryGetSessionMessage(Target.Session,Session->CurrentStreamingMessageIndex,Message))
        { Target.SnapshotFailure=TEXT("canonical streaming message lookup refused"); return false; }
        auto& Bridge=FRuntimeHostSessionBridge::Get(); const auto State=Bridge.GetSessionState(Target.Session);
        if (!Bridge.GetToolTerminal(Target.Session,Message.MessageId,Target.Tool,Target.Receipt))
        {
            Target.SnapshotFailure=FString::Printf(TEXT("terminal receipt refused: bridge state=%d streaming=%d role=%d tool=%s"),
                State.IsSet() ? static_cast<int32>(State.GetValue()) : -1,Message.bIsStreaming,static_cast<int32>(Message.Role),*Target.Tool);
            return false;
        }
        const bool Valid=Target.Receipt.TerminalId==Target.Terminal && Target.Receipt.State==ERuntimeToolTerminalState::Running;
        Target.SnapshotFailure=Valid ? TEXT("running receipt admitted") : TEXT("receipt terminal identity/state mismatch");
        return Valid;
    }
    TSharedRef<SWidget> Row(const FObserved& Target,TSharedPtr<SWidget> Actions)
    {
        using namespace NeoStackNativeChat;
        const auto* Session=FACPSessionManager::Get().GetActiveSession(Target.Session); FACPChatMessage Message;
        if (Session) FACPSessionManager::Get().TryGetSessionMessage(Target.Session,Session->CurrentStreamingMessageIndex,Message);
        auto Block=MakeShared<FTranscriptBlock>(); Block->Id.MessageId=Target.Receipt.MessageId; Block->Type=EACPContentBlockType::ToolCall;
        Block->Presentation=MakeShared<FTranscriptRowPresentation>(); Block->Presentation->Kind=ETranscriptRowKind::Tool;
        Block->Presentation->Started=Message.Timestamp; Block->Presentation->bRunning=true;
        for (int32 I=0; I<Message.ContentBlocks.Num() && I<64; ++I) if (Message.ContentBlocks[I].ToolCallId==Target.Tool)
        { Block->Id.PartIndex=I; Block->Presentation->Title=FText::FromString(Message.ContentBlocks[I].ToolName); Block->Presentation->Label=FText::FromString(Message.ContentBlocks[I].ToolCallKind); break; }
        return MakeActivityRow(Block,FOnClicked::CreateLambda([] { return FReply::Handled(); }),9,{},false,Actions);
    }
    bool Capture(const TCHAR* Name)
    {
        if (!RootWidget) return false;
        TArray<FColor> Pixels; FIntVector Size;
        return Check(FSlateApplication::Get().TakeScreenshot(RootWidget.ToSharedRef(),Pixels,Size) && !Pixels.IsEmpty()
            && NativeToolStopDiagnostic::NoLinks(Root/Name) && FImageUtils::SaveImageByExtension(*(Root/Name),FImageView(Pixels.GetData(),Size.X,Size.Y)),TEXT("Capture actual native tool rows"));
    }
    void CloseOne(FObserved& Target,bool& WasClosed)
    {
        if (WasClosed || Target.Session.IsEmpty()) return; WasClosed=true;
        // CloseSession refreshes the catalog and can reconnect a dead client.
        if (FRuntimeHostSessionBridge::Get().Client==Client && Client
            && (Client->IsReady() || Client->GetState()==FClient::EState::AwaitingHello))
            FRuntimeHostSessionBridge::Get().CloseSession(Target.Session);
        (&Target == &A ? RetirementA : RetirementB).Begin(Target.Session);
    }
    void CloseOwned()
    {
        if (Closed) return; Closed=true; Current=false;
        if (Client) Client->OnSessionEvent.Remove(Event);
        CloseOne(B,BClosed); CloseOne(A,AClosed);
    }
    bool Finish(bool Passed)
    {
        if (Finishing) return PollFinish();
        Finishing=true; FinishPassed=Passed; FinishStarted=FPlatformTime::Seconds(); Current=false;
        if (ActionA) NeoStackNativeChat::ShutdownNativeToolActions(ActionA.ToSharedRef());
        if (ActionB) NeoStackNativeChat::ShutdownNativeToolActions(ActionB.ToSharedRef());
        const bool Owned=OnlyOwned();
        if (!Owned || !Client || !Client->IsReady()) { CloseOwned(); return CompleteFinish(false); }
        if (Passed)
        {
            FString Agent;
            if (!Check(FRuntimeHostSessionBridge::Get().GetLiveSessionIdentity(B.Session,Agent,WaiterProviderSession)
                && Agent.Equals(TEXT("owned-terminal-fixture"),ESearchCase::CaseSensitive) && (WaiterProviderSession.Equals(TEXT("owned-acp-1"),ESearchCase::CaseSensitive) || WaiterProviderSession.Equals(TEXT("owned-acp-2"),ESearchCase::CaseSensitive)),
                TEXT("Capture exact sibling provider identity before close"))) { FinishPassed=false; CloseOwned(); return PollFinish(); }
            if (!Check(WaiterJobs.Start(1,1),TEXT("Start one owned waiter reader"))) { FinishPassed=false; CloseOwned(); return PollFinish(); }
            if (Client) Client->OnSessionEvent.Remove(Event);
            // Retain A's completed session lease so B's real pending ACP wait
            // can be delivered before the shared adapter loses its last lease.
            WaitingForSibling=true; CloseOne(B,BClosed);
        }
        else CloseOwned();
        return PollFinish();
    }
    bool PollFinish()
    {
        if (AwaitingManagerRetirement) return CompleteFinish(FinishPassed);
        if (!OnlyOwned() || !Client || !Client->IsReady() || !MarkerUnchanged())
        { Test->AddError(TEXT("Owned close drain lost its exact ready client or marker.")); return CompleteFinish(false); }
        if (WaitingForSibling)
        {
            if (WaiterRead.IsValid() && WaiterRead.IsReady())
            {
                const auto Evidence=WaiterRead.Get(); WaiterRead=TFuture<TOptional<NativeToolStopDiagnostic::EWaiterEvidence>>();
                if (!Evidence.IsSet() || Evidence.GetValue()==NativeToolStopDiagnostic::EWaiterEvidence::Invalid)
                { Test->AddError(TEXT("Owned sibling waiter evidence has conflicting identity or result.")); FinishPassed=false; WaitingForSibling=false; CloseOwned(); }
                else if (Evidence.GetValue()==NativeToolStopDiagnostic::EWaiterEvidence::Matched)
                { SiblingWaiterObserved=true; WaitingForSibling=false; CloseOwned(); }
            }
            if (WaitingForSibling)
            {
                if (FPlatformTime::Seconds()-FinishStarted>10)
                { Test->AddError(TEXT("Exact sibling ACP waiter did not arrive before the finite close deadline.")); CloseOwned(); return CompleteFinish(false); }
                if (!WaiterRead.IsValid() && WaiterJobs.GetOutstandingJobs()==0 && FPlatformTime::Seconds()>=NextWaiterRead)
                {
                    NextWaiterRead=FPlatformTime::Seconds()+.05;
                    WaiterRead=WaiterJobs.Submit<NativeToolStopDiagnostic::EWaiterEvidence>(WaiterScope,
                        [OwnedRoot=Root,OwnedMarker=MarkerHash,OwnedNonce=Nonce,ProviderSession=WaiterProviderSession,Tool=B.Tool,Terminal=B.Terminal]
                        (const NeoStackNativeChat::FBackgroundJobCancellation& Cancellation)
                    {
                        if (Cancellation.IsCancelled()) return NativeToolStopDiagnostic::EWaiterEvidence::Pending;
                        return NativeToolStopDiagnostic::ReadWaiterEvidence(OwnedRoot,OwnedMarker,OwnedNonce,ProviderSession,Tool,Terminal);
                    });
                }
                return false;
            }
        }
        // CloseSession's requests have 30s deadlines. This 10s cleanup budget
        // ends before expiry, so an empty map means dispatched callbacks, not
        // locally expired closes. Their original errors remain test failures.
        if (Client->PendingRequests.IsEmpty() && Client->GetPendingFrameCount()==0)
        { CloseDrained=true; return CompleteFinish(FinishPassed); }
        if (FPlatformTime::Seconds()-FinishStarted>10)
        {
            Test->AddError(FString::Printf(TEXT("Owned close responses did not drain: requests=%d frames=%d"),Client->PendingRequests.Num(),Client->GetPendingFrameCount()));
            return CompleteFinish(false);
        }
        return false;
    }
    bool CompleteFinish(bool Passed)
    {
        if (!AwaitingManagerRetirement) { AwaitingManagerRetirement=true; FinishPassed=Passed; CloseOwned(); }
        // Provider close responses do not imply durable manager retirement.
        // Poll both receipts even when one fails; neither callback owns this command.
        RetirementA.Begin(A.Session); RetirementB.Begin(B.Session);
        const bool AFinished=RetirementA.Poll(*Test), BFinished=RetirementB.Poll(*Test);
        if (!AFinished || !BFinished) return false;
        Passed=FinishPassed && RetirementA.Succeeded() && RetirementB.Succeeded();
        Done=true;
        if (!Root.IsEmpty() && MarkerUnchanged())
        {
            auto Report=MakeShared<FJsonObject>(); Report->SetBoolField(TEXT("nativeButtonInvoked"),Clicks==1); Report->SetNumberField(TEXT("clicks"),Clicks);
            Report->SetBoolField(TEXT("nativeStagePassed"),Passed && !Test->HasAnyErrors()); Report->SetBoolField(TEXT("realProviderUsed"),false); Report->SetStringField(TEXT("nonce"),Nonce);
            Report->SetStringField(TEXT("sessionA"),A.Session); Report->SetStringField(TEXT("sessionB"),B.Session); Report->SetStringField(TEXT("terminalA"),A.Terminal); Report->SetStringField(TEXT("terminalB"),B.Terminal);
            Report->SetNumberField(TEXT("observedExitMs"),ObservedExitMs); Report->SetNumberField(TEXT("laterSiblingPulseMs"),B.LatestPulseMs);
            Report->SetBoolField(TEXT("siblingWaiterObserved"),SiblingWaiterObserved); Report->SetBoolField(TEXT("closeResponsesDrained"),CloseDrained); Report->SetBoolField(TEXT("managerRetirementAcknowledged"),RetirementA.Succeeded() && RetirementB.Succeeded()); Report->SetStringField(TEXT("snapshotA"),A.SnapshotFailure); Report->SetStringField(TEXT("snapshotB"),B.SnapshotFailure);
            Report->SetNumberField(TEXT("initialToolStateA"),A.InitialToolState); Report->SetNumberField(TEXT("initialToolStateB"),B.InitialToolState);
            Report->SetBoolField(TEXT("siblingSurvivedStop"),SiblingSurvived); Report->SetStringField(TEXT("adapter"),GRHIAdapterName); Report->SetStringField(TEXT("dllSha256"),DllHash);
            Report->SetNumberField(TEXT("editorPid"),FPlatformProcess::GetCurrentProcessId()); Report->SetStringField(TEXT("markerSha256"),MarkerHash);
            FString Text; FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Text));
            Check(NativeToolStopDiagnostic::NoLinks(Root/TEXT("native-stop.json")) && FFileHelper::SaveStringToFile(Text,*(Root/TEXT("native-stop.json")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM),TEXT("Write bounded native-stage receipt; external runtime verification remains required"));
        }
        Cleanup(); return true;
    }
    void Cleanup()
    {
        if (Cleaned) return; Cleaned=true; Current=false;
        // Shutdown joins the owned worker and callable destruction; future readiness alone is not an unload barrier.
        WaiterScope.Cancel(); WaiterJobs.Shutdown(); WaiterRead=TFuture<TOptional<NativeToolStopDiagnostic::EWaiterEvidence>>();
        if (ActionA) NeoStackNativeChat::ShutdownNativeToolActions(ActionA.ToSharedRef()); if (ActionB) NeoStackNativeChat::ShutdownNativeToolActions(ActionB.ToSharedRef());
        const bool Owned=OnlyOwned(); CloseOwned();
        if (Owned && CloseDrained && Client && FRuntimeHostSessionBridge::Get().Client==Client) FRuntimeHostSessionBridge::Get().Shutdown();
        if (Window) { Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); }
        if (auto Focus=PreviousFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus,EFocusCause::SetDirectly);
    }
    NeoStackDiagnostic::FSessionRetirement RetirementA,RetirementB;
    bool AwaitingManagerRetirement=false;
    FAutomationTestBase* Test;
    FString Root,Host,Nonce,MarkerHash,DllHash,WaiterProviderSession;
    NeoStackNativeChat::FNativeChatBackgroundJobs WaiterJobs;
    NeoStackNativeChat::FBackgroundJobScope WaiterScope;
    TFuture<TOptional<NativeToolStopDiagnostic::EWaiterEvidence>> WaiterRead;
    TSharedPtr<FClient,ESPMode::ThreadSafe> Client;
    FDelegateHandle Event;
    TSharedPtr<SWidget> RootWidget,ActionA,ActionB;
    TSharedPtr<SButton> ButtonA,ButtonB;
    TSharedPtr<SWindow> Window;
    TWeakPtr<SWidget> PreviousFocus;
    double Started=0,FinishStarted=0,NextWaiterRead=0;
    int64 ObservedExitMs=0;
    int32 Step=0,Clicks=0;
    bool Current=true,Closed=false,Cleaned=false,Done=false,SiblingSurvived=false,Finishing=false,FinishPassed=false,CloseDrained=false,AClosed=false,BClosed=false,WaitingForSibling=false,SiblingWaiterObserved=false;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeToolStopRuntimeTest,"NeoStack.Diagnostics.ToolTerminal.NativeStop",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter|EAutomationTestFlags::NonNullRHI)
bool FNativeToolStopRuntimeTest::RunTest(const FString&)
{
    if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FNativeToolStopRuntimeAcceptance(this)); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeToolStopWaiterEvidenceTest,"NeoStack.Diagnostics.ToolTerminal.WaiterEvidence",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FNativeToolStopWaiterEvidenceTest::RunTest(const FString&)
{
    using namespace NativeToolStopDiagnostic;
    const FString Valid=TEXT("{\"event\":\"wait-exit\",\"nonce\":\"owned\",\"sessionId\":\"owned-acp-2\",\"toolCallId\":\"tool-b\",\"terminalId\":\"neoterm-1\",\"result\":{\"signal\":\"SIGKILL\"}}\n");
    const auto Parse=[&](const FString& Text) { return MatchWaiterEvidence(Text,TEXT("owned"),TEXT("owned-acp-2"),TEXT("tool-b"),TEXT("neoterm-1")); };
    TestTrue(TEXT("Exact actual waiter identity and killed result accepted"),Parse(Valid)==EWaiterEvidence::Matched);
    TestTrue(TEXT("Partial append stays pending"),Parse(Valid.LeftChop(2))==EWaiterEvidence::Pending);
    TestTrue(TEXT("Duplicate waiter refused"),Parse(Valid+Valid)==EWaiterEvidence::Invalid);
    TestTrue(TEXT("Wrong nonce refused"),Parse(Valid.Replace(TEXT("owned\""),TEXT("other\"")))==EWaiterEvidence::Invalid);
    TestTrue(TEXT("Wrong provider session refused"),Parse(Valid.Replace(TEXT("owned-acp-2"),TEXT("owned-acp-1")))==EWaiterEvidence::Invalid);
    TestTrue(TEXT("Wrong tool refused"),Parse(Valid.Replace(TEXT("tool-b"),TEXT("tool-a")))==EWaiterEvidence::Invalid);
    TestTrue(TEXT("Real exit code cannot impersonate a kill"),Parse(Valid.Replace(TEXT("\"SIGKILL\""),TEXT("\"SIGKILL\",\"exitCode\":77")))==EWaiterEvidence::Invalid);
    TestTrue(TEXT("Nonce comparison is case sensitive"),Parse(Valid.Replace(TEXT("owned\""),TEXT("OWNED\""),ESearchCase::CaseSensitive))==EWaiterEvidence::Invalid);
    TestTrue(TEXT("Provider session comparison is case sensitive"),Parse(Valid.Replace(TEXT("owned-acp-2"),TEXT("owned-ACP-2"),ESearchCase::CaseSensitive))==EWaiterEvidence::Invalid);
    TestTrue(TEXT("Tool comparison is case sensitive"),Parse(Valid.Replace(TEXT("tool-b"),TEXT("TOOL-B"),ESearchCase::CaseSensitive))==EWaiterEvidence::Invalid);
    TestTrue(TEXT("Terminal case variant cannot match the requested terminal"),Parse(Valid.Replace(TEXT("neoterm-1"),TEXT("NEOTERM-1"),ESearchCase::CaseSensitive))==EWaiterEvidence::Pending);
    TestTrue(TEXT("Event kind is case sensitive"),Parse(Valid.Replace(TEXT("wait-exit"),TEXT("WAIT-EXIT"),ESearchCase::CaseSensitive))==EWaiterEvidence::Pending);
    TestTrue(TEXT("Signal is case sensitive"),Parse(Valid.Replace(TEXT("SIGKILL"),TEXT("sigkill"),ESearchCase::CaseSensitive))==EWaiterEvidence::Invalid);
    return true;
}
#endif
