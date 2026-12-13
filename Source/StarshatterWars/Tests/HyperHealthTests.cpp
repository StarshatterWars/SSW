#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "ScopedTestWorldContext.h"
#include "Misc/ScopeExit.h"
#include "Engine/World.h"
#include "Engine/DamageEvents.h"
#include "HyperDamageComponent.h"
#include "HyperHealthComponent.h"
#include "../StarshatterWarsCharacter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHyperHealthDamageTest, "Starshatter.Hyper.HealthAndDamage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FHyperHealthDamageTest::RunTest(const FString&)
{
    const auto Options = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr, true,
        ERHIFeatureLevel::Num, &Options);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    auto* Character = World->SpawnActor<AStarshatterWarsCharacter>();
    if (!TestNotNull(TEXT("Native character spawns"), Character))
        return false;
    auto* Health = Character->FindComponentByClass<UHyperHealthComponent>();
    if (!TestNotNull(TEXT("Character has native health"), Health))
        return false;
    TestNotNull(TEXT("Character has native damage receiver"), Character->FindComponentByClass<UHyperDamageComponent>());
    Character->SetCanBeDamaged(true);
    Character->DispatchBeginPlay();

    TestEqual(TEXT("Health starts full"), Health->GetHealthFraction(), 1.f);
    Character->AActor::TakeDamage(25.f, FDamageEvent(), nullptr, nullptr);
    TestEqual(TEXT("Unreal damage is applied exactly once"), Health->GetCurrentHealth(), 75.f);
    Character->AActor::TakeDamage(-10.f, FDamageEvent(), nullptr, nullptr);
    TestEqual(TEXT("Negative damage does not heal"), Health->GetCurrentHealth(), 75.f);
    TestEqual(TEXT("Healing returns actual restored health"), Health->Heal(100.f), 25.f);
    Character->AActor::TakeDamage(250.f, FDamageEvent(), nullptr, nullptr);
    TestEqual(TEXT("Lethal damage clamps to zero"), Health->GetCurrentHealth(), 0.f);
    TestEqual(TEXT("Ordinary healing cannot revive"), Health->Heal(10.f), 0.f);
    Character->SetOrionHealthFraction(.5f);
    auto* Damage = Character->FindComponentByClass<UHyperDamageComponent>();
    if (!Damage) return false;
    Damage->ApplyLandingImpact(800.0);
    TestEqual(TEXT("Ordinary jump does not cause damage"), Health->GetCurrentHealth(), 50.f);
    Damage->ApplyLandingImpact(1050.0);
    TestEqual(TEXT("Hard landing damages the character"), Health->GetCurrentHealth(), 30.f);
    Character->SetOrionHealthFraction(.5f);
    TestEqual(TEXT("Existing vitals setter updates native health"), Health->GetCurrentHealth(), 50.f);
    return true;
}
#endif
