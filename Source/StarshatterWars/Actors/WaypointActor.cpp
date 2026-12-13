#include "WaypointActor.h"
#include "WaypointArrival.h"
#include "ProceduralMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "Components/SphereComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"
namespace
{
float WaypointPulse()
{
    // Real-time phase keeps accelerated travel from turning this into a strobe.
    return float(.875+.125*FMath::Sin(2.0*PI*FMath::Fmod(FPlatformTime::Seconds(),2.2)/2.2));
}
}
AWaypointActor::AWaypointActor()
{
    PrimaryActorTick.bCanEverTick = true;
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("WaypointRoot"));
    ArrivalSphere = CreateDefaultSubobject<USphereComponent>(TEXT("ArrivalSphere"));
    ArrivalSphere->SetupAttachment(RootComponent);
    ArrivalSphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ArrivalSphere->SetGenerateOverlapEvents(false);
    ArrivalSphere->SetHiddenInGame(true);
    ArrivalSphere->SetSphereRadius(0.0f, false);
    WaypointMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("WaypointMesh"));
    WaypointMesh->SetupAttachment(RootComponent);
    WaypointMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    WaypointMesh->SetGenerateOverlapEvents(false);
    WaypointMesh->SetCastShadow(false);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    if (Sphere.Succeeded()) WaypointMesh->SetStaticMesh(Sphere.Object);
    WaypointMesh->SetVisibility(false);WaypointMesh->SetHiddenInGame(true);
    WaypointMarker=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("WaypointMarker"));WaypointMarker->SetupAttachment(RootComponent);WaypointMarker->SetCollisionEnabled(ECollisionEnabled::NoCollision);WaypointMarker->SetGenerateOverlapEvents(false);WaypointMarker->SetCastShadow(false);
    WaypointLabel=CreateDefaultSubobject<UTextRenderComponent>(TEXT("WaypointLabel"));WaypointLabel->SetupAttachment(RootComponent);WaypointLabel->SetHorizontalAlignment(EHTA_Center);WaypointLabel->SetVerticalAlignment(EVRTA_TextCenter);WaypointLabel->SetWorldSize(28);WaypointLabel->SetTextRenderColor(FColor(65,255,130));WaypointLabel->SetCastShadow(false);
    // Kept for Blueprint compatibility; the new marker owns the visible shape.
    // Visible for authoring, hidden in gameplay along with its owning actor.
    SetActorHiddenInGame(true);
    SetActorEnableCollision(false);
    bReplicates = false;
    Tags.Add(TEXT("MissionNavigationTarget"));
}

double AWaypointActor::LegacyArrivalRadius(double HullRadius)
{
    return LegacyWaypointArrival::Radius(HullRadius);
}
void AWaypointActor::SetArrivalHullRadius(double HullRadius)
{
    ArrivalRadiusMeters = LegacyArrivalRadius(HullRadius);
    // Display-only volume. Simulation arrival never depends on UE overlaps.
    if (ArrivalSphere) ArrivalSphere->SetSphereRadius(float(ArrivalRadiusMeters), false);
}

FString AWaypointActor::CompactLabel() const{if (!NamedLocationType.IsEmpty()) return Description; return SectorName.IsEmpty()?FString::Printf(TEXT("NAV %02d"),WaypointIndex):FString::Printf(TEXT("NAV %02d\n%s"),WaypointIndex,*SectorName);}
void AWaypointActor::BuildPlumbob(TArray<FVector>& V, TArray<int32>& T, TArray<FVector>& N,
    TArray<FVector2D>& UV, TArray<FLinearColor>& C, double H, double W)
{
    // Each face of the central box opens into one straight arm of the navigation cross.
    constexpr int32 VertexCount = 6 * 4 * (4 + 3);
    V.Reset(VertexCount);
    T.Reset(6 * 4 * (6 + 3));
    N.Reset(VertexCount);
    UV.Reset(VertexCount);
    C.Reset(VertexCount);
    const FVector Radius(W * .5, W * .5, H * .5);
    constexpr double ArmHalfWidth = .155;
    constexpr double Shoulder = .68;
    const FVector Core = Radius * ArmHalfWidth;
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        const int32 U = (Axis + 1) % 3;
        const int32 B = (Axis + 2) % 3;
        for (int32 Sign : {-1, 1})
        {
            FVector Tip = FVector::ZeroVector;
            Tip[Axis] = Sign * Radius[Axis];
            FVector Rim[4];
            for (int32 I = 0; I < 4; ++I)
            {
                Rim[I][Axis] = Sign * Core[Axis];
                Rim[I][U] = (I == 0 || I == 3) ? -Core[U] : Core[U];
                Rim[I][B] = (I < 2 ? -Sign : Sign) * Core[B];
            }
            for (int32 I = 0; I < 4; ++I)
            {
                const FVector& A = Rim[I];
                const FVector& D = Rim[(I + 1) % 4];
                const FVector Offset = Tip * (Shoulder - ArmHalfWidth);
                const FVector OuterA = A + Offset;
                const FVector OuterD = D + Offset;
                const float Shade = .55f + .12f * I;
                const FLinearColor Color(Shade, Shade, Shade, 1);
                const FVector SideNormal = FVector::CrossProduct(D - A, Offset).GetSafeNormal();
                const int32 Base = V.Num();
                V.Append({A, D, OuterD, OuterA});
                UV.Append({FVector2D(0, 0), FVector2D(1, 0), FVector2D(1, 1), FVector2D(0, 1)});
                N.Append({SideNormal, SideNormal, SideNormal, SideNormal});
                C.Append({Color, Color, Color, Color});
                T.Append({Base, Base+1, Base+2, Base, Base+2, Base+3});

                const FVector Normal = FVector::CrossProduct(OuterA - Tip, OuterD - Tip).GetSafeNormal();
                const int32 Start = V.Num();
                V.Append({Tip, OuterA, OuterD});
                UV.Append({FVector2D(.5, 0), FVector2D(0, 1), FVector2D(1, 1)});
                for (int32 J = 0; J < 3; ++J)
                {
                    N.Add(Normal);
                    C.Add(Color);
                    T.Add(Start + J);
                }
            }
        }
    }
}
void AWaypointActor::RebuildMarker(){TArray<FVector> V,N;TArray<int32>T;TArray<FVector2D>UV;TArray<FLinearColor>C;TArray<FProcMeshTangent>Tangents;BuildPlumbob(V,T,N,UV,C,MarkerHeight,MarkerWidth);WaypointMarker->CreateMeshSection_LinearColor(0,V,T,N,UV,C,Tangents,false);WaypointLabel->SetRelativeLocation(FVector(0,0,-MarkerHeight*.5-44));WaypointMesh->SetVisibility(false);WaypointMesh->SetHiddenInGame(true);}
void AWaypointActor::OnConstruction(const FTransform& T){Super::OnConstruction(T);RebuildMarker();RefreshAppearance(!IsHidden());}
void AWaypointActor::RefreshAppearance(bool Visible){
 SetActorHiddenInGame(!Visible);SetActorEnableCollision(false);WaypointMesh->SetVisibility(false);WaypointMesh->SetHiddenInGame(true);
 WaypointLabel->SetText(FText::FromString(CompactLabel()));WaypointLabel->SetVisibility(Visible && bShowWorldLabel);WaypointMarker->SetVisibility(Visible);
 if(!MarkerMaterial){if(auto* Base=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Models/Waypoint/M_WaypointMarker.M_WaypointMarker"))){MarkerMaterial=UMaterialInstanceDynamic::Create(Base,this);WaypointMarker->SetMaterial(0,MarkerMaterial);}}
 if(MarkerMaterial){MarkerMaterial->SetVectorParameterValue(TEXT("MarkerColor"),FLinearColor(.18f,1.f,.4f));MarkerMaterial->SetScalarParameterValue(TEXT("Intensity"),(bNextWaypoint?2.5f:1.2f)*WaypointPulse());MarkerMaterial->SetScalarParameterValue(TEXT("Opacity"),bNextWaypoint?.85f:.35f);}
 WaypointLabel->SetTextRenderColor(bNextWaypoint?FColor(125,255,175):FColor(50,150,85));
}
void AWaypointActor::Tick(float Delta){Super::Tick(Delta);if(IsHidden())return;WaypointMarker->AddLocalRotation(FRotator(0,10*Delta,0));if(MarkerMaterial)MarkerMaterial->SetScalarParameterValue(TEXT("Intensity"),(bNextWaypoint?2.5f:1.2f)*WaypointPulse());if(auto* W=GetWorld())if(auto* PC=W->GetFirstPlayerController())if(PC->PlayerCameraManager)WaypointLabel->SetWorldRotation((PC->PlayerCameraManager->GetCameraLocation()-WaypointLabel->GetComponentLocation()).Rotation());}
