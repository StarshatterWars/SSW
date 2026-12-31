#include "CampaignFleetTransit.h"
#include "Sim.h"
#include "SimRegion.h"
#include "Ship.h"
#include "SimElement.h"
#include "QuantumDrive.h"
#include "QuantumTravel.h"
#include "Farcaster.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "ShipDesign.h"
#include "ShipDesignRegistry.h"
#include "StarSystem.h"
#include "OrbitalRegion.h"
#include "Orbital.h"
#include "Mission.h"
#include "Game.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "FlightDeck.h"
#include "Hangar.h"
#include "DeckResumeState.h"
#include "FlightOpsAccessRules.h"
#include "TrainingCarrier.h"

namespace CampaignFleetTransit
{
SimRegion* EnsureRegion(Sim& Simulation,const FString& System,const FString& Region)
{
    for(ListIter<SimRegion> R=Simulation.GetRegions();++R;)
        if(R->GetSystem() && System.Equals(UTF8_TO_TCHAR(R->GetSystem()->GetName()),ESearchCase::IgnoreCase) &&
            Region.Equals(UTF8_TO_TCHAR(R->GetName()),ESearchCase::IgnoreCase))return R.value();
    auto* Environment=UStarshatterEnvironmentSubsystem::Get();
    if(!Environment)return nullptr;
    for(auto* World:Environment->GetRuntimeStarSystems())
        if(World && System.Equals(UTF8_TO_TCHAR(World->GetName()),ESearchCase::IgnoreCase))
            if(auto* Meta=World->FindRegion(TCHAR_TO_UTF8(*Region)))
            {
                auto* Result=new SimRegion(&Simulation,Meta);
                Simulation.GetRegions().append(Result);
                return Result;
            }
    return nullptr;
}

TArray<Ship*> Group(Ship& Carrier)
{
    TArray<Ship*> Result;Result.Add(&Carrier);
    auto* Source=Carrier.GetRegion();auto* Element=Carrier.GetElement();
    if(!Source || !Element)return Result;
    const auto* Command=Element->GetCommander();
    for(ListIter<Ship> S=Source->GetShips();++S;)
    {
        Ship* Candidate=S.value();
        if(!Candidate || Candidate==&Carrier || TrainingCarrier::IsPermanent(*Candidate) || Candidate->IsStatic() || !Candidate->IsStarship() ||
            Candidate->IsDead() || Candidate->IsDying() || Candidate->GetIFF()!=Carrier.GetIFF())continue;
        const auto* Flight=Candidate->GetElement();
        if(Flight && (Flight==Element || Flight->GetCommander()==Element ||
            (Command && (Flight==Command || Flight->GetCommander()==Command))))Result.Add(Candidate);
    }
    return Result;
}

bool BoardCarrier(Sim& Simulation,Ship& Carrier,FText& Reason)
{
    Ship* Pilot=Simulation.GetPlayerShip();
    Ship* Base=Pilot?Pilot->GetCarrier():nullptr;
    SimRegion* Destination=Carrier.GetRegion();
    if(!Pilot || !Base || !Pilot->Design() || Pilot->GetFlightPhase()>EOPSMode::ALERT ||
        Carrier.IsDead() || Carrier.IsDying() || !Destination ||
        !Simulation.GetRegions().contains(Destination) || Pilot->GetIFF()!=Carrier.GetIFF())
    {Reason=INVTEXT("Dock before boarding the training shuttle.");return false;}
    if(Base==&Carrier){Reason=INVTEXT("You are already at the shuttle destination.");return true;}
    Carrier.InitializeRuntimeHangarFromDesign();
    auto* Inventory=Carrier.GetHangar();
    bool HasDeck=false;
    for(ListIter<FlightDeck> Deck=Carrier.GetFlightDecks();++Deck;)
        if(Deck->IsLaunchDeck() && Deck->SpaceLeft(static_cast<int>(Pilot->GetClassification()))>0){HasDeck=true;break;}
    if(!Inventory || !HasDeck)
    {Reason=INVTEXT("The carrier has no clear arrival bay. Remain at Janek Station and retry.");return false;}
    // Reserve an empty inventory slot for this existing craft; do not manufacture a spare.
    if(!Inventory->CanStow(Pilot) && !Inventory->CreateSquadron(Text("Training Return"),nullptr,
        Pilot->Design(),1,Pilot->GetIFF(),nullptr,0,1))
    {Reason=INVTEXT("The carrier cannot receive the return transfer yet.");return false;}
    if(!Inventory->Stow(Pilot))
    {Reason=INVTEXT("The carrier could not reserve the arrival berth. You remain at Janek Station.");return false;}
    auto* PreviousDeck=Pilot->GetDock();
    const auto PreviousPhase=Pilot->GetFlightPhase();
    Pilot->SetCarrier(&Carrier,nullptr);Pilot->SetFlightPhase(EOPSMode::DOCKED);
    if(!Inventory->RestagePlayer(Pilot))
    {
        Inventory->Update(Pilot);
        Inventory->Ignore(Pilot);
        Pilot->SetCarrier(Base,PreviousDeck);Pilot->SetFlightPhase(PreviousPhase);
        Reason=INVTEXT("The carrier could not stage the return transfer. Retry from Janek Station.");return false;
    }
    for(ListIter<FlightDeck> Deck=Base->GetFlightDecks();++Deck;)DeckResumeState::Release(*Deck,*Pilot);
    if(auto* OldInventory=Base->GetHangar())
    {
        OldInventory->Update(Pilot);
        OldInventory->Ignore(Pilot);
    }
    Destination->TransferObject(Pilot);
    Pilot->SetThrottle(0);Pilot->SetVelocity(Carrier.GetVelocity());Pilot->ClearTrack();
    if(auto* Element=Pilot->GetElement())Element->SetCarrier(&Carrier);
    Simulation.ActivateRegion(Destination);
    Reason=FText::FromString(FString::Printf(TEXT("Shuttle arrival at %hs. Your active training fighter accompanies you; other stored craft remain at their bases."),Carrier.GetName()));
    UE_LOG(LogTemp,Display,TEXT("[CampaignTransit] Return shuttle: %hs -> %hs, pilot %hs"),Base->GetName(),Carrier.GetName(),Pilot->GetName());
    return true;
}

FText CampaignFleetTransit::DriveWaitReason(const Ship& Member)
{
    const auto* Drive = Member.GetQuantumDrive();
    if (!Drive) return INVTEXT("No quantum drive");
    if (Drive->GetStatus() != SYSTEM_STATUS::NOMINAL) return INVTEXT("Quantum drive damaged");
    if (!Drive->IsPowerOn()) return INVTEXT("Quantum drive offline");
    if (Drive->GetEnergy() != Drive->GetCapacity()) return INVTEXT("Quantum drive charging");
    if (Drive->ActiveState() != QuantumDrive::ACTIVE_READY) return INVTEXT("Quantum drive busy");
    return FText::GetEmpty();
}

// Keep one validated version for the simulation. HTTP callbacks run on the game thread.
struct FGateEndpoint
{
    FString Region, System, Destination, Design;
    FVector Map;
    int32 Iff = 0;
};
static TMap<FString, FGateEndpoint> GateCatalog;
static FString GateVersion;

void ResetGateCatalog()
{
    GateCatalog.Reset();
    GateVersion.Reset();
}

bool ReadGateCatalog(const FString& Document, const FString& Version)
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    const auto Reader = TJsonReaderFactory<>::Create(Document);
    if (Version.IsEmpty())
    {
        if (!FJsonSerializer::Deserialize(Reader, Rows)) return false;
    }
    else
    {
        TSharedPtr<FJsonObject> Root;
        const TArray<TSharedPtr<FJsonValue>>* Data = nullptr;
        FString Received;
        if (!FJsonSerializer::Deserialize(Reader, Root) || !Root ||
            !Root->TryGetStringField(TEXT("catalogVersion"), Received) || Received!=Version ||
            !Root->TryGetArrayField(TEXT("farcasters"), Data)) return false;
        Rows = *Data;
    }
    if (Rows.IsEmpty() || Rows.Num()>4096) return false;
    TMap<FString, FGateEndpoint> Parsed;
    for (const auto& Row : Rows)
    {
        FGateEndpoint Gate;
        const TSharedPtr<FJsonObject>* Object = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Pos = nullptr;
        if (!Row->TryGetObject(Object) || !Object->IsValid() ||
            !(*Object)->TryGetStringField(TEXT("region"),Gate.Region) ||
            !(*Object)->TryGetStringField(TEXT("destination"),Gate.Destination) ||
            !(*Object)->TryGetStringField(TEXT("system"),Gate.System) ||
            !(*Object)->TryGetStringField(TEXT("design"),Gate.Design) ||
            !(*Object)->TryGetNumberField(TEXT("iff"),Gate.Iff) ||
            !(*Object)->TryGetArrayField(TEXT("mapM"),Pos) || Pos->Num()!=3 ||
            Gate.Region.IsEmpty() || Gate.Destination.IsEmpty() || Gate.System.IsEmpty() ||
            Gate.Region==Gate.Destination || (Gate.Design!=TEXT("Farcaster") && Gate.Design!=TEXT("Farcaster2"))) return false;
        for (int Axis=0; Axis<3; ++Axis)
            if (!(*Pos)[Axis]->TryGetNumber(Gate.Map[Axis]) || !FMath::IsFinite(Gate.Map[Axis]) ||
                FMath::Abs(Gate.Map[Axis])>1.e9) return false;
        const FString Name = Gate.Region+TEXT("-")+Gate.Destination;
        if (Parsed.Contains(Name)) return false;
        Parsed.Add(Name, MoveTemp(Gate));
    }
    for (const auto& Pair : Parsed)
        if (!Parsed.Contains(Pair.Value.Destination+TEXT("-")+Pair.Value.Region)) return false;
    GateCatalog = MoveTemp(Parsed);
    GateVersion = Version;
    return true;
}

bool HasGateVersion(const FString& Version) { return GateVersion==Version; }

static bool LinksTo(OrbitalRegion* From, const char* Name)
{
    for (ListIter<Text> Link = From->GetLinks(); ++Link;)
        if (!FCStringAnsi::Stricmp(Link.value()->data(), Name)) return true;
    return false;
}

void EnsureUniverseGates(Sim& Simulation, ShipDesign* Fixture)
{
    if (!Simulation.HasSimulationAuthority()) return;
    if (GateCatalog.IsEmpty())
    {
        FString Document;
        if (!FFileHelper::LoadFileToString(Document, *(FPaths::ProjectContentDir()/TEXT("GameData/Galaxy/farcasters.json"))) ||
            !ReadGateCatalog(Document, FString())) return;
    }
    TMap<FString,StarSystem*> Systems;
    for (ListIter<SimRegion> R = Simulation.GetRegions(); ++R;)
        if (auto* World = R->GetSystem()) Systems.Add(UTF8_TO_TCHAR(World->GetName()), World);
    // A free-flight mission shell can list only the pilot's system.
    if (!Fixture && Simulation.GetMission() && Simulation.GetMission()->IsFreeFlight())
        if (auto* Env = UStarshatterEnvironmentSubsystem::Get())
            for (auto* World : Env->GetRuntimeStarSystems())
                if (World)
                {
                    const FString Name = UTF8_TO_TCHAR(World->GetName());
                    if (!Systems.Contains(Name)) Systems.Add(Name, World);
                }
    auto Resolve = [&](const FGateEndpoint& Gate) -> OrbitalRegion*
    {
        auto* World = Systems.FindRef(Gate.System);
        return World ? World->FindRegion(TCHAR_TO_UTF8(*Gate.Region)) : nullptr;
    };
    auto Sector = [&](OrbitalRegion* Meta)
    {
        if (auto* Existing = Simulation.FindRegion(Meta)) return Existing;
        auto* Added = new SimRegion(&Simulation, Meta);
        Simulation.GetRegions().append(Added);
        return Added;
    };
    auto Find = [](SimRegion* Region, SimRegion* Other, const FString& Name) -> Ship*
    {
        for (ListIter<Ship> S = Region->GetShips(); ++S;)
        {
            auto* Gate = S->GetFarcaster();
            if (Name.Equals(UTF8_TO_TCHAR(S->GetName()),ESearchCase::IgnoreCase) ||
                (Gate && Gate->GetDest() && Gate->GetDest()->GetRegion()==Other)) return S.value();
        }
        return nullptr;
    };
    auto Available = [](Ship* S, Ship* Other)
    {
        return !S || (!S->IsDead() && !S->IsDying() && S->GetFarcaster() &&
            (!S->GetFarcaster()->GetDest() || S->GetFarcaster()->GetDest()==Other));
    };
    auto Install = [](SimRegion* Region, const FString& Name, const FGateEndpoint& Endpoint, ShipDesign* Design)
    {
        auto* S = new Ship(TCHAR_TO_UTF8(*Name), "", Design, Endpoint.Iff, 0, nullptr, false);
        S->MoveTo(OtherHand(Endpoint.Map));
        Region->InsertObject(S);
        S->GetFarcaster()->SetPowerOn();
        return S;
    };
    for (const auto& Pair : GateCatalog)
    {
        const auto& First = Pair.Value;
        if (First.Region.Compare(First.Destination)>0) continue;
        const FString Reverse = First.Destination+TEXT("-")+First.Region;
        const auto& Second = GateCatalog.FindChecked(Reverse);
        auto* From = Resolve(First);
        auto* To = Resolve(Second);
        if (!From || !To || (First.System!=Second.System &&
            (!LinksTo(From,To->GetName()) || !LinksTo(To,From->GetName())))) continue;
        auto* A = Sector(From);
        auto* B = Sector(To);
        if (First.System!=Second.System)
        {
            if (!A->GetLinks().contains(B)) A->GetLinks().append(B);
            if (!B->GetLinks().contains(A)) B->GetLinks().append(A);
        }
        Ship* Left = Find(A,B,Pair.Key);
        Ship* Right = Find(B,A,Reverse);
        if (!Available(Left,Right) || !Available(Right,Left)) continue;
        auto ResolveHull = [Fixture](const FString& Name) -> ShipDesign*
        {
            if (Fixture) return Fixture;
            if (auto* Exact = ShipDesignRegistry::FindLegacy(Name)) return Exact;
            // Farcaster2 is the model key. The cooked Type II row is named Marakan.
            return Name==TEXT("Farcaster2") ? ShipDesignRegistry::FindLegacy("Marakan") : nullptr;
        };
        auto* D1 = ResolveHull(First.Design);
        auto* D2 = ResolveHull(Second.Design);
        if ((!Left && (!D1 || !D1->farcasters.size())) || (!Right && (!D2 || !D2->farcasters.size()))) continue;
        if (!Left) Left = Install(A,Pair.Key,First,D1);
        if (!Right) Right = Install(B,Reverse,Second,D2);
        Left->GetFarcaster()->SetDest(Right);
        Right->GetFarcaster()->SetDest(Left);
    }
}

static bool GateOnline(const Farcaster* Gate)
{
    return Gate && Gate->IsPowerOn() && Gate->GetStatus()==SYSTEM_STATUS::NOMINAL &&
        Gate->ActiveState()==QuantumDrive::ACTIVE_READY && Gate->GetEnergy()>=Gate->GetCapacity();
}

// Strategic travel for a docked pilot. Only the last, in-system leg uses the group drives.
static bool StageThroughGate(Sim& Simulation, Ship& Carrier, const TArray<Ship*>& Members, SimRegion* Destination)
{
    SimRegion* Source = Carrier.GetRegion();
    Ship* Pilot = Simulation.GetPlayerShip();
    if (Simulation.GetMission() && !Simulation.GetMission()->IsFreeFlight()) EnsureUniverseGates(Simulation);
    for (ListIter<SimRegion> Entry = Simulation.GetRegions(); ++Entry;)
    {
        if (!QuantumTravel::SameSystem(Source, Entry.value())) continue;
        for (ListIter<Ship> Gate = Entry->GetShips(); ++Gate;)
        {
            const auto* Drive = Gate->GetFarcaster();
            const Ship* Peer = Drive ? Drive->GetDest() : nullptr;
            SimRegion* Exit = Peer ? Peer->GetRegion() : nullptr;
            if (!QuantumTravel::SameSystem(Exit, Destination) || !Simulation.GetRegions().contains(Exit) ||
                !QuantumTravel::CanTransfer(Entry.value(), Exit, Gate.value(), Peer) ||
                !QuantumTravel::CanTransfer(Exit, Entry.value(), Peer, Gate.value()) ||
                !GateOnline(Drive) || !GateOnline(Peer->GetFarcaster())) continue;

            TArray<Ship*> Convoy = Members;
            Convoy.AddUnique(Pilot);
            for (Ship* Member : Members)
                for (ListIter<FlightDeck> Deck = Member->GetFlightDecks(); ++Deck;)
                    for (int Slot = 0; Slot < Deck->NumSlots(); ++Slot)
                        if (Ship* Craft = Deck->GetShip(Slot); Craft && Craft->GetCarrier()==Member &&
                            Craft->GetRegion()==Source && Craft->GetFlightPhase()<=EOPSMode::ALERT)
                            Convoy.AddUnique(Craft);

            for (SimRegion* Sector : {Entry.value(), Exit})
            {
                if (Carrier.GetRegion()==Sector) continue;
                const FVector Offset = (Sector==Exit ? Peer : Gate.value())->GetLocation() +
                    FVector(25000,0,0) - Carrier.GetLocation();
                for (Ship* Vessel : Convoy)
                {
                    Vessel->MoveTo(Vessel->GetLocation()+Offset);
                    Sector->TransferObject(Vessel);
                }
            }
            Simulation.ActivateRegion(Exit);
            return true;
        }
    }
    return false;
}

static bool DeployGroup(Sim& Simulation, Ship& Carrier, const TArray<Ship*>& Members,
    const FString& System, const FString& Region, FText& Reason)
{
    if (TrainingCarrier::IsPermanent(Carrier))
    {
        Reason=INVTEXT("The Janek training carrier is on permanent orbital duty.");
        return false;
    }
    SimRegion* Current=Carrier.GetRegion();
    if(Current->GetSystem() && System.Equals(UTF8_TO_TCHAR(Current->GetSystem()->GetName()),ESearchCase::IgnoreCase) &&
        Region.Equals(UTF8_TO_TCHAR(Current->GetName()),ESearchCase::IgnoreCase))
    {Reason=INVTEXT("Your group is already at its deployment sector.");return true;}
    SimRegion* Destination=EnsureRegion(Simulation,System,Region);
    auto* Meta=Destination?Destination->GetOrbitalRegion():nullptr;
    if(!Meta || !Meta->Primary() || Meta->GetType()==Orbital::TERRAIN)
    {Reason=INVTEXT("The fleet destination is unavailable. Deployment orders remain accepted.");return false;}
    for(auto* Member:Members)
        if (const FText Wait = CampaignFleetTransit::DriveWaitReason(*Member); !Wait.IsEmpty())
        {
            Reason = FText::Format(INVTEXT("{0} is holding deployment. {1}."),
                FText::FromString(UTF8_TO_TCHAR(Member->GetName())), Wait);
            return false;
        }
    if (!QuantumTravel::SameSystem(Current, Destination))
    {
        Ship* Pilot = Simulation.GetPlayerShip();
        if (!Simulation.HasSimulationAuthority() || !Pilot || Pilot->GetCarrier()!=&Carrier ||
            Pilot->GetRegion()!=Current || Pilot->GetFlightPhase()>EOPSMode::ALERT ||
            !StageThroughGate(Simulation, Carrier, Members, Destination))
        {
            Reason=INVTEXT("Deployment requires a docked pilot and an operational paired Farcaster route.");
            return false;
        }
    }
    FVector Outward=(Meta->Location()-Meta->Primary()->Location()).GetSafeNormal();
    if(Outward.IsNearlyZero())Outward=FVector::ForwardVector;
    const FVector Arrival=Outward*200000.0;
    TArray<QuantumDrive*> Started;
    for(auto* Member:Members)
    {
        auto* Drive=Member->GetQuantumDrive();
        Drive->SetPointDestination(Destination,Arrival+OtherHand(Member->GetLocation()-Carrier.GetLocation()));
        if(!Drive->Engage())
        {
            for(auto* Prior:Started)Prior->CancelJump();
            Reason=INVTEXT("Fleet drives are charging. Deployment orders remain accepted; retry when ready.");return false;
        }
        Started.Add(Drive);
    }
    for(auto* Member:Members){Member->SetThrottle(0);Member->SetVelocity(FVector::ZeroVector);Member->ArcadeStop();}
    Reason=FText::FromString(FString::Printf(TEXT("%hs and its group are deploying to %s, %s."),Carrier.GetName(),*Region,*System));
    UE_LOG(LogTemp,Display,TEXT("[CampaignTransit] %d group ships departing for %s / %s"),Members.Num(),*System,*Region);
    return true;
}

bool Start(Sim& Simulation,const FString& System,const FString& Region,FText& Reason)
{
    Ship* Pilot=Simulation.GetPlayerShip();
    Ship* Carrier=Pilot?Pilot->GetCarrier():nullptr;
    if(!Pilot || !Carrier || Carrier->IsStatic() || !Carrier->GetRegion() || Pilot->GetFlightPhase()>EOPSMode::ALERT)
    {Reason=INVTEXT("Return aboard your fleet carrier before beginning fleet deployment.");return false;}
    return DeployGroup(Simulation,*Carrier,Group(*Carrier),System,Region,Reason);
}

bool StartCommandedGroup(Sim& Simulation, Ship& Carrier, const FString& System,
    const FString& Region, FText& Reason)
{
    if (!Simulation.HasSimulationAuthority() || !FlightOpsAccessRules::CanCommand(Simulation.GetPlayerShip(), &Carrier)
        || Carrier.IsStatic() || !Carrier.GetRegion())
    {
        Reason = INVTEXT("Carrier command authority is required to deploy this group.");
        return false;
    }

    auto Members = Group(Carrier);
    SimElement* Commander = Carrier.GetElement();
    Members.RemoveAll([&](Ship* Member)
    {
        return Member != &Carrier && (!Commander || !Member->GetElement() || !Commander->CanCommand(Member->GetElement()));
    });
    return DeployGroup(Simulation, Carrier, Members, System, Region, Reason);
}
}
