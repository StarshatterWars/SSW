#pragma once

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

class FShipOverviewCompass
{
public:
    ~FShipOverviewCompass()
    {
        if (AActor* Actor = CompassActor.Get())
            Actor->Destroy();
    }

    void Show(AActor& Ship, double Heading, double Pitch)
    {
        if (UWorld* World = Ship.GetWorld(); !World || World->IsNetMode(NM_DedicatedServer))
            return;
        if (!CompassActor.IsValid() || CompassActor->GetAttachParentActor() != &Ship)
        {
            if (AActor* Old = CompassActor.Get())
                Old->Destroy();
            if (!Mount(Ship))
                return;
        }

        if (CompassActor->IsHidden())
            CompassActor->SetActorHiddenInGame(false);
        if (!FMath::IsNearlyEqual(LastHeading, Heading, .002))
        {
            const FQuat Turn(FVector::UpVector, PI - Heading);
            Ring->SetRelativeRotation(Turn * HorizontalFrame());
            LastHeading = Heading;
        }
        if (!FMath::IsNearlyEqual(LastPitch, Pitch, .002))
        {
            const FQuat Turn(FVector::RightVector, -Pitch);
            PitchRing->SetRelativeRotation(Turn * FRotator(0.f, -90.f, 0.f).Quaternion());
            LastPitch = Pitch;
        }
    }

    void Hide()
    {
        if (AActor* Actor = CompassActor.Get(); Actor && !Actor->IsHidden())
            Actor->SetActorHiddenInGame(true);
    }

    AActor* GetActor() const { return CompassActor.Get(); }

private:
    static FQuat HorizontalFrame()
    {
        // The original azimuth quad is in XZ. Map its top edge onto ship forward.
        return FRotationMatrix::MakeFromXY(FVector::RightVector, FVector::UpVector).ToQuat();
    }

    bool Mount(AActor& Ship)
    {
        USceneComponent* ShipCenter = Ship.GetRootComponent();
        if (!ShipCenter)
            return false;

        FActorSpawnParameters Params;
        Params.Owner = &Ship;
        Params.ObjectFlags |= RF_Transient;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        AActor* Actor = Ship.GetWorld()->SpawnActor<AActor>(Params);
        if (!Actor)
            return false;

        auto* Root = NewObject<USceneComponent>(Actor, TEXT("CompassCenter"));
        Root->SetMobility(EComponentMobility::Movable);
        Actor->SetRootComponent(Root);
        Actor->AddInstanceComponent(Root);
        Root->RegisterComponent();
        Root->AttachToComponent(ShipCenter, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
        Root->SetAbsolute(false, false, true);
        Root->SetWorldScale3D(FVector::OneVector);
        Actor->SetActorEnableCollision(false);
        Actor->SetActorHiddenInGame(true);

        const auto AddMesh = [Actor, Root](const TCHAR* Name)
        {
            const FString Path = FString::Printf(TEXT("/Game/Models/Overview/%s.%s"), Name, Name);
            UStaticMesh* Asset = LoadObject<UStaticMesh>(nullptr, *Path);
            if (!Asset)
                return static_cast<UStaticMeshComponent*>(nullptr);

            auto* Mesh = NewObject<UStaticMeshComponent>(Actor, FName(Name));
            Mesh->SetMobility(EComponentMobility::Movable);
            Mesh->SetupAttachment(Root);
            Mesh->SetStaticMesh(Asset);
            Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Mesh->SetGenerateOverlapEvents(false);
            Mesh->SetCastShadow(false);
            Mesh->SetCanEverAffectNavigation(false);
            Actor->AddInstanceComponent(Mesh);
            Mesh->RegisterComponent();
            return Mesh;
        };

        Ring = AddMesh(TEXT("SM_CompassRing"));
        PitchRing = AddMesh(TEXT("SM_PitchRing"));
        auto* Pointer = AddMesh(TEXT("SM_CompassPointer"));
        if (!Ring.IsValid() || !PitchRing.IsValid() || !Pointer)
        {
            Actor->Destroy();
            return false;
        }
        Pointer->SetRelativeLocation(FVector(0, 0, .25));
        Pointer->SetRelativeRotation(HorizontalFrame());
        CompassActor = Actor;
        LastHeading = DBL_MAX;
        LastPitch = DBL_MAX;
        return true;
    }

    TWeakObjectPtr<AActor> CompassActor;
    TWeakObjectPtr<UStaticMeshComponent> Ring;
    TWeakObjectPtr<UStaticMeshComponent> PitchRing;
    double LastHeading = DBL_MAX;
    double LastPitch = DBL_MAX;
};
