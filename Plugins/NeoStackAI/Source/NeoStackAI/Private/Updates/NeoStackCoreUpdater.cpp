#include "Updates/NeoStackCoreUpdater.h"
#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Extensions/NeoStackIntegrationCatalog.h"
#include "Extensions/NeoStackLegacyExtensionMigration.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "NeoStackAIModule.h"
#include "Runtime/Launch/Resources/Version.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Updates/NeoStackCoreInPlaceInstall.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

namespace
{
struct FStageOutcome
{
    bool bOk = false;
    FString Candidate;
    FString Error;
};
struct FPendingUpdate
{
    FString Root;
    FString Attempt;
    FProcHandle Process;
    double Deadline = 0;
    bool bArmed = false;
    bool bCloseRequested = false;
    FDelegateHandle ShutdownHandle;
    FTSTicker::FDelegateHandle TickHandle;
    TFunction<void(const FString&)> OnStopped;
    // In-process install (Mac): staged on a worker, swapped during shutdown.
    // Root is then the recovery directory, not a helper's attempt directory.
    bool bInPlace = false;
    bool bStaged = false;
    TFuture<FStageOutcome> Staging;
    TSharedPtr<std::atomic<bool>, ESPMode::ThreadSafe> Cancelled;
    FString Target, Candidate, Backup, StagingDir, Version, Engine, Platform, Descriptor, ResultPath;
};
TUniquePtr<FPendingUpdate> Pending;

bool PhysicalPath(FString Path, FString& Error)
{
#if PLATFORM_WINDOWS
    Path = FPaths::ConvertRelativePathToFull(Path);
    FPaths::NormalizeFilename(Path);
    while (!Path.IsEmpty())
    {
        const DWORD Attributes = ::GetFileAttributesW(*Path);
        if (Attributes != INVALID_FILE_ATTRIBUTES && (Attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        {
            Error = TEXT("Linked development installations cannot be updated automatically. Use a physical installed copy.");
            return false;
        }
        const FString Parent = FPaths::GetPath(Path);
        if (Parent == Path) break;
        Path = Parent;
    }
    return true;
#elif PLATFORM_MAC
    if (!NeoStackCoreInPlace::IsPhysicalPath(Path))
    {
        Error = TEXT("Linked development installations cannot be updated automatically. Use a physical installed copy.");
        return false;
    }
    return true;
#else
    Error = TEXT("Automatic installation is not yet available on this platform. Close the editor and install the downloaded package manually.");
    return false;
#endif
}
// The Epic Games Launcher installs a Fab plugin as
// <Engine>/Plugins/Marketplace/<listing id><version>, never as NeoStackAI.
// Update-NeoStackCore.ps1 applies the same rule.
bool IsLauncherInstall(const FString& FullTarget)
{
    const FString Marketplace = FPaths::GetPath(FullTarget);
    const FString Plugins = FPaths::GetPath(Marketplace);
    const FString Engine = FPaths::GetPath(Plugins);
    return !Engine.IsEmpty()
        && FPaths::GetCleanFilename(Marketplace).Equals(TEXT("Marketplace"), ESearchCase::IgnoreCase)
        && FPaths::GetCleanFilename(Plugins).Equals(TEXT("Plugins"), ESearchCase::IgnoreCase)
        && FPaths::FileExists(FPaths::Combine(Engine, TEXT("Build/Build.version")));
}
void WriteCancel(const FPendingUpdate& Value)
{
    // No helper reads a cancel file for an in-process attempt.
    if (Value.bInPlace) return;
    FFileHelper::SaveStringToFile(Value.Attempt, *FPaths::Combine(Value.Root, TEXT("cancel")));
}
void ReleasePending(bool bFromTicker)
{
    if (!Pending) return;
    FEditorDelegates::OnShutdownPostPackagesSaved.Remove(Pending->ShutdownHandle);
    if (!bFromTicker && Pending->TickHandle.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Pending->TickHandle);
    if (Pending->Process.IsValid()) FPlatformProcess::CloseProc(Pending->Process);
    if (Pending->bInPlace)
    {
        if (Pending->Cancelled) Pending->Cancelled->store(true);
        if (Pending->Staging.IsValid()) Pending->Staging.Wait();
        // Only an attempt that never swapped still holds a staging tree.
        if (!Pending->bArmed && FPaths::IsUnderDirectory(Pending->StagingDir, Pending->Root))
        {
            IFileManager::Get().DeleteDirectory(*Pending->StagingDir, false, true);
            // Not a tree delete: the attempt directory goes only when empty.
            IFileManager::Get().DeleteDirectory(*Pending->Root, false, false);
        }
    }
    Pending.Reset();
}
bool FinishPending(const FString& Message)
{
    WriteCancel(*Pending);
    auto Callback = MoveTemp(Pending->OnStopped);
    ReleasePending(true);
    if (Callback) Callback(Message);
    return false;
}
bool IsCurrentAttempt(const FString& Attempt)
{
    return Pending && Pending->Attempt == Attempt;
}
bool DispatchClose(TFunctionRef<void()> RequestClose)
{
    const FString Attempt = Pending->Attempt;
    Pending->bCloseRequested = true;
    RequestClose();
    // Save dialogs and plugin close delegates can pump nested ticks, stop this
    // update or unload the module. Never touch a replacement attempt afterward.
    return IsCurrentAttempt(Attempt);
}
void ArmShutdown(const FString& Attempt)
{
    if (IsCurrentAttempt(Attempt) && FPlatformTime::Seconds() <= Pending->Deadline)
    {
        Pending->bArmed = FFileHelper::SaveStringToFile(Pending->Attempt,
            *FPaths::Combine(Pending->Root, TEXT("shutdown.confirmed")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    }
}
/** Runs inside the editor's shutdown, after the user saved and nothing vetoed
 *  the close. Two renames; the next launch reports the outcome. */
void SwapInPlace(const FString& Attempt)
{
    if (!IsCurrentAttempt(Attempt) || !Pending->bInPlace || !Pending->bStaged || !Pending->bCloseRequested) return;
    Pending->bArmed = true;
    FString Error, Current;
    bool bInstalled = false;
    if (!FFileHelper::LoadFileToString(Current, *FPaths::Combine(Pending->Target, TEXT("NeoStackAI.uplugin"))) || Current != Pending->Descriptor)
    {
        Error = TEXT("The installed plugin changed while waiting for shutdown.");
    }
    else if (NeoStackCoreInPlace::SwapInstallation(Pending->Target, Pending->Candidate, Pending->Backup, Error))
    {
        bInstalled = NeoStackCoreInPlace::VerifyReleaseTree(Pending->Target, Pending->Version, Pending->Engine, Pending->Platform, Error);
        FString RollbackError;
        if (!bInstalled && !NeoStackCoreInPlace::RollBackInstallation(Pending->Target, Pending->Backup, RollbackError))
            Error += TEXT(" ") + RollbackError;
    }
    IFileManager::Get().DeleteDirectory(*Pending->StagingDir, false, true);
    auto Result = MakeShared<FJsonObject>();
    Result->SetStringField(TEXT("attempt"), Attempt);
    Result->SetStringField(TEXT("state"), bInstalled ? TEXT("installed") : TEXT("failed"));
    Result->SetStringField(TEXT("version"), Pending->Version);
    Result->SetStringField(TEXT("message"), bInstalled ? FString() : Error);
    Result->SetStringField(TEXT("backup"), Pending->Backup);
    FString Text;
    FJsonSerializer::Serialize(Result, TJsonWriterFactory<>::Create(&Text));
    FFileHelper::SaveStringToFile(Text, *Pending->ResultPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    if (bInstalled)
    {
        UE_LOG(LogNeoStackAI, Log, TEXT("[NSAI] Core update v%s installed; previous core kept at %s"), *Pending->Version, *Pending->Backup);
    }
    else
    {
        UE_LOG(LogNeoStackAI, Error, TEXT("[NSAI] Core update v%s not installed: %s"), *Pending->Version, *Error);
    }
}
bool PollInPlace()
{
    if (!Pending->bStaged)
    {
        if (!Pending->Staging.IsReady()) return true;
        const FStageOutcome Outcome = Pending->Staging.Get();
        if (!Outcome.bOk) return FinishPending(Outcome.Error);
        Pending->Candidate = Outcome.Candidate;
        Pending->bStaged = true;
        if (!GEngine) return FinishPending(TEXT("The editor cannot close right now. Install again when ready."));
        Pending->Deadline = FPlatformTime::Seconds() + 180.0;
        if (!DispatchClose([] { GEngine->Exec(nullptr, TEXT("CLOSE_SLATE_MAINFRAME")); })) return false;
        if (!Pending->bArmed && !GEngine->DeferredCommands.Contains(TEXT("CLOSE_SLATE_MAINFRAME")))
            return FinishPending(TEXT("Installation postponed. Your downloaded update is ready when you are."));
        return true;
    }
    if (!Pending->bArmed && FPlatformTime::Seconds() > Pending->Deadline)
        return FinishPending(TEXT("Editor shutdown was not confirmed. Install again when ready."));
    return true;
}
bool PollUpdate(float)
{
    if (!Pending) return false;
    if (Pending->bInPlace) return PollInPlace();
    FString Text;
    TSharedPtr<FJsonObject> Result;
    if (FFileHelper::LoadFileToString(Text, *FPaths::Combine(Pending->Root, TEXT("result.json")))
        && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Result) && Result.IsValid())
    {
        FString Attempt, State, Message;
        if (Result->TryGetStringField(TEXT("attempt"), Attempt) && Attempt == Pending->Attempt
            && Result->TryGetStringField(TEXT("state"), State))
        {
            Result->TryGetStringField(TEXT("message"), Message);
            if (State == TEXT("failed")) return FinishPending(Message);
            if (State == TEXT("ready") && !Pending->bCloseRequested)
            {
                // EditorServer dispatches this through MainFrame's save, modal,
                // loading and plugin-veto checks. QUIT_EDITOR bypasses them.
                if (!GEngine) return FinishPending(TEXT("The editor cannot close right now. Install again when ready."));
                if (!DispatchClose([] { GEngine->Exec(nullptr, TEXT("CLOSE_SLATE_MAINFRAME")); })) return false;
                if (!Pending->bArmed && !GEngine->DeferredCommands.Contains(TEXT("CLOSE_SLATE_MAINFRAME")))
                    return FinishPending(TEXT("Installation postponed. Your downloaded update is ready when you are."));
            }
        }
    }
    if (!FPlatformProcess::IsProcRunning(Pending->Process))
        return FinishPending(TEXT("The update helper stopped. Installation was not confirmed; check the update attempt log before retrying."));
    if (!Pending->bArmed && FPlatformTime::Seconds() > Pending->Deadline)
        return FinishPending(TEXT("Editor shutdown was not confirmed. Install again when ready."));
    return true;
}
}

bool FNeoStackCoreUpdater::ValidateInstallation(const FString& Target, const FString& Parent, FString& OutError)
{
    OutError.Reset();
    const FString FullTarget = FPaths::ConvertRelativePathToFull(Target);
    const FString FullParent = FPaths::ConvertRelativePathToFull(Parent);
    if (Target.IsEmpty() || Parent.IsEmpty() || !FPaths::IsSamePath(FPaths::GetPath(FullTarget), FullParent)
        || !(FPaths::GetCleanFilename(FullTarget).Equals(TEXT("NeoStackAI"), ESearchCase::IgnoreCase) || IsLauncherInstall(FullTarget))
        || !FPaths::FileExists(FPaths::Combine(FullTarget, TEXT("NeoStackAI.uplugin"))))
    {
        OutError = TEXT("Could not verify a physical NeoStackAI installation. Install the package manually after closing the editor.");
        return false;
    }
    return PhysicalPath(FullTarget, OutError);
}

bool FNeoStackCoreUpdater::WriteAndLaunch(const FNeoStackCoreUpdatePayload& Payload, FString& OutError,
    TFunction<void(const FString&)> OnStopped)
{
#if PLATFORM_MAC
    // The rest is the helper-script path. It sits under #else, not after an
    // early return: clang's -Wunreachable-code is an error on UE 5.8 Mac.
    return LaunchInPlace(Payload, TEXT("Mac"), OutError, MoveTemp(OnStopped));
#else
    OutError.Reset();
    if (Pending) { OutError = TEXT("An update is already waiting for this editor."); return false; }
    if (!ValidateInstallation(Payload.TargetPluginDir, Payload.PluginParentDir, OutError)) return false;
#if !PLATFORM_WINDOWS
    return false;
#else
    if (!FPaths::FileExists(Payload.ZipPath) || Payload.ExpectedSha256.Len() != 64 || Payload.ScriptDirectory.IsEmpty())
    { OutError = TEXT("The verified download is no longer available. Download the update again."); return false; }
    const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
    const FString SourceScript = Plugin.IsValid() ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources/Updater/Update-NeoStackCore.ps1")) : FString();
    FString Script;
    if (!FFileHelper::LoadFileToString(Script, *SourceScript))
    { OutError = TEXT("The update helper is missing. Repair this installation before updating."); return false; }
    FNeoStackIntegrationCatalog Catalog;
    if (!Catalog.Load(OutError)) return false;
    TArray<FString> Legacy;
    // Detection only. PrepareForCoreUpdate rewrites the project and must not be
    // called here: the user has not completed the editor's save/close prompts.
    if (!FNeoStackLegacyExtensionMigration::FindLegacyInstallsInProject(FPaths::ProjectDir(), Catalog.GetIntegrations(), Legacy, OutError)) return false;
    const FString ProjectFile = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
    if (!FPaths::FileExists(ProjectFile) || !PhysicalPath(ProjectFile, OutError))
    { if (OutError.IsEmpty()) OutError = TEXT("The project file is unavailable."); return false; }
    for (const FString& Directory : Legacy) if (!PhysicalPath(Directory, OutError)) return false;
    FILETIME Created, Exited, Kernel, User;
    if (!::GetProcessTimes(::GetCurrentProcess(), &Created, &Exited, &Kernel, &User))
    { OutError = TEXT("Could not identify the editor process safely."); return false; }
    const uint64 CreationTime = (static_cast<uint64>(Created.dwHighDateTime) << 32) | Created.dwLowDateTime;
    const FString Attempt = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(Payload.ScriptDirectory, Attempt));
    if (!PhysicalPath(Root, OutError)) return false;
    if (!IFileManager::Get().MakeDirectory(*Root, true)) { OutError = TEXT("Could not create the update attempt directory."); return false; }
    auto Request = MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("Attempt"), Attempt);
    Request->SetNumberField(TEXT("OwnerPid"), FPlatformProcess::GetCurrentProcessId());
    Request->SetStringField(TEXT("OwnerStartTime"), FString::Printf(TEXT("%llu"), CreationTime));
    Request->SetStringField(TEXT("TargetPluginDir"), FPaths::ConvertRelativePathToFull(Payload.TargetPluginDir));
    Request->SetStringField(TEXT("PluginParentDir"), FPaths::ConvertRelativePathToFull(Payload.PluginParentDir));
    Request->SetStringField(TEXT("ZipPath"), FPaths::ConvertRelativePathToFull(Payload.ZipPath));
    Request->SetStringField(TEXT("ProjectFile"), ProjectFile);
    Request->SetStringField(TEXT("LatestVersion"), Payload.LatestVersion);
    Request->SetStringField(TEXT("ExpectedSha256"), Payload.ExpectedSha256);
    Request->SetStringField(TEXT("Engine"), FString::Printf(TEXT("%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION));
    TArray<TSharedPtr<FJsonValue>> Paths, Names;
    for (const FString& Directory : Legacy) Paths.Add(MakeShared<FJsonValueString>(FPaths::ConvertRelativePathToFull(Directory)));
    for (const auto& Integration : Catalog.GetIntegrations()) Names.Add(MakeShared<FJsonValueString>(Integration.LegacyPluginName));
    Request->SetArrayField(TEXT("LegacyDirectories"), Paths);
    Request->SetArrayField(TEXT("LegacyNames"), Names);
    FString RequestText;
    FJsonSerializer::Serialize(Request, TJsonWriterFactory<>::Create(&RequestText));
    const FString RequestPath = FPaths::Combine(Root, TEXT("request.json"));
    const FString ScriptPath = FPaths::Combine(Root, TEXT("update.ps1"));
    if (!FFileHelper::SaveStringToFile(RequestText, *RequestPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
        || !FFileHelper::SaveStringToFile(Script, *ScriptPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    { OutError = TEXT("Could not prepare the update helper."); return false; }
    // Direct PowerShell launch: path values are argv, never cmd.exe expansion.
    const FString Arguments = FString::Printf(TEXT("-NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"%s\" -RequestPath \"%s\""), *ScriptPath, *RequestPath);
    FProcHandle Process = FPlatformProcess::CreateProc(TEXT("powershell.exe"), *Arguments, true, true, true, nullptr, 0, nullptr, nullptr);
    if (!Process.IsValid()) { OutError = TEXT("Could not start the update helper."); return false; }
    Pending = MakeUnique<FPendingUpdate>();
    Pending->Root = Root; Pending->Attempt = Attempt; Pending->Process = Process;
    Pending->Deadline = FPlatformTime::Seconds() + 180.0;
    Pending->OnStopped = MoveTemp(OnStopped);
    Pending->ShutdownHandle = FEditorDelegates::OnShutdownPostPackagesSaved.AddLambda([Attempt] { ArmShutdown(Attempt); });
    Pending->TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Attempt](float Delta)
    {
        return IsCurrentAttempt(Attempt) && PollUpdate(Delta);
    }), 0.25f);
    return true;
#endif
#endif
}

FString FNeoStackCoreUpdater::LastInstallResultPath(const FString& ScriptDirectory)
{
    return FPaths::Combine(ScriptDirectory, TEXT("last-install.json"));
}

bool FNeoStackCoreUpdater::LaunchInPlace(const FNeoStackCoreUpdatePayload& Payload, const FString& Platform, FString& OutError,
    TFunction<void(const FString&)> OnStopped)
{
    OutError.Reset();
    if (Pending) { OutError = TEXT("An update is already waiting for this editor."); return false; }
    if (!ValidateInstallation(Payload.TargetPluginDir, Payload.PluginParentDir, OutError)) return false;
    if (!FPaths::FileExists(Payload.ZipPath) || Payload.ExpectedSha256.Len() != 64 || Payload.ScriptDirectory.IsEmpty())
    { OutError = TEXT("The verified download is no longer available. Download the update again."); return false; }
    FNeoStackIntegrationCatalog Catalog;
    if (!Catalog.Load(OutError)) return false;
    TArray<FString> Legacy;
    if (!FNeoStackLegacyExtensionMigration::FindLegacyInstallsInProject(FPaths::ProjectDir(), Catalog.GetIntegrations(), Legacy, OutError)) return false;
    // The helper script quarantines these and edits the project after the
    // editor exits. In process that would rewrite a project still open.
    if (Legacy.Num() > 0)
    { OutError = TEXT("Old NeoStack integration plugins are still in this project. Remove them from its Plugins folder, then install again."); return false; }
    const FString ProjectFile = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
    if (!FPaths::FileExists(ProjectFile) || !NeoStackCoreInPlace::IsPhysicalPath(ProjectFile))
    { OutError = TEXT("The project file is unavailable."); return false; }
    const FString Attempt = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
    const FString Root = NeoStackCoreInPlace::ResolveRecoveryRoot(Payload.PluginParentDir, ProjectFile, Attempt, OutError);
    if (Root.IsEmpty()) return false;
    if (!NeoStackCoreInPlace::IsPhysicalPath(Root))
    { OutError = TEXT("Update recovery storage must be a physical directory."); return false; }
    const FString Target = FPaths::ConvertRelativePathToFull(Payload.TargetPluginDir);
    FString Descriptor;
    if (!FFileHelper::LoadFileToString(Descriptor, *FPaths::Combine(Target, TEXT("NeoStackAI.uplugin"))))
    { OutError = TEXT("Could not read the installed plugin descriptor."); return false; }

    NeoStackCoreInPlace::FStageRequest Request;
    Request.ZipPath = FPaths::ConvertRelativePathToFull(Payload.ZipPath);
    Request.ExpectedSha256 = Payload.ExpectedSha256;
    Request.Version = Payload.LatestVersion;
    Request.Engine = FString::Printf(TEXT("%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION);
    Request.Platform = Platform;
    Request.StagingDir = FPaths::Combine(Root, TEXT("staging"));

    Pending = MakeUnique<FPendingUpdate>();
    Pending->bInPlace = true;
    Pending->Root = Root;
    Pending->Attempt = Attempt;
    Pending->Target = Target;
    Pending->Backup = FPaths::Combine(Root, TEXT("NeoStackAI"));
    Pending->StagingDir = Request.StagingDir;
    Pending->Version = Request.Version;
    Pending->Engine = Request.Engine;
    Pending->Platform = Platform;
    Pending->Descriptor = Descriptor;
    Pending->ResultPath = LastInstallResultPath(FPaths::ConvertRelativePathToFull(Payload.ScriptDirectory));
    Pending->OnStopped = MoveTemp(OnStopped);
    Pending->Cancelled = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
    Pending->Staging = Async(EAsyncExecution::ThreadPool, [Request, Cancelled = Pending->Cancelled]()
    {
        FStageOutcome Outcome;
        Outcome.bOk = NeoStackCoreInPlace::StageRelease(Request, NeoStackCoreInPlace::SystemArchiveTool(),
            Outcome.Candidate, Outcome.Error, Cancelled.Get());
        return Outcome;
    });
    Pending->ShutdownHandle = FEditorDelegates::OnShutdownPostPackagesSaved.AddLambda([Attempt] { SwapInPlace(Attempt); });
    Pending->TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Attempt](float Delta)
    {
        return IsCurrentAttempt(Attempt) && PollUpdate(Delta);
    }), 0.25f);
    return true;
}

void FNeoStackCoreUpdater::Shutdown()
{
    if (Pending && !Pending->bArmed) WriteCancel(*Pending);
    ReleasePending(false);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackUpdateCloseReentry,
    "NeoStack.NativeChat.Updates.CloseReentry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackUpdateCloseReentry::RunTest(const FString&)
{
    if (Pending) { AddError(TEXT("An actual update is pending; lifecycle fixture refused.")); return false; }
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(),
        TEXT("Automation/UpdateCloseReentry"), FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    IFileManager::Get().MakeDirectory(*Root, true);
    auto SetAttempt = [&Root](const FString& Attempt)
    {
        Pending = MakeUnique<FPendingUpdate>();
        Pending->Attempt = Attempt;
        Pending->Root = Root;
        Pending->Deadline = FPlatformTime::Seconds() + 60.0;
    };
    SetAttempt(TEXT("first"));
    TestFalse(TEXT("Close callback may shut down the updater without dereferencing freed state"),
        DispatchClose([] { FNeoStackCoreUpdater::Shutdown(); }));
    TestFalse(TEXT("Shutdown released the original attempt"), Pending.IsValid());
    SetAttempt(TEXT("first"));
    TestFalse(TEXT("Nested close callback cannot resume against a replacement attempt"), DispatchClose([&]
    {
        ReleasePending(false);
        SetAttempt(TEXT("replacement"));
    }));
    ArmShutdown(TEXT("first"));
    TestFalse(TEXT("Stale shutdown delegate cannot arm replacement"), Pending->bArmed);
    TestFalse(TEXT("Stale shutdown delegate writes no confirmation"), FPaths::FileExists(FPaths::Combine(Root, TEXT("shutdown.confirmed"))));
    TestTrue(TEXT("Current attempt survives an ordinary callback"), DispatchClose([] {}));
    ArmShutdown(TEXT("replacement"));
    FString Confirmation;
    FFileHelper::LoadFileToString(Confirmation, *FPaths::Combine(Root, TEXT("shutdown.confirmed")));
    TestEqual(TEXT("Only the current attempt can confirm shutdown"), Confirmation, FString(TEXT("replacement")));
    ReleasePending(false);
    return true;
}
#endif
