#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionPilotAppearance.h"
#include "OrionPilotWardrobeComponent.h"
#include "ScopedTestWorldContext.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameStructs.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionPilotHelmetTest, "Starshatter.Presentation.Orion.PilotHelmet",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionPilotHelmetTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Helmet = LoadObject<UStaticMesh>(nullptr,
        TEXT("/Game/OrionWardrobe/Equipment/SM_OrionFlightHelmet.SM_OrionFlightHelmet"));
    if (!TestNotNull(TEXT("Flight helmet asset"), Helmet))
        return false;

    int32 TestedScalpParts = 0;
    for (bool bFemale : {false, true})
    {
        for (const FName Preset : OrionPilotAppearance::BodyPresets(bFemale))
        {
            const FString Label = OrionPilotAppearance::BaseBodyName(Preset);
            UClass* BodyClass = OrionPilotAppearance::BaseBodyClass(Preset).TryLoadClass<AActor>();
            AActor* Body = BodyClass ? World->SpawnActor<AActor>(BodyClass) : nullptr;
            if (!TestNotNull(Label + TEXT(" spawns"), Body))
                continue;

            USkeletalMeshComponent* Face = nullptr;
            for (auto* Part : TInlineComponentArray<USkeletalMeshComponent*>(Body))
                if (const auto* Mesh = Part->GetSkeletalMeshAsset();
                    Mesh && Mesh->GetName().EndsWith(TEXT("_FaceMesh")))
                    Face = Part;
            if (!TestNotNull(Label + TEXT(" has its MetaHuman face"), Face))
                return false;

            TInlineComponentArray<USceneComponent*> BodyParts;
            Body->GetComponents(BodyParts, true);
            TArray<USceneComponent*> ScalpParts;
            TArray<USceneComponent*> FacialParts;
            for (auto* Part : BodyParts)
            {
                const FString Name = Part->GetName();
                if (Name.Contains(TEXT("Eyebrow")) || Name.Contains(TEXT("Eyelash")) ||
                    Name.Contains(TEXT("Beard")) || Name.Contains(TEXT("Peachfuzz")) || Part == Face)
                {
                    TestFalse(Name + TEXT(" is facial detail"), OrionPilotAppearance::IsScalpHair(*Part));
                    if (Part->IsVisible())
                        FacialParts.Add(Part);
                }
                else if (OrionPilotAppearance::IsScalpHair(*Part) && Part->IsVisible())
                {
                    ScalpParts.Add(Part);
                }
            }
            TestedScalpParts += ScalpParts.Num();

            auto* Wardrobe = NewObject<UOrionPilotWardrobeComponent>(Body);
            Wardrobe->RegisterComponent();
            Wardrobe->BindPoseSource(Face);
            TestTrue(Label + TEXT(" can wear the helmet"), Wardrobe->SetWornHelmetMesh(Helmet, Face));
            for (const auto* Part : ScalpParts)
                TestFalse(Part->GetName() + TEXT(" stays inside the helmet"), Part->IsVisible());
            for (const auto* Part : FacialParts)
                TestTrue(Part->GetName() + TEXT(" stays visible"), Part->IsVisible());

            TestTrue(Label + TEXT(" can stow the helmet"), Wardrobe->SetHelmetState(EOrionPilotHelmetState::Stowed));
            for (const auto* Part : ScalpParts)
                TestTrue(Part->GetName() + TEXT(" is restored"), Part->IsVisible());
            Body->Destroy();
        }
    }
    return TestTrue(TEXT("Hairstyle geometry was tested"), TestedScalpParts > 0);
}
#endif
