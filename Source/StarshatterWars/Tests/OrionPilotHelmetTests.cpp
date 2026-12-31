#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionPilotAppearance.h"
#include "Materials/MaterialInterface.h"
#include "OrionPilotWardrobeComponent.h"
#include "ScopedTestWorldContext.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "GameStructs.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/SavePackage.h"
#include "Misc/PackageName.h"
#include "Animation/Skeleton.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionPilotHelmetTest, "Starshatter.Presentation.Orion.PilotHelmet",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionPilotHelmetTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Visor=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/OrionWardrobe/FlightSuits/M_ClearVisor.M_ClearVisor"));
    if (!TestNotNull(TEXT("Shared flight visor"),Visor)) return false;
    TestTrue(TEXT("Visor transmits light"),Visor->GetBlendMode()==BLEND_Translucent);

    auto* ShellPaint = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/OrionWardrobe/FlightSuits/M_HelmetPaint.M_HelmetPaint"));
    if (!TestNotNull(TEXT("Helmet paint"), ShellPaint)) return false;
    float Roundel = -1.f;
    TestTrue(TEXT("Default uses native crest alpha"), ShellPaint->GetScalarParameterValue(
        FMaterialParameterInfo(TEXT("Roundel")), Roundel) && Roundel == 0.f);
    float Lettering = -1.f;
    TestTrue(TEXT("Vinyl lettering mask available"), ShellPaint->GetScalarParameterValue(
        FMaterialParameterInfo(TEXT("Lettering")), Lettering) && Lettering == 0.f);
    TestTrue(TEXT("Shell stays opaque under transparent edges"), ShellPaint->GetBlendMode() == BLEND_Opaque);
    for (const TCHAR* Home : {TEXT("Orion"), TEXT("Archon"), TEXT("Manticore"), TEXT("Mentor"), TEXT("Varkesh"), TEXT("Orison"), TEXT("TirVaren")})
    {
        const FString Crest = FString::Printf(TEXT("/Game/OrionWardrobe/FlightSuits/MI_Carrier_%s.MI_Carrier_%s"), Home, Home);
        UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, *Crest);
        if (!TestNotNull(Crest, Paint)) return false;
        UTexture* Fabric = nullptr;
        TestTrue(Crest + TEXT(" has the correct crest"), Paint->GetTextureParameterValue(
            FMaterialParameterInfo(TEXT("Fabric")), Fabric) && Fabric && Fabric->GetName() == FString(TEXT("T_Carrier_")) + Home);
    }
    for (const TCHAR* Emblem : {
        TEXT("Ship_Lodestar"), TEXT("Ship_Lantern"), TEXT("Ship_Fairlead"),
        TEXT("Ship_TirSaren"), TEXT("Ship_KeshNar"), TEXT("Ship_VesKora"),
        TEXT("Ship_Halberd"), TEXT("Ship_Shearwater"), TEXT("Ship_Northwake"),
        TEXT("Ship_IshVar"), TEXT("Ship_TalVenn"), TEXT("Ship_SulKareth"),
        TEXT("Squadron_Alliance_Kestrels"), TEXT("Squadron_Alliance_Nightjars"),
        TEXT("Squadron_Marakan_AshTalons"), TEXT("Squadron_Dantari_EmberDrakes"),
        TEXT("Squadron_Alliance_BlackKites"), TEXT("Squadron_Alliance_StarOwls"),
        TEXT("Squadron_Marakan_Moonlances"), TEXT("Squadron_Marakan_NightArrows")})
    {
        const FString Path = FString::Printf(TEXT("/Game/OrionWardrobe/FlightSuits/MI_%s.MI_%s"), Emblem, Emblem);
        UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, *Path);
        UTexture* Fabric = nullptr;
        TestTrue(Path + TEXT(" resolves the correct insignia"), Paint && Paint->GetTextureParameterValue(
            FMaterialParameterInfo(TEXT("Fabric")), Fabric) && Fabric && Fabric->GetName() == FString(TEXT("T_")) + Emblem);
    }
    int32 TestedScalpParts = 0;
    for (bool bFemale : {false, true})
    {
        UStaticMesh* Helmet=nullptr;
        for (bool Red : {true,false})
        {
            const FString Name=FString(Red ? TEXT("SM_Marakan_") : TEXT("SM_"))+
                (bFemale ? TEXT("Zuri_PressureHelmet") : TEXT("Pilot_PressureHelmet"));
            Helmet=LoadObject<UStaticMesh>(nullptr,*FString::Printf(TEXT("/Game/OrionWardrobe/FlightSuits/%s.%s"),*Name,*Name));
            if (!TestNotNull(Name, Helmet)) return false;
            for (FName Slot : { FName(TEXT("Squadron")), FName(TEXT("Carrier")), FName(TEXT("Callsign")) })
                TestTrue(Name + TEXT(" has ") + Slot.ToString(), Helmet->GetMaterialIndex(Slot) != INDEX_NONE);
            TestTrue(Name+TEXT(" uses clear faceplate"),Helmet->GetStaticMaterials().ContainsByPredicate(
                [Visor](const FStaticMaterial& Slot){return Slot.MaterialInterface==Visor;}));
        }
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

            USkeletalMeshComponent* PoseBody = nullptr;
            for (auto* Part : TInlineComponentArray<USkeletalMeshComponent*>(Body))
                if (Part->GetSkeletalMeshAsset() &&
                    Part->GetSkeletalMeshAsset()->GetName() == TEXT("SKM_") + Label + TEXT("_BodyMesh"))
                    PoseBody = Part;
            if (!TestNotNull(Label + TEXT(" has a pose source"), PoseBody)) return false;
            auto* BaseMesh = PoseBody->GetSkeletalMeshAsset();
            // Optional importer repair for the two presets assembled with a
            // duplicate skeleton. Ordinary acceptance runs are read-only.
            if (FParse::Param(FCommandLine::Get(), TEXT("AlignOrionPilotSkeletons")) &&
                (Preset == TEXT("Bruce") || Preset == TEXT("Vivian")))
            {
                const FString Peer = OrionPilotAppearance::BaseBodyName(FName(bFemale ? TEXT("Zuri") : TEXT("Mateo")));
                auto* Reference = LoadObject<USkeletalMesh>(nullptr, *FString::Printf(
                    TEXT("/Game/OrionWardrobe/BaseBodies/Assembled/%s/Body/SKM_%s_BodyMesh.SKM_%s_BodyMesh"), *Peer, *Peer, *Peer));
                if (!Reference || !Reference->GetSkeleton()) return false;
                if (BaseMesh->GetSkeleton() != Reference->GetSkeleton())
                {
                    const auto& A = BaseMesh->GetRefSkeleton();
                    const auto& B = Reference->GetRefSkeleton();
                    if (!TestEqual(Label + TEXT(" bone count"), A.GetRawBoneNum(), B.GetRawBoneNum())) return false;
                    for (int32 Index = 0; Index < A.GetRawBoneNum(); ++Index)
                        if (A.GetBoneName(Index) != B.GetBoneName(Index) || A.GetParentIndex(Index) != B.GetParentIndex(Index))
                        {
                            AddError(Label + TEXT(" incompatible bone hierarchy"));
                            return false;
                        }
                    BaseMesh->SetSkeleton(Reference->GetSkeleton());
                    BaseMesh->MarkPackageDirty();
                    FSavePackageArgs Args;
                    Args.TopLevelFlags = RF_Public | RF_Standalone;
                    const FString Path = FPackageName::LongPackageNameToFilename(BaseMesh->GetPackage()->GetName(),
                        FPackageName::GetAssetPackageExtension());
                    if (!UPackage::SavePackage(BaseMesh->GetPackage(), BaseMesh, *Path, Args))
                    {
                        AddError(TEXT("Could not save ") + Label);
                        return false;
                    }
                }
            }
            const FString Size = bFemale ? TEXT("Zuri") : TEXT("Pilot");
            const FString Garments[] = {
                TEXT("SKM_Alliance_") + Size + TEXT("_Flight"),
                TEXT("SKM_Marakan_") + Size + TEXT("_Flight"),
                TEXT("SKM_") + Size + TEXT("_Gloves"),
                TEXT("SKM_") + Size + TEXT("_Boots")
            };
            for (const FString& Asset : Garments)
            {
                auto* Mesh = LoadObject<USkeletalMesh>(nullptr,
                    *FString::Printf(TEXT("/Game/OrionWardrobe/FlightSuits/%s.%s"), *Asset, *Asset));
                if (!TestNotNull(Asset, Mesh)) return false;
                TestTrue(Label + TEXT(" can drive ") + Asset,
                    Mesh->GetSkeleton() == PoseBody->GetSkeletalMeshAsset()->GetSkeleton());
            }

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
