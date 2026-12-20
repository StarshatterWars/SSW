#include "ContactImages.h"
#include "FleetDefense.h"
#include "Engine/Texture2D.h"
#include "GameStructs_System.h"
#include "ProductionCatalog.h"
#include "ShipyardActor.h"
#include "ShipVisualCatalog.h"

namespace
{
FString ContactAsset(const FString& Name)
{
    return FString::Printf(TEXT("/Game/UI/Contact/%s.%s"), *Name, *Name);
}

}

FString ContactImages::FacilityPath(const FString& Profile)
{
    if (Profile.Equals(TEXT("Shipyard"), ESearchCase::IgnoreCase)) return ContactAsset(TEXT("Shipyard"));
    if (Profile.Equals(TEXT("Refinery"), ESearchCase::IgnoreCase)) return ContactAsset(TEXT("Refinery"));
    return ContactAsset(TEXT("Factory"));
}

FString ContactImages::NamedFacility(const FString& Name)
{
    if (Name.IsEmpty()) return {};
    const FString Variant = AShipyardActor::YardVariant(Name);
    if (!Variant.IsEmpty()) return ContactAsset(Variant);
    const auto& Sites = SSWProductionCatalog::Facilities();
    if (const auto* Match = Sites.Find(FName(*Name, FNAME_Find)))
        return FacilityPath(Match->ServiceProfile.ToString());
    for (const auto& Site : Sites)
        if (Site.Value.Facility.Equals(Name, ESearchCase::IgnoreCase))
            return FacilityPath(Site.Value.ServiceProfile.ToString());
    return {};
}

FString ContactImages::ShipPath(const FShipDesign* Design, const FString& RuntimeName, int32 Facing, bool bMap)
{
    // Resolve the overhead icon first. The contacts list selects its own camera angle.
    FString Name = Design ? Design->ShipName : RuntimeName;
    if (Name == TEXT("Airbase2") && Design)
    {
        if (Design->Model == TEXT("Base2")) Name = TEXT("FoothillBase");
        if (Design->Model == TEXT("Radix")) Name = TEXT("RadixBase");
    }
    Name.ReplaceInline(TEXT(" "), TEXT(""));
    Name.ReplaceInline(TEXT("-"), TEXT(""));
    if (Name == TEXT("Manticore")) Name = TEXT("Dragon");
    if (const TCHAR* Hull=SSWFleetDefense::Hull(Name)) Name=Hull;
    if (Name == TEXT("Farcaster2") || Name == TEXT("MarakanFarcaster")) Name = TEXT("Marakan");
    if (Name.IsEmpty()) return TEXT("/Game/UI/HUD/hud_icon.hud_icon");
    return ContactAsset(Name);
}

FString ContactImages::ObjectPath(const FString& Type, const FString& Authored)
{
    if (Type.Contains(TEXT("Asteroid")) || Authored.Contains(TEXT("AsteroidHud")))
        return ContactAsset(TEXT("Asteroid"));
    for (const TCHAR* Key : {TEXT("Star"), TEXT("Moon"), TEXT("Planet"), TEXT("Station"),
        TEXT("City"), TEXT("Airbase"), TEXT("Installation"), TEXT("Factory"), TEXT("Shipyard"),
        TEXT("Refinery"), TEXT("Waypoint")})
        if (Type.Equals(Key, ESearchCase::IgnoreCase)) return ContactAsset(Key);
    return Authored.IsEmpty() ? ContactAsset(TEXT("Waypoint")) : Authored;
}

FString ContactImages::AuthoredMapPath(const FShipDesign& Design, int32 Facing)
{
    if (!Design.Map.IsValidIndex(Facing)) return {};
    const FString& Sprite = Design.Map[Facing].SpriteName;
    if (Sprite.IsEmpty()) return {};
    return FString::Printf(TEXT("/Game/UI/Ships/%s/%s.%s"),
        *ShipVisualCatalog::IconFolder(Design.ShipName), *Sprite, *Sprite);
}

FString ContactImages::ListPath(const FString& MapPath)
{
    if (!MapPath.StartsWith(TEXT("/Game/UI/Contact/"))) return MapPath;
    FString Package, Name;
    if (!MapPath.Split(TEXT("."), &Package, &Name) || Name.StartsWith(TEXT("List_"))) return MapPath;
    return ContactAsset(FString(TEXT("List_")) + Name);
}

UTexture2D* ContactImages::Load(const FString& Path)
{
    if (Path.IsEmpty() || IsRunningDedicatedServer()) return nullptr;
    return LoadObject<UTexture2D>(nullptr, *Path, nullptr, LOAD_NoWarn);
}
