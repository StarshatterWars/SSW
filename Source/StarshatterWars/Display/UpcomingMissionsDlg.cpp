#include "UpcomingMissionsDlg.h"

#include "AgentCatalogSubsystem.h"
#include "FlightPanelStyle.h"
#include "MissionUIStyle.h"
#include "PlayerCharacter.h"
#include "SSWGameInstance.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> UUpcomingMissionsDlg::RebuildWidget()
{
    Rows = SNew(SVerticalBox);
    RefreshMissions();

    return SNew(SBorder).Padding(18).BorderImage(&FlightPanelStyle::Window())
        [SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 14)
            [SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1)
                [SNew(STextBlock).Text(INVTEXT("Upcoming Missions")).Font(MissionUIStyle::GetHeaderFont(16))]
                + SHorizontalBox::Slot().AutoWidth()
                [SNew(SButton).Text(INVTEXT("Back")).OnClicked_Lambda([this]()
                {
                    OnBack.ExecuteIfBound();
                    return FReply::Handled();
                })]]
            + SVerticalBox::Slot().FillHeight(1)
            [SNew(SScrollBox) + SScrollBox::Slot()[Rows.ToSharedRef()]]];
}

void UUpcomingMissionsDlg::RefreshMissions()
{
    if (!Rows)
        return;

    Rows->ClearChildren();
    auto* Game = Cast<USSWGameInstance>(GetGameInstance());
    const auto* Pilot = PlayerCharacter::GetCurrentPlayer();
    auto* Catalog = Game ? Game->GetSubsystem<UAgentCatalogSubsystem>() : nullptr;
    if (Catalog && Pilot)
    {
        for (const auto& Mission : Game->GetTrainingAgent().GetQueue(AgentAI::PilotKey(*Pilot)))
        {
            if (Mission.State != AgentAI::EState::Accepted)
                continue;
            Rows->AddSlot().AutoHeight().Padding(0, 0, 0, 8)
                [SNew(STextBlock).Text(Catalog->GetMissionTitle(Mission.MissionId))
                    .Font(MissionUIStyle::GetRowFont(14)).AutoWrapText(true)];
        }
    }
    if (Rows->GetChildren()->Num() == 0)
    {
        Rows->AddSlot().AutoHeight()
            [SNew(STextBlock).Text(INVTEXT("No missions queued")).Font(MissionUIStyle::GetRowFont(14))];
    }
}

void UUpcomingMissionsDlg::ReleaseSlateResources(bool bReleaseChildren)
{
    Super::ReleaseSlateResources(bReleaseChildren);
    Rows.Reset();
}
