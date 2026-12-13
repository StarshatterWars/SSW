#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "ScopedTestWorldContext.h"
#include "MissileActor.h"
#include "MissileFlightPresentation.h"
#include "Components/StaticMeshComponent.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMissileForwardAlignmentTest,"Starshatter.Weapons.MissileForwardAlignment",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMissileForwardAlignmentTest::RunTest(const FString&)
{
    const auto Options=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    auto* World=UWorld::CreateWorld(EWorldType::EditorPreview,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
    FScopedSSWTestWorldContext TestWorldContext1(World);
    if(!TestNotNull(TEXT("Preview world"),World))return false;
    ON_SCOPE_EXIT{World->DestroyWorld(false);};
    for(const TCHAR* Name:{TEXT("Archer"),TEXT("Harpoon"),TEXT("Javelin"),TEXT("Vector"),TEXT("Hammer"),TEXT("Torpedo"),TEXT("Rocket")})
    {
        const FString Path=FString::Printf(TEXT("/Game/Models/Weapons/%s/BP_%s.BP_%s_C"),Name,Name,Name);
        UClass* Class=LoadClass<AMissileActor>(nullptr,*Path);
        if(!TestNotNull(*(FString(Name)+TEXT(" native missile Blueprint")),Class))continue;
        const FTransform Pose(FRotator(13,47,-9),FVector(110,220,330),FVector(.27));
        auto* Missile=World->SpawnActor<AMissileActor>(Class,Pose);
        if(!TestNotNull(TEXT("Saved missile spawns"),Missile))continue;
        TArray<UStaticMeshComponent*> Meshes;Missile->GetComponents(Meshes);int32 Bodies=0;
        const UStaticMeshComponent* Nozzle = nullptr;
        for(auto* Mesh:Meshes)if(Mesh->GetStaticMesh()){
            if (Mesh->GetFName() == TEXT("ThrusterDetail"))
            {
                Nozzle = Mesh;
                TestEqual(TEXT("Thruster detail disables collision"), Mesh->GetCollisionEnabled(),
                          ECollisionEnabled::NoCollision);
            }
            else ++Bodies;
            TestTrue(*(FString(Name)+TEXT(" nose agrees with actor forward")),Mesh->GetComponentTransform().TransformVector(FVector::RightVector).GetSafeNormal().Equals(Missile->GetActorForwardVector(),.0001));
            TestTrue(TEXT("Authored centre remains at attachment origin"),Mesh->GetRelativeLocation().IsNearlyZero(.001));
            const FTransform Before=Mesh->GetRelativeTransform();
            Missile->OnConstruction(Missile->GetActorTransform());Missile->OnConstruction(Missile->GetActorTransform());
            TestTrue(TEXT("Repeated construction does not compound -90 rotation"),Mesh->GetRelativeTransform().Equals(Before,.001));
        }
        TestTrue(TEXT("Actual body mesh checked"),Bodies>0);
        TestNotNull(*(FString(Name) + TEXT(" uses its Orion thruster")), Nozzle);
        TestTrue(TEXT("Visual correction preserves actor pose and scale"),Missile->GetActorTransform().Equals(Pose,.001));
        TestTrue(TEXT("Exhaust remains behind missile centre"),Missile->TrailComponent->GetRelativeLocation().X<0);
        TestFalse(TEXT("Carried missile has no visible exhaust"),Missile->TrailComponent->IsVisible());
        Missile->BeginSimulationFlight(false);
        TestFalse(TEXT("Rack release has no exhaust"),Missile->TrailComponent->IsVisible());
        Missile->SetSimulationExhaust(true,false,1);
        TestTrue(TEXT("Burning missile has visible native exhaust"),Missile->TrailComponent->IsVisible() && Missile->TrailComponent->IsActive());
        TestTrue(TEXT("All stock missile classes use native nozzle Niagara"),Missile->TrailComponent->GetAsset() && Missile->TrailComponent->GetAsset()->GetPathName().Contains(TEXT("NS_SSW_Nozzle_OrangeYellow")));
        TestTrue(TEXT("Native plume is fitted in world scale once"),Missile->TrailComponent->IsUsingAbsoluteScale() && Missile->TrailComponent->GetRelativeScale3D().X>0);
        Missile->SetSimulationExhaust(true,true,2);TestTrue(TEXT("Exhaust follows simulation pause"),Missile->TrailComponent->IsPaused());
        Missile->SetSimulationExhaust(false,false,1);TestFalse(TEXT("Coasting missile has no exhaust"),Missile->TrailComponent->IsVisible() || Missile->TrailComponent->IsActive());
        Missile->SetSimulationExhaust(true,false,1);
        TestTrue(TEXT("Release preserves launch pose"),Missile->GetActorTransform().Equals(Pose,.001));
        TestNull(TEXT("Fired missile is detached"),Missile->GetAttachParentActor());
        Missile->Destroy();
    }
    return true;
}
#endif
