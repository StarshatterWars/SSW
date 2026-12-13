// Copyright 2026 Betide Studio. All Rights Reserved.
#include "MeshTerrainBuildBinding.h"
#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"
#include "EngineUtils.h"
#include "Engine/Level.h"
#include "FileHelpers.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "InteractiveToolManager.h"
#include "Internationalization/Regex.h"
#include "Serialization/Archive.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionCompiledSection.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace NSAIMeshTerrainBuild
{
namespace
{
// Independent of FLuaSessionData: disconnecting the request cannot orphan the
// process or cancel recovery. Only one world-changing job may run at a time.
struct FBuildJob
{
 FString Id, Map, MapFile, LogFile, Arguments, State = TEXT("queued"), Error, LogTail;
 FString Outcome = TEXT("failed");
 FProcHandle Process;
 TWeakObjectPtr<UWorld> ExpectedWorld;
 int32 StableTicks = 0, ExitCode = -1, LoadedCompiledSections = 0;
 int32 Built = 0, Reused = 0, Failed = 0, FailedRemovals = 0, FailedTerrains = 0;
 int64 LogOffset = 0;
 FString LogCarry;
 double StartedAt = FPlatformTime::Seconds(), FinishedAt = 0;
 bool bFinished = false, bCancelled = false, bUnloaded = false, bSummaryFound = false;
};
TSharedPtr<FBuildJob> Job;
FTSTicker::FDelegateHandle TickHandle;
FDelegateHandle LoadMapHandle;
UWorld* World() { return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr; }
bool IsIdle()
{
 if (!GEditor || !GUnrealEd || GEditor->PlayWorld || GUnrealEd->IsPlaySessionRequestQueued() || GUnrealEd->IsPlayingSessionInEditor()) return false;
 if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
  if (Context.WorldType == EWorldType::PIE || Context.WorldType == EWorldType::GamePreview) return false;
 return true;
}
FString DirtyReason()
{
 // GetDirtyPackages only enumerates packages permitted by the editor's save
 // filters. Include dirty nontransient packages even in read-only/temporary
 // roots: inability to save is not permission to discard work during unload.
 TArray<UPackage*> Packages;
 for (TObjectIterator<UPackage> It; It; ++It)
  if (IsValid(*It) && It->IsDirty() && !It->GetOuter() && *It != GetTransientPackage()
   && !It->HasAnyFlags(RF_Transient) && !It->HasAnyPackageFlags(PKG_CompiledIn | PKG_PlayInEditor)) Packages.Add(*It);
 if (Packages.IsEmpty()) return {};
 return FString::Printf(TEXT("Save dirty packages before building/reloading (%d dirty; first: %s). Nothing was discarded."), Packages.Num(), *GetPathNameSafe(Packages[0]));
}
bool HasActiveTool()
{
 // Includes child mode contexts and asset editors, not only the root context.
 for (TObjectIterator<UInteractiveToolManager> It; It; ++It)
  if (IsValid(*It) && (It->HasActiveTool(EToolSide::Left) || It->HasActiveTool(EToolSide::Right))) return true;
 return false;
}
bool ReadSummaryChunk(FBuildJob& J)
{
 TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*J.LogFile,FILEREAD_AllowWrite));
 if (!Reader) return true;
 const int64 Size=Reader->TotalSize();
 if (Size<J.LogOffset) { J.LogOffset=0; J.LogCarry.Reset(); J.bSummaryFound=false; }
 const int32 Count=static_cast<int32>(FMath::Min<int64>(Size-J.LogOffset,65536));
 if (Count<=0) return true;
 TArray<ANSICHAR> Bytes; Bytes.SetNumZeroed(Count+1);
 Reader->Seek(J.LogOffset); Reader->Serialize(Bytes.GetData(),Count); J.LogOffset+=Count;
 const FString Text=J.LogCarry+UTF8_TO_TCHAR(Bytes.GetData());
 const FRegexPattern Pattern(TEXT("Finished Build for World [^\\r\\n]* \\(Built ([0-9]+), Reused ([0-9]+), Failed ([0-9]+), Removed ([0-9]+), Could Not Remove ([0-9]+) Compiled Sections, ([0-9]+) Failed Mesh Partitions\\)"));
 FRegexMatcher Match(Pattern,Text);
 while (Match.FindNext())
 {
  J.bSummaryFound=true; J.Built=FCString::Atoi(*Match.GetCaptureGroup(1)); J.Reused=FCString::Atoi(*Match.GetCaptureGroup(2));
  J.Failed=FCString::Atoi(*Match.GetCaptureGroup(3)); J.FailedRemovals=FCString::Atoi(*Match.GetCaptureGroup(5)); J.FailedTerrains=FCString::Atoi(*Match.GetCaptureGroup(6));
 }
 J.LogCarry=Text.Right(2048); return J.LogOffset>=Size;
}
bool QuoteArgument(const FString& Input, FString& Output)
{
 if (Input.Contains(TEXT("\"")) || Input.Contains(TEXT("\r")) || Input.Contains(TEXT("\n"))) return false;
 Output = TEXT("\"") + Input + TEXT("\""); return true;
}
void ReadLog(FBuildJob& J)
{
 // Bounded tail; never send an entire commandlet log over the client transport.
 TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*J.LogFile, FILEREAD_AllowWrite));
 if (!Reader) return;
 const int64 Size = Reader->TotalSize();
 const int32 Count = static_cast<int32>(FMath::Min<int64>(Size, 8192));
 if (Count <= 0) return;
 TArray<ANSICHAR> Bytes; Bytes.SetNumZeroed(Count + 1);
 Reader->Seek(Size - Count); Reader->Serialize(Bytes.GetData(), Count);
 J.LogTail = UTF8_TO_TCHAR(Bytes.GetData());
}
void Finish(FBuildJob& J, const FString& State, const FString& Error = {})
{
 J.State = State; if (!Error.IsEmpty()) J.Error = Error; J.bFinished = true; J.FinishedAt = FPlatformTime::Seconds();
 FEditorFileUtils::GetOnLoadMapStartDelegate().Remove(LoadMapHandle); LoadMapHandle.Reset();
}
bool Tick(float)
{
 using namespace UE::MeshPartition;
 if (!Job || Job->bFinished) return false;
 const TSharedPtr<FBuildJob> LocalJob=Job;
 FBuildJob& J = *LocalJob;
 if (J.State == TEXT("queued"))
 {
  if (J.bCancelled) { Finish(J,TEXT("cancelled")); return false; }
  if (World() != J.ExpectedWorld.Get() || !IsIdle())
  { Finish(J,TEXT("failed"),TEXT("Editor world or play state changed before build; no map unloaded")); return false; }
  const FString Dirty = DirtyReason();
  if (!Dirty.IsEmpty()) { Finish(J,TEXT("failed"),Dirty); return false; }
  if (HasActiveTool()) { Finish(J,TEXT("failed"),TEXT("Accept or cancel active interactive tools before building; tools were not changed")); return false; }
  if (++J.StableTicks < 3) return true;
  // Core ticker runs outside the Lua/world tick. The source world has been
  // checked again immediately before destructive replacement; never auto-save.
  if (!UEditorLoadingAndSavingUtils::NewBlankMap(false))
  { Finish(J,TEXT("failed"),TEXT("Could not unload source map")); return false; }
  if (Job!=LocalJob) return false;
  J.bUnloaded = true; J.ExpectedWorld = World();
  uint32 ProcessId = 0;
  J.Process = FPlatformProcess::CreateProc(FPlatformProcess::ExecutablePath(), *J.Arguments,
   true, true, true, &ProcessId, 0, nullptr, nullptr);
  if (!J.Process.IsValid()) { J.Error = TEXT("Commandlet process could not start"); J.State = TEXT("recovering"); }
  else J.State = TEXT("running");
  return true;
 }
 if (J.State == TEXT("running"))
 {
  if (World()!=J.ExpectedWorld.Get() || !IsIdle())
  { J.bCancelled=true; J.Error=TEXT("Editor world/play state changed during build; child terminated to limit concurrent writes. Preserve current work and rebuild the source map."); }
  if (J.bCancelled && FPlatformProcess::IsProcRunning(J.Process)) FPlatformProcess::TerminateProc(J.Process, true);
  ReadSummaryChunk(J);
  if (FPlatformProcess::IsProcRunning(J.Process)) return true;
  const bool bHaveCode = FPlatformProcess::GetProcReturnCode(J.Process, &J.ExitCode);
  FPlatformProcess::CloseProc(J.Process); ReadLog(J);
  J.Outcome = J.bCancelled ? TEXT("cancelled_needs_rebuild") : (bHaveCode && J.ExitCode == 0 ? TEXT("succeeded") : TEXT("failed"));
  if (J.Outcome == TEXT("failed")) J.Error = FString::Printf(TEXT("Commandlet failed (exit %d); inspect log_tail/log_path"),J.ExitCode);
  J.State = TEXT("checking_output"); return true;
 }
 if (J.State == TEXT("checking_output"))
 {
  if (!ReadSummaryChunk(J)) return true;
  if (J.Outcome==TEXT("succeeded") && (!J.bSummaryFound || J.Built+J.Reused==0 || J.Failed>0 || J.FailedTerrains>0 || J.FailedRemovals>0))
  { J.Outcome=TEXT("failed"); J.Error=TEXT("Exit code was zero but complete nonempty compiled output was not confirmed by the engine build summary; inspect log_path"); }
  J.State=TEXT("recovering"); return true;
 }
 if (J.State == TEXT("recovering"))
 {
  const FString Dirty = DirtyReason();
  if (World() != J.ExpectedWorld.Get() || !IsIdle() || !Dirty.IsEmpty() || HasActiveTool())
  { Finish(J,TEXT("recovery_blocked"),TEXT("Editor was modified during build; source map was not reloaded. Save current work, then load ") + J.Map + TEXT(". ") + Dirty); return false; }
  // The commandlet writes external actor packages. Rescan before reloading,
  // including failure/cancel paths that may have produced partial results.
  IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
  Registry.ScanModifiedAssetFiles({J.MapFile});
  Registry.ScanPathsSynchronous(ULevel::GetExternalObjectsPaths(J.Map), true);
  if (!FEditorFileUtils::LoadMap(J.MapFile, false, false))
  { Finish(J,TEXT("recovery_failed"),TEXT("Could not reload source map: ") + J.Map); return false; }
  if (Job!=LocalJob) return false;
  J.ExpectedWorld = World(); J.StableTicks = 0; J.State = TEXT("settling"); return true;
 }
 if (J.State == TEXT("settling"))
 {
  if (World() != J.ExpectedWorld.Get() || !IsIdle())
  { Finish(J,TEXT("recovery_blocked"),TEXT("Editor changed while source world settled")); return false; }
  if (++J.StableTicks < 3) return true;
  for (TActorIterator<ACompiledSection> It(World()); It; ++It) ++J.LoadedCompiledSections;
  Finish(J,J.Outcome); return false;
 }
 return true;
}
sol::table Status(sol::state& L, const FBuildJob& J)
{
 sol::table R = L.create_table();
 auto Str=[](const FString& V){return std::string(TCHAR_TO_UTF8(*V));};
 R["id"]=Str(J.Id); R["state"]=Str(J.State); R["finished"]=J.bFinished;
 R["map"]=Str(J.Map); R["error"]=Str(J.Error); R["exit_code"]=J.ExitCode;
 R["current_map"]=Str(World() ? World()->GetOutermost()->GetName() : FString());
 R["log_path"]=Str(J.LogFile); R["log_tail"]=Str(J.LogTail);
 R["loaded_compiled_section_count"]=J.LoadedCompiledSections;
 R["built_section_count"]=J.Built; R["reused_section_count"]=J.Reused;
 R["build_summary_found"]=J.bSummaryFound;
 R["includes_unloaded"]=false; R["runtime_verified"]=false;
 R["elapsed_seconds"]=(J.bFinished ? J.FinishedAt : FPlatformTime::Seconds())-J.StartedAt;
 return R;
}
sol::object Fail(sol::state& L, FLuaSessionData& S, const FString& Error)
{ S.Log(TEXT("[FAIL] mesh_terrain_build -> ")+Error); return sol::make_object(L,sol::lua_nil); }
}
const TArray<FLuaFunctionDoc>& GetLuaDocs()
{
 static const TArray<FLuaFunctionDoc> Docs {
  {TEXT("mesh_terrain_build({mode?, max_tasks?})"),TEXT("Start managed compiled terrain build in saved World Partition map. mode incremental (default) or full; max_tasks 1..16 (default 4). Requires all nontransient packages clean, no active interactive tool and no PIE. Temporarily unloads map and reloads after process exits. Do not edit/load/play during build: changes trigger cancellation, but this is not a global editor write lock. Poll returned id. Completion requires nonempty engine build summary; does not certify runtime collision or cook."),TEXT("job table or nil")},
  {TEXT("mesh_terrain_build_status(id)"),TEXT("Get latest host-owned build status, bounded log tail and exit code. Job survives request disconnect; only most recent job retained. recovery_blocked means editor changed: save work and manually reopen returned map."),TEXT("job table or nil")},
  {TEXT("mesh_terrain_build_cancel(id)"),TEXT("Request cancellation of active build. Termination can leave partial compiled output; source map recovery is attempted. Poll until finished; cancelled_needs_rebuild requires another build."),TEXT("boolean")}
 }; return Docs;
}
void BindLua(sol::state& L, FLuaSessionData& S)
{
 using namespace UE::MeshPartition;
 L.set_function("mesh_terrain_build",[&L,&S](sol::optional<sol::table> Options)->sol::object {
  if (!IsInGameThread() || !IsIdle() || !World() || !World()->GetWorldPartition()) return Fail(L,S,TEXT("Requires idle World Partition editor world outside PIE"));
  if (Job && !Job->bFinished) return Fail(L,S,TEXT("Another terrain build is active"));
  if (HasActiveTool()) return Fail(L,S,TEXT("Accept or cancel active interactive tools before building; tools were not changed"));
  FString Mode=TEXT("incremental"); int32 Tasks=4;
  if (Options)
  {
   for (const auto& Pair:*Options)
   {
    if (!Pair.first.is<std::string>()) return Fail(L,S,TEXT("Options require named keys"));
    const std::string Key=Pair.first.as<std::string>();
    if (Key=="mode" && Pair.second.is<std::string>()) Mode=UTF8_TO_TCHAR(Pair.second.as<std::string>().c_str());
    else if (Key=="max_tasks" && Pair.second.is<double>())
    { const double V=Pair.second.as<double>(); if (!FMath::IsFinite(V) || V<1 || V>16 || V!=FMath::FloorToDouble(V)) return Fail(L,S,TEXT("max_tasks must be integer 1..16")); Tasks=static_cast<int32>(V); }
    else return Fail(L,S,TEXT("Unknown or invalid build option"));
   }
  }
  if (Mode!=TEXT("incremental") && Mode!=TEXT("full")) return Fail(L,S,TEXT("mode must be incremental or full"));
  const FString Dirty=DirtyReason(); if (!Dirty.IsEmpty()) return Fail(L,S,Dirty);
  const FString Map=World()->GetOutermost()->GetName(); FString MapFile;
  if (!FPackageName::DoesPackageExist(Map,&MapFile)) return Fail(L,S,TEXT("Save this map before building"));
  int32 Count=0;
  for (TActorIterator<AMeshPartition> It(World()); It; ++It)
  {
   const UMeshPartitionDefinition* D=It->GetMeshPartitionDefinition();
   if (!D || D->GetCompiledSectionBuildVariants().IsEmpty()) return Fail(L,S,TEXT("Every loaded terrain needs a definition with compiled build variants"));
   ++Count;
  }
  if (!Count) return Fail(L,S,TEXT("No loaded terrain; load the target terrain before building"));
  const FString Project=FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
  if (Project.IsEmpty() || !IFileManager::Get().FileExists(*Project)) return Fail(L,S,TEXT("Project file not found"));
  auto NewJob=MakeShared<FBuildJob>(); NewJob->Id=FGuid::NewGuid().ToString(EGuidFormats::Digits);
  NewJob->Map=Map; NewJob->MapFile=MapFile; NewJob->ExpectedWorld=World();
  NewJob->LogFile=FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/ (TEXT("NeoStackMeshTerrain-")+NewJob->Id+TEXT(".log")));
  FString QProject,QMap,QLog;
  if (!QuoteArgument(Project,QProject)||!QuoteArgument(Map,QMap)||!QuoteArgument(NewJob->LogFile,QLog)) return Fail(L,S,TEXT("Unsupported quote/newline in host path"));
  NewJob->Arguments=FString::Printf(TEXT("%s %s -run=WorldPartitionBuilderCommandlet -AllowCommandletRendering -Builder=WorldPartitionMeshPartitionBuilder -ReuseMode=%s -MaxTasksInFlight=%d -SCCProvider=None -unattended -abslog=%s"),*QProject,*QMap,Mode==TEXT("full")?TEXT("ForceRebuild"):TEXT("ByPackageHash"),Tasks,*QLog);
  Job=NewJob;
  LoadMapHandle=FEditorFileUtils::GetOnLoadMapStartDelegate().AddLambda([] {
   if (Job && !Job->bFinished && Job->State==TEXT("running"))
   {
    Job->bCancelled=true; Job->Error=TEXT("Map load requested during build; terminating commandlet. Compiled output needs rebuilding.");
    if (Job->Process.IsValid() && FPlatformProcess::IsProcRunning(Job->Process)) FPlatformProcess::TerminateProc(Job->Process,true);
   }
  });
  TickHandle=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick),0.1f);
  return sol::make_object(L,Status(L,*Job));
 });
 L.set_function("mesh_terrain_build_status",[&L,&S](const std::string& Id)->sol::object {
  if (!Job || Job->Id!=UTF8_TO_TCHAR(Id.c_str())) return Fail(L,S,TEXT("Unknown job id"));
  ReadLog(*Job); return sol::make_object(L,Status(L,*Job));
 });
 L.set_function("mesh_terrain_build_cancel",[](const std::string& Id)->bool {
  if (!Job || Job->bFinished || Job->Id!=UTF8_TO_TCHAR(Id.c_str()) || (Job->State!=TEXT("queued") && Job->State!=TEXT("running"))) return false;
  Job->bCancelled=true; return true;
 });
}
void Shutdown()
{
 FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
 FEditorFileUtils::GetOnLoadMapStartDelegate().Remove(LoadMapHandle); LoadMapHandle.Reset();
 if (Job && Job->Process.IsValid())
 { if (FPlatformProcess::IsProcRunning(Job->Process)) FPlatformProcess::TerminateProc(Job->Process,true); FPlatformProcess::CloseProc(Job->Process); }
 if (Job && !Job->bFinished && Job->bUnloaded)
  UE_LOG(LogTemp, Warning, TEXT("Mesh Terrain build interrupted by module shutdown. Reopen %s; compiled output may require rebuilding."), *Job->Map);
 Job.Reset();
}
}
#endif
