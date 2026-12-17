#include "OrionRoute.h"
#include "OrionLaunchBayComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/DefaultValueHelper.h"
#include "ShipActor.h"
#include "Ship.h"
#include "Sim.h"
#include "TimerManager.h"

namespace OrionRoute
{
static FString Folder() { return FPaths::ProjectSavedDir()/TEXT("Routes"); }

bool NameOK(const FString& Name)
{
    if (Name.IsEmpty() || Name.Len()>64) return false;
    for (TCHAR C : Name)
        if (!(FChar::IsAlnum(C) || C=='-' || C=='_')) return false;
    return true;
}

// Units are seconds and centimetres in the launch bay frame. Keep corners and
// height changes. A discontinuity invalidates a patrol, never bridge a teleport.
bool Patrol(const FString& Name, TArray<FVector>& Out)
{
    Out.Reset();
    if (!NameOK(Name)) return false;
    const FString Path=Folder()/(Name+TEXT(".csv"));
    if (IFileManager::Get().FileSize(*Path)>32*1024*1024) return false;
    TArray<FString> Lines;
    if (!FFileHelper::LoadFileToStringArray(Lines,*Path) || Lines.Num()<3 || Lines[0]!=Header) return false;
    TArray<FVector> Points;
    FVector Prev=FVector::ZeroVector;
    double Last=-1;
    for (int32 I=1; I<Lines.Num(); ++I)
    {
        TArray<FString> Fields;
        Lines[I].ParseIntoArray(Fields,TEXT(","),false);
        double N[4];
        if (Fields.Num()!=12) return false;
        for (int32 J=0; J<4; ++J)
            if (!FDefaultValueHelper::ParseDouble(Fields[J],N[J]) || !FMath::IsFinite(N[J])) return false;
        const FVector Point(N[1],N[2],N[3]);
        if (Point.GetAbsMax()>200000 || N[0]<0 || N[0]<=Last ||
            (I>1 && (FVector::Dist(Prev,Point)>100 || FMath::Abs(Prev.Z-Point.Z)>35))) return false;
        if (Points.IsEmpty() || FVector::Dist(Points.Last(),Point)>=65 ||
            FMath::Abs(Points.Last().Z-Point.Z)>=18) Points.Add(Point);
        Last=N[0];
        Prev=Point;
    }
    if (Points.Num()<2) return false;
    if (FVector::Dist(Points.Last(),Prev)>25) Points.Add(Prev);
    Out=MoveTemp(Points);
    return true;
}

#if !UE_BUILD_SHIPPING && !UE_SERVER
struct FTake : TSharedFromThis<FTake>
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<ACharacter> Player;
    TWeakObjectPtr<UOrionLaunchBayComponent> Frame;
    FTimerHandle Timer;
    FString Path;
    FString Rows;
    double Begin=0, Last=-1;

    void Finish()
    {
        if (World.IsValid()) World->GetTimerManager().ClearTimer(Timer);
        if (Path.IsEmpty()) return;
        const bool Saved=FFileHelper::SaveStringToFile(Rows,*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
            &IFileManager::Get(),FILEWRITE_NoReplaceExisting);
        UE_LOG(LogTemp,Display,TEXT("Orion route %s %s"),Saved?TEXT("saved"):TEXT("write failed"),*Path);
        Rows.Empty();
        Path.Reset();
    }
    void Sample()
    {
        auto* PC=World.IsValid()?World->GetFirstPlayerController():nullptr;
        if (!PC || !PC->PlayerCameraManager || !Frame.IsValid() || !Player.IsValid() ||
            PC->GetPawn()!=Player.Get() || Rows.Len()>30*1024*1024) { Finish(); return; }
        const double T=World->GetTimeSeconds()-Begin;
        if (T-Last<.001) return;
        Last=T;
        const auto B=Frame->GetComponentTransform();
        const FVector Feet=B.InverseTransformPosition(Player->GetActorLocation()-Player->GetActorUpVector()*Player->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
        const double Yaw=B.InverseTransformRotation(Player->GetActorQuat()).Rotator().Yaw;
        const auto* Cam=PC->PlayerCameraManager.Get();
        const FVector C=B.InverseTransformPosition(Cam->GetCameraLocation());
        const FRotator R=B.InverseTransformRotation(Cam->GetCameraRotation().Quaternion()).Rotator();
        Rows.Appendf(TEXT("%.6f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\n"),
            T,Feet.X,Feet.Y,Feet.Z,Yaw,C.X,C.Y,C.Z,R.Roll,R.Pitch,R.Yaw,Cam->GetFOVAngle());
    }
};
static TSharedPtr<FTake> Active;
static FAutoConsoleCommandWithWorldAndArgs Record(TEXT("Orion.Route.Start"),TEXT("Capture local feet and camera to Saved/Routes/<name>.csv"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args,UWorld* W)
    {
        if (!W || !W->IsGameWorld() || W->GetNetMode()!=NM_Standalone || Args.Num()!=1 || !NameOK(Args[0])) return;
        if (Active && Active->World.IsValid() && !Active->Path.IsEmpty()) return;
        auto* PC=W->GetFirstPlayerController();
        auto* Pawn=PC?Cast<ACharacter>(PC->GetPawn()):nullptr;
        auto* S=Sim::GetSim();
        auto* Pilot=S?S->GetPlayerShip():nullptr;
        auto* Host=Pilot?Pilot->GetCarrier():nullptr;
        auto* Actor=Host?Host->GetNativePresentation():nullptr;
        auto* Bay=Actor?Actor->FindComponentByClass<UOrionLaunchBayComponent>():nullptr;
        if (!Pawn || !Pawn->ActorHasTag(TEXT("OrionReadyingPawn")) || !Bay || Bay->GetWorld()!=W) return;
        const FString File=Folder()/(Args[0]+TEXT(".csv"));
        if (FPaths::FileExists(File)) { UE_LOG(LogTemp,Display,TEXT("Choose a new route name")); return; }
        IFileManager::Get().MakeDirectory(*Folder(),true);
        Active=MakeShared<FTake>();
        Active->World=W; Active->Player=Pawn; Active->Frame=Bay;
        Active->Begin=W->GetTimeSeconds(); Active->Rows=FString(Header)+TEXT("\n"); Active->Path=File;
        FTimerManagerTimerParameters Params;
        Params.bLoop=true;
        Params.bMaxOncePerFrame=true;
        W->GetTimerManager().SetTimer(Active->Timer,FTimerDelegate::CreateSP(Active.ToSharedRef(),&FTake::Sample),1.f/30.f,Params);
        UE_LOG(LogTemp,Display,TEXT("Recording Orion route %s"),*File);
    }));
static FAutoConsoleCommand Stop(TEXT("Orion.Route.Stop"),TEXT("Save current camera and patrol take"),
    FConsoleCommandDelegate::CreateLambda([](){ if (Active) { Active->Finish(); Active.Reset(); } }));
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionRouteTest,"Starshatter.Presentation.Orion.RecordedRoute",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOrionRouteTest::RunTest(const FString&)
{
    TestFalse(TEXT("No traversal"),OrionRoute::NameOK(TEXT("../Take")));
    const FString Take=FGuid::NewGuid().ToString(EGuidFormats::Digits);
    IFileManager::Get().MakeDirectory(*OrionRoute::Folder(),true);
    const FString File=OrionRoute::Folder()/(Take+TEXT(".csv"));
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*File); };
    const FString Sample=FString(OrionRoute::Header)+TEXT("\n0,0,0,0,0,0,0,170,0,0,0,90\n.03,2,0,0,0,0,0,170,0,0,90,90\n.6,75,0,0,0,0,0,170,0,0,90,90\n1,75,60,0,0,0,0,170,0,0,120,90\n");
    TArray<FVector> Result;
    if (!FFileHelper::SaveStringToFile(Sample,*File)) return false;
    TestTrue(TEXT("Feet retained independently of camera"),OrionRoute::Patrol(Take,Result) &&
        Result.Num()==3 && Result.Last().Equals(FVector(75,60,0)));
    if (!FFileHelper::SaveStringToFile(Sample+TEXT("2,450,0,0,0,0,0,170,0,0,90,90\n"),*File)) return false;
    TestTrue(TEXT("Reject a teleport without leaving partial patrol points"),!OrionRoute::Patrol(Take,Result) && Result.IsEmpty());
    return !HasAnyErrors();
}
#endif
