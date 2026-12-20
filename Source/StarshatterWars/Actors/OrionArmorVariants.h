#pragma once

#include "CoreMinimal.h"
#include "../Util/GameStructs.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

namespace OrionArmorVariants
{
    inline const FName FlightSuit(TEXT("Clothing/FlightSuit"));

    inline const FName CommandDress(TEXT("Clothing/CommandDress"));

    inline bool HasBridgeKit(const FS_PlayerGameInfo& Info)
    {
        const auto Empire = static_cast<EEMPIRE_NAME>(Info.Empire);
        return Empire == EEMPIRE_NAME::Terellian || Empire == EEMPIRE_NAME::Marakan;
    }

    inline bool IssueUniforms(FS_PlayerGameInfo& Info)
    {
        const bool FirstIssue = !Info.OwnedClothing.Contains(FlightSuit);
        const bool AddDress = HasBridgeKit(Info) && !Info.OwnedClothing.Contains(CommandDress);
        if (FirstIssue) Info.OwnedClothing.Add(FlightSuit);
        if (AddDress) Info.OwnedClothing.Add(CommandDress);
        // Preserve purchased outfits and later explicit armor selections.
        if (Info.bOrionDutyJumpsuit || Info.EquippedArmorVariant == CommandDress ||
            (FirstIssue && Info.EquippedArmorVariant.IsNone()))
        {
            Info.bOrionDutyJumpsuit = false;
            Info.EquippedArmorVariant = FlightSuit;
            return true;
        }
        return FirstIssue || AddDress;
    }

    inline FName ActiveUniform(const FS_PlayerGameInfo& Info)
    {
        if (Info.OrionDutyDepartment == TEXT("Bridge") && HasBridgeKit(Info)) return CommandDress;
        const FName Choice = Info.EquippedArmorVariant;
        if (Info.bOrionDutyJumpsuit || Choice == CommandDress || Choice == FlightSuit) return FlightSuit;
        if (Info.OwnedClothing.Contains(Choice)) return Choice;
        return Info.OwnedClothing.Contains(FlightSuit) ? NAME_None : FlightSuit;
    }

    inline FString FlightMaterial(EEMPIRE_NAME Empire, bool Female)
    {
        return FString(Empire==EEMPIRE_NAME::Pirate ? TEXT("MI_Pirate_") :
            Empire==EEMPIRE_NAME::Dantari ? TEXT("MI_Dantari_") :
            Empire==EEMPIRE_NAME::Marakan ? TEXT("MI_Marakan_") : TEXT("MI_Alliance_"))+
            (Female ? TEXT("Zuri_Flight") : TEXT("Pilot_Flight"));
    }

    inline FString SquadronMaterial(FName Squadron, EEMPIRE_NAME Empire)
    {
        if (Squadron.IsNone()) return {};
        struct FBadge { EEMPIRE_NAME Faction; FName Designation; FName Nickname; const TCHAR* Material; };
        static const FBadge Badges[] = {
#include "OrionSquadronRoll.inl"
        };
        const TCHAR* Alias = nullptr;
        for (const FBadge& Badge : Badges)
        {
            if (Badge.Faction != Empire) continue;
            if (Badge.Designation == Squadron) return FString(Badge.Material);
            if (Badge.Nickname == Squadron)
            {
                if (Badge.Designation.IsNone()) return FString(Badge.Material);
                Alias = Badge.Material;
            }
        }
        return Alias ? FString(Alias) : FString();
    }
    template<typename T> T* FlightAsset(const FString& Name)
    {
        return LoadObject<T>(nullptr,*FString::Printf(TEXT("/Game/OrionWardrobe/FlightSuits/%s.%s"),*Name,*Name));
    }

    inline constexpr const TCHAR* Colors[] = { TEXT("Blue"), TEXT("Red"), TEXT("Green"), TEXT("White"), TEXT("Yellow"), TEXT("Purple"), TEXT("Orange"), TEXT("Cyan"), TEXT("Black") };

    struct FClothingPack
    {
        const TCHAR* Id;
        const TCHAR* PilotName;
        const TCHAR* DisplayName;
    };

    inline constexpr FClothingPack Packs[] = {
        {TEXT("Clothing/SciFiPack01"), TEXT("MH_OrionPilot_Pack01"), TEXT("Sci-Fi Clothing 01")},
        {TEXT("Clothing/SciFiPack02"), TEXT("MH_OrionPilot_Pack02"), TEXT("Sci-Fi Clothing 02")},
        {TEXT("Clothing/SciFiPack03"), TEXT("MH_OrionPilot_Pack03"), TEXT("Sci-Fi Armor 03")},
    };

    inline const FClothingPack* FindPack(FName Id)
    {
        for (const auto& Pack : Packs)
            if (Id == FName(Pack.Id))
                return &Pack;
        return nullptr;
    }

    inline UClass* LoadPackAppearance(const FClothingPack& Pack)
    {
        return LoadClass<AActor>(nullptr, *FString::Printf(
            TEXT("/Game/OrionWardrobe/Assembled/%s/BP_%s.BP_%s_C"),
            Pack.PilotName, Pack.PilotName, Pack.PilotName));
    }

    inline FName IdForColor(const TCHAR* Color)
    {
        return FName(*FString::Printf(TEXT("Clothing/OrionArmor%s"), Color));
    }

    inline UMaterialInterface* LoadMaterial(FName Variant)
    {
        for (const TCHAR* Color : Colors)
            if (Variant == IdForColor(Color))
                return LoadObject<UMaterialInterface>(nullptr, *FString::Printf(
                    TEXT("/Game/OrionWardrobe/Equipment/M_OrionFlightArmor%s.M_OrionFlightArmor%s"), Color, Color));
        return nullptr;
    }

    inline bool IsAvailable(FName Variant)
    {
        if (const auto* Pack = FindPack(Variant))
            return LoadPackAppearance(*Pack) && LoadObject<USkeletalMesh>(nullptr, *FString::Printf(
                TEXT("/Game/OrionWardrobe/Assembled/%s/Body/SKM_%s_BodyMesh.SKM_%s_BodyMesh"),
                Pack->PilotName, Pack->PilotName, Pack->PilotName));
        return LoadMaterial(Variant) && LoadObject<USkeletalMesh>(nullptr,
            TEXT("/Game/OrionWardrobe/Equipment/SKM_OrionFlightArmorBody.SKM_OrionFlightArmorBody"));
    }
}
