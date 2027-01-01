#include "FleetRegister.h"
#include "Ship.h"
#include "Sim.h"
#include "CombatGroup.h"
#include "CombatUnit.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "StarshatterPlayerSubsystem.h"

namespace FleetRegister
{
struct FEntry
{
    EEMPIRE_NAME Empire;
    const TCHAR *Name, *Number, *Design, *Registry, *Asset;
    bool Reserve;
};
static constexpr FEntry Ships[] = {
#include "FleetRegister.inl"
};

EEMPIRE_NAME PilotEmpire(UGameInstance* Game)
{
    const auto* Players = Game ? Game->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    return Players ? static_cast<EEMPIRE_NAME>(Players->GetPlayerInfo().Empire) : EEMPIRE_NAME::Unknown;
}

bool Visible(bool OwnEmpire, EIntel Intel)
{
    return OwnEmpire || Intel == EIntel::KNOWN || Intel == EIntel::LOCATED ||
        Intel == EIntel::TRACKED || Intel == EIntel::ACTIVE;
}

static FStringView ClassKey(FStringView Design)
{
    if (Design.Equals(TEXT("Mentor"), ESearchCase::IgnoreCase)) return FStringView(TEXT("AvengerCVL"));
    if (Design.Equals(TEXT("Varkesh"), ESearchCase::IgnoreCase)) return FStringView(TEXT("VarkeshFCL"));
    return Design;
}

FString ClassList(EEMPIRE_NAME Empire, FName Design)
{
    if (Design.IsNone()) return {};
    const FString Name = Design.ToString();
    const FStringView Key = ClassKey(Name);
    FString Text;
    for (const auto& Ship : Ships)
    {
        if (Ship.Empire != Empire || !Key.Equals(ClassKey(Ship.Design), ESearchCase::IgnoreCase)) continue;
        if (Text.IsEmpty()) Text = TEXT("\n\nSHIPS OF THIS CLASS");
        Text += TEXT("\n");
        if (*Ship.Registry) { Text += Ship.Registry; Text += TEXT("   "); }
        Text += Ship.Name;
        if (Ship.Reserve) Text += TEXT("   (reserve)");
    }
    return Text;
}

FName Crest(EEMPIRE_NAME Empire, const FString& Name, const FString& Number, const FString& Design)
{
    const FEntry* Match = nullptr;
    for (const auto& Ship : Ships)
    {
        if (Ship.Empire != Empire || !Name.Equals(Ship.Name, ESearchCase::IgnoreCase)) continue;
        if (!Number.IsEmpty() && Number != TEXT("0") && Number != Ship.Number && Number != Ship.Registry) continue;
        if (!Design.IsEmpty() && !Design.Equals(Ship.Design, ESearchCase::IgnoreCase)) continue;
        if (Match) return NAME_None;
        Match = &Ship;
    }
    return Match ? FName(Match->Asset) : NAME_None;
}

FName Crest(CombatUnit* Unit)
{
    CombatGroup* Group = Unit ? Unit->GetCombatGroup() : nullptr;
    if (!Group) return NAME_None;
    return Crest(Group->GetEmpire(), UTF8_TO_TCHAR(Unit->GetName().data()),
        UTF8_TO_TCHAR(Unit->GetRegistryNumber().data()), UTF8_TO_TCHAR(Unit->GetDesignName().data()));
}

FName Squadron(EEMPIRE_NAME Empire, int32 Id, const FString& Name, bool Allied)
{
    if (!Allied || Name.IsEmpty()) return NAME_None;
    struct FBadge { EEMPIRE_NAME Side; const TCHAR *Designation, *Nickname, *Material; };
    static constexpr FBadge Roll[] = {
#include "OrionSquadronRoll.inl"
    };
    for (const auto& Badge : Roll)
    {
        if (Badge.Side != Empire || FCString::Atoi(Badge.Designation) != Id) continue;
        if (Name.Equals(Badge.Nickname, ESearchCase::IgnoreCase) || Name.Equals(Badge.Designation, ESearchCase::IgnoreCase))
            return FName(*(FString(TEXT("T_")) + (Badge.Material + 3)));
    }
    return NAME_None;
}

FCarrierPanel CarrierPanel(const Ship* Host)
{
    if (!Host)
    {
        Sim* World = Sim::GetSim();
        const Ship* Pilot = World ? World->GetPlayerShip() : nullptr;
        Host = Pilot ? Pilot->GetCarrier() : nullptr;
    }
    if (Host && Host->GetClassification()==CLASSIFICATION::CARRIER)
    {
        const FString Hull = FString(UTF8_TO_TCHAR(Host->GetObserverName())).TrimStartAndEnd();
        for (const auto& Entry : Ships)
        {
            if (!Hull.Equals(Entry.Name,ESearchCase::IgnoreCase)) continue;
            const FString Registry(Entry.Registry);
            if (!(Registry.StartsWith(TEXT("CV-")) || Registry.StartsWith(TEXT("CVL-")) ||
                Registry.StartsWith(TEXT("FC-")) || Registry.StartsWith(TEXT("FCL-")))) continue;
            const TCHAR* Logo = Entry.Empire==EEMPIRE_NAME::Terellian
                ? TEXT("/Game/OrionWardrobe/Insignia/T_Terellian_Alliance_Patch.T_Terellian_Alliance_Patch")
                : Entry.Empire==EEMPIRE_NAME::Marakan ? TEXT("/Game/UI/Factions/T_MarakanLogo.T_MarakanLogo")
                : TEXT("/Game/UI/Factions/T_DantariLogo.T_DantariLogo");
            return {Registry+TEXT("  ")+Hull.ToUpper(),FName(Entry.Asset),FName(Logo)};
        }
    }
    return {TEXT("SHIPBOARD"),NAME_None,NAME_None};
}

UTexture2D* LoadCrest(FName Key)
{
    if (Key.IsNone()) return nullptr;
    const FString Asset = Key.ToString();
    const TCHAR* Folder = Asset.StartsWith(TEXT("T_Squadron_")) ? TEXT("FlightSuits") : TEXT("Insignia/Fleet");
    return LoadObject<UTexture2D>(nullptr, *FString::Printf(TEXT("/Game/OrionWardrobe/%s/%s.%s"), Folder, *Asset, *Asset));
}
}
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFleetRegisterTest,"Starshatter.Data.FleetRegister",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFleetRegisterTest::RunTest(const FString&)
{
    using namespace FleetRegister;
    using E = EEMPIRE_NAME;
    const FString Alliance = ClassList(E::Terellian,TEXT("Orion"));
    TestTrue(TEXT("Full carriers"), Alliance.Contains(TEXT("CV-2   Archon")) && Alliance.Contains(TEXT("CV-6   Orion")));
    TestTrue(TEXT("School and reserve"),ClassList(E::Terellian,TEXT("AvengerCVL")).Contains(TEXT("Mentor")) &&
        ClassList(E::Terellian,TEXT("Mentor")).Contains(TEXT("Peregrine   (reserve)")));
    TestTrue(TEXT("Varkesh and Tir Varen"), ClassList(E::Marakan,TEXT("Varkesh")).Contains(TEXT("Tir Varen")));
    TestTrue(TEXT("No imperial ships for Dantari"), ClassList(E::Dantari,TEXT("Varkesh")).IsEmpty());
    TestTrue(TEXT("Dantari carriers"), ClassList(E::Dantari,TEXT("Goliath")).Contains(TEXT("FC-21   Goliath")));
    TestTrue(TEXT("No profile, no list"),ClassList(E::Unknown,TEXT("Orion")).IsEmpty());
    TestTrue(TEXT("Ambiguous name"),Crest(E::Terellian,TEXT("Gamma"),TEXT(""),TEXT("")).IsNone());
    TestNotEqual(TEXT("Namesakes"),Crest(E::Terellian,TEXT("Gamma"),TEXT("324"),TEXT("Asher")),
        Crest(E::Terellian,TEXT("Gamma"),TEXT("632"),TEXT("Berents")));
    for (auto Intel : {EIntel::SECRET,EIntel::UNKNOWN,EIntel::RESERVE})
        TestFalse(TEXT("Enemy undisclosed"),Visible(false,Intel));
    for (auto Intel : {EIntel::KNOWN,EIntel::LOCATED,EIntel::TRACKED,EIntel::ACTIVE})
        TestTrue(TEXT("Enemy reported"),Visible(false,Intel));
    for (const auto& Entry : FleetRegister::Ships)
    {
        const FName Asset = Crest(Entry.Empire,Entry.Name,Entry.Number,Entry.Design);
        if (!TestEqual(Entry.Name,Asset,FName(Entry.Asset))) return false;
        if (!TestTrue(Entry.Name,FPackageName::DoesPackageExist(FString(TEXT("/Game/OrionWardrobe/Insignia/Fleet/"))+Entry.Asset))) return false;
    }
    TestTrue(TEXT("Hostile squadron crest withheld"), Squadron(E::Dantari,904,TEXT("Ember Drakes"),false).IsNone());
    TestNotNull(TEXT("Visiting Ember Drakes"), LoadCrest(Squadron(E::Dantari,904,TEXT("Ember Drakes"),true)));
    TestNotNull(TEXT("Mentor school squadron"), LoadCrest(Squadron(E::Terellian,901,TEXT("Kestrels"),true)));
    TestNotNull(TEXT("Mentor crest loads"),LoadCrest(Crest(E::Terellian,TEXT("Mentor"),TEXT("9"),TEXT("Mentor"))));
    return true;
}
#endif
