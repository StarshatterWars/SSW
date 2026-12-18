#include "MeshScaleSubsystem.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMeshActor.h"
#include "PlanetActor.h"
#include "GasGiantActor.h"
#include "Engine/World.h"
#include "InstancedStaticMeshDelegates.h"

namespace SSWMeshScale
{
    // World scale, not distance from the origin. Retain zero and negative axes.
    constexpr double Standard = 100000.;
    constexpr double Astronomical = 1.e12;
    static double Limit(const UMeshComponent& Mesh)
    {
        // Only classify exceptional scales. Solar system orbit rings and sky
        // spheres use astronomical dimensions, including Blueprint subclasses.
        for (const AActor* Owner=Mesh.GetOwner(); Owner; Owner=Owner->GetAttachParentActor())
        {
            if (Owner->IsA<APlanetActor>() || Owner->IsA<AGasGiantActor>() ||
                Owner->GetName().StartsWith(TEXT("StarfieldSphere"))) return Astronomical;
            const FString Name=Owner->GetClass()->GetName();
            if (Name.Contains(TEXT("Planet")) || Name.Contains(TEXT("StarActor")) ||
                Name.Contains(TEXT("Sky")) || Name.Contains(TEXT("Orbit")) ||
                Name.Contains(TEXT("WorldScape")) || Name.Contains(TEXT("SystemSceneBuilder")))
                return Astronomical;
        }
        return Standard;
    }
    static FVector Bound(FVector Scale, double Max)
    {
        for(int I=0;I<3;++I)
            if(!FMath::IsFinite(Scale[I])) Scale[I]=1.;
        const double Peak=Scale.GetAbsMax();
        // Absurd exponents indicate corrupt input. Unit scale is safer than
        // stretching a small part to the entire permitted size.
        if (Peak>Astronomical)
        {
            for(int I=0;I<3;++I)
                if(FMath::Abs(Scale[I])>Astronomical) Scale[I]=Scale[I]<0.?-1.:1.;
        }
        const double Largest=Scale.GetAbsMax();
        if (Largest>Max) Scale*=Max/Largest;
        return Scale;
    }
    static bool Normal(const FVector& Scale)
    {
        return !Scale.ContainsNaN() && Scale.GetAbsMax()<=Standard;
    }
}

void UMeshScaleSubsystem::CheckMesh(USceneComponent* Component,EUpdateTransformFlags,ETeleportType)
{
    const FVector Scale=Component->GetComponentScale();
    if (SSWMeshScale::Normal(Scale) || !IsInGameThread() || bCorrecting) return;
    const FVector Safe=SSWMeshScale::Bound(Scale,SSWMeshScale::Limit(*CastChecked<UMeshComponent>(Component)));
    if (Scale==Safe) return;
    TGuardValue<bool> Guard(bCorrecting,true);
    UE_LOG(LogTemp,Warning,TEXT("[MeshScale] %s world scale %s corrected to %s"),*Component->GetPathName(),*Scale.ToString(),*Safe.ToString());
    Component->SetWorldScale3D(Safe);
}

void UMeshScaleSubsystem::CheckInstance(UInstancedStaticMeshComponent* Mesh,int32 Index)
{
    FTransform T;
    if(!Mesh->GetInstanceTransform(Index,T,false)) return;
    const FVector Scale=T.GetScale3D();
    if(SSWMeshScale::Normal(Scale))return;
    const FVector Safe=SSWMeshScale::Bound(Scale,SSWMeshScale::Limit(*Mesh));
    if(Scale==Safe)return;
    T.SetScale3D(Safe);
    Mesh->UpdateInstanceTransform(Index,T,false,true,true);
    UE_LOG(LogTemp,Warning,TEXT("[MeshScale] Corrected instance %d of %s"),Index,*Mesh->GetPathName());
}

void UMeshScaleSubsystem::Watch(UActorComponent* Component)
{
    auto* Mesh=Cast<UMeshComponent>(Component);
    if(!Mesh || !IsInGameThread() || Mesh->GetWorld()!=GetWorld() || Mesh->TransformUpdated.IsBoundToObject(this))return;
    Mesh->TransformUpdated.AddUObject(this,&UMeshScaleSubsystem::CheckMesh);
    CheckMesh(Mesh,EUpdateTransformFlags::None,ETeleportType::None);
    if(auto* Batch=Cast<UInstancedStaticMeshComponent>(Mesh))
        for(int32 I=0;I<Batch->GetInstanceCount();++I) CheckInstance(Batch,I);
}

void UMeshScaleSubsystem::WatchActor(AActor* Actor)
{
    if (IsValid(Actor))
        for(auto* Mesh:TInlineComponentArray<UMeshComponent*>(Actor)) Watch(Mesh);
}

void UMeshScaleSubsystem::WatchLevel(ULevel* Level,UWorld* World)
{
    if(Level && World==GetWorld())
        for(AActor* Actor:Level->Actors) WatchActor(Actor);
}

void UMeshScaleSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Spawn=GetWorld()->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateUObject(this,&UMeshScaleSubsystem::WatchActor));
    FWorldDelegates::LevelAddedToWorld.AddUObject(this,&UMeshScaleSubsystem::WatchLevel);
    UActorComponent::GlobalCreatePhysicsDelegate.AddUObject(this,&UMeshScaleSubsystem::Watch);
    using FISM=FInstancedStaticMeshDelegates;
    FISM::OnInstanceIndexUpdated.AddWeakLambda(this,[this](UInstancedStaticMeshComponent* Mesh,TArrayView<const FISM::FInstanceIndexUpdateData> Changes)
    {
        if(!IsInGameThread() || Mesh->GetWorld()!=GetWorld())return;
        for(const auto& Change:Changes)
            if(Change.Type==FISM::EInstanceIndexUpdateType::Added) CheckInstance(Mesh,Change.Index);
    });
}

void UMeshScaleSubsystem::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    for(ULevel* Level:World.GetLevels())WatchLevel(Level,&World);
}

void UMeshScaleSubsystem::Deinitialize()
{
    GetWorld()->RemoveOnActorSpawnedHandler(Spawn);
    FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
    UActorComponent::GlobalCreatePhysicsDelegate.RemoveAll(this);
    FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.RemoveAll(this);
    Super::Deinitialize();
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "../Tests/ScopedTestWorldContext.h"
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshScaleGuardTest,"Starshatter.Rendering.MeshScaleGuard",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshScaleGuardTest::RunTest(const FString&)
{
    using namespace SSWMeshScale;
    const FVector CrashScale(1.0839363964856446e37);
    TestTrue(TEXT("Lumen crash magnitude returns to unit scale"),Bound(CrashScale,Standard)==FVector::OneVector);
    const FVector Tiny(-.00005,0,500);
    TestTrue(TEXT("Mirrored, hidden and tiny axes remain intact"),Bound(Tiny,Standard)==Tiny);
    TestTrue(TEXT("Clamping preserves proportions"),Bound(FVector(2*Standard,-Standard,0),Standard)==FVector(Standard,-.5*Standard,0));
    TestTrue(TEXT("Orbit rings retain large scales"),Bound(FVector(1.e9),Astronomical)==FVector(1.e9));
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true);
    if (!TestNotNull(TEXT("Mesh test world"),World))return false;
    FScopedSSWTestWorldContext Context(World);
    AStaticMeshActor* Actor=World->SpawnActor<AStaticMeshActor>();
    if(Actor)
    {
        auto* Mesh=Actor->GetStaticMeshComponent();
        Mesh->SetMobility(EComponentMobility::Movable);
        AddExpectedMessage(TEXT("[MeshScale]"),ELogVerbosity::Warning,EAutomationExpectedMessageFlags::Contains,2,false);
        Mesh->SetWorldScale3D(CrashScale);
        TestTrue(TEXT("Bad runtime scale is intercepted"),Mesh->GetComponentScale()==FVector::OneVector);
        Mesh->SetWorldScale3D(Tiny);
        TestTrue(TEXT("Ordinary transform updates still work"),Mesh->GetComponentScale().Equals(Tiny));
        auto* Batch=NewObject<UInstancedStaticMeshComponent>(Actor);
        Batch->RegisterComponent();
        int32 Index=Batch->AddInstance(FTransform(FQuat::Identity,FVector::ZeroVector,FVector(2*Standard)));
        FTransform Result;
        TestTrue(TEXT("Instance additions limited"),Batch->GetInstanceTransform(Index,Result) && Result.GetScale3D().Equals(FVector(Standard),1.));
    }
    else AddError(TEXT("Test actor did not spawn"));
    World->DestroyWorld(false);
    return true;
}
#endif
