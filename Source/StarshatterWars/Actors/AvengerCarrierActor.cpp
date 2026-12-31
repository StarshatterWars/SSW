#include "AvengerCarrierActor.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "FlightDeck.h"
#include "CarrierFlightDeckComponent.h"
#include "FlightDeckShield.h"
#include "Engine/World.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "UObject/ConstructorHelpers.h"

AThroughDeckCarrierActor::AThroughDeckCarrierActor()
{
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
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Rail(TEXT("/Game/Models/Orion/LaunchBay/SM_OrionCatapult.SM_OrionCatapult"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sled(TEXT("/Game/Models/Orion/LaunchBay/SM_OrionGreyhound.SM_OrionGreyhound"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Panel(TEXT("/Engine/BasicShapes/Cube.Cube"));
    for(int32 Lane=0;Lane<2;++Lane)
    {
        auto Mount=[&](const TCHAR* Part,UStaticMesh* Mesh)
        {
            auto* Component=CreateDefaultSubobject<UStaticMeshComponent>(*FString::Printf(TEXT("Cat%d_%s"),Lane,Part));
            Component->SetupAttachment(HullMesh);
            Component->SetStaticMesh(Mesh);
            Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Component->SetGenerateOverlapEvents(false);
            Component->SetCanEverAffectNavigation(false);
            return Component;
        };
        Gear[Lane].Track=Mount(TEXT("Rail"),Rail.Object);
        Gear[Lane].Sled=Mount(TEXT("Greyhound"),Sled.Object);
        Gear[Lane].Shield=Mount(TEXT("BlastDeflector"),Panel.Object);
    }
    SternRegistry=CreateDefaultSubobject<UTextRenderComponent>(TEXT("RecoveryRegistry"));
    SternRegistry->SetupAttachment(HullMesh);
    SternRegistry->SetHorizontalAlignment(EHTA_Center);
    SternRegistry->SetVerticalAlignment(EVRTA_TextCenter);
    SternRegistry->SetRelativeRotation(FRotator(0,180,0));
    SternRegistry->SetTextRenderColor(FColor(240,246,255));
    SternRegistry->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SternRegistry->SetCanEverAffectNavigation(false);
    SternRegistry->SetCastShadow(false);
    SternRegistry->SetText(FText::GetEmpty());
    static ConstructorHelpers::FObjectFinder<UStaticMesh> PlaneMesh(TEXT("/Engine/BasicShapes/Plane.Plane"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Ripple(
        TEXT("/Game/ThirdPerson/OrionRecoveryArt/M_OrionBayPassageRipple.M_OrionBayPassageRipple"));
    FieldPlane=PlaneMesh.Object;
    PassageMaterial=Ripple.Object;
    // Both hulls use native +X ports and the inherited ship FX systems.
    bEnableNavLights=true;
    bEnableThrusterEmitters=true;
}

AAvengerCarrierActor::AAvengerCarrierActor()
{
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Hull(TEXT("/Game/Models/Mentor/SM_Mentor.SM_Mentor"));
    HullMesh->SetStaticMesh(Hull.Object);
    FitDoors(false);
}

void AThroughDeckCarrierActor::FitDoors(bool bWide)
{
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Black(TEXT("/Game/Models/Dragon/Recovery/M_ManticoreBulkheadBlack.M_ManticoreBulkheadBlack"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Red(TEXT("/Game/Models/Dragon/Recovery/M_ManticoreBulkheadRed.M_ManticoreBulkheadRed"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Orange(TEXT("/Game/Models/Dragon/Recovery/M_ManticoreBulkheadOrange.M_ManticoreBulkheadOrange"));
    const double S=bWide ? 2. : 1.;
    bWideHull=bWide;
    SternRegistry->SetRelativeLocation(FVector(bWide ? -412.15 : -382.15,0,70.55));
    for(int32 Lane=0;Lane<2;++Lane)
    {
        auto& G=Gear[Lane];
        const double Y=(Lane ? -32. : 32.)*S;
        const double Begin=bWide ? 224. : 108.;
        const double End=bWide ? 542. : 408.;
        auto Fit=[&](UStaticMeshComponent* Part,FVector Center,FVector Size)
        {
            if(!Part->GetStaticMesh()) return;
            const FBox Bounds=Part->GetStaticMesh()->GetBoundingBox();
            const FVector Scale=Size/Bounds.GetSize().ComponentMax(FVector(.001));
            Part->SetRelativeScale3D(Scale);
            Part->SetRelativeLocation(Center-Scale*Bounds.GetCenter());
        };
        Fit(G.Track,FVector((Begin+End)*.5,Y,-.35),FVector(End-Begin,5.,.90));
        const double Nose=(bWide ? 284. : 150.)+6.;
        Fit(G.Sled,FVector(Nose,Y,.24),FVector(4.,2.2,.42));
        G.Home=G.Sled->GetRelativeLocation();
        G.Travel=End-Nose-2.;
        G.Sled->SetVisibility(false);
        G.Shield->SetVisibility(false);
        G.Shield->SetRelativeScale3D(FVector(.14,.30*S,.006));
        G.Shield->SetMaterial(0,HullMesh->GetMaterial(2));
    }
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

void AThroughDeckCarrierActor::BeginPlay()
{
    Super::BeginPlay();
    InstallPassageFields();
}

void AThroughDeckCarrierActor::InstallPassageFields()
{
    if(!Fields.IsEmpty() || GetNetMode()==NM_DedicatedServer || !FieldPlane || !PassageMaterial) return;
    Fields.SetNum(4);
    for(int32 I=0;I<4;++I)
    {
        // BeginPlay may precede binding the simulation; the permanent native
        // components exist even when the runtime deck array is still empty.
        auto* Deck=NativeFlightDecks.IsValidIndex(I) ? NativeFlightDecks[I].Get() : nullptr;
        if(!Deck) continue;
        FActorSpawnParameters Params;
        Params.Owner=this;
        auto* Field=GetWorld()->SpawnActor<AFlightDeckShield>(Params);
        if(!Field) continue;
        Fields[I]=Field;
        Field->AttachToComponent(HullMesh,FAttachmentTransformRules::KeepRelativeTransform);
        const double X=I<2 ? (bWideHull ? 553. : 419.) : (bWideHull ? -449. : -419.);
        const double Half=bWideHull ? 73. : 36.5;
        Field->SetActorRelativeLocation(FVector(X,I%2 ? -Half : Half,27.5));
        Field->SetActorRelativeRotation(FRotator(0.,90.,0.));
        Field->ConfigureOpening(FieldPlane,PassageMaterial,FVector2D(Half,27.5));
        Deck->SetPassageShield(Field);
    }
}

void AThroughDeckCarrierActor::EndPlay(const EEndPlayReason::Type Reason)
{
    for(int32 I=0;I<Fields.Num();++I)
    {
        if(NativeFlightDecks.IsValidIndex(I) && IsValid(NativeFlightDecks[I])) NativeFlightDecks[I]->SetPassageShield(nullptr);
        if(IsValid(Fields[I])) Fields[I]->Destroy();
    }
    Fields.Reset();
    Super::EndPlay(Reason);
}

void AThroughDeckCarrierActor::BindRuntimeShip(Ship* InShip)
{
    Super::BindRuntimeShip(InShip);
    if(!SternRegistry) return;
    SternRegistry->SetText(FText::GetEmpty());
    if(!InShip || !InShip->Design()) return;

    const FString Prefix=bWideHull ? TEXT("FCL") : TEXT("CVL");
    FString Number=FString(UTF8_TO_TCHAR(InShip->Registry())).TrimStartAndEnd();
    Number.RemoveFromStart(Prefix,ESearchCase::IgnoreCase);
    Number.RemoveFromStart(TEXT("-"));
    // Training scenes can supply an inventory GUID instead of a pennant.
    if(Number.IsEmpty() || !Number.IsNumeric() || Number.Len()>2)
    {
        const FString Design=UTF8_TO_TCHAR(InShip->Design()->name);
        if(Design==TEXT("Mentor")) Number=TEXT("9");
        else if(Design==TEXT("Varkesh")) Number=TEXT("19");
        else return;
    }
    const FString Name=FString(UTF8_TO_TCHAR(InShip->GetName())).TrimStartAndEnd().ToUpper();
    const FString Registry=Prefix+TEXT("-")+Number;
    SetRegistryText(Name.IsEmpty() ? Registry : Registry+TEXT("   ")+Name);
}

void AThroughDeckCarrierActor::SetRegistryText(const FString& Registry)
{
    SternRegistry->SetWorldSize(6.f);
    SternRegistry->SetText(FText::FromString(Registry));
    const FVector Size=SternRegistry->GetTextLocalSize();
    const double Fit=FMath::Min(1.,FMath::Min(112./FMath::Max(Size.Y,.01),5.5/FMath::Max(Size.Z,.01)));
    SternRegistry->SetWorldSize(static_cast<float>(6.*Fit));
}

void AThroughDeckCarrierActor::Tick(float DeltaTime)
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
        // A practice roll-through stays assigned to the recovery deck. Track
        // the bow crossing separately until release, even if the slot clears.
        auto& Lane=Gear[I];
        if(Fields.IsValidIndex(I) && IsValid(Fields[I]))
        {
            const FTransform Bow=Fields[I]->GetActorTransform();
            if(Ship* Craft=In->GetShip(0))
            {
                AShipActor* View=Craft->GetNativePresentation();
                if(View && View!=Lane.RollThrough.Get())
                {
                    Lane.RollThrough=View;
                    Lane.PreviousPoint=Bow.InverseTransformPosition(View->GetActorLocation());
                }
            }
            if(auto* View=Lane.RollThrough.Get())
            {
                const FVector Local=Bow.InverseTransformPosition(View->GetActorLocation());
                if(Fields[I]->CheckPassage(Lane.PreviousPoint,Local) || Local.Y<0. ||
                    (!In->GetShip(0) && Local.Y>180.) || FMath::Abs(Local.X)>80. || !View->GetRuntimeShip()) Lane.RollThrough.Reset();
                Lane.PreviousPoint=Local;
            }
        }
        UpdateLaunchGear(I,Out,InUse,DeltaTime);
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

void AThroughDeckCarrierActor::UpdateLaunchGear(int32 Lane,FlightDeck* Out,bool Recovering,float Seconds)
{
    auto& G=Gear[Lane];
    Ship* Fighter=Out->GetShip(0);
    const bool Locked=!Recovering && Fighter && (Out->State(0)==FlightDeck::LOCKED || Out->State(0)==FlightDeck::LAUNCH);
    if(Locked) G.Aircraft=Fighter->GetNativePresentation();
    if(Recovering || (Fighter && !Locked)) G.Aircraft.Reset();
    const double Start=bWideHull ? 284. : 150.;
    double Along=0.;
    if(auto* Plane=G.Aircraft.Get())
    {
        Along=HullMesh->GetComponentTransform().InverseTransformPosition(Plane->GetActorLocation()).X-Start;
        if(!Locked && (Along>=G.Travel || Along< -2.)) G.Aircraft.Reset();
    }
    const bool Driving=G.Aircraft.IsValid() && Along>=-1.;
    const float Next=FMath::Clamp(G.Rise+(Driving ? 1.f : -1.f)*Seconds,0.f,1.f);
    if(G.Rise!=Next || G.Shield->IsVisible()!=(Next>0))
    {
        G.Rise=Next;
        const FRotator Pitch(64.*FMath::SmoothStep(0.f,1.f,Next),0.,0.);
        const FVector Hinge(bWideHull ? 210. : 94.,(Lane ? -32. : 32.)*(bWideHull ? 2. : 1.),.01);
        G.Shield->SetRelativeLocationAndRotation(Hinge+Pitch.RotateVector(FVector(7,0,-.3)),Pitch);
        G.Shield->SetVisibility(Next>0);
    }
    const double Stroke=Driving ? FMath::Clamp(Along,0.,G.Travel) : FMath::Max(0.,G.Stroke-90.*Seconds);
    if(G.Stroke!=Stroke) G.Sled->SetRelativeLocation(G.Home+FVector(Stroke,0,0));
    G.Stroke=Stroke;
    const bool Visible=!Recovering && (Driving || Stroke>0.);
    if(G.Sled->IsVisible()!=Visible) G.Sled->SetVisibility(Visible);
}
