#include "AwardsDlg.h"
#include "AwardInfoRegistry.h"
#include "StarshatterPlayerSubsystem.h"
#include "PlayerCharacter.h"
#include "MissionUIStyle.h"
#include "ShipSystemIcon.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"

namespace
{
class SPilotAwards : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SPilotAwards) {} SLATE_END_ARGS()
    void Construct(const FArguments&, const TArray<FMedalInfo>& Earned, EEMPIRE_NAME Empire)
    {
        TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
        TSharedRef<STextBlock> Details = SNew(STextBlock).Font(MissionUIStyle::GetRowFont(13)).AutoWrapText(true)
            .Text(Earned.IsEmpty() ? INVTEXT("No decorations earned yet.") : INVTEXT("Select a decoration to view its citation."));
        for (const FMedalInfo& Medal : Earned)
        {
            TSharedRef<SWidget> Insignia = SNew(SShipSystemIcon).Icon(EShipSystemIcon::Awards);
            if (auto* Texture = Medal.LargeImage.LoadSynchronous())
            {
                Textures.Emplace(Texture);
                auto Brush = MakeUnique<FSlateBrush>();
                Brush->SetResourceObject(Texture);
                Brush->ImageSize = FVector2D(42.0, 42.0);
                Insignia = SNew(SImage).Image(Brush.Get());
                Brushes.Add(MoveTemp(Brush));
            }
            Rows->AddSlot().AutoHeight().Padding(0,2)
                [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(FText::FromString(Medal.Desc)))
                    .ButtonColorAndOpacity_Lambda([this, Id=Medal.MedalId, Empire]()
                    {
                        if (Empire == EEMPIRE_NAME::Marakan)
                            return Selected == Id ? FLinearColor(.34f,.09f,.05f) : FLinearColor(.13f,.055f,.033f);
                        return Selected == Id ? FLinearColor(.08f,.3f,.42f) : FLinearColor(.03f,.09f,.13f);
                    })
                    .OnClicked_Lambda([this, Medal, Details]() { Selected=Medal.MedalId; Details->SetText(FText::FromString(Medal.Name+TEXT("\n\n")+Medal.Desc+TEXT("\n\n")+Medal.AwardText)); return FReply::Handled(); })
                    [SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6)[Insignia]
                        + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(6)
                            [SNew(STextBlock).Font(MissionUIStyle::GetRowFont(13)).Text(FText::FromString(Medal.Name).ToUpper())]]];
        }
        ChildSlot[MissionUIStyle::MakeDataPane(SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(8)[SNew(STextBlock).Font(MissionUIStyle::GetHeaderFont(15))
                .Text(FText::Format(INVTEXT("DECORATIONS EARNED: {0}"),FText::AsNumber(Earned.Num())))]
            + SVerticalBox::Slot().FillHeight(.6f).Padding(8)[SNew(SScrollBox)+SScrollBox::Slot()[Rows]]
            + SVerticalBox::Slot().FillHeight(.4f).Padding(8)[SNew(SScrollBox)+SScrollBox::Slot()[Details]])];
    }
private:
    TArray<TStrongObjectPtr<UTexture2D>> Textures;
    TArray<TUniquePtr<FSlateBrush>> Brushes;
    int32 Selected=0;
};
}
TSharedRef<SWidget> UAwardsDlg::RebuildWidget()
{
    UGameInstance* Instance=GetGameInstance();
    const auto* Players=Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    FS_PlayerGameInfo Pilot=Players ? Players->GetPlayerInfo() : FS_PlayerGameInfo{};
    if (const auto* Live=PlayerCharacter::GetCurrentPlayer(); Live && (Pilot.Name.IsEmpty() || Pilot.Name.Equals(Live->GetName(),ESearchCase::IgnoreCase))) Live->ToPlayerInfo(Pilot);
    TArray<FMedalInfo> Earned;
    const auto Empire = static_cast<EEMPIRE_NAME>(Pilot.Empire);
    for (uint32 Bit=0;Bit<16;++Bit)
    {
        const uint32 Flag = 1u << Bit;
        if ((static_cast<uint32>(Pilot.MedalsMask) & Flag) != 0)
            if (const auto* Medal = UAwardInfoRegistry::FindMedal(Flag, Empire))
                Earned.Add(*Medal);
    }
    return SNew(SPilotAwards,Earned,Empire);
}
