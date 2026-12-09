#include "RepairManual.h"
#include "CargoCatalogSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/DataTable.h"
#include "MissionUIStyle.h"
#include "ProductionCatalog.h"
#include "StarshatterSystemDesignSubsystem.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> RepairManual::Build(UGameInstance* Instance, const FString& Context, const FString& Filter)
{
    const auto* Systems = Instance ? Instance->GetSubsystem<UStarshatterSystemDesignSubsystem>() : nullptr;
    const auto* Cargo = Instance ? Instance->GetSubsystem<UCargoCatalogSubsystem>() : nullptr;
    const auto& Recipes = SSWProductionCatalog::Recipes();
    auto Entries = MakeShared<TArray<TPair<FString, FString>>>();
    if (Systems)
    {
        TArray<FName> Keys;
        Systems->GetDesignsByName().GetKeys(Keys);
        Keys.Sort(FNameLexicalLess());
        for (FName Key : Keys)
        {
            const auto& System = Systems->GetDesignsByName().FindChecked(Key);
            for (const auto& Component : System.Components)
            {
                FString Details = FString::Printf(TEXT("%s | %s | %.0f s base work time"),
                    Component.bFieldRepairable ? TEXT("Field repair") : TEXT("Shipyard required"),
                    Component.bFieldUpgradable ? TEXT("Field upgrade") : TEXT("Shipyard upgrade"),
                    Component.bFieldRepairable ? Component.RepairTime : Component.ReplaceTime);
                double AssemblyValue = 0;
                bool bPriced = !Component.Subcomponents.IsEmpty();
                for (const auto& Requirement : Component.Subcomponents)
                {
                    const auto* Part = Systems->FindSubcomponent(Requirement.Id);
                    const FString Item = TEXT("ship_part_") + Requirement.Id.ToString().Replace(TEXT("-"), TEXT("_"));
                    const auto* Good = Cargo ? Cargo->FindCargoByKey(FName(*Item)) : nullptr;
                    const FString PartName = Part ? Part->Name : Requirement.Id.ToString();
                    Details += FString::Printf(TEXT("\n  %s x%d"), *PartName, Requirement.Quantity);
                    if (Good && Good->Value >= 0)
                    {
                        AssemblyValue += Good->Value * Requirement.Quantity;
                        Details += FString::Printf(TEXT(" | %s cr each"), *FText::AsNumber(Good->Value).ToString());
                    }
                    else bPriced = false;

                    const auto* Recipe = Recipes.Find(FName(*(TEXT("Make_") + Item)));
                    if (!Recipe) continue;
                    TArray<FString> Inputs;
                    for (const auto& Input : Recipe->Inputs)
                    {
                        const auto* Material = Cargo ? Cargo->FindCargoByKey(DataTableUtils::MakeValidName(Input.Item.ToString())) : nullptr;
                        const FString Name = Material ? Material->DisplayName : Input.Item.ToString();
                        Inputs.Add(FString::Printf(TEXT("%s %s %s"), *FString::SanitizeFloat(Input.Quantity),
                            Material ? *Material->Unit : TEXT("units"), *Name));
                    }
                    Details += FString::Printf(TEXT("\n    Factory batch: %s → %s %s in %.0f s"),
                        *FString::Join(Inputs, TEXT(" + ")), *FString::SanitizeFloat(Recipe->OutputQuantity),
                        *Recipe->OutputUnit, Recipe->SecondsPerBatch);
                }
                if (bPriced) Details += FString::Printf(TEXT("\n  Parts at base prices: %s cr"), *FText::AsNumber(AssemblyValue).ToString());
                Entries->Emplace(System.Name + TEXT(" / ") + Component.Name, MoveTemp(Details));
            }
        }
    }
    const auto Results = SNew(SScrollBox);
    const auto Refresh = [Entries, Weak = TWeakPtr<SScrollBox>(Results)](const FText& Search)
    {
        const auto List = Weak.Pin();
        if (!List) return;
        List->ClearChildren();
        const FString Term = Search.ToString().TrimStartAndEnd();
        int32 Matches = 0;
        for (const auto& Entry : *Entries)
        {
            if (!Term.IsEmpty() && !Entry.Key.Contains(Term) && !Entry.Value.Contains(Term)) continue;
            ++Matches;
            List->AddSlot().Padding(10,6)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                    [SNew(STextBlock).Text(FText::FromString(Entry.Key)).Font(MissionUIStyle::GetRowFont(17)).AutoWrapText(true)]
                + SVerticalBox::Slot().AutoHeight().Padding(0,4,0,0)
                    [SNew(STextBlock).Text(FText::FromString(Entry.Value)).Font(MissionUIStyle::GetRowFont(14)).AutoWrapText(true)]
            ];
        }
        if (!Matches)
            List->AddSlot().Padding(10)[SNew(STextBlock).Text(Entries->IsEmpty() ?
                INVTEXT("Repair catalog unavailable.") : INVTEXT("No matching components. Clear the filter to browse the manual."))];
        List->ScrollToStart();
    };
    const FText Initial = FText::FromString(Filter);
    Refresh(Initial);
    return MissionUIStyle::MakeDataPane(
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(10,8)
            [SNew(STextBlock).Text(FText::FromString(Context.IsEmpty() ? TEXT("Repair Manual / Crafting") : Context))
                .Font(MissionUIStyle::GetRowFont(20)).AutoWrapText(true)]
        + SVerticalBox::Slot().AutoHeight().Padding(10,0,10,8)
            [SNew(STextBlock).Text(INVTEXT("Onboard assemblies cover field repairs first. Base cargo prices exclude factory fees and freight."))
                .AutoWrapText(true)]
        + SVerticalBox::Slot().AutoHeight().Padding(10,0,10,8)
            [SNew(SSearchBox).HintText(INVTEXT("Search systems, components, or parts")).InitialText(Initial).OnTextChanged_Lambda(Refresh)]
        + SVerticalBox::Slot().FillHeight(1)[Results]);
}
