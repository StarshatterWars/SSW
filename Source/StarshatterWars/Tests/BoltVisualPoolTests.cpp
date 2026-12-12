#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "ScopedTestWorldContext.h"
#include "Misc/ScopeExit.h"
#include "Engine/World.h"
#include "BoltVisualPoolSubsystem.h"
#include "BoltWeaponActor.h"
#include "BeamWeaponActor.h"
#include "MissileActor.h"
#include "MuzzleFlashExplosionActor.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBoltVisualPoolTest,"Starshatter.Weapons.BoltPoolLifecycle",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FBoltVisualPoolTest::RunTest(const FString&)
{
    const auto Options=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
    FScopedSSWTestWorldContext Context(World);if(!TestNotNull(TEXT("Pool world"),World))return false;
    ON_SCOPE_EXIT{World->DestroyWorld(false);};
    auto* Pool=World->GetSubsystem<UBoltVisualPoolSubsystem>();if(!TestNotNull(TEXT("World owns presentation pool"),Pool))return false;
    auto* First=Pool->Acquire(ABoltWeaponActor::StaticClass(),FVector(1,2,3),FRotator::ZeroRotator);
    if(!TestNotNull(TEXT("First bolt allocated"),First))return false;
    const FVector AuthoredScale = First->GetActorScale3D();
    First->BeginSimulationFlight(false, 100.0);
    TestTrue(TEXT("Space bolt uses full presentation scale"), First->GetActorScale3D().Equals(AuthoredScale * 100.0));
    Pool->Release(First);Pool->Release(First);
    TestEqual(TEXT("Double release cannot duplicate idle entries"),Pool->GetIdleCount(),1);
    TestTrue(TEXT("Dormant bolt is hidden and noncolliding"),First->IsHidden() && !First->GetActorEnableCollision());
    auto* Second=Pool->Acquire(ABoltWeaponActor::StaticClass(),FVector(4,5,6),FRotator(0,90,0));
    TestEqual(TEXT("Next shot reuses the same actor"),Second,First);
    TestTrue(TEXT("Reused bolt has the new muzzle position"),Second->GetActorLocation().Equals(FVector(4,5,6)));
    TestEqual(TEXT("Reuse removes idle ownership"),Pool->GetIdleCount(),0);
    TestEqual(TEXT("Only one spawn required"),Pool->GetSpawnCount(),uint64(1));
    TestEqual(TEXT("Reuse recorded"),Pool->GetReuseCount(),uint64(1));
    Second->BeginSimulationFlight(false);TestFalse(TEXT("Activation restores visibility"),Second->IsHidden());
    TestTrue(TEXT("Pooled bolt restores legacy scale in a ground region"), Second->GetActorScale3D().Equals(AuthoredScale));
    Pool->Release(Second);

    Pool->Prime(AMissileActor::StaticClass(), 4);
    TestEqual(TEXT("Mission priming allocates four missiles"), Pool->GetIdleCount(), 5);
    const uint64 AfterPrime = Pool->GetSpawnCount();
    Pool->Prime(AMissileActor::StaticClass(), 4);
    TestEqual(TEXT("Repeated priming does not allocate more missiles"), Pool->GetSpawnCount(), AfterPrime);
    auto* FirstMissile = Cast<AMissileActor>(Pool->AcquireProjectile(AMissileActor::StaticClass(),
        FVector::ZeroVector, FRotator::ZeroRotator));
    if (!TestNotNull(TEXT("Prewarmed missile available"), FirstMissile))
        return false;
    TestEqual(TEXT("First missile uses the mission reserve"), Pool->GetSpawnCount(), AfterPrime);
    const FVector MissileScale = FirstMissile->GetActorScale3D();
    FirstMissile->SetActorScale3D(MissileScale * 100.0);
    Pool->Release(FirstMissile);
    auto* ReusedMissile = Pool->AcquireProjectile(AMissileActor::StaticClass(), FVector(100, 0, 0), FRotator::ZeroRotator);
    TestEqual(TEXT("Missile visual is reused"), ReusedMissile, static_cast<AActor*>(FirstMissile));
    TestTrue(TEXT("Missile scale does not accumulate"), ReusedMissile->GetActorScale3D().Equals(MissileScale));
    Pool->Release(ReusedMissile);

    auto* Beam = Cast<ABeamWeaponActor>(Pool->AcquireProjectile(ABeamWeaponActor::StaticClass(),
        FVector::ZeroVector, FRotator::ZeroRotator));
    if (!TestNotNull(TEXT("Beam visual available"), Beam))
        return false;
    const FVector BeamScale = Beam->GetActorScale3D();
    Beam->BeginPooledSimulationBeam(TEXT(""), FVector::ZeroVector, FVector(100, 0, 0), 100.0);
    Pool->Release(Beam);
    auto* ReusedBeam = Pool->AcquireProjectile(ABeamWeaponActor::StaticClass(), FVector(10, 0, 0), FRotator::ZeroRotator);
    TestEqual(TEXT("Beam visual is reused"), ReusedBeam, static_cast<AActor*>(Beam));
    TestTrue(TEXT("Beam scale does not accumulate"), ReusedBeam->GetActorScale3D().Equals(BeamScale));
    Pool->Release(ReusedBeam);

    UClass* FlashClass = AMuzzleFlashExplosionActor::MuzzleClass().Get();
    TestTrue(TEXT("Authored muzzle-flash Blueprint can be pooled"), UBoltVisualPoolSubsystem::Supports(FlashClass));
    Pool->Prime(FlashClass, 2);
    const uint64 BeforeFlash = Pool->GetSpawnCount();
    auto* Flash = Cast<AMuzzleFlashExplosionActor>(Pool->AcquireProjectile(FlashClass,
        FVector::ZeroVector, FRotator::ZeroRotator));
    if (!TestNotNull(TEXT("Prewarmed muzzle flash available"), Flash)) return false;
    TestEqual(TEXT("First muzzle flash uses the reserve"), Pool->GetSpawnCount(), BeforeFlash);
    const FVector FlashScale = Flash->GetActorScale3D();
    Flash->SetFlashAppearance(TEXT("flash1"), 1.f);
    auto* FlashMaterial = Flash->GlowMID.Get();
    Flash->SetActorScale3D(FlashScale * 100.0);
    Flash->PlayExplosion(1.f, 1.f, .1f);
    TestTrue(TEXT("Muzzle flash expires without destroying the pooled actor"), Flash->AdvancePresentation(.2, false));
    TestFalse(TEXT("Expired flash remains available to release"), Flash->IsActorBeingDestroyed());
    Pool->Release(Flash);
    auto* ReusedFlash = Cast<AMuzzleFlashExplosionActor>(Pool->AcquireProjectile(FlashClass,
        FVector(100, 0, 0), FRotator(0, 90, 0)));
    if (!TestNotNull(TEXT("Muzzle flash can be acquired again"), ReusedFlash)) return false;
    TestEqual(TEXT("Muzzle flash visual is reused"), ReusedFlash, Flash);
    TestTrue(TEXT("Muzzle flash scale does not accumulate"), ReusedFlash->GetActorScale3D().Equals(FlashScale));
    ReusedFlash->SetFlashAppearance(TEXT("flash4"), .5f);
    TestEqual(TEXT("Reused muzzle flash keeps its material instance"), ReusedFlash->GlowMID.Get(), FlashMaterial);
    Pool->Release(ReusedFlash);

    UClass* ImpactClass = AExplosionActor::VisualClass(EExplosionType::SHIELD_FLASH).Get();
    Pool->Prime(ImpactClass, 1);
    auto* Hit = Cast<AExplosionActor>(Pool->AcquireProjectile(ImpactClass, FVector::ZeroVector, FRotator::ZeroRotator));
    if (!TestNotNull(TEXT("Prewarmed shield impact available"), Hit)) return false;
    Hit->PlayExplosion(1.f, 1.f, .1f);
    TestTrue(TEXT("A brief impact can return to the pool"), Hit->AdvancePresentation(.2, false));
    Pool->Release(Hit);
    AActor* ReusedHit = Pool->AcquireProjectile(ImpactClass, FVector(200, 0, 0), FRotator::ZeroRotator);
    TestEqual(TEXT("The next shield impact reuses its own visual class"), ReusedHit, static_cast<AActor*>(Hit));
    Pool->Release(ReusedHit);
    TestFalse(TEXT("Sustained hull fires keep their own lifetime"),
        UBoltVisualPoolSubsystem::Supports(AExplosionActor::NativeClass(EExplosionType::HULL_FIRE).Get()));
    return true;
}
#endif
