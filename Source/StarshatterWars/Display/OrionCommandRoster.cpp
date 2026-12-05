#include "OrionCommandRoster.h"
#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "MissionUIStyle.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
class SOrionDivisionBadge final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SOrionDivisionBadge) {}
    SLATE_END_ARGS()

    void Construct(const FArguments&, const FString& DivisionCode)
    {
        const FString Asset = FString::Printf(TEXT("/Game/UI/OrionDivisions/OrionDivision_%s.OrionDivision_%s"),
            *DivisionCode, *DivisionCode);
        Texture.Reset(LoadObject<UTexture2D>(nullptr, *Asset));
        if (Texture.IsValid())
        {
            Brush.SetResourceObject(Texture.Get());
            Brush.ImageSize = FVector2D(44, 44);
            ChildSlot[SNew(SImage).Image(&Brush)];
        }
        else
        {
            ChildSlot[SNew(STextBlock).Text(FText::FromString(DivisionCode))];
        }
    }

private:
    TStrongObjectPtr<UTexture2D> Texture;
    FSlateBrush Brush;
};

TSharedRef<SHorizontalBox> RosterRow(const TArray<FText>& Cells, bool bHeader = false)
{
    const float Widths[] = {2.5f, 1.1f, 3.0f, 1.4f, 1.6f};
    auto Row = SNew(SHorizontalBox);
    for (int32 Index = 0; Index < Cells.Num(); ++Index)
    {
        Row->AddSlot().FillWidth(Widths[Index]).Padding(8, 5)
        [
            SNew(STextBlock).Text(Cells[Index])
            .Font(MissionUIStyle::GetHeaderFont(bHeader ? 15 : 13))
            .ColorAndOpacity(bHeader ? FLinearColor(.55f, .8f, .92f) : FLinearColor::White)
            .Clipping(EWidgetClipping::ClipToBounds).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
            .ToolTipText(Cells[Index])
        ];
    }
    return Row;
}
}

TSharedRef<SWidget> MakeOrionCommandRoster()
{
    FString Data;
    TSharedPtr<FJsonObject> Root;
    const TSharedPtr<FJsonObject>* Divisions = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Officers = nullptr;
    if (!FFileHelper::LoadFileToString(Data,
            *(FPaths::ProjectContentDir() / TEXT("GameData/Ships/OrionCommandRoster.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Data), Root) || !Root ||
        !Root->TryGetObjectField(TEXT("divisions"), Divisions) ||
        !Root->TryGetArrayField(TEXT("officers"), Officers))
    {
        return SNew(STextBlock).Text(INVTEXT("Orion officer roster unavailable"));
    }

    auto Scroll = SNew(SScrollBox);
    Scroll->AddSlot().Padding(8, 4)
        [SNew(STextBlock).Font(MissionUIStyle::GetHeaderFont(21))
            .Text(FText::Format(INVTEXT("CV-6 ORION  ·  {0} OFFICERS"), Officers->Num()))];

    TArray<FString> Names;
    for (const auto& Member : *Officers)
    {
        if (const TSharedPtr<FJsonObject> Officer = Member->AsObject())
            Names.AddUnique(Officer->GetStringField(TEXT("division")));
    }
    Names.Sort();
    Names.Remove(TEXT("Command Staff"));
    Names.Insert(TEXT("Command Staff"), 0);

    for (const FString& Name : Names)
    {
        const TSharedPtr<FJsonObject>* Definition = nullptr;
        if (!(*Divisions)->TryGetObjectField(Name, Definition))
            continue;
        const FString Code = (*Definition)->GetStringField(TEXT("code"));
        auto Section = SNew(SVerticalBox);
        Section->AddSlot().AutoHeight().Padding(8, 8)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()[SNew(SOrionDivisionBadge, Code)]
            + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(10, 0)
                [SNew(STextBlock).Text(FText::FromString(Name)).Font(MissionUIStyle::GetHeaderFont(18))]
        ];
        Section->AddSlot().AutoHeight()[RosterRow(
            {INVTEXT("Officer"), INVTEXT("Rank"), INVTEXT("Billet"), INVTEXT("Rating"), INVTEXT("Berth")}, true)];
        for (const auto& Member : *Officers)
        {
            const TSharedPtr<FJsonObject> Officer = Member->AsObject();
            if (!Officer || Officer->GetStringField(TEXT("division")) != Name)
                continue;
            FString Billet = Officer->GetStringField(TEXT("billet"));
            const FString Squadron = Officer->GetStringField(TEXT("squadron"));
            if (!Squadron.IsEmpty())
                Billet += TEXT(" / ") + Squadron;
            const FString Berth = Officer->GetStringField(TEXT("berth_id"));
            Section->AddSlot().AutoHeight()[RosterRow({
                FText::FromString(Officer->GetStringField(TEXT("name"))),
                FText::FromString(Officer->GetStringField(TEXT("rank"))),
                FText::FromString(Billet),
                FText::FromString(Officer->GetStringField(TEXT("initial_rating"))),
                Berth.IsEmpty() ? INVTEXT("Unassigned") : FText::FromString(Berth)})];
        }
        Scroll->AddSlot().Padding(0, 2, 12, 10)[Section];
    }
    return Scroll;
}
