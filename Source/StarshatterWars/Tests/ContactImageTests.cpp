#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "ContactImages.h"
#include "GameStructs_System.h"
#include "ProductionCatalog.h"
#include "Engine/DataTable.h"
#include "Engine/Texture2D.h"
#include "TextureCompiler.h"
#include "ScopedTestWorldContext.h"
#include "ShipyardActor.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FContactImageCoverage, "Starshatter.HUD.ContactImageCoverage",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FContactImageCoverage::RunTest(const FString&)
{
    auto* Ships = LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_ShipDesign.DT_ShipDesign"));
    if (!TestNotNull(TEXT("Ships"),Ships)) return false;
    TSet<FString> Verified;
    auto Verify = [&](const FString& Name,const FString& Path)
    {
        if (!Path.StartsWith(TEXT("/Game/UI/Contact/")))
        {
            AddError(Name + TEXT(" has no assigned image"));
            return;
        }
        if (Verified.Contains(Path)) return;
        auto* Texture = ContactImages::Load(Path);
        if (!Texture)
        {
            AddError(Name + TEXT(" missing texture ") + Path);
            return;
        }
        // In editor GetSizeX/Y return placeholder dimensions during async compilation.
        UTexture* Pending[] = {Texture};
        FTextureCompilingManager::Get().FinishCompilation(Pending);
        // NullRHI has no resident texture resource. Check imported dimensions there.
        const int32 Width=GUsingNullRHI ? int32(Texture->Source.GetSizeX()) : Texture->GetSizeX();
        const int32 Height=GUsingNullRHI ? int32(Texture->Source.GetSizeY()) : Texture->GetSizeY();
        if (Width!=256 || Height!=256 || Texture->LODGroup!=TEXTUREGROUP_UI)
            AddError(FString::Printf(TEXT("%s invalid contact texture %s (%dx%d, group %d)"),
                *Name,*Path,Width,Height,int32(Texture->LODGroup)));
        else Verified.Add(Path);
    };
    int32 Designs=0, Sites=0;
    Ships->ForeachRow<FShipDesign>(TEXT("ContactCoverage"),[&](const FName& Row,const FShipDesign& Design)
    {
        ++Designs;
        Verify(Row.ToString(),ContactImages::ShipPath(&Design,Row.ToString(),0,false));
        for(int32 Index=0; Index<FMath::Max(1,Design.Map.Num()); ++Index)
            Verify(Row.ToString(),ContactImages::ShipPath(&Design,Row.ToString(),Index));
    });
    for (const auto& Pair : SSWProductionCatalog::Facilities())
    {
        ++Sites;
        const auto& Site = Pair.Value;
        Verify(Pair.Key.ToString(),ContactImages::NamedFacility(Pair.Key.ToString()));
        const FString Expected = Site.Facility == TEXT("Jarnell Fleet Construction Yard") ? TEXT("/Game/UI/Contact/Jarnell.Jarnell") :
            Site.Facility == TEXT("Lornas Fleet Yards") ? TEXT("/Game/UI/Contact/Lornas.Lornas") :
            Site.Facility == TEXT("Organon Motives Repair Yard") ? TEXT("/Game/UI/Contact/Thrale.Thrale") :
            Site.ServiceProfile == TEXT("Shipyard") && Site.Empire == TEXT("Terellian Alliance")
            ? FString(TEXT("/Game/UI/Contact/AllianceShipyard.AllianceShipyard"))
            : ContactImages::FacilityPath(Site.ServiceProfile.ToString());
        TestEqual(Site.Facility,ContactImages::NamedFacility(Site.Facility),Expected);
        TestEqual(Pair.Key.ToString(),ContactImages::NamedFacility(Pair.Key.ToString()),Expected);
    }
    for(const TCHAR* Type : {TEXT("Moon"),TEXT("Planet"),TEXT("Star"),TEXT("City"),TEXT("Airbase"),TEXT("Installation"),TEXT("Waypoint"),TEXT("Station")})
        Verify(Type,ContactImages::ObjectPath(Type));
    Verify(TEXT("Asteroid"),ContactImages::ObjectPath(TEXT("Asteroid")));
    Verify(TEXT("Repair dock"),ContactImages::NamedFacility(TEXT("Jarnell Fleet Repair Dock One")));
    const TArray<FString> MapPaths = Verified.Array();
    for (const FString& Path : MapPaths)
    {
        const FString ListIcon = ContactImages::ListPath(Path);
        TestTrue(Path, ListIcon.StartsWith(TEXT("/Game/UI/Contact/List_")));
        Verify(Path, ListIcon);
    }
    AddInfo(FString::Printf(TEXT("%d ship designs, %d facilities, %d distinct texture assets"),Designs,Sites,Verified.Num()));
    TestTrue(TEXT("Ship catalog populated"),Designs>=125);
    TestTrue(TEXT("Facilities populated"),Sites>=52);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAllianceShipyardVisualTest, "Starshatter.HUD.AllianceShipyard",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FAllianceShipyardVisualTest::RunTest(const FString&)
{
    auto* World = UWorld::CreateWorld(EWorldType::Game,false);
    FScopedSSWTestWorldContext Context(World);
    auto* BP = LoadClass<AShipyardActor>(nullptr,TEXT("/Game/Models/Shipyard/BP_Shipyard.BP_Shipyard_C"));
    auto* Actor = BP ? World->SpawnActor<AShipyardActor>(BP) : nullptr;
    if (TestNotNull(TEXT("Shipyard Blueprint"),Actor))
    {
        auto* Hull = Actor->HullMesh;
        const auto Original = Hull->GetStaticMesh();
        const auto Initial = Hull->CalcBounds(Hull->GetRelativeTransform());
        int32 Alliance = 0, Others = 0;
        for (const auto& Pair : SSWProductionCatalog::Facilities())
        {
            const auto& Site = Pair.Value;
            if (Site.ServiceProfile != TEXT("Shipyard")) continue;
            Actor->ApplyYardVisual(Site.Facility);
            const bool bLornas = Site.Facility == TEXT("Lornas Fleet Yards");
            if (Site.Empire == TEXT("Terellian Alliance") || bLornas)
            {
                if (!bLornas) ++Alliance;
                TestTrue(TEXT("No yard at Janek"),Site.Region != TEXT("Janek"));
                const FString Expected = bLornas ? TEXT("SM_Lornas") :
                    Site.Region == TEXT("Jarnell") ? TEXT("SM_Jarnell") :
                    Site.Region == TEXT("Thrale") ? TEXT("SM_Thrale") : TEXT("SM_AllianceOrbitalYard");
                TestEqual(Site.Facility,Hull->GetStaticMesh()->GetName(),Expected);
                TestEqual(TEXT("Maintenance bot pair"),Actor->MaintenanceBots->GetInstanceCount(),2);
                TestEqual(TEXT("Service craft pair"),Actor->CargoPods->GetInstanceCount(),2);
                TestEqual(TEXT("Yard material slots"),Hull->GetNumMaterials(),6);
                const auto Bounds = Hull->CalcBounds(Hull->GetRelativeTransform());
                TestTrue(TEXT("Shipyard stays centered"),Bounds.Origin.Equals(Initial.Origin,.05));
                TestTrue(TEXT("Yard within clearance"),Bounds.SphereRadius <= Initial.SphereRadius + .05);
                TestEqual(TEXT("Jarnell is largest"),FMath::IsNearlyEqual(Bounds.SphereRadius,Initial.SphereRadius,.05),Site.Region == TEXT("Jarnell"));
            }
            else
            {
                ++Others;
                TestTrue(Site.Facility,Hull->GetStaticMesh()==Original);
            }
        }
        TestEqual(TEXT("Alliance yards"),Alliance,4);
        TestEqual(TEXT("Other yards"),Others,4);
        for (const TCHAR* Dock : {TEXT("Jarnell Fleet Repair Dock One"),TEXT("Jarnell Fleet Repair Dock Two")})
        {
            Actor->ApplyYardVisual(Dock);
            TestEqual(Dock,Hull->GetStaticMesh()->GetName(),FString(TEXT("SM_AllianceRepair")));
        }
        Actor->ApplyYardVisual(TEXT("Imperial Marak Naval Yard"));
        TestEqual(TEXT("Rebinding clears bots"),Actor->MaintenanceBots->GetInstanceCount(),0);
        TestEqual(TEXT("Rebinding clears dock traffic"),Actor->CargoPods->GetInstanceCount(),0);
        TestTrue(TEXT("Rebinding clears Alliance mesh"),Hull->GetStaticMesh()==Original);
    }
    World->DestroyWorld(false);
    return !HasAnyErrors();
}
#endif
