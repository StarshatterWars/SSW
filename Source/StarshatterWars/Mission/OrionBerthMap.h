#pragma once

#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "OrionShipActor.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Ship.h"
#include "Hangar.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

inline bool IsOrionBerthMapCarrier(Ship* Carrier)
{
    return Carrier && Cast<AOrionShipActor>(Carrier->GetNativePresentation());
}

inline TSharedRef<SWidget> MakeOrionBerthMap(TFunction<Ship*()> ResolveCarrier)
{
    FString Contents;
    TSharedPtr<FJsonObject> Plan;
    if (!FFileHelper::LoadFileToString(Contents,
            *(FPaths::ProjectContentDir() / TEXT("GameData/FlightDecks/OrionBerths.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Contents), Plan) || !Plan)
    {
        return SNew(STextBlock).Text(INVTEXT("Deck 14 berth layout unavailable"));
    }

    const TSharedPtr<FJsonObject>* Assignments = nullptr;
    Plan->TryGetObjectField(TEXT("assignments"), Assignments);
    const TSharedPtr<FJsonObject> BerthAssignments = Assignments ? *Assignments : nullptr;
    const auto Selection = MakeShared<FString>();
    const auto Detail = SNew(STextBlock).AutoWrapText(true).Text_Lambda([Selection, BerthAssignments, ResolveCarrier]
    {
        if (Selection->IsEmpty())
            return INVTEXT("Select a berth to check the assigned aircraft and its live hangar status.");
        const TSharedPtr<FJsonObject>* Assignment = nullptr;
        if (!BerthAssignments || !BerthAssignments->TryGetObjectField(**Selection, Assignment) || !Assignment || !*Assignment)
            return FText::Format(INVTEXT("{0} | No initial assignment"), FText::FromString(*Selection));

        FString Squadron, Design;
        int32 Number = 0;
        if (!(*Assignment)->TryGetStringField(TEXT("squadron"), Squadron)
            || !(*Assignment)->TryGetStringField(TEXT("design"), Design)
            || !(*Assignment)->TryGetNumberField(TEXT("slot"), Number) || Number < 1)
            return FText::Format(INVTEXT("{0} | Invalid initial assignment"), FText::FromString(*Selection));

        const FText Initial = FText::Format(INVTEXT("{0} | {1} | {2} | Slot {3}"),
            FText::FromString(*Selection), FText::FromString(Squadron), FText::FromString(Design), Number);
        Ship* Carrier = ResolveCarrier ? ResolveCarrier() : nullptr;
        const auto* Bay = Carrier ? Carrier->GetHangar() : nullptr;
        for (int32 Index = 0; Bay && Index < Bay->NumSquadrons(); ++Index)
        {
            const auto* SquadronDesign = Bay->SquadronDesign(Index);
            if (!SquadronDesign || !Squadron.Equals(UTF8_TO_TCHAR(Bay->SquadronName(Index).data()), ESearchCase::IgnoreCase)
                || !Design.Equals(UTF8_TO_TCHAR(SquadronDesign->name), ESearchCase::IgnoreCase)
                || Number > Bay->SquadronSize(Index))
                continue;
            const auto* Slot = Bay->GetSlot(Index, Number - 1);
            if (!Slot) break;
            const auto* Craft = Bay->GetShip(Slot);
            const FString State = UTF8_TO_TCHAR(Bay->StatusName(Slot).data());
            if (Craft)
                return FText::Format(INVTEXT("{0} | Live: {1} ({2})"), Initial,
                    FText::FromString(UTF8_TO_TCHAR(Craft->GetName())), FText::FromString(State));
            return FText::Format(INVTEXT("{0} | Live: {1}"), Initial, FText::FromString(State));
        }
        return FText::Format(INVTEXT("{0} | Initial assignment"), Initial);
    });
    auto Maps = SNew(SVerticalBox);

    for (int32 Tier = 1; Tier <= 2; ++Tier)
    {
        Maps->AddSlot().AutoHeight().Padding(8)
            [SNew(STextBlock).Text(FText::Format(INVTEXT("Deck 14 · Tier {0} · Aft left / Forward right"), Tier))];
        auto Canvas = SNew(SConstraintCanvas);
        Maps->AddSlot().AutoHeight().Padding(8)
            [SNew(SBox).WidthOverride(850).HeightOverride(300)[Canvas]];

        auto Plot = [&Canvas, Selection](const TArray<TSharedPtr<FJsonValue>>& Bounds,
                        const FString& Id, const FString& Kind)
        {
            if (Bounds.Num() != 4)
                return;
            constexpr double XScale = .6;
            constexpr double YScale = .39;
            const double X = (Bounds[0]->AsNumber() + 625) * XScale;
            const double Y = (Bounds[1]->AsNumber() + 375) * YScale;
            const double W = (Bounds[2]->AsNumber() - Bounds[0]->AsNumber()) * XScale;
            const double H = (Bounds[3]->AsNumber() - Bounds[1]->AsNumber()) * YScale;
            if (Id.IsEmpty())
            {
                Canvas->AddSlot().Offset(FMargin(X, Y, W, H))
                    [SNew(SBorder).BorderBackgroundColor(FLinearColor(.1f, .3f, .46f, .7f))
                        .ToolTipText(FText::FromString(Kind))];
                return;
            }
            Canvas->AddSlot().Offset(FMargin(X, Y, W, H))
            [
                SNew(SButton).ContentPadding(0)
                .ToolTipText(FText::FromString(Id))
                                .OnClicked_Lambda([Selection, Id]
                {
                    *Selection = Id;
                    return FReply::Handled();
                })
                [SNew(STextBlock).Text(FText::FromString(Id.Right(2)))
                    .Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))]
            ];
        };

        for (const TCHAR* BankField : {TEXT("banks"), TEXT("zodiac_banks"), TEXT("ready_reserve_banks")})
        {
            const bool bFighterBank = FCString::Strcmp(BankField, TEXT("banks")) == 0;
            const bool bZodiac = FCString::Strcmp(BankField, TEXT("zodiac_banks")) == 0;
            if (!bFighterBank && Tier != 1)
                continue;
            const TArray<TSharedPtr<FJsonValue>>* Banks = nullptr;
            if (!Plan->TryGetArrayField(BankField, Banks))
                continue;
            for (const auto& Entry : *Banks)
            {
                const auto Bank = Entry->AsObject();
                const FString Side = Bank->GetStringField(TEXT("side"));
                const FString Kind = bZodiac ? TEXT("Zodiac") : TEXT("Fighter");
                if (bFighterBank)
                {
                    const TArray<TSharedPtr<FJsonValue>>* Aisles = nullptr;
                    if (Tier == 1 || !Bank->TryGetArrayField(TEXT("upper_taxi_aisles"), Aisles))
                        Aisles = &Bank->GetArrayField(TEXT("taxi_aisles"));
                    for (const auto& Aisle : *Aisles)
                        Plot(Aisle->AsArray(), FString(), Side + TEXT(" tow aisle"));
                }
                const TArray<TSharedPtr<FJsonValue>>* UpperBerths = nullptr;
                const auto& Berths = Tier == 2 && Bank->TryGetArrayField(TEXT("upper_stalls"), UpperBerths)
                    ? *UpperBerths : Bank->GetArrayField(bFighterBank ? TEXT("stalls_per_tier") : TEXT("berths"));
                for (int32 Index = 0; Index < Berths.Num(); ++Index)
                    Plot(Berths[Index]->AsArray(),
                        FString::Printf(TEXT("D14-%s-%s%d-%02d"), *Side.Left(1),
                            bFighterBank ? TEXT("F") : bZodiac ? TEXT("Z") : TEXT("R"), Tier, Index + 1), Kind);
            }
        }
        if (Tier == 1)
            for (const double Y : {-116.0, 116.0})
            {
                TArray<TSharedPtr<FJsonValue>> LiftBounds;
                for (const double Coordinate : {590.0, Y - 30, 680.0, Y + 30})
                    LiftBounds.Add(MakeShared<FJsonValueNumber>(Coordinate));
                Plot(LiftBounds, FString(), Y < 0 ? TEXT("Port aircraft lift to Deck 13")
                                                   : TEXT("Starboard aircraft lift to Deck 13"));
            }
    }

    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(8)[Detail]
        + SVerticalBox::Slot().FillHeight(1)
            [SNew(SScrollBox).Orientation(Orient_Horizontal)
                + SScrollBox::Slot()[SNew(SScrollBox) + SScrollBox::Slot()[Maps]]];
}
