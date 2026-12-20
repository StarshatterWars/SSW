#include "PerformanceCapture.h"
#include "CoreMinimal.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/App.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "HAL/FileManager.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "FractalVerseGameMode.h"
#include "RenderTimer.h"
#include "DynamicRHI.h"
#include "RHIStats.h"
#include "RenderingThread.h"
#include "Game.h"
#include "Mission.h"
#include "Ship.h"
#include "Sim.h"
#include "SimRegion.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/UObjectGlobals.h"
#include <atomic>
namespace
{
std::atomic<bool> Enabled{false};
std::atomic<uint64> EconomyNs{0},EconomyCount{0},SimulationNs{0},SimulationCount{0},TextureBytes{0};
FDelegateHandle FrameHandle, PreGarbageCollectHandle, PostGarbageCollectHandle;
double Started=0,LastMemory=0,SSWCaptureDurationSeconds=60,Warmup=10;
double GarbageCollectStarted = 0.0;
double GarbageCollectCallbackMs = 0.0;
FString Scenario;
bool bEditorWorld=false;
bool bOrbitalFlightOnly=false;
bool bFractalFlightOnly=false;
TArray<TSharedPtr<FJsonValue>> Samples;
void WriteCapture()
{
    if(!Enabled.exchange(false))return;
    auto Root=MakeShared<FJsonObject>();Root->SetStringField(TEXT("scenarioLabel"),Scenario);
    Root->SetBoolField(TEXT("allowsEditorWorld"),bEditorWorld);
    Root->SetBoolField(TEXT("orbitalFlightOnly"),bOrbitalFlightOnly);
    Root->SetStringField(TEXT("cpu"),FPlatformMisc::GetCPUBrand());
    Root->SetStringField(TEXT("graphicsAdapter"),GRHIAdapterName);
    Root->SetStringField(TEXT("scope"),TEXT("Observed client frames; scenario label does not automate flight. GPU time may be unavailable. Texture allocation is not total VRAM use."));
    Root->SetNumberField(TEXT("economyWorkerTasks"),double(EconomyCount.load()));
    Root->SetNumberField(TEXT("economyWorkerMeanMs"),EconomyCount.load()?double(EconomyNs.load())/double(EconomyCount.load())/1.e6:0);
    Root->SetNumberField(TEXT("simulationWorkerTasks"),double(SimulationCount.load()));
    Root->SetNumberField(TEXT("simulationWorkerMeanMs"),SimulationCount.load()?double(SimulationNs.load())/double(SimulationCount.load())/1.e6:0);
    Root->SetArrayField(TEXT("samples"),Samples);
    FString Text;FJsonSerializer::Serialize(Root,TJsonWriterFactory<>::Create(&Text));
    const FString Folder=FPaths::ProjectSavedDir()/TEXT("Profiling");IFileManager::Get().MakeDirectory(*Folder,true);
    const FString Path=Folder/(TEXT("ClientPerformance-")+FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"))+TEXT(".json"));
    if(FFileHelper::SaveStringToFile(Text,*Path)){UE_LOG(LogTemp,Display,TEXT("[PerformanceCapture] Saved %d samples to %s"),Samples.Num(),*Path);}
    else {UE_LOG(LogTemp,Error,TEXT("[PerformanceCapture] Could not write %s"),*Path);}
}
void SampleFrame()
{
    if(!Enabled.load())return;
    const double Now=FPlatformTime::Seconds();
    const double CollectionMs = GarbageCollectCallbackMs;
    GarbageCollectCallbackMs = 0.0;
    UWorld* World=nullptr;
    if(GEngine)for(const auto& Context:GEngine->GetWorldContexts())if(Context.World() && Context.World()->IsGameWorld()){World=Context.World();break;}
    if(!World && bEditorWorld && GEngine)for(const auto& Context:GEngine->GetWorldContexts())if(Context.World()){World=Context.World();break;}
    if(!World)return;
    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    SimRegion* Region = Player ? Player->GetRegion() : nullptr;
    const bool bOrbitalFlight = World->IsGameWorld() && Player && Region && Region->IsOrbital() &&
        !Game::Paused() && Player->GetFlightPhase() == EOPSMode::ACTIVE && !Player->IsDead() && !Player->IsDying();
    if (bOrbitalFlightOnly && !bOrbitalFlight)
    {
        if (Samples.IsEmpty())
            Started = 0;
        else
            WriteCapture();
        return;
    }
    const auto* Flight = bFractalFlightOnly ? Cast<AFractalVerseController>(World->GetFirstPlayerController()) : nullptr;
    if (bFractalFlightOnly && (!Flight || !Flight->HasFlightPresentation() || !Flight->GetAssignedShipState()))
    {
        if (Samples.IsEmpty()) Started=0;
        else WriteCapture();
        return;
    }
    if(Started<=0)Started=Now;
    const double Elapsed=Now-Started;
    if(Elapsed<Warmup)return;
    if(Elapsed>=Warmup+SSWCaptureDurationSeconds){WriteCapture();return;}
    auto Row=MakeShared<FJsonObject>();Row->SetNumberField(TEXT("elapsedSeconds"),Elapsed-Warmup);
    const auto Timing = SSWPerformanceCapture::ReadFrameTimings();
    Row->SetNumberField(TEXT("frameMs"),Timing.FrameMs);
    {
        Row->SetBoolField(TEXT("focused"),FApp::HasFocus());
        if (const auto* View = World->GetGameViewport(); View && View->Viewport)
        {
            const auto Size = View->Viewport->GetSizeXY();
            Row->SetNumberField(TEXT("width"),Size.X);
            Row->SetNumberField(TEXT("height"),Size.Y);
        }
    }
    if (Flight)
    {
        if (const auto* Contacts = Flight->GetFlightContacts()) Row->SetNumberField(TEXT("contacts"),Contacts->Num());
        Row->SetNumberField(TEXT("shots"),Flight->GetAssignedShipState()->ShotsFired);
    }
    Row->SetNumberField(TEXT("gameThreadMs"),Timing.GameMs);
    Row->SetNumberField(TEXT("renderThreadMs"),Timing.RenderMs);
    Row->SetNumberField(TEXT("garbageCollectCallbackMs"), CollectionMs);
    if(Timing.GpuMs>0)Row->SetNumberField(TEXT("gpuMs"),Timing.GpuMs);else Row->SetField(TEXT("gpuMs"),MakeShared<FJsonValueNull>());
    if(Now-LastMemory>=1)
    {
        LastMemory=Now;const auto Memory=FPlatformMemory::GetStats();
        Row->SetNumberField(TEXT("processRamBytes"),double(Memory.UsedPhysical));Row->SetNumberField(TEXT("peakProcessRamBytes"),double(Memory.PeakUsedPhysical));
        Row->SetNumberField(TEXT("actorCount"),World->GetActorCount());Row->SetStringField(TEXT("map"),World->GetMapName());
        if (bOrbitalFlight)
        {
            Row->SetNumberField(TEXT("regionShips"), Region->GetShips().size());
            Row->SetNumberField(TEXT("regionShots"), Region->GetShots().size());
            Row->SetNumberField(TEXT("regionDrones"), Region->GetDrones().size());
            if (const Mission* ActiveMission = Simulation->GetMission())
                Row->SetStringField(TEXT("mission"), UTF8_TO_TCHAR(ActiveMission->GetName()));
        }
        if(GDynamicRHI && !GUsingNullRHI)
        {
            ENQUEUE_RENDER_COMMAND(SSWCaptureTextureMemory)([](FRHICommandListImmediate&){FTextureMemoryStats Stats;RHIGetTextureMemoryStats(Stats);TextureBytes.store(Stats.StreamingMemorySize+Stats.NonStreamingMemorySize);});
        }
        Row->SetNumberField(TEXT("textureAllocatedBytes"),double(TextureBytes.load()));
    }
    if(Samples.Num()<120000)Samples.Add(MakeShared<FJsonValueObject>(Row));
}
}
namespace SSWPerformanceCapture
{
FFrameTimings ReadFrameTimings()
{
    const uint32 GpuCycles = GDynamicRHI && !GUsingNullRHI ? RHIGetGPUFrameCycles() : 0;
    return {FApp::GetDeltaTime() * 1000.0, FPlatformTime::ToMilliseconds(GGameThreadTime),
        FPlatformTime::ToMilliseconds(GRenderThreadTime), FPlatformTime::ToMilliseconds(GpuCycles)};
}
void Initialize()
{
    if(!FCommandLine::IsInitialized() || !FParse::Param(FCommandLine::Get(),TEXT("SSWPerfCapture")))return;
    if(FrameHandle.IsValid())return;
    FParse::Value(FCommandLine::Get(),TEXT("SSWPerfSeconds="),SSWCaptureDurationSeconds);SSWCaptureDurationSeconds=FMath::Clamp(SSWCaptureDurationSeconds,5.0,600.0);
    FParse::Value(FCommandLine::Get(),TEXT("SSWPerfWarmup="),Warmup);Warmup=FMath::Clamp(Warmup,0.0,300.0);
    FParse::Value(FCommandLine::Get(),TEXT("SSWPerfScenario="),Scenario);
    bEditorWorld=FParse::Param(FCommandLine::Get(),TEXT("SSWPerfEditorWorld"));
    bFractalFlightOnly=FParse::Param(FCommandLine::Get(),TEXT("SSWPerfFractalFlightOnly"));
    bOrbitalFlightOnly=FParse::Param(FCommandLine::Get(),TEXT("SSWPerfOrbitalFlightOnly"));
    Samples.Reset();EconomyNs=EconomyCount=SimulationNs=SimulationCount=TextureBytes=0;
    Started=0;LastMemory=0;Enabled=true;
    GarbageCollectStarted = GarbageCollectCallbackMs = 0.0;
    PreGarbageCollectHandle = FCoreUObjectDelegates::GetPreGarbageCollectDelegate().AddLambda([]
    {
        if (Enabled.load())
            GarbageCollectStarted = FPlatformTime::Seconds();
    });
    PostGarbageCollectHandle = FCoreUObjectDelegates::GetPostGarbageCollect().AddLambda([]
    {
        if (GarbageCollectStarted > 0.0)
        {
            GarbageCollectCallbackMs += (FPlatformTime::Seconds() - GarbageCollectStarted) * 1000.0;
            GarbageCollectStarted = 0.0;
        }
    });
    FrameHandle=FCoreDelegates::OnEndFrame.AddStatic(&SampleFrame);
}
void Shutdown()
{
    WriteCapture();
    if (FrameHandle.IsValid())
    {
        FCoreDelegates::OnEndFrame.Remove(FrameHandle);
        FCoreUObjectDelegates::GetPreGarbageCollectDelegate().Remove(PreGarbageCollectHandle);
        FCoreUObjectDelegates::GetPostGarbageCollect().Remove(PostGarbageCollectHandle);
        FrameHandle.Reset();
        PreGarbageCollectHandle.Reset();
        PostGarbageCollectHandle.Reset();
    }
    Samples.Reset();
}
void RecordEconomy(double Seconds)
{if(Enabled.load() && FMath::IsFinite(Seconds) && Seconds>=0){EconomyNs.fetch_add(uint64(Seconds*1.e9));EconomyCount.fetch_add(1);}}
void RecordSimulation(double Seconds)
{if(Enabled.load() && FMath::IsFinite(Seconds) && Seconds>=0){SimulationNs.fetch_add(uint64(Seconds*1.e9));SimulationCount.fetch_add(1);}}
}
