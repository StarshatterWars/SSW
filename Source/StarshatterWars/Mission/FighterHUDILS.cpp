#include "FighterHUDDetails.h"
#include "ILSOverlay.h"
#include "Ship.h"
#include "ShipActor.h"
#include "ExternalBerthGuidance.h"
#include "StationServicesAI.h"
#include "FlightDeck.h"
#include "RecoveryGuidance.h"
#include "Camera.h"
#include "Styling/CoreStyle.h"
#include "Sim.h"
#include "SimRegion.h"
#include "SSWRuntimeSubsystem.h"
#include "../StarshatterWarsCharacter.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameViewportClient.h"
#include "SceneView.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"

void SFighterHUDDetails::DrawILS(const FGeometry& Geometry, FSlateWindowElementList& Elements, int32 Layer) const
{
    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
    // ILS is available for ALL player spacecraft (fighters, shuttles, etc.),
    // not only vessels classified as dropships.
    const FlightDeck* DepartureDeck = Player ? Player->GetDock() : nullptr;
    const bool bDeparture = DepartureDeck && DepartureDeck->IsLaunchDeck() &&
        Player->GetFlightPhase() < EOPSMode::ACTIVE;
    if ((!bILSMode && !bDeparture) || !Player || !Region || !Region->GetShips().contains(Player) ||
        Player->IsDead() || Player->InTransition() ||
        (!bDeparture && (!Player->CanBeginRecovery() ||
         (Player->GetFlightPhase() != EOPSMode::ACTIVE &&
          Player->GetFlightPhase() != EOPSMode::APPROACH && Player->GetFlightPhase() != EOPSMode::RECOVERY))) ||
        !GEngine || !FSlateApplication::IsInitialized()) return;

    APlayerController* Controller = nullptr;
    USSWRuntimeSubsystem* Runtime = nullptr;
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        UWorld* World = Context.World();
        if (!World || !World->IsGameWorld() || !World->GetGameInstance()) continue;
        APlayerController* Candidate = World->GetFirstPlayerController();
        if (!Candidate || !Candidate->IsLocalController()) continue;
        Runtime = World->GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>();
        if (Runtime) { Controller = Candidate; break; }
    }
    if (!Controller || !Runtime || Controller->GetPawn<AStarshatterWarsCharacter>()) return;

    // Match the navigation overlay. UMG widget coordinates double-apply
    // viewport scaling when the HUD is painted directly into Slate.
    const auto* LocalPlayer = Controller->GetLocalPlayer();
    FSceneViewProjectionData Projection;
    int32 Width = 0, Height = 0;
    Controller->GetViewportSize(Width, Height);
    if (Width <= 0 || Height <= 0 || !LocalPlayer || !LocalPlayer->ViewportClient ||
        !LocalPlayer->ViewportClient->Viewport ||
        !LocalPlayer->GetProjectionData(LocalPlayer->ViewportClient->Viewport, Projection)) return;
    const FMatrix Matrix = Projection.ComputeViewProjectionMatrix();
    const FIntRect Rect = Projection.GetConstrainedViewRect();
    const FVector2D Size = Geometry.GetLocalSize();
    const FVector2D Scale(Size.X / Width, Size.Y / Height);
    auto Project = [&](Ship* Carrier, const FVector& SimulationPoint, FVector2D& Local) -> bool
    {
        FVector World;
        FVector2D Pixel;
        if (!Runtime->GetCarrierVisualPoint(Carrier, SimulationPoint, World) ||
            !FSceneView::ProjectWorldToScreen(World, Rect, Matrix, Pixel)) return false;
        Local = Pixel * Scale;
        return !Local.ContainsNaN();
    };

    const FLinearColor ILSColor(0.15f, 0.55f, 1.0f, 0.9f);
    if (bDeparture)
    {
        Ship* Carrier = const_cast<Ship*>(DepartureDeck->GetCarrier());
        if (!Carrier || Carrier->IsDead() || Carrier->GetRegion() != Region) return;

        for (int32 Index = 1; Index <= 3; ++Index)
        {
            const FVector Position = FMath::Lerp(DepartureDeck->StartPoint(), DepartureDeck->EndPoint(), Index / 3.0);
            FVector2D Point;
            if (!Project(Carrier, Position, Point)) continue;
            const TArray<FVector2D> Diamond = {Point + FVector2D(0,-6), Point + FVector2D(6,0),
                Point + FVector2D(0,6), Point + FVector2D(-6,0), Point + FVector2D(0,-6)};
            FSlateDrawElement::MakeLines(Elements, Layer+2, Geometry.ToPaintGeometry(), Diamond,
                ESlateDrawEffect::None, ILSColor, true, 1.5f);
            if (Index == 3)
                FSlateDrawElement::MakeText(Elements, Layer+2,
                    Geometry.ToPaintGeometry(FVector2D(240,20), FSlateLayoutTransform(Point + FVector2D(9,-8))),
                    FString::Printf(TEXT("DEPART %hs"), DepartureDeck->GetName()),
                    FCoreStyle::GetDefaultFontStyle("Regular",10), ESlateDrawEffect::None, ILSColor);
        }
        return;
    }

    auto DrawDeck = [&](FlightDeck* Deck) -> bool
    {
        Ship* Carrier = Deck ? const_cast<Ship*>(Deck->GetCarrier()) : nullptr;
        if (!Deck || !Deck->IsRecoveryDeck() || !Carrier || Carrier->IsDead() || Carrier->GetRegion() != Region) return false;
        // Assigned deck first. Like legacy HUDView::DrawILS, draw its mounting cross
        // and the exact four simulation hoops; never create a parallel approach path.
        FVector2D Mount;
        if (Project(Carrier, Deck->GetMountLocation(), Mount))
        {
            TArray<FVector2D> First = {Mount + FVector2D(-6,-6), Mount + FVector2D(6,6)};
            TArray<FVector2D> Second = {Mount + FVector2D(6,-6), Mount + FVector2D(-6,6)};
            FSlateDrawElement::MakeLines(Elements, Layer+1, Geometry.ToPaintGeometry(), First, ESlateDrawEffect::None, ILSColor, true);
            FSlateDrawElement::MakeLines(Elements, Layer+1, Geometry.ToPaintGeometry(), Second, ESlateDrawEffect::None, ILSColor, true);
        }
        auto Label=[&](const FVector2D& At,const FString& Message)
        {
            FSlateDrawElement::MakeText(Elements,Layer+2,
                Geometry.ToPaintGeometry(FVector2D(240,20),FSlateLayoutTransform(At+FVector2D(9,-8))),
                Message,FCoreStyle::GetDefaultFontStyle("Regular",10),ESlateDrawEffect::None,ILSColor);
        };
        InboundSlot* Assigned=Player->GetInbound();
        const FVector Start=Assigned && Assigned->GetDeck()==Deck ? Assigned->FinalStart() : Deck->StartPoint();
        for(int32 Marker=0;Marker<3;++Marker)
        {
            FVector2D Point;
            const FVector Position=RecoveryGuidance::Marker(Start,Deck->EndPoint(),Marker);
            if(Project(Carrier,Position,Point))
            {
                ILSOverlay::PaintMarker(Elements,Layer+2,Geometry,Point,
                    FString::Printf(TEXT("%s  %.1f km"),RecoveryGuidance::Name(Marker),FVector::Distance(Player->GetLocation(),Position)/1000.0),
                    ILSColor);
            }
        }
        if(Assigned && Assigned->GetDeck()==Deck)
        {
            double Deviation=0.;
            if(Carrier->GetClassification()==CLASSIFICATION::CARRIER && Assigned->Cleared() &&
                Assigned->Approach()<=0 && Player->GetFlightPhase()!=EOPSMode::DOCKING &&
                RecoveryGuidance::Ball(Start,Deck->EndPoint(),Carrier->GetCam().vup(),Player->GetLocation(),Deviation))
            {
                // Keep the optical landing aid readable on the pilot's left,
                // independent of how small the recovery aperture projects.
                const FVector2D Size=Geometry.GetLocalSize();
                const FVector2D Datum(Size.X*.31,Size.Y*.52);
                const auto* White=FCoreStyle::Get().GetBrush("WhiteBrush");
                auto Lamp=[&](double X,double Y,double W,double H,FLinearColor Tint)
                {
                    FSlateDrawElement::MakeBox(Elements,Layer+5,
                        Geometry.ToPaintGeometry(FVector2D(W,H),FSlateLayoutTransform(Datum+FVector2D(X-W*.5,Y-H*.5))),
                        White,ESlateDrawEffect::None,Tint);
                };
                Lamp(0,0,18,92,FLinearColor(0,0,.01f,.62f));
                for(int Side:{-1,1})
                    for(int Light=0;Light<4;++Light)
                        Lamp(Side*(15+8*Light),0,6,4,FLinearColor(.08f,1.f,.26f));
                const FLinearColor Lens=Deviation<-.75 ? FLinearColor(1.f,.035f,.01f) : FLinearColor(1.f,.54f,.025f);
                for(int Row=-5;Row<=5;++Row)
                    Lamp(0,Row-38.*Deviation,2.*FMath::Sqrt(31.-Row*Row),1.25,Lens);
                FSlateDrawElement::MakeText(Elements,Layer+6,
                    Geometry.ToPaintGeometry(FVector2D(130,20),FSlateLayoutTransform(Datum+FVector2D(-42,49))),
                    FString(TEXT("CALL THE BALL")),FCoreStyle::GetDefaultFontStyle("Bold",9),
                    ESlateDrawEffect::None,FLinearColor::White);
            }
            const FVector Aim=Assigned->Approach()>0 || !Assigned->Cleared()
                ? Deck->ApproachPoint(Assigned->Approach())+Assigned->Offset()
                : Assigned->Final()?Deck->EndPoint():Start;
            FVector2D Point;
            if(Project(Carrier,Aim,Point)) Label(Point,FString::Printf(TEXT("LAND %hs"),Deck->GetName()));
        }
        bool HasHoops = false;
        // Far to near, matching the foreground translucent legacy frames.
        for (int32 Index = Deck->NumHoops()-1; Index >= 0; --Index)
        {
            FVector Corners[4];
            if (!Deck->GetILSHoopCorners(Index, Corners)) continue;
            const FVector Center = (Corners[0]+Corners[2])*.5;
            const FVector Target = FMath::Lerp(Deck->EndPoint(),Start,double(Index+1)/Deck->NumHoops());
            if (Assigned && Assigned->GetDeck()==Deck && Assigned->IsLocalCircuit())
                for (auto& Corner : Corners) Corner += Target-Center;
            HasHoops = true;
            FVector2D Points[4];
            bool InFront = true;
            for (int32 Corner = 0; Corner < 4; ++Corner)
                if (!Project(Carrier, Corners[Corner], Points[Corner])) { InFront = false; break; }
            if (!InFront) continue;
            ILSOverlay::PaintHoop(Elements, Layer+1, Geometry, Points, ILSColor,
                ILSTexture.IsValid() ? &ILSBrush : nullptr);
        }
        return HasHoops;
    };

    InboundSlot* Arrival = Player->GetInbound();
    if (Arrival && DrawDeck(Arrival->GetDeck())) return;
    // External berths use the exact same endpoint as cargo transfers. Display
    // only the selected friendly/neutral station and its nearest berth; this
    // does not grant landing clearance or create a launch/recovery deck.
    const auto* SelectedVisual=Cast<AShipActor>(SelectedTarget.Get().Get());
    Ship* SelectedStation=IsValid(SelectedVisual)?SelectedVisual->GetRuntimeShip():nullptr;
    if (SelectedStation && SelectedStation != Player && Region->GetShips().contains(SelectedStation) &&
        Player->GetClassification() == CLASSIFICATION::LCA && !SelectedStation->IsDead() &&
        !SelectedStation->IsDying() && StationServicesAI::FactionAllows(Player,SelectedStation) &&
        SelectedStation->NumFlightDecks() == 1)
    {
        auto* Bay = SelectedStation->GetFlightDeck(0);
        if (Bay && Bay->IsSharedShuttleBay())
        {
            Bay->Orient(SelectedStation);
            if (DrawDeck(Bay))
                return;
        }
    }
    if(SelectedStation && SelectedStation!=Player && Region->GetShips().contains(SelectedStation) &&
       (SelectedStation->NumFlightDecks()==0 || !Player->IsDropship() ||
           (SelectedStation->NumFlightDecks()==1 && SelectedStation->GetFlightDeck(0)->IsSharedShuttleBay())) &&
       !SelectedStation->IsDead() && !SelectedStation->IsDying() && StationServicesAI::FactionAllows(Player,SelectedStation))
    {
        FExternalBerthGuidance Best;bool Found=false;double Distance=TNumericLimits<double>::Max();int32 BerthIndex=0;
        for(int32 Index=0;Index<2;++Index)
        {
            FExternalBerthGuidance Candidate;
            if(!SelectedStation->GetExternalBerthGuidance(Index,Player->GetNavigationHullRadius(),Candidate))continue;
            const double CandidateDistance=FVector::DistSquared(Player->GetLocation(),Candidate.Berth);
            if(CandidateDistance<Distance){Best=Candidate;Distance=CandidateDistance;BerthIndex=Index;Found=true;}
        }
        if(Found)
        {
            for(int32 Index=3;Index>=0;--Index)
            {
                FVector Corners[4];Best.Corners(Index,Corners);TArray<FVector2D> Points;bool Visible=true;
                for(const FVector& Corner:Corners){FVector2D Point;if(!Project(SelectedStation,Corner,Point)){Visible=false;break;}Points.Add(Point);}
                if(!Visible)continue;Points.Add(Points[0]);
                FSlateDrawElement::MakeLines(Elements,Layer+1,Geometry.ToPaintGeometry(),Points,ESlateDrawEffect::None,ILSColor,true,1.5f);
            }
            FVector2D Point;
            if(Project(SelectedStation,Best.Berth,Point))
                FSlateDrawElement::MakeText(Elements,Layer+2,Geometry.ToPaintGeometry(FVector2D(360,20),FSlateLayoutTransform(Point+FVector2D(9,-8))),
                    FString::Printf(TEXT("BERTH %d  %hs  %.1f km"),BerthIndex+1,SelectedStation->GetName(),FMath::Sqrt(Distance)/1000),
                    FCoreStyle::GetDefaultFontStyle("Regular",10),ESlateDrawEffect::None,ILSColor);
            return;
        }
    }
    // Legacy ILS preview: without an assigned deck, show friendly/neutral recovery decks.
    ListIter<Ship> Carriers = Region->GetCarriers();
    while (++Carriers)
    {
        Ship* Carrier = Carriers.value();
        if (!Carrier || (Carrier->GetIFF() != Player->GetIFF() && Carrier->GetIFF() != 0)) continue;
        for (int32 Index = 0; Index < Carrier->NumFlightDecks(); ++Index)
            DrawDeck(Carrier->GetFlightDeck(Index));
    }
}
