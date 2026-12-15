#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionLaunchBayComponent.h"
#include "OrionOfficerQuarters.h"
#include "Camera/CameraActor.h"
#include "Components/PointLightComponent.h"
#include "Engine/PointLight.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "TimerManager.h"

// In an isolated Entry world, inspect either native prop fronts or actual baked room placements.
static FAutoConsoleCommandWithWorld OrionFitReview(TEXT("Orion.FitReview"),
    TEXT("Read Saved/OrionFitReview.csv and capture the listed stations."),
    FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
    {
        if (!World || !World->IsGameWorld() || !World->GetMapName().EndsWith(TEXT("Entry"))) return;
        auto* PC = World->GetFirstPlayerController();
        if (!PC) return;
        struct FShots
        {
            TArray<FString> Rows;
            FTimerHandle Timer;
            TWeakObjectPtr<AOrionOfficerQuarters> Room;
            int32 Step = 0;
        };
        auto Shots = MakeShared<FShots>();
        FFileHelper::LoadFileToStringArray(Shots->Rows, *(FPaths::ProjectSavedDir()/TEXT("OrionFitReview.csv")));
        auto* Cam = World->SpawnActor<ACameraActor>();
        auto* Lamp = World->SpawnActor<APointLight>();
        if (!Lamp || !Cam) return;
        auto* Bulb = CastChecked<UPointLightComponent>(Lamp->GetLightComponent());
        Bulb->SetMobility(EComponentMobility::Movable);
        Bulb->SetIntensity(5000.f);
        Bulb->SetAttenuationRadius(1500.f);
        PC->SetViewTarget(Cam);
        World->GetTimerManager().SetTimer(Shots->Timer, FTimerDelegate::CreateWeakLambda(Cam, [World, Cam, Lamp, Shots]()
        {
            if (Shots->Step / 2 >= Shots->Rows.Num())
            {
                World->GetTimerManager().ClearTimer(Shots->Timer);
                return;
            }
            TArray<FString> Data;
            Shots->Rows[Shots->Step / 2].ParseIntoArray(Data, TEXT(","));
            const int32 Step = Shots->Step++;
            if (Data.Num() != 9) return;
            if (Step % 2)
            {
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                    FPaths::ProjectSavedDir() / (TEXT("Fit_") + Data[0] + TEXT(".png"))), false, false);
                return;
            }
            if (Shots->Room.IsValid()) Shots->Room->Destroy();
            const FVector Eye(FCString::Atod(*Data[3]), FCString::Atod(*Data[4]), FCString::Atod(*Data[5]));
            const FVector Aim(FCString::Atod(*Data[6]), FCString::Atod(*Data[7]), FCString::Atod(*Data[8]));
            Cam->SetActorLocationAndRotation(Eye, (Aim - Eye).Rotation());
            Lamp->SetActorLocation(Eye + FVector(0,0,65));
            const int32 Index = FCString::Atoi(*Data[2]);
            TSubclassOf<AOrionOfficerQuarters> Type = AOrionOfficerQuarters::StaticClass();
            TArray<FOrionQuarterProp> Props;
            if (Index < 0)
            {
                int32 N = -2;
                for (const TCHAR* Mesh : {TEXT("ServiceRack"), TEXT("TransitBench"), TEXT("FlightMaintenanceBench"),
                    TEXT("StraightConsole"), TEXT("ClinicalDisposalBin")})
                {
                    auto& P = Props.AddDefaulted_GetRef();
                    P.Mesh = LoadObject<UStaticMesh>(nullptr, *(FString(TEXT("/Game/Models/Orion/RoomEquipment/SM_Orion")) + Mesh));
                    P.Transform = FTransform(FVector(N++ * 172.,0,0));
                }
            }
            else
            {
                auto* Section = LoadObject<UOrionRoomSection>(nullptr, *Data[1]);
                if (!Section || !Section->Rooms.IsValidIndex(Index)) return;
                const auto& Placement = Section->Rooms[Index];
                Type = Placement.RoomClass;
                Props = Placement.Furnishings;
            }
            auto* Room = World->SpawnActorDeferred<AOrionOfficerQuarters>(Type, FTransform::Identity,
                nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
            if (!Room) return;
            Room->Furnishings = MoveTemp(Props);
            Room->FinishSpawning(FTransform::Identity);
            Shots->Room = Room;
        }), 1.25f, true);
    }));
#endif
