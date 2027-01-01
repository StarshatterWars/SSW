#include "StationPA.h"
#include "Misc/PackageName.h"
#include "AudioRouting.h"
#include "Components/AudioComponent.h"
#include "DragonShipActor.h"
#include "Engine/World.h"
#include "OrionShipActor.h"
#include "Ship.h"
#include "Sim.h"
#include "SimRegion.h"
#include "Sound/SoundBase.h"
#include "StarSystem.h"
#include "TimerManager.h"
#include "UObject/SoftObjectPath.h"

bool FStationPA::HasSharedCalls()
{
    static const bool Complete = []()
    {
        for (int32 I=1;I<=9;++I)
            if (!FPackageName::DoesPackageExist(FString::Printf(TEXT("/Game/Audio/Announcements/Carrier/Routine_%02d"),I)))
                return false;
        return true;
    }();
    return Complete;
}

void FStationPA::Update(TSharedPtr<FStationPA>& Current, UWorld& World, Ship* Host,
    bool bGround, bool bWalking, bool bBriefing)
{
    FName Setting;
    if (Host && !World.IsNetMode(NM_DedicatedServer) && World.bAllowAudioPlayback)
    {
        if (bGround && bWalking) Setting = TEXT("GroundBase");
        else if (!bGround && bWalking && Host->GetClassification()==CLASSIFICATION::CARRIER &&
            (FCStringAnsi::Stricmp(Host->GetObserverName(),"Archon") != 0 || HasSharedCalls()))
        {
            const FString Hull = UTF8_TO_TCHAR(Host->GetObserverName());
            if (Hull.Equals(TEXT("Orion"),ESearchCase::IgnoreCase)) Setting = TEXT("Orion");
            else if (Hull.Equals(TEXT("Manticore"),ESearchCase::IgnoreCase)) Setting = TEXT("Manticore");
            else Setting = TEXT("Carrier");
        }
        else if (!bGround && FCStringAnsi::Stricmp(Host->GetObserverName(),"Manticore")==0)
            Setting = TEXT("Manticore");
    }
    Sim* Simulation = Sim::GetSim();
    if (Setting.IsNone() || !Simulation) { Current.Reset(); return; }
    if (!Current || Current->HostIdentity != Host || Current->Source != Simulation ||
        Current->SettingId != Setting)
    {
        Current.Reset();
        Current = MakeShared<FStationPA>();
        Current->Start(World,*Simulation,*Host,Setting);
    }
    if (bBriefing && !Current->bBusy)
    {
        ++Current->VoiceGeneration;
        if (Current->Voice.IsValid()) Current->Voice->Stop();
        Current->Pending.Reset();
        Current->Schedule(14.f);
    }
    Current->bBusy = bBriefing;
}

void FStationPA::Start(UWorld& World, Sim& Simulation, Ship& Carrier, FName Setting)
{
    Context = &World;
    Source = &Simulation;
    HostIdentity = &Carrier;
    SettingId = Setting;
    Bank = Setting.ToString();
    if (Bank != TEXT("GroundBase"))
    {
        const FString HostName=FString(UTF8_TO_TCHAR(Carrier.GetObserverName())).ToLower();
        for (TCHAR Letter : HostName)
            CarrierKey.AppendChar(FChar::IsAlnum(Letter) ? Letter : TEXT('_'));
    }
    if (Bank == TEXT("Carrier"))
    {
        Load(TEXT("OrionBed"),true);
        Schedule(14.f);
        return;
    }
    if (Bank != TEXT("GroundBase"))
        TransferHandle = Simulation.OnShipTransferred.AddSP(AsShared(), &FStationPA::Transfer);
    Load(Bank+TEXT("Bed"),true);
    Schedule(14.f);
}

FStationPA::~FStationPA()
{
    if (TransferHandle.IsValid() && Sim::GetSim() == Source)
        Source->OnShipTransferred.Remove(TransferHandle);
    if (Context.IsValid()) Context->GetTimerManager().ClearTimer(Timer);
    if (Voice.IsValid()) Voice->Stop();
    if (Ambience.IsValid()) Ambience->Stop();
}

TArray<FString> FStationPA::Transit(const FString& Origin, const FString& Destination,
    bool bFromGround, bool bToGround)
{
    if (bFromGround != bToGround)
        return {bToGround ? TEXT("BreakingOrbit") : TEXT("EnteringOrbit")};
    if (bFromGround || Origin.IsEmpty() || Destination.IsEmpty() || Origin.Equals(Destination,ESearchCase::IgnoreCase))
        return {};
    return {TEXT("Departing_")+Origin,TEXT("Jumping_")+Destination,TEXT("Arriving_")+Destination};
}

void FStationPA::Transfer(const Ship& Subject, const SimRegion& From, const SimRegion& To)
{
    if (&Subject != HostIdentity || bBusy || !Context.IsValid()) return;
    const auto* Origin = From.GetSystem();
    const auto* Destination = To.GetSystem();
    auto Calls = Transit(Origin ? UTF8_TO_TCHAR(Origin->GetName()) : TEXT(""),
        Destination ? UTF8_TO_TCHAR(Destination->GetName()) : TEXT(""),
        From.GetTerrain()!=nullptr, To.GetTerrain()!=nullptr);
    if (Calls.IsEmpty()) return;
    Pending = MoveTemp(Calls);
    ++VoiceGeneration;
    if (Voice.IsValid()) Voice->Stop();
    Schedule(.1f);
}

void FStationPA::Schedule(float Delay)
{
    if (Context.IsValid())
        Context->GetTimerManager().SetTimer(Timer,FTimerDelegate::CreateSP(AsShared(),&FStationPA::Speak),Delay,false);
}

void FStationPA::Speak()
{
    if (bBusy || (Voice.IsValid() && Voice->IsPlaying())) { Schedule(1.f); return; }
    if (!Pending.IsEmpty())
    {
        const FString Cue = Pending[0];
        Pending.RemoveAt(0);
        Load(Cue,false);
        return;
    }
    if (Order.IsEmpty())
    {
        for (int32 I=1; I<=9; ++I) Order.Add(I);
        for (int32 I=8; I>0; --I) Order.Swap(I,FMath::RandRange(0,I));
        if (Order.Last()==Last) Order.Swap(0,8);
    }
    Last=Order.Pop(EAllowShrinking::No);
    if (Bank == TEXT("Carrier") || (Bank != TEXT("GroundBase") && HasSharedCalls()))
    {
        const bool School = CarrierKey==TEXT("mentor") || CarrierKey==TEXT("varkesh");
        const FString Body = FString::Printf(TEXT("%s_%02d"), School ? TEXT("School") : TEXT("Routine"), Last);
        if (FPackageName::DoesPackageExist(TEXT("/Game/Audio/Announcements/Carrier/")+Body))
        {
            if (!CarrierKey.IsEmpty() && FPackageName::DoesPackageExist(TEXT("/Game/Audio/Vox/Pilots/10/")+CarrierKey))
            {
                Pending.Add(Body);
                Load(TEXT("Name"),false);
            }
            else Load(Body,false);
        }
        else Load(Last%2 ? TEXT("Shared02") : TEXT("Shared04"),false);
        return;
    }
    Load(FString::Printf(TEXT("Routine_%02d"),Last),false);
}

void FStationPA::Load(const FString& Cue, bool bBed)
{
    const bool Shared = Bank == TEXT("Carrier") && (bBed || Cue.StartsWith(TEXT("Shared")));
    const FString Clip = Shared && !bBed ? TEXT("Routine_")+Cue.Right(2) : Cue;
    const bool Common = !bBed && !Shared && Bank != TEXT("GroundBase") &&
        (Cue.StartsWith(TEXT("School_")) || (Cue.StartsWith(TEXT("Routine_")) && HasSharedCalls()));
    const FSoftObjectPath Asset(Cue==TEXT("Name")
        ? FString::Printf(TEXT("/Game/Audio/Vox/Pilots/10/%s.%s"),*CarrierKey,*CarrierKey)
        : FString::Printf(TEXT("/Game/Audio/Announcements/%s/%s.%s"),Shared ? TEXT("Orion") : Common ? TEXT("Carrier") : *Bank,*Clip,*Clip));
    const uint32 Ticket = VoiceGeneration;
    Asset.LoadAsync(FLoadSoftObjectPathAsyncDelegate::CreateSPLambda(AsShared(),
        [this,Ticket,bBed,bName=Cue==TEXT("Name")](const FSoftObjectPath& Path, UObject* Object)
        {
            if (!Context.IsValid() || (!bBed && Ticket!=VoiceGeneration)) return;
            USoundBase* Sound = Cast<USoundBase>(Object);
            auto* Audio = Sound ? SSWAudioRouting::Play2D(Context.Get(),Sound,
                bBed ? EStarshatterAudioChannel::Effects : EStarshatterAudioChannel::Voice,
                bBed ? .65f : .38f) : nullptr;
            if (bBed) Ambience = Audio;
            else
            {
                Voice = Audio;
                if (!Audio && bName) Pending.Reset();
                Schedule(Pending.IsEmpty() ? FMath::FRandRange(54.f,80.f) : (Sound ? Sound->GetDuration()+.25f : .25f));
            }
            UE_LOG(LogTemp,Display,TEXT("[StationPA] %s %s"),Audio ? TEXT("Playing") : TEXT("Unavailable"),*Path.ToString());
        }));
}
