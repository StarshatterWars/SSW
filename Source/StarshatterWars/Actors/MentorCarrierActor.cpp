#include "MentorCarrierActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "FlightDeck.h"
#include "Ship.h"
#include "UObject/ConstructorHelpers.h"

AMentorCarrierActor::AMentorCarrierActor()
{
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Hull(TEXT("/Game/Models/Mentor/SM_Mentor.SM_Mentor"));
    HullMesh->SetStaticMesh(Hull.Object);
    // The FBX is bow +X. Cancel ShipActor's legacy +90 degree rotation.
    HullMesh->SetRelativeRotation(FRotator(0,-90,0));
    SetActorScale3D(FVector::OneVector);
    for (int32 Index=0;Index<4;++Index)
    {
        AddNativeFlightDeck(Index,Index>=2);
        AddNativeHangarBay(Index);
    }
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Door(TEXT(
        "/Game/Models/Orion/LaunchBay/TransferDoors/SM_OrionLaunchTransfer_Starboard.SM_OrionLaunchTransfer_Starboard"));
    for(int32 I=0;I<6;++I)
    {
        auto* Leaf=CreateDefaultSubobject<UStaticMeshComponent>(*FString::Printf(TEXT("FlightShutter_%d"),I));
        Leaf->SetupAttachment(HullMesh);
        Leaf->SetStaticMesh(Door.Object);
        Leaf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Leaf->SetGenerateOverlapEvents(false);
        Leaf->SetCanEverAffectNavigation(false);
        Leaves.Add(Leaf);
    }
    FitDoors(false);
}

AVarkeshCarrierActor::AVarkeshCarrierActor()
{
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Hull(TEXT("/Game/Models/Varkesh/SM_Varkesh.SM_Varkesh"));
    HullMesh->SetStaticMesh(Hull.Object);
    FitDoors(true);
}

void AMentorCarrierActor::FitDoors(bool bWide)
{
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Black(TEXT("/Game/Models/Dragon/Recovery/M_ManticoreBulkheadBlack.M_ManticoreBulkheadBlack"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Red(TEXT("/Game/Models/Dragon/Recovery/M_ManticoreBulkheadRed.M_ManticoreBulkheadRed"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Orange(TEXT("/Game/Models/Dragon/Recovery/M_ManticoreBulkheadOrange.M_ManticoreBulkheadOrange"));
    const double S=bWide ? 2. : 1.;
    for(int32 I=0;I<Leaves.Num();++I)
    {
        auto* Leaf=Leaves[I].Get();
        if(!Leaf->GetStaticMesh()) continue;
        const double Side=I%2 ? -1. : 1.;
        const bool Bay=I>=4;
        const FRotator Turn(0.,Bay ? 0. : 90.,0.);
        const FBox Bounds=Leaf->GetStaticMesh()->GetBoundingBox();
        const FVector Fit=FVector((Bay ? 94. : 73.)*S,2.,Bay ? 44. : 55.)/Bounds.GetSize();
        const double End=I<2 ? (bWide ? -446. : -416.) : (bWide ? 550. : 416.);
        const FVector Center=Bay ? FVector(87.*S,Side*78.*S,22.) : FVector(End,Side*36.5*S,27.5);
        Closed[I]=Center-Turn.RotateVector(Bounds.GetCenter()*Fit);
        Slide[I]=Bay ? FVector(-96.*S,0.,0.) : FVector(0.,Side*75.*S,0.);
        Leaf->SetRelativeTransform(FTransform(Turn,Closed[I],Fit));
        if(bWide)
        {
            Leaf->SetMaterialByName(TEXT("Armor"),Black.Object);
            Leaf->SetMaterialByName(TEXT("Recess"),Red.Object);
            Leaf->SetMaterialByName(TEXT("Titanium"),Orange.Object);
        }
    }
}

void AMentorCarrierActor::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
    Ship* Hull=GetRuntimeShip();
    if(!Hull || Hull->NumFlightDecks()<4) return;
    bool Arriving=false, Departing=false;
    bool Bay[2]={};
    for(int32 I=0;I<2;++I)
    {
        auto* Out=Hull->GetFlightDeck(I);
        auto* In=Hull->GetFlightDeck(I+2);
        if(!Out || !In) continue;
        const bool InUse=In->GetShip(0) || In->GetRecoveryQueue().size()>0;
        const bool Taxi=Out->GetShip(0) && Out->State(0)!=FlightDeck::READY;
        Arriving|=InUse;
        Departing|=Taxi;
        Bay[I]=InUse || Taxi;
    }
    for(int32 I=0;I<Leaves.Num();++I)
    {
        const bool Needed=I<2 ? Arriving : I<4 ? Arriving || Departing : Bay[I-4];
        Hold[I]=Needed ? 4.f : FMath::Max(0.f,Hold[I]-DeltaTime);
        const float Next=FMath::Clamp(Open[I]+(Hold[I]>0.f ? 1.f : -1.f)*DeltaTime*.5f,0.f,1.f);
        if(Next==Open[I]) continue;
        Open[I]=Next;
        Leaves[I]->SetRelativeLocation(Closed[I]+Slide[I]*FMath::SmoothStep(0.f,1.f,Next));
    }
}
