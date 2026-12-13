// Copyright 2026 Betide Studio. All Rights Reserved.
// Explicit, owned-project diagnostic. Not part of the routine NativeChat suite.
#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "AgentRuntime/CodexProjectMcpConfig.h"
#include "NativeChat/NativeChatClientConnectSettings.h"
#include "NativeChat/NativeChatClientConnectionsSettings.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "MCPServer.h"
#include "Misc/DateTime.h"
#include "Widgets/SWindow.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Skills/NeoStackSkillRegistry.h"
#include "Skills/SkillInstallStore.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/Text/STextBlock.h"
#include "Windows/WindowsHWrapper.h"
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace CodexConnectAcceptancePrivate
{

FString FullDirectory(FString Path)
{
    Path = FPaths::ConvertRelativePathToFull(Path);
    FPaths::NormalizeDirectoryName(Path);
    return Path;
}
bool SamePath(const FString& A, const FString& B)
{ return FullDirectory(A).Equals(FullDirectory(B), ESearchCase::IgnoreCase); }
bool NoReparse(FString Path)
{
    Path = FullDirectory(Path);
    for (int32 Depth = 0; Depth < 128 && !Path.IsEmpty(); ++Depth)
    {
        const DWORD Attributes = ::GetFileAttributesW(*Path);
        if (Attributes != INVALID_FILE_ATTRIBUTES && (Attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
        if (Attributes == INVALID_FILE_ATTRIBUTES && ::GetLastError() != ERROR_FILE_NOT_FOUND
            && ::GetLastError() != ERROR_PATH_NOT_FOUND) return false;
        const FString Parent = FPaths::GetPath(Path);
        if (Parent.IsEmpty() || Parent == Path) return true;
        Path = Parent;
    }
    return false;
}
// Only the one planned plugin junction is permitted. Final-path identity is
// verified against a non-linked physical plugin root before reading its payload.
bool FinalPath(const FString& Path, FString& Out)
{
    HANDLE Handle = ::CreateFileW(*Path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (Handle == INVALID_HANDLE_VALUE) return false;
    TCHAR Buffer[4096];
    const DWORD Count = ::GetFinalPathNameByHandleW(Handle, Buffer, UE_ARRAY_COUNT(Buffer), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    ::CloseHandle(Handle);
    if (Count == 0 || Count >= UE_ARRAY_COUNT(Buffer)) return false;
    Out = Buffer;
    if (Out.StartsWith(TEXT("\\\\?\\"))) Out.RightChopInline(4);
    return !Out.StartsWith(TEXT("UNC\\")) && !FPaths::IsRelative(Out);
}
bool Read(const FString& Path, int64 Cap, TArray<uint8>& Bytes)
{
    const int64 Size = IFileManager::Get().FileSize(*Path);
    if (Size < 0 || Size > Cap) return false;
    TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Path));
    if (!File || File->TotalSize() != Size) return false;
    Bytes.SetNumUninitialized(static_cast<int32>(Size));
    if (Size) File->Serialize(Bytes.GetData(), Size);
    return !File->IsError() && File->TotalSize() == Size;
}
FString Sha(const TArray<uint8>& Bytes)
{
    uint8 Digest[SHA256_DIGEST_LENGTH];
    SHA256(Bytes.GetData(), Bytes.Num(), Digest);
    return BytesToHex(Digest, SHA256_DIGEST_LENGTH).ToLower();
}
bool Hex(const FString& Value, int32 Length)
{
    if (Value.Len() != Length) return false;
    for (TCHAR C : Value) if (!((C >= '0' && C <= '9') || (C >= 'a' && C <= 'f'))) return false;
    return true;
}
bool Object(const TArray<uint8>& Bytes, TSharedPtr<FJsonObject>& Out)
{
    FString Text;
    FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
    return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out) && Out.IsValid();
}
TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Root, FName Tag, int32& Budget, int32 Depth = 0)
{
    if (--Budget < 0 || Depth > 32) return nullptr;
    if (Root->GetTag() == Tag) return Root;
    auto* Children = Root->GetChildren();
    if (Children) for (int32 I = 0; I < Children->Num(); ++I)
        if (auto Found = Find(Children->GetChildAt(I), Tag, Budget, Depth + 1)) return Found;
    return nullptr;
}
TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Root, FName Tag)
{ int32 Budget = 2048; return Find(Root, Tag, Budget); }
bool Press(const TSharedRef<SWidget>& Widget)
{
    if (!Widget->IsEnabled()) return false;
    const FKeyEvent Key(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
    const auto Down = Widget->OnKeyDown(Widget->GetCachedGeometry(), Key);
    const auto Up = Widget->OnKeyUp(Widget->GetCachedGeometry(), Key);
    return Down.IsEventHandled() && Up.IsEventHandled();
}

struct FAcceptance final : IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    FString Root, MarkerHash, CatalogHash, BinaryHash, SkillHash, Version, SourceCommit, SourceBinary, PluginRoot, DllHash, RuntimeInstance;
    TSharedPtr<SWindow> Window;
    TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> WindowClosed = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
    bool bCleaning = false, bVerified = false;
    const bool bClaudeOuter;
    FString ProjectFile = TEXT("CodexAcceptance.uproject");
    NeoStackSkillStore::FSnapshot SharedSkillsBefore;
    TMap<FString, FString> Preserved;
    TSharedPtr<SScrollBox> OuterScroll;
    bool bScrollRequested = false;
    const TCHAR* MarkerName() const { return bClaudeOuter ? TEXT("NEOSTACK_CLAUDE_CONNECT_ACCEPTANCE.json") : TEXT("NEOSTACK_CODEX_CONNECT_ACCEPTANCE.json"); }
    const TCHAR* ReportRelative() const { return bClaudeOuter ? TEXT("Saved/Automation/ClaudeConnectAcceptance/installation.json") : TEXT("Saved/Automation/CodexConnectAcceptance/installation.json"); }
    TArray<uint8> Baseline;
    TSharedPtr<SWidget> Panel;
    double Deadline = 0;
    bool Pressed = false;
    explicit FAcceptance(FAutomationTestBase& InTest, bool InClaudeOuter = false) : Test(InTest), bClaudeOuter(InClaudeOuter) {}
    ~FAcceptance() override { Close(); }
    void Close()
    {
        using namespace NeoStackNativeChat;
        if (Panel) { if (bClaudeOuter) ShutdownNativeClientConnectionsForTest(Panel.ToSharedRef()); else ShutdownNativeClientConnectSettings(Panel.ToSharedRef()); }
        if (Window) { Window->SetOnWindowClosed(FOnWindowClosed()); Window->RequestDestroyWindow(); Window.Reset(); }
        Panel.Reset();
    }
    bool Require(bool Value, const TCHAR* Message)
    { return Test.TestTrue(Message, Value); }
    bool Preflight()
    {
        using namespace NeoStackNativeChat;
        FString Requested;
        if (!Require(FParse::Param(FCommandLine::Get(), bClaudeOuter ? TEXT("NeoStackClaudeAcceptance") : TEXT("NeoStackCodexAcceptance"))
            && FParse::Value(FCommandLine::Get(), bClaudeOuter ? TEXT("NeoStackClaudeAcceptanceRoot=") : TEXT("NeoStackCodexAcceptanceRoot="), Requested)
            && !Requested.IsEmpty() && !FPaths::IsRelative(Requested), TEXT("Explicit absolute owned-project argument is required"))) return false;
        Root = FullDirectory(Requested);
        if (!Require(SamePath(Root, FPaths::ProjectDir())
            && SamePath(FPaths::ProjectSavedDir(), Root / TEXT("Saved")) && NoReparse(Root)
            && (FPaths::GetCleanFilename(Root).StartsWith(TEXT("neostack-codex-acceptance-"), ESearchCase::CaseSensitive)
                || (bClaudeOuter && FPaths::GetCleanFilename(Root).StartsWith(TEXT("neostack-claude-acceptance-"), ESearchCase::CaseSensitive)))
            && IFileManager::Get().DirectoryExists(*(Root / TEXT(".git"))) && NoReparse(Root / TEXT(".git")),
            TEXT("Launched project must be the exact non-linked owned Git root"))) return false;
        TArray<uint8> MarkerBytes;
        TSharedPtr<FJsonObject> Marker;
        FString Kind, MarkedRoot, Owner, BaselineHash, GitHeadHash, GitConfigHash, ProjectHash;
        double Schema = 0; bool Allowed = false;
        if (!Require(NoReparse(Root / MarkerName()) && Read(Root / MarkerName(), 8192, MarkerBytes) && Object(MarkerBytes, Marker)
            && Marker->HasTypedField<EJson::Number>(TEXT("schema")) && Marker->TryGetNumberField(TEXT("schema"), Schema) && Schema == 1
            && Marker->TryGetStringField(TEXT("kind"), Kind) && Kind == (bClaudeOuter ? TEXT("neostack-claude-outer-native-install-acceptance") : TEXT("neostack-codex-native-install-acceptance"))
            && Marker->TryGetStringField(TEXT("project"), MarkedRoot) && SamePath(MarkedRoot, Root)
            && Marker->TryGetStringField(TEXT("owner"), Owner) && Hex(Owner, 32)
            && Marker->TryGetBoolField(TEXT("allowNativeConnect"), Allowed) && Allowed
            && Marker->TryGetStringField(TEXT("catalogSha256"), CatalogHash) && Hex(CatalogHash, 64)
            && Marker->TryGetStringField(TEXT("bridgeSha256"), BinaryHash) && Hex(BinaryHash, 64)
            && Marker->TryGetStringField(TEXT("skillSha256"), SkillHash) && Hex(SkillHash, 64)
            && (bClaudeOuter || (Marker->TryGetStringField(TEXT("baselineConfigSha256"), BaselineHash) && Hex(BaselineHash, 64)))
            && Marker->TryGetStringField(TEXT("pluginRoot"), PluginRoot) && !PluginRoot.IsEmpty() && PluginRoot.Len() <= 4096
            && !FPaths::IsRelative(PluginRoot) && NoReparse(PluginRoot)
            && Marker->TryGetStringField(TEXT("dllSha256"), DllHash) && Hex(DllHash, 64)
            && Marker->TryGetStringField(TEXT("gitHeadSha256"), GitHeadHash) && Hex(GitHeadHash, 64)
            && Marker->TryGetStringField(TEXT("gitConfigSha256"), GitConfigHash) && Hex(GitConfigHash, 64)
            && Marker->TryGetStringField(TEXT("uprojectSha256"), ProjectHash) && Hex(ProjectHash, 64),
            TEXT("Owned marker must opt into this exact project and payload"))) return false;
        if (bClaudeOuter)
        {
            double Pid = 0;
            if (!Require(Marker->TryGetStringField(TEXT("uprojectFilename"), ProjectFile) && ProjectFile.Len() <= 128
                && FPaths::GetCleanFilename(ProjectFile) == ProjectFile && ProjectFile.EndsWith(TEXT(".uproject"))
                && Marker->HasTypedField<EJson::Number>(TEXT("editorPid")) && Marker->TryGetNumberField(TEXT("editorPid"), Pid)
                && Pid == FPlatformProcess::GetCurrentProcessId(), TEXT("Claude marker binds the exact project file and current editor PID"))) return false;
        }
        MarkerHash = Sha(MarkerBytes);
        TArray<uint8> GitHead, GitConfig, ProjectBytes, LoadedDll;
        FString PhysicalPlugin, PhysicalJunction, PhysicalDll, PhysicalSkill;
        TCHAR DllPath[4096];
        const HMODULE Module = ::GetModuleHandleW(TEXT("UnrealEditor-NeoStackAI.dll"));
        const DWORD DllPathLength = Module ? ::GetModuleFileNameW(Module, DllPath, UE_ARRAY_COUNT(DllPath)) : 0;
        if (!Require(NoReparse(Root / TEXT(".git/HEAD")) && Read(Root / TEXT(".git/HEAD"), 1024, GitHead) && Sha(GitHead) == GitHeadHash
            && NoReparse(Root / TEXT(".git/config")) && Read(Root / TEXT(".git/config"), 8192, GitConfig) && Sha(GitConfig) == GitConfigHash
            && NoReparse(Root / TEXT(".git/objects")) && IFileManager::Get().DirectoryExists(*(Root / TEXT(".git/objects")))
            && NoReparse(Root / TEXT(".git/refs")) && IFileManager::Get().DirectoryExists(*(Root / TEXT(".git/refs")))
            && !IFileManager::Get().FileExists(*(Root / TEXT(".git/commondir")))
            && !IFileManager::Get().FileExists(*(Root / TEXT(".git/objects/info/alternates")))
            && NoReparse(Root / ProjectFile) && Read(Root / ProjectFile, 8192, ProjectBytes) && Sha(ProjectBytes) == ProjectHash
            && SamePath(FPaths::GetProjectFilePath(), Root / ProjectFile)
            && NoReparse(Root / TEXT("Plugins")) && FinalPath(Root / TEXT("Plugins/NeoStackAI"), PhysicalJunction) && SamePath(PhysicalJunction, PluginRoot)
            && DllPathLength > 0 && DllPathLength < UE_ARRAY_COUNT(DllPath) && FinalPath(DllPath, PhysicalDll)
            && SamePath(PhysicalDll, PluginRoot / TEXT("Binaries/Win64/UnrealEditor-NeoStackAI.dll"))
            && NoReparse(PhysicalDll) && Read(PhysicalDll, 128 * 1024 * 1024, LoadedDll) && Sha(LoadedDll) == DllHash,
            TEXT("Owned Git/project bytes, the one planned junction and loaded diagnostic DLL match the marker"))) return false;
        if (!ValidateRuntime()) return false;
        if (bClaudeOuter)
        {
            if (!PrepareClaudePreservation(Marker)) return false;
        }
        else
        {
        const FString Config = Root / TEXT(".codex/config.toml");
        NeoStackCodexProjectMcpConfig::FEntry Entry;
        if (!Require(NoReparse(Config) && Read(Config, 256 * 1024, Baseline) && Sha(Baseline) == BaselineHash
            && NeoStackCodexProjectMcpConfig::Inspect(Baseline, Entry, [] { return false; }) && !Entry.bPresent
            && !IFileManager::Get().DirectoryExists(*(Root / TEXT(".agents")))
            && !IFileManager::Get().DirectoryExists(*(Root / TEXT(".claude")))
            && !IFileManager::Get().FileExists(*(Root / TEXT(".mcp.json")))
            && !IFileManager::Get().DirectoryExists(*(Root / TEXT(".neostack")))
            && !IFileManager::Get().DirectoryExists(*(Root / TEXT("Saved/NeoStackAI/ClientConnections")))
            && !IFileManager::Get().FileExists(*(Root / ReportRelative())),
            TEXT("Fresh owned project must have only its unchanged baseline Codex config"))) return false;
        }
        const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
        if (!Require(Plugin.IsValid() && FinalPath(Plugin->GetBaseDir(), PhysicalPlugin) && SamePath(PhysicalPlugin, PluginRoot), TEXT("Actual NeoStack plugin is loaded from the pinned physical root"))) return false;
        const FString Bundle = FullDirectory(PluginRoot / TEXT("Binaries/Win64"));
        SourceBinary = Bundle / TEXT("neostack-bridge.exe");
        TArray<uint8> CatalogBytes, Binary, SkillBytes;
        TSharedPtr<FJsonObject> Catalog;
        FString Id, Platform, Executable, DeclaredHash, Tree; double Size = 0, CatalogSchema = 0; bool Dirty = true;
        FNeoStackSkill Skill;
        if (!Require(NoReparse(Bundle / TEXT("neostack-connect.json")) && Read(Bundle / TEXT("neostack-connect.json"), 8192, CatalogBytes) && Sha(CatalogBytes) == CatalogHash
            && Object(CatalogBytes, Catalog)
            && Catalog->HasTypedField<EJson::Number>(TEXT("schemaVersion")) && Catalog->TryGetNumberField(TEXT("schemaVersion"), CatalogSchema) && CatalogSchema == 1
            && Catalog->TryGetStringField(TEXT("sourceTreeSha256"), Tree) && Hex(Tree, 64) && Catalog->TryGetStringField(TEXT("id"), Id) && Id == TEXT("neostack-connect")
            && Catalog->TryGetStringField(TEXT("platform"), Platform) && Platform == TEXT("win32-x64")
            && Catalog->TryGetStringField(TEXT("executable"), Executable) && Executable == TEXT("neostack-bridge.exe")
            && Catalog->TryGetStringField(TEXT("sha256"), DeclaredHash) && DeclaredHash == BinaryHash
            && Catalog->TryGetStringField(TEXT("version"), Version)
            && Catalog->TryGetStringField(TEXT("sourceCommit"), SourceCommit) && Hex(SourceCommit, 40)
            && Catalog->TryGetBoolField(TEXT("sourceDirty"), Dirty) && !Dirty
            && Catalog->TryGetNumberField(TEXT("sizeBytes"), Size)
            && NoReparse(SourceBinary) && Read(SourceBinary, 64 * 1024 * 1024, Binary) && Binary.Num() == Size && Sha(Binary) == BinaryHash
            && FNeoStackSkillRegistry::Get().FindByName(TEXT("neostack-hello"), Skill) && Skill.SourceId == TEXT("neostack.core")
            && FinalPath(Skill.SkillMdAbsPath, PhysicalSkill) && SamePath(PhysicalSkill, PluginRoot / TEXT("Resources/Skills/neostack-hello/SKILL.md"))
            && NoReparse(PhysicalSkill) && Read(PhysicalSkill, 64 * 1024, SkillBytes) && Sha(SkillBytes) == SkillHash,
            TEXT("Actual bundled catalog/binary and registered canonical skill match the owned marker"))) return false;
        if (!Require(FSlateApplication::IsInitialized() && GetClientSetupJobs().IsRunning(), TEXT("Production Slate and setup worker are running"))) return false;
        if (bClaudeOuter)
        {
            // No Fixture argument: real outer discovery, global setup jobs,
            // canonical skill registry and the normal immutable cache path.
            Panel = BuildNativeClientConnectionsSettings();
            SelectNativeClientForTest(Panel.ToSharedRef(), NeoStackClientReadiness::EClient::Claude, NeoStackClientReadiness::ESurface::CLI);
        }
        else
        {
        // Same production subpanel and worker as Apps & connections. Only the cache
        // destination is fixture-owned; this does not claim outer app discovery.
        NeoStackClientConnection::FContext Context;
        Context.Route = NeoStackClientConnectionInstall::ERoute::CodexProject;
        Context.ProjectDirectory = Root; Context.ArtifactRoot = Root / TEXT("Saved/AcceptanceConnectorCache");
        Context.BundledDirectory = Bundle; Context.bIncludeSkills = true; Context.Skills.Add({Skill, {TEXT("SKILL.md")}});
        if (!Require(NoReparse(Context.ArtifactRoot) && !IFileManager::Get().DirectoryExists(*Context.ArtifactRoot), TEXT("Owned cache is fresh"))) return false;
        Panel = BuildNativeClientConnectSettings(Context);
        }
        Window = SNew(SWindow).Title(FText::FromString(bClaudeOuter ? TEXT("Owned Claude Code outer Connect acceptance") : TEXT("Owned Codex Connect acceptance"))).ClientSize(FVector2D(680, 420));
        if (bClaudeOuter)
        {
            OuterScroll = SNew(SScrollBox) + SScrollBox::Slot()[Panel.ToSharedRef()];
            Window->SetContent(OuterScroll.ToSharedRef());
        }
        else Window->SetContent(Panel.ToSharedRef());
        Window->SetOnWindowClosed(FOnWindowClosed::CreateLambda([Flag = WindowClosed, WeakPanel = TWeakPtr<SWidget>(Panel), Outer = bClaudeOuter](const TSharedRef<SWindow>&)
        {
            Flag->store(true);
            if (const auto Pinned = WeakPanel.Pin()) { if (Outer) ShutdownNativeClientConnectionsForTest(Pinned.ToSharedRef()); else ShutdownNativeClientConnectSettings(Pinned.ToSharedRef()); }
        }));
        FSlateApplication::Get().AddWindow(Window.ToSharedRef());
        Deadline = FPlatformTime::Seconds() + 70.0;
        return true;
    }
    bool SnapshotFile(const FString& Relative, FString& Hash)
    {
        const FString Path = Root / Relative; Hash = TEXT("missing");
        if (!NoReparse(Path) || IFileManager::Get().DirectoryExists(*Path)) return false;
        if (!IFileManager::Get().FileExists(*Path)) return true;
        TArray<uint8> Bytes;
        if (!Read(Path, 256 * 1024, Bytes)) return false;
        Hash = Sha(Bytes); return true;
    }
    bool PrepareClaudePreservation(const TSharedPtr<FJsonObject>& Marker)
    {
        if (!Require(!IFileManager::Get().FileExists(*(Root / TEXT(".mcp.json")))
            && !IFileManager::Get().DirectoryExists(*(Root / TEXT(".claude")))
            && !IFileManager::Get().DirectoryExists(*(Root / TEXT("Saved/NeoStackAI/ClientConnections/claude-code")))
            && !IFileManager::Get().FileExists(*(Root / TEXT(".neostack/skills-journal.json")))
            && !IFileManager::Get().FileExists(*(Root / ReportRelative())),
            TEXT("Claude installation starts fresh; prior client setups remain in place"))) return false;
        const TSharedPtr<FJsonObject>* Pins = nullptr;
        if (!Require(Marker->TryGetObjectField(TEXT("preserved"), Pins) && Pins && *Pins,
            TEXT("Owned marker supplies before-state preservation pins"))) return false;
        for (const TCHAR* Relative : {TEXT(".codex/config.toml"), TEXT(".agents/mcp_config.json"),
            TEXT(".agents/skills/neostack-hello/SKILL.md"), TEXT(".agents/plugins/neostack/plugin.json"), TEXT(".agents/plugins/neostack/mcp_config.json"),
            TEXT("Saved/NeoStackAI/ClientConnections/codex/receipt.json"), TEXT("Saved/NeoStackAI/ClientConnections/antigravity/receipt.json"),
            TEXT("Saved/NeoStackAI/ClientConnections/antigravity-app/receipt.json")})
        {
            FString Hash, Expected;
            if (!Require(SnapshotFile(Relative, Hash) && (*Pins)->TryGetStringField(Relative, Expected) && Hash == Expected,
                TEXT("Existing Codex/shared configuration exactly matches its preservation pin"))) return false;
            Preserved.Add(Relative, Hash);
        }
        FString ManifestHash, ExpectedManifest;
        SharedSkillsBefore = NeoStackSkillStore::Inspect(Root);
        if (!Require(SnapshotFile(TEXT(".neostack/skills-manifest.json"), ManifestHash)
            && Marker->TryGetStringField(TEXT("skillsManifestSha256"), ExpectedManifest) && ManifestHash == ExpectedManifest
            && SharedSkillsBefore.bValid && !SharedSkillsBefore.bLegacy && SharedSkillsBefore.Files.Num() <= 64 && SharedSkillsBefore.Packages.Num() <= 32,
            TEXT("Existing shared skill ownership is readable, bounded and pinned"))) return false;
        for (const auto& Package : SharedSkillsBefore.Packages)
            if (!Require(Package.Target != TEXT("claude"), TEXT("Fresh Claude enrollment does not replace an old Claude package"))) return false;
        for (const auto& File : SharedSkillsBefore.Files)
        {
            const FString Absolute = NeoStackSkillStore::TargetPath(Root, File.Target, File.Name, File.Relative);
            FString Relative = Absolute;
            if (!Require(FPaths::MakePathRelativeTo(Relative, *(Root + TEXT("/"))) && !Relative.StartsWith(TEXT("..")), TEXT("Preserved skill remains under owned project"))) return false;
            FString Hash;
            if (!Require(SnapshotFile(Relative, Hash), TEXT("Snapshot existing shared skill bytes"))) return false;
            Preserved.Add(Relative, Hash);
        }
        return true;
    }
    bool VerifyClaude()
    {
        TArray<uint8> Bytes, Config, ReceiptBytes, Installed, SkillBytes;
        if (!Require(Read(Root / MarkerName(), 8192, Bytes) && Sha(Bytes) == MarkerHash && ValidateRuntime(),
            TEXT("Owned marker and exact running editor identity stayed unchanged"))) return false;
        for (const auto& Pair : Preserved)
        {
            FString Current;
            if (!Require(SnapshotFile(Pair.Key, Current) && Current == Pair.Value, TEXT("Prior Codex/shared config and skill bytes were preserved"))) return false;
        }
        const FString ReceiptPath = Root / TEXT("Saved/NeoStackAI/ClientConnections/claude-code/receipt.json");
        const FString ExpectedCache = FullDirectory(FString(FPlatformProcess::UserSettingsDir()) / TEXT("NeoStack/Connect"));
        const FString ExpectedExecutable = ExpectedCache / BinaryHash / TEXT("neostack-bridge.exe");
        TSharedPtr<FJsonObject> Receipt;
        FString Project, Route, Cache, Executable, Hash, EntryHash, RecordedVersion, Commit;
        double Size = 0; bool Active = false;
        if (!Require(NoReparse(ReceiptPath) && Read(ReceiptPath, 8192, ReceiptBytes) && Object(ReceiptBytes, Receipt)
            && Receipt->TryGetStringField(TEXT("route"), Route) && Route == TEXT("claude-code-project")
            && Receipt->TryGetStringField(TEXT("project"), Project) && SamePath(Project, Root)
            && Receipt->TryGetBoolField(TEXT("active"), Active) && Active
            && Receipt->TryGetStringField(TEXT("artifactRoot"), Cache) && SamePath(Cache, ExpectedCache)
            && Receipt->TryGetStringField(TEXT("executable"), Executable) && SamePath(Executable, ExpectedExecutable)
            && Receipt->TryGetStringField(TEXT("artifactSha256"), Hash) && Hash == BinaryHash
            && Receipt->TryGetStringField(TEXT("entrySha256"), EntryHash)
            && Receipt->TryGetStringField(TEXT("version"), RecordedVersion) && RecordedVersion == Version
            && Receipt->TryGetStringField(TEXT("sourceCommit"), Commit) && Commit == SourceCommit
            && Receipt->TryGetNumberField(TEXT("sizeBytes"), Size)
            && Read(Executable, 64 * 1024 * 1024, Installed) && Installed.Num() == Size && Sha(Installed) == BinaryHash,
            TEXT("Actual outer-route receipt uses its normal immutable cache and exact project"))) return false;
        // Mirror the shipped entry's exact condensed bytes; no file is written here.
        auto Entry = MakeShared<FJsonObject>(); Entry->SetStringField(TEXT("type"), TEXT("stdio"));
        Entry->SetStringField(TEXT("command"), ExpectedExecutable);
        Entry->SetArrayField(TEXT("args"), {MakeShared<FJsonValueString>(TEXT("--project-dir")), MakeShared<FJsonValueString>(Root)});
        FString EntryText; FJsonSerializer::Serialize(Entry, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&EntryText));
        const FString ExpectedText = TEXT("{\"mcpServers\":{\"neostack\":") + EntryText + TEXT("}}");
        FTCHARToUTF8 Encoded(*ExpectedText, ExpectedText.Len()), EncodedEntry(*EntryText, EntryText.Len());
        TArray<uint8> Expected, EntryBytes; Expected.Append(reinterpret_cast<const uint8*>(Encoded.Get()), Encoded.Length());
        EntryBytes.Append(reinterpret_cast<const uint8*>(EncodedEntry.Get()), EncodedEntry.Length());
        if (!Require(Read(Root / TEXT(".mcp.json"), 256 * 1024, Config) && Config == Expected && Sha(EntryBytes) == EntryHash
            && Read(Root / TEXT(".claude/skills/neostack-hello/SKILL.md"), 64 * 1024, SkillBytes) && Sha(SkillBytes) == SkillHash,
            TEXT("Production Connect wrote exact Claude MCP bytes and canonical skill"))) return false;
        const auto Skills = NeoStackSkillStore::Inspect(Root);
        if (!Require(Skills.bValid && !Skills.bLegacy && Skills.Packages.Num() == SharedSkillsBefore.Packages.Num() + 1
            && Skills.Files.Num() == SharedSkillsBefore.Files.Num() + 1, TEXT("Only one Claude skill enrollment was added"))) return false;
        for (const auto& Before : SharedSkillsBefore.Packages)
            if (!Require(Skills.Packages.ContainsByPredicate([&](const NeoStackSkillStore::FPackage& After) {
                return After.Target == Before.Target && After.Name == Before.Name && After.SourceId == Before.SourceId
                    && After.SourceVersion == Before.SourceVersion && After.Files == Before.Files;
            }), TEXT("Every previous skill package record stayed unchanged"))) return false;
        for (const auto& Before : SharedSkillsBefore.Files)
            if (!Require(Skills.Files.ContainsByPredicate([&](const NeoStackSkillStore::FFile& After) {
                return After.Target == Before.Target && After.Name == Before.Name && After.Relative == Before.Relative && After.Written == Before.Written
                    && After.Upstream == Before.Upstream && After.Conflict == Before.Conflict && After.bKept == Before.bKept;
            }), TEXT("Every previous skill file ownership record stayed unchanged"))) return false;
        if (!Require(Skills.Packages.ContainsByPredicate([](const NeoStackSkillStore::FPackage& Package) {
                return Package.Target == TEXT("claude") && Package.Name == TEXT("neostack-hello") && Package.SourceId == TEXT("neostack.core") && Package.Files == TArray<FString>{TEXT("SKILL.md")};
            }) && Skills.Files.ContainsByPredicate([&](const NeoStackSkillStore::FFile& File) {
                return File.Target == TEXT("claude") && File.Name == TEXT("neostack-hello") && File.Relative == TEXT("SKILL.md")
                    && File.Written == SkillHash && File.Upstream == SkillHash && !File.bKept && File.Conflict.IsEmpty();
            }) && !IFileManager::Get().FileExists(*(Root / TEXT(".neostack/skills-journal.json")))
            && !IFileManager::Get().FileExists(*(FPaths::GetPath(ReceiptPath) / TEXT("journal.json"))), TEXT("Exact Claude ownership and both transactions completed"))) return false;
        if (!Require(Read(SourceBinary, 64 * 1024 * 1024, Bytes) && Sha(Bytes) == BinaryHash, TEXT("Bundled bridge bytes stayed unchanged"))) return false;
        auto Report = MakeShared<FJsonObject>();
        Report->SetStringField(TEXT("kind"), TEXT("native-claude-outer-installation-acceptance"));
        Report->SetStringField(TEXT("scope"), TEXT("production-outer-route-normal-cache-worker"));
        Report->SetStringField(TEXT("project"), Root); Report->SetStringField(TEXT("runtimeInstanceId"), RuntimeInstance);
        Report->SetNumberField(TEXT("editorPid"), FPlatformProcess::GetCurrentProcessId()); Report->SetStringField(TEXT("adapter"), GRHIAdapterName);
        Report->SetStringField(TEXT("dllSha256"), DllHash); Report->SetStringField(TEXT("markerSha256"), MarkerHash);
        Report->SetStringField(TEXT("bridgeSha256"), BinaryHash); Report->SetStringField(TEXT("catalogSha256"), CatalogHash);
        Report->SetStringField(TEXT("skillSha256"), SkillHash); Report->SetStringField(TEXT("configSha256"), Sha(Config));
        Report->SetStringField(TEXT("receiptSha256"), Sha(ReceiptBytes)); Report->SetStringField(TEXT("artifactRoot"), ExpectedCache);
        Report->SetStringField(TEXT("executable"), ExpectedExecutable); Report->SetStringField(TEXT("sourceCommit"), SourceCommit); Report->SetStringField(TEXT("version"), Version);
        Report->SetBoolField(TEXT("productionButtonActivated"), Pressed); Report->SetBoolField(TEXT("productionOuterRouteUsed"), true);
        Report->SetBoolField(TEXT("runtimeIdentityVerified"), true); Report->SetBoolField(TEXT("normalClientStarted"), false);
        Report->SetBoolField(TEXT("priorClientConfigurationPreserved"), true); Report->SetBoolField(TEXT("installationVerified"), true);
        Report->SetBoolField(TEXT("clientTrustVerified"), false); Report->SetBoolField(TEXT("clientToolUseVerified"), false);
        FString Text; FJsonSerializer::Serialize(Report, TJsonWriterFactory<>::Create(&Text));
        const FString Path = Root / ReportRelative();
        if (!Require(NoReparse(Path) && IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true)
            && FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM), TEXT("Write installation-only owned receipt"))) return false;
        Test.AddInfo(TEXT("Production outer Claude Code Connect installation verified; normal client consent and tool use remain separate."));
        return true;
    }

    bool ValidateRuntime()
    {
        TArray<uint8> RuntimeBytes; TSharedPtr<FJsonObject> Runtime;
        FString Project, Uproject, Instance, Heartbeat; double Schema = 0, Pid = 0; bool Running = false;
        FDateTime Time; const TArray<TSharedPtr<FJsonValue>>* Servers = nullptr;
        const bool Valid = NoReparse(Root / TEXT("Saved/NeoStackAI/runtime.json"))
            && Read(Root / TEXT("Saved/NeoStackAI/runtime.json"), 64 * 1024, RuntimeBytes) && Object(RuntimeBytes, Runtime)
            && Runtime->HasTypedField<EJson::Number>(TEXT("schemaVersion")) && Runtime->TryGetNumberField(TEXT("schemaVersion"), Schema) && Schema == 2
            && Runtime->HasTypedField<EJson::Number>(TEXT("editorPid")) && Runtime->TryGetNumberField(TEXT("editorPid"), Pid) && Pid == FPlatformProcess::GetCurrentProcessId()
            && Runtime->TryGetStringField(TEXT("projectPath"), Project) && SamePath(Project, Root)
            && Runtime->TryGetStringField(TEXT("uprojectPath"), Uproject) && SamePath(Uproject, Root / ProjectFile)
            && Runtime->TryGetStringField(TEXT("instanceId"), Instance) && !Instance.IsEmpty() && Instance.Len() <= 128
            && (RuntimeInstance.IsEmpty() || Instance.Equals(RuntimeInstance, ESearchCase::CaseSensitive))
            && Runtime->TryGetBoolField(TEXT("mcpRunning"), Running) && Running
            && Runtime->TryGetStringField(TEXT("lastHeartbeatAt"), Heartbeat) && FDateTime::ParseIso8601(*Heartbeat, Time)
            && (FDateTime::UtcNow() - Time).GetTotalSeconds() >= -5 && (FDateTime::UtcNow() - Time).GetTotalSeconds() < 120
            && Runtime->TryGetArrayField(TEXT("mcpServers"), Servers) && Servers && Servers->Num() == 1;
        if (!Require(Valid, TEXT("Live runtime belongs to this exact project, editor PID and instance"))) return false;
        const TSharedPtr<FJsonObject>* Server = nullptr; FString Name, Type, Url;
        if (!Require((*Servers)[0]->TryGetObject(Server) && Server && *Server
            && (*Server)->TryGetStringField(TEXT("name"), Name) && Name == TEXT("unreal-editor")
            && (*Server)->TryGetStringField(TEXT("type"), Type) && Type == TEXT("http")
            && (*Server)->TryGetStringField(TEXT("url"), Url) && FMCPServer::Get().IsRunning()
            && Url == FString::Printf(TEXT("http://127.0.0.1:%d/mcp"), FMCPServer::Get().GetPort()),
            TEXT("Runtime advertises this editor's loopback MCP route; no request is sent"))) return false;
        RuntimeInstance = Instance; return true;
    }
    bool Verify()
    {
        if (bClaudeOuter) return VerifyClaude();
        TArray<uint8> Bytes, Config, ReceiptBytes, Installed, SkillBytes;
        if (!Require(Read(Root / MarkerName(), 8192, Bytes) && Sha(Bytes) == MarkerHash,
            TEXT("Owned-project marker stayed unchanged"))) return false;
        const FString ReceiptPath = Root / TEXT("Saved/NeoStackAI/ClientConnections/codex/receipt.json");
        TSharedPtr<FJsonObject> Receipt;
        FString Project, Route, Cache, Executable, Hash, EntryHash, RecordedVersion, Commit;
        double Size = 0; bool Active = false;
        const FString ExpectedCache = Root / TEXT("Saved/AcceptanceConnectorCache");
        const FString ExpectedExecutable = ExpectedCache / BinaryHash / TEXT("neostack-bridge.exe");
        if (!Require(NoReparse(ReceiptPath) && Read(ReceiptPath, 8192, ReceiptBytes) && Object(ReceiptBytes, Receipt)
            && Receipt->TryGetStringField(TEXT("route"), Route) && Route == TEXT("codex-project")
            && Receipt->TryGetStringField(TEXT("project"), Project) && SamePath(Project, Root)
            && Receipt->TryGetBoolField(TEXT("active"), Active) && Active
            && Receipt->TryGetStringField(TEXT("artifactRoot"), Cache) && SamePath(Cache, ExpectedCache)
            && Receipt->TryGetStringField(TEXT("executable"), Executable) && SamePath(Executable, ExpectedExecutable)
            && Receipt->TryGetStringField(TEXT("artifactSha256"), Hash) && Hash == BinaryHash
            && Receipt->TryGetStringField(TEXT("entrySha256"), EntryHash)
            && Receipt->TryGetStringField(TEXT("version"), RecordedVersion) && RecordedVersion == Version
            && Receipt->TryGetStringField(TEXT("sourceCommit"), Commit) && Commit == SourceCommit
            && Receipt->TryGetNumberField(TEXT("sizeBytes"), Size)
            && NoReparse(Executable) && Read(Executable, 64 * 1024 * 1024, Installed)
            && Installed.Num() == Size && Sha(Installed) == BinaryHash,
            TEXT("Real Codex ownership receipt binds the installed cache bytes and intended project"))) return false;
        TArray<uint8> Entry = NeoStackCodexProjectMcpConfig::EntryBytes(ExpectedExecutable, Root);
        TArray<uint8> Expected = Baseline;
        if (!Expected.IsEmpty() && Expected.Last() != '\n') Expected.Add('\n');
        Expected.Append(Entry);
        if (!Require(NoReparse(Root / TEXT(".codex/config.toml")) && Read(Root / TEXT(".codex/config.toml"), 256 * 1024, Config)
            && Config == Expected && Sha(Entry) == EntryHash
            && NoReparse(Root / TEXT(".agents/skills/neostack-hello/SKILL.md"))
            && Read(Root / TEXT(".agents/skills/neostack-hello/SKILL.md"), 64 * 1024, SkillBytes) && Sha(SkillBytes) == SkillHash,
            TEXT("Normal project config preserves baseline and installs the exact canonical skill"))) return false;
        const auto Skills = NeoStackSkillStore::Inspect(Root);
        if (!Require(Skills.bValid && !Skills.bLegacy && Skills.Packages.Num() == 1 && Skills.Files.Num() == 1
            && Skills.Packages[0].Target == TEXT("agents") && Skills.Packages[0].Name == TEXT("neostack-hello")
            && Skills.Packages[0].SourceId == TEXT("neostack.core")
            && Skills.Files[0].Written == SkillHash && Skills.Files[0].Upstream == SkillHash
            && Skills.Files[0].Conflict.IsEmpty() && !Skills.Files[0].bKept
            && !IFileManager::Get().FileExists(*(Root / TEXT(".mcp.json")))
            && !IFileManager::Get().DirectoryExists(*(Root / TEXT(".claude")))
            && !IFileManager::Get().FileExists(*(Root / TEXT(".neostack/skills-journal.json")))
            && !IFileManager::Get().FileExists(*(FPaths::GetPath(ReceiptPath) / TEXT("journal.json"))),
            TEXT("Only the selected skill is enrolled and both transactions are complete"))) return false;
        if (!Require(Read(SourceBinary, 64 * 1024 * 1024, Bytes) && Sha(Bytes) == BinaryHash,
            TEXT("Bundled bridge bytes stayed unchanged"))) return false;
        if (!ValidateRuntime()) return false;
        auto Report = MakeShared<FJsonObject>();
        Report->SetStringField(TEXT("kind"), TEXT("native-codex-installation-acceptance"));
        Report->SetStringField(TEXT("scope"), TEXT("production-connect-subpanel-owned-cache"));
        Report->SetStringField(TEXT("runtimeInstanceId"), RuntimeInstance);
        Report->SetNumberField(TEXT("editorPid"), FPlatformProcess::GetCurrentProcessId());
        Report->SetStringField(TEXT("dllSha256"), DllHash); Report->SetStringField(TEXT("markerSha256"), MarkerHash);
        Report->SetBoolField(TEXT("runtimeIdentityVerified"), true); Report->SetBoolField(TEXT("outerAppDiscoveryVerified"), false);
        Report->SetStringField(TEXT("project"), Root); Report->SetStringField(TEXT("executable"), Executable);
        Report->SetStringField(TEXT("bridgeSha256"), BinaryHash); Report->SetStringField(TEXT("catalogSha256"), CatalogHash);
        Report->SetStringField(TEXT("skillSha256"), SkillHash); Report->SetStringField(TEXT("configSha256"), Sha(Config));
        Report->SetStringField(TEXT("receiptSha256"), Sha(ReceiptBytes)); Report->SetStringField(TEXT("sourceCommit"), SourceCommit);
        Report->SetStringField(TEXT("version"), Version); Report->SetBoolField(TEXT("productionButtonActivated"), Pressed);
        Report->SetBoolField(TEXT("installationVerified"), true); Report->SetBoolField(TEXT("clientTrustVerified"), false);
        Report->SetBoolField(TEXT("clientToolUseVerified"), false);
        FString Text; FJsonSerializer::Serialize(Report, TJsonWriterFactory<>::Create(&Text));
        const FString ReportPath = Root / ReportRelative();
        if (!Require(NoReparse(ReportPath) && IFileManager::Get().MakeDirectory(*FPaths::GetPath(ReportPath), true)
            && NoReparse(ReportPath) && FFileHelper::SaveStringToFile(Text, *ReportPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM),
            TEXT("Installation-only evidence is written inside the owned project"))) return false;
        Test.AddInfo(TEXT("Native Codex installation verified. Client trust, loading and tool use were not attempted."));
        return true;
    }
    void BeginCleanup(const FString& Reason)
    {
        Test.AddInfo(FString::Printf(TEXT("Closing owned Connect diagnostic after %s."), *Reason));
        bCleaning = true; Deadline = FPlatformTime::Seconds() + 15.0;
        if (Panel)
        {
            if (auto Cancel = Find(Panel.ToSharedRef(), TEXT("NativeConnect.Cancel")); Cancel && Cancel->IsEnabled()) Press(Cancel.ToSharedRef());
        }
        Close(); // Cancels the owned scope; completed commits remain inspectable.
    }
    bool Update() override
    {
        using namespace NeoStackNativeChat;
        if (bCleaning)
        {
            if (GetClientSetupJobs().GetOutstandingJobs() == 0)
            {
                Test.AddInfo(bVerified ? TEXT("Owned settings closed; setup workers drained.") : TEXT("Owned settings cancelled and closed; workers drained. Partial fixture files were retained for inspection."));
                return true;
            }
            if (FPlatformTime::Seconds() < Deadline) return false;
            Test.AddError(TEXT("Setup cancellation did not drain within 15 seconds; no cleanup or completed-installation claim is safe.")); return true;
        }
        if (!Panel) return true;
        if (WindowClosed->load())
        { Test.AddError(TEXT("Owned acceptance window was closed; installation acceptance cancelled.")); BeginCleanup(TEXT("window closed")); return false; }
        if (FPlatformTime::Seconds() >= Deadline)
        { Test.AddError(TEXT("Native Connect diagnostic timed out; retained project evidence requires inspection.")); BeginCleanup(TEXT("deadline")); return false; }
        const auto Connect = Find(Panel.ToSharedRef(), TEXT("NativeConnect.Connect"));
        const auto Cancel = Find(Panel.ToSharedRef(), TEXT("NativeConnect.Cancel"));
        if (!Connect || !Cancel)
        { Test.AddError(TEXT("Production selected-client Connect controls are absent.")); BeginCleanup(TEXT("missing controls")); return false; }
        if (!Pressed)
        {
            if (!Connect->IsEnabled() || Connect->GetCachedGeometry().GetLocalSize().X <= 0) return false;
            if (bClaudeOuter)
            {
                if (!bScrollRequested) { OuterScroll->ScrollDescendantIntoView(Connect, false); bScrollRequested = true; return false; }
                const auto& Bounds = OuterScroll->GetCachedGeometry();
                const auto& ButtonGeometry = Connect->GetCachedGeometry();
                const FVector2D Start = Bounds.AbsoluteToLocal(ButtonGeometry.GetAbsolutePosition());
                const FVector2D End = Bounds.AbsoluteToLocal(ButtonGeometry.GetAbsolutePosition() + ButtonGeometry.GetAbsoluteSize());
                if (Start.Y < 0 || End.Y > Bounds.GetLocalSize().Y + 1) return false;
                const auto Title = Find(Panel.ToSharedRef(), TEXT("NativeConnect.Title"));
                if (!Require(Title && StaticCastSharedPtr<STextBlock>(Title)->GetText().ToString().Contains(TEXT("Claude Code")),
                    TEXT("Actual outer selection produced the Claude Code child route"))) { BeginCleanup(TEXT("wrong route")); return false; }
            }
            Pressed = Press(Connect.ToSharedRef());
            if (!Pressed) { Test.AddError(TEXT("Real Connect button keyboard activation failed.")); BeginCleanup(TEXT("activation")); return false; }
            Deadline = FPlatformTime::Seconds() + 70.0;
            return false;
        }
        if (Cancel->GetVisibility() != EVisibility::Hidden) return false;
        bVerified = Verify(); BeginCleanup(bVerified ? TEXT("verified") : TEXT("readback")); return false;
    }
};
} // namespace CodexConnectAcceptancePrivate

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCodexConnectAcceptance, "NeoStack.Diagnostics.CodexConnect.NativeInstallation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeCodexConnectAcceptance::RunTest(const FString&)
{
    using namespace CodexConnectAcceptancePrivate;
    if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
    auto Command = MakeShared<FAcceptance>(*this);
    if (!Command->Preflight()) return false;
    FAutomationTestFramework::Get().EnqueueLatentCommand(Command);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeClaudeConnectAcceptance, "NeoStack.Diagnostics.ClaudeConnect.NativeOuterInstallation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeClaudeConnectAcceptance::RunTest(const FString&)
{
    using namespace CodexConnectAcceptancePrivate;
    if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
    auto Command = MakeShared<FAcceptance>(*this, true);
    if (!Command->Preflight()) return false;
    FAutomationTestFramework::Get().EnqueueLatentCommand(Command);
    return true;
}
#endif
