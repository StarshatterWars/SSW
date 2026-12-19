#pragma once
#include "Mission.h"
#include "MissionText.h"
#include "MissionElement.h"
#include "MissionLoad.h"
#include "Instruction.h"
#include "GameStructs_System.h"

// Shared by agent offers and the live Mission panel.
namespace MissionBriefingContent
{
    inline FString LoadingArtworkPackage(int32 CampaignId, bool bMarakan, const FString& UnlockScene,
        bool bBlockadeBroken, bool bRenserOperation)
    {
        if (CampaignId == 1)
            return TEXT("/Game/UI/Splash/SSW_OrionLaunch_1080p");
        if (CampaignId == 2)
        {
            const TCHAR* Phase = TEXT("Blockade");
            if (UnlockScene.Equals(TEXT("13-Renser-Invasion"), ESearchCase::IgnoreCase) ||
                UnlockScene.Equals(TEXT("M3-Why-Renser"), ESearchCase::IgnoreCase) ||
                (UnlockScene.IsEmpty() && bRenserOperation))
                Phase = TEXT("Renser");
            else if ((UnlockScene.IsEmpty() && bBlockadeBroken) ||
                (!UnlockScene.IsEmpty() && !UnlockScene.StartsWith(TEXT("01-")) && !UnlockScene.StartsWith(TEXT("02-"))))
                Phase = TEXT("Relief");
            return FString::Printf(TEXT("/Game/UI/Campaigns/02/Map_%s"), Phase);
        }
        if (CampaignId >= 3 && CampaignId <= 5)
            return FString::Printf(TEXT("/Game/UI/Campaigns/%02d/%s"), CampaignId, bMarakan ? TEXT("Map_Marakan") : TEXT("Map"));
        return bMarakan ? TEXT("/Game/UI/Splash/Loading_Marakan") : TEXT("/Game/UI/Splash/Loading_Terellian");
    }

    inline TArray<FString> LoadingArtworkCompanions(int32 CampaignId, bool bMarakan, const FString& OperationMap,
        const FString& UnlockScene = FString())
    {
        if (CampaignId < 1 || CampaignId > 5) return {};
        static constexpr struct
        {
            int32 Campaign;
            const TCHAR* Scene;
            const TCHAR* Artwork;
        } StoryCards[] = {
            {2, TEXT("04-Harmony-Risk"), TEXT("Harmony")},
            {2, TEXT("07-Research-Lab"), TEXT("Meridian")},
            {2, TEXT("13-Renser-Invasion"), TEXT("Manticore")},
            {3, TEXT("04-Fort-Talden"), TEXT("FortTalden")},
            {3, TEXT("12-Colony-Ship"), TEXT("ColonyShip")},
            {3, TEXT("13-Marauder"), TEXT("Marauder")},
            {4, TEXT("03-Technite-Found"), TEXT("MiningOutpost")},
            {4, TEXT("04-Zolon-Ambassador"), TEXT("ZolonAmbassador")},
            {5, TEXT("06-Geothermal-Platforms"), TEXT("GeothermalPlatform")},
            {5, TEXT("08-Ramek-Station"), TEXT("Ramek")},
            {5, TEXT("09-Garrison-Station"), TEXT("Garrison")},
            {5, TEXT("10-Trocanther-Biodomes"), TEXT("Trocanther")},
        };
        TArray<FString> Cards;
        for (const auto& Entry : StoryCards)
            if (Entry.Campaign == CampaignId && UnlockScene.Equals(Entry.Scene, ESearchCase::IgnoreCase))
            {
                Cards.Add(FString::Printf(TEXT("/Game/UI/Campaigns/%02d/Card_%s"), CampaignId, Entry.Artwork));
                break;
            }
        if (bMarakan)
        {
            Cards.Add(LoadingArtworkPackage(0, true, FString(), false, false));
            return Cards;
        }

        Cards.Add(FString::Printf(TEXT("/Game/UI/MissionCards/C%02d_Fleet"), CampaignId));
        if (CampaignId == 2 && OperationMap.EndsWith(TEXT("/Map_Blockade")))
            Cards.Add(TEXT("/Game/UI/MissionCards/C02_BlockadeApproach"));
        return Cards;
    }

    inline TArray<FString> CaptionPages(const FString& Script)
    {
        TArray<FString> Words;
        FString Clean = Script;
        Clean.ReplaceInline(TEXT("\uFEFF"),TEXT(""));
        Clean.ReplaceInline(TEXT("\u200B"),TEXT(""));
        Clean.ReplaceInline(TEXT("\u00A0"),TEXT(" "));
        Clean.ParseIntoArrayWS(Words);
        TArray<FString> Pages;
        FString Page;
        for (const FString& Word : Words)
        {
            if (!Page.IsEmpty() && (Page.Len() + Word.Len() + 1 > 76 ||
                (Page.Len() >= 40 && (Page.EndsWith(TEXT(".")) || Page.EndsWith(TEXT("?")) || Page.EndsWith(TEXT("!"))))))
            {
                Pages.Add(MoveTemp(Page));
                Page.Reset();
            }
            if (!Page.IsEmpty())
                Page += TEXT(" ");
            Page += Word;
        }
        if (!Page.IsEmpty())
            Pages.Add(MoveTemp(Page));
        return Pages;
    }

    inline float CaptionReadSeconds(const FString& Page)
    {
        return FMath::Clamp(static_cast<float>(Page.Len()) / 16.f, 2.5f, 8.f);
    }

    inline FString Build(const Mission& Model)
    {
        const auto Text = [](const char* Value) { return FString(UTF8_TO_TCHAR(Value ? Value : "")).TrimStartAndEnd(); };
        FString Body = FString::Printf(TEXT("LOCATION\n%s / %s"), *Text(Model.GetSystem()), *Text(Model.GetRegion()));
        const auto Section = [&Body, &Text](const TCHAR* Caption, const char* Value)
        {
            const FString Content = Text(Value);
            if (!Content.IsEmpty()) Body += FString::Printf(TEXT("\n\n%s\n%s"), Caption, *Content);
        };
        // Legacy getter is not const-qualified; this display path only reads it.
        if(auto* Player=const_cast<Mission&>(Model).GetPlayer())
        {
            if(const auto* Design=Player->GetShipDesign())
                Body+=FString::Printf(TEXT("\n\nASSIGNED SHIP\n%s"),*(Design->DisplayName.IsEmpty()?Design->ShipName:Design->DisplayName));
            TArray<FString> Loads;
            for(ListIter<MissionLoad> Load=Player->GetLoadouts();++Load;)
            {
                const FString Name=Text(Load->GetName().data());
                if(!Name.IsEmpty())Loads.AddUnique(Name);
            }
            if(!Loads.IsEmpty())Body+=TEXT("\nLOADOUT: ")+FString::Join(Loads,TEXT(" / "));
            else Body+=TEXT("\nLOADOUT: Mission assigned");
            int32 Index=0;
            for(ListIter<Instruction> Point=Player->NavList();++Point;)
            {
                if(Index==0)Body+=TEXT("\n\nFLIGHT PLAN");
                const FString Sector=Text(Point->GetRegionName());
                const FString Target=Text(Point->GetTargetName());
                Body+=FString::Printf(TEXT("\nNAV %02d  %s%s"),++Index,*Sector,Target.IsEmpty()?TEXT(""):*(TEXT(" | ")+Target));
            }
        }
        Section(TEXT("BRIEFING"), Model.GetDescription());
        Section(TEXT("OBJECTIVES"), Model.GetObjective());
        Section(TEXT("SITUATION"), Model.GetSituation());
        return MissionText::Resolve(Body, nullptr, Model.GetStart());
    }
}
