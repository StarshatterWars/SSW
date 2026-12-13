// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Skills/NeoStackSkillInstaller.h"
#include "Skills/SkillInstallStore.h"
#include "Skills/NeoStackSkillRegistry.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace NeoStackSkillInstallerPrivate
{
FString Project() { FString P = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()); FPaths::NormalizeDirectoryName(P); return P; }
bool NeverCancel() { return false; }
const TArray<FString>& Targets() { static const TArray<FString> Values{TEXT("claude"), TEXT("agents")}; return Values; }
} // namespace NeoStackSkillInstallerPrivate
FString FNeoStackSkillInstaller::GetManifestPath() { return NeoStackSkillStore::ManifestPath(NeoStackSkillInstallerPrivate::Project()); }
FNeoStackSkillSyncReport FNeoStackSkillInstaller::SyncProject()
{ return NeoStackSkillStore::SyncEnrolled(NeoStackSkillInstallerPrivate::Project(), FNeoStackSkillRegistry::Get().GetAll(), NeoStackSkillInstallerPrivate::NeverCancel); }
FNeoStackSkillSyncReport FNeoStackSkillInstaller::SyncSelected(const FString& ProjectDirectory, ENeoStackSkillTarget Target,
    const TArray<FNeoStackSkillPackage>& Packages, TFunctionRef<bool()> IsCancelled)
{ return NeoStackSkillStore::Sync(ProjectDirectory, Target, Packages, IsCancelled); }
FNeoStackSkillSyncReport FNeoStackSkillInstaller::ResolveSelected(const FString& ProjectDirectory, ENeoStackSkillTarget Target,
    const FString& SkillName, const FString& Mode, TFunctionRef<bool()> IsCancelled)
{ return NeoStackSkillStore::Resolve(ProjectDirectory, Target, SkillName, Mode, IsCancelled); }
FNeoStackSkillSyncReport FNeoStackSkillInstaller::RemoveSelected(const FString& ProjectDirectory, ENeoStackSkillTarget Target,
    const TArray<FString>& SkillNames, TFunctionRef<bool()> IsCancelled)
{ return NeoStackSkillStore::Remove(ProjectDirectory, Target, SkillNames, IsCancelled); }

TArray<FNeoStackSkillStatus> FNeoStackSkillInstaller::GetStatus()
{
    using namespace NeoStackSkillInstallerPrivate;
    const FString Root = Project();
    const auto State = NeoStackSkillStore::Inspect(Root);
    auto Sources = FNeoStackSkillRegistry::Get().GetAll();
    // Uninstalling a source must not hide the files and conflicts it left behind.
    if (State.bValid) for (const auto& Package : State.Packages)
    {
        if (Sources.ContainsByPredicate([&](const FNeoStackSkill& Source) { return Source.Name == Package.Name; })) continue;
        FNeoStackSkill Missing;
        Missing.Name = Package.Name; Missing.SourceId = Package.SourceId;
        Missing.SourceDisplayName = Package.SourceId; Missing.SourceVersion = Package.SourceVersion;
        Missing.Description = TEXT("Installed skill whose source is unavailable.");
        Sources.Add(MoveTemp(Missing));
    }
    TArray<FNeoStackSkillStatus> Result;
    for (const auto& Source : Sources)
    {
        FNeoStackSkillStatus Row;
        Row.Name = Source.Name; Row.SourceId = Source.SourceId; Row.SourceDisplayName = Source.SourceDisplayName;
        Row.SourceVersion = Source.SourceVersion; Row.Description = Source.Description; Row.Tags = Source.Tags;
        for (const auto& Target : Targets())
        {
            const FString Path = NeoStackSkillStore::TargetPath(Root, Target, Source.Name, TEXT("SKILL.md"));
            bool Readable = false, Exists = false;
            const FString Sha = NeoStackSkillStore::FileDigest(Path, Readable, Exists);
            if (Exists) Row.InstalledPaths.Add(Path);
            const auto* Owned = State.Files.FindByPredicate([&](const NeoStackSkillStore::FFile& F) { return F.Target == Target && F.Name == Source.Name && F.Relative == TEXT("SKILL.md"); });
            if (!Readable || (Exists && (!Owned || Owned->bKept || Sha != Owned->Written))) Row.bUserEdited = true;
        }
        for (const auto& File : State.Files)
        {
            if (File.Name != Source.Name) continue;
            bool Readable = false, Exists = false;
            const FString Sha = NeoStackSkillStore::FileDigest(NeoStackSkillStore::TargetPath(Root, File.Target, File.Name, File.Relative), Readable, Exists);
            Row.bUserEdited |= !Readable || File.bKept || Sha != File.Written;
            if (!File.Conflict.IsEmpty())
            {
                Row.bConflictPending = true;
                if (Row.ConflictNewPath.IsEmpty() || File.Relative == TEXT("SKILL.md")) Row.ConflictNewPath = NeoStackSkillStore::ConflictPath(Root, File.Conflict);
            }
        }
        Result.Add(MoveTemp(Row));
    }
    return Result;
}

TArray<FNeoStackProjectSkillStatus> FNeoStackSkillInstaller::GetProjectSkills()
{
    using namespace NeoStackSkillInstallerPrivate;
    const FString Root = Project(); const auto State = NeoStackSkillStore::Inspect(Root);
    TMap<FString, FNeoStackProjectSkillStatus> Seen;
    for (const FString Target : {FString(TEXT("agents")), FString(TEXT("claude"))})
    {
        const FString Directory = Root / (Target == TEXT("agents") ? TEXT(".agents/skills") : TEXT(".claude/skills"));
        int32 Visited = 0;
        FPlatformFileManager::Get().GetPlatformFile().IterateDirectory(*Directory, [&](const TCHAR* Filename, bool IsDirectory)
        {
            if (++Visited > 256) return false;
            if (!IsDirectory) return true;
            const FString Name = FPaths::GetCleanFilename(Filename);
            if (!NeoStackSkillStore::ValidName(Name)) return true;
            if (State.Packages.ContainsByPredicate([&](const NeoStackSkillStore::FPackage& P) { return P.Target == Target && P.Name == Name; })) return true;
            const FString Path = NeoStackSkillStore::TargetPath(Root, Target, Name, TEXT("SKILL.md"));
            FString Body;
            if (!NeoStackSkillStore::ReadBody(Path, Body)) return true;
            FNeoStackSkill Parsed;
            const bool Valid = ParseSkillMdText(Body, Path, Parsed);
            auto& Row = Seen.FindOrAdd(Name); Row.FolderName = Name; Row.Name = Valid ? Parsed.Name : Name;
            if (Row.Description.IsEmpty()) { Row.Description = Parsed.Description; Row.Tags = Parsed.Tags; }
            if (!Valid) Row.ParseError = TEXT("SKILL.md has invalid or missing frontmatter");
            Row.Paths.AddUnique(Path);
            return true;
        });
    }
    TArray<FNeoStackProjectSkillStatus> Result; Seen.GenerateValueArray(Result);
    Result.Sort([](const FNeoStackProjectSkillStatus& A, const FNeoStackProjectSkillStatus& B) { return A.Name < B.Name; });
    return Result;
}
FString FNeoStackSkillInstaller::ReadSkillBody(const FString& SkillName)
{
    using namespace NeoStackSkillInstallerPrivate;
    if (!NeoStackSkillStore::ValidName(SkillName)) return {};
    for (const auto& Target : Targets())
    {
        FString Body;
        if (NeoStackSkillStore::ReadBody(NeoStackSkillStore::TargetPath(Project(), Target, SkillName, TEXT("SKILL.md")), Body)) return Body;
    }
    FNeoStackSkill Source;
    if (FNeoStackSkillRegistry::Get().FindByName(SkillName, Source))
    {
        FString Body;
        if (NeoStackSkillStore::ReadBody(Source.SkillMdAbsPath, Body, true)) return Body;
    }
    return {};
}
FString FNeoStackSkillInstaller::ReadConflictBody(const FString& SkillName)
{
    using namespace NeoStackSkillInstallerPrivate;
    if (!NeoStackSkillStore::ValidName(SkillName)) return {};
    const auto State = NeoStackSkillStore::Inspect(Project());
    for (const auto& File : State.Files)
    {
        if (File.Name != SkillName || File.Conflict.IsEmpty()) continue;
        bool Readable = false, Exists = false;
        const FString Path = NeoStackSkillStore::ConflictPath(Project(), File.Conflict);
        if (NeoStackSkillStore::FileDigest(Path, Readable, Exists) != File.Conflict || !Readable || !Exists) continue;
        FString Body; if (NeoStackSkillStore::ReadBody(Path, Body)) return Body;
    }
    return {};
}
bool FNeoStackSkillInstaller::ResolveConflict(const FString& SkillName, const FString& Mode)
{
    using namespace NeoStackSkillInstallerPrivate;
    if (!NeoStackSkillStore::ValidName(SkillName) || (Mode != TEXT("take-new") && Mode != TEXT("keep-user"))) return false;
    bool Any = false;
    for (const auto Target : {ENeoStackSkillTarget::ClaudeCode, ENeoStackSkillTarget::SharedAgents})
    {
        const auto State = NeoStackSkillStore::Inspect(Project());
        if (!State.bValid) return false;
        if (!State.Files.ContainsByPredicate([&](const NeoStackSkillStore::FFile& F) { return F.Target == NeoStackSkillStore::TargetKey(Target) && F.Name == SkillName && !F.Conflict.IsEmpty(); })) continue;
        const auto Report = ResolveSelected(Project(), Target, SkillName, Mode, NeverCancel);
        if (!Report.Errors.IsEmpty() || Report.bRecoveryRequired || Report.bCancelled) return false;
        Any = true;
    }
    return Any;
}
