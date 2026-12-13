#include "MissionObjectivesDlg.h"
#include "ShipBriefingPreview.h"
#include "MissionUIStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "FlightPanelStyle.h"
#include "Mission.h"
#include "MissionBriefingContent.h"
#include "AudioRouting.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundWave.h"
#include "TimerManager.h"
#include "Widgets/Layout/SSeparator.h"
void UMissionObjectivesDlg::SetMissionBriefing(const Mission& Mission,FText InTitle,FText Agent,FText Status,
    FSimpleDelegate OnAccept,FSimpleDelegate OnDecline,FSimpleDelegate OnClose)
{
    StopNarration();
    NarrationScript = MissionText::Resolve(Mission.GetBriefingCaptionText(), nullptr, Mission.GetStart());
    NarrationRecording = Mission.GetBriefingVoiceOverAsset(Mission.GetRadioBriefingSpeaker());
    SetAssignmentMetadata(Agent,Status,FText::GetEmpty());
    const FText BriefingText=FText::FromString(MissionBriefingContent::Build(Mission));
    if(auto* PC=GetOwningPlayer())
    {
        Rehearsal=CreateWidget<UShipBriefingPreview>(PC);
        if(Rehearsal)
        {
            Rehearsal->UseExternalPlaybackControls();auto Scene=Rehearsal->TakeWidget();
            Rehearsal->SetMissionScene(const_cast<class Mission*>(&Mission));Rehearsal->SetPreviewActive(true);
            const TWeakObjectPtr<UShipBriefingPreview> Preview(Rehearsal);
            auto Controls=SNew(SHorizontalBox);
            auto Add=[&](const FText& Label,void(UShipBriefingPreview::*Action)())
            {
                Controls->AddSlot().AutoWidth().Padding(0, 0, 7, 0)
                [
                    SNew(SButton).ContentPadding(FMargin(12, 6))
                    .OnClicked_Lambda([Preview,Action](){if(Preview.IsValid())(Preview.Get()->*Action)();return FReply::Handled();})
                    [SNew(STextBlock).Text(Label).Font(MissionUIStyle::GetRowFont(14))]
                ];
            };
            Add(INVTEXT("Restart"),&UShipBriefingPreview::RewindRehearsal);
            Add(INVTEXT("Play"),&UShipBriefingPreview::PlayRehearsal);
            Add(INVTEXT("Pause"),&UShipBriefingPreview::PauseRehearsal);
            Add(INVTEXT("Stop"),&UShipBriefingPreview::StopRehearsal);
            SetSupplement(SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                    [SNew(STextBlock).Text(INVTEXT("Mission rehearsal")).Font(MissionUIStyle::GetHeaderFont(14))]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).ContentPadding(FMargin(12, 6))
                        .Visibility(NarrationScript.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
                        .OnClicked_Lambda([this]() { ToggleNarration(); return FReply::Handled(); })
                        [
                            SNew(STextBlock)
                            .Text_Lambda([this]()
                            {
                                if (!NarrationPages.IsEmpty()) return INVTEXT("Stop briefing");
                                return NarrationRecording.IsEmpty() ? INVTEXT("Show captions") : INVTEXT("Play briefing");
                            })
                            .Font(MissionUIStyle::GetRowFont(14))
                        ]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
                [
                    SAssignNew(NarrationCaption, STextBlock)
                    .Visibility_Lambda([this]() { return NarrationPages.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
                    .Font(MissionUIStyle::GetRowFont(16)).ColorAndOpacity(MissionUIStyle::InfoValueText).AutoWrapText(true)
                ]
                + SVerticalBox::Slot().FillHeight(1)[SNew(SBorder).BorderImage(&FlightPanelStyle::Window()).Padding(0)[SNew(SBox).MinAspectRatio(16.f/9.f).MaxAspectRatio(16.f/9.f)[Scene]]]
                + SVerticalBox::Slot().AutoHeight()[Controls]);
        }
    }
    SetDetails(MoveTemp(InTitle),BriefingText,MoveTemp(OnAccept),MoveTemp(OnDecline),MoveTemp(OnClose));
}

void UMissionObjectivesDlg::ToggleNarration()
{
    if (!NarrationPages.IsEmpty())
    {
        StopNarration();
        return;
    }

    NarrationPages = MissionBriefingContent::CaptionPages(NarrationScript);
    if (NarrationPages.IsEmpty())
        return;

    if (!NarrationRecording.IsEmpty())
    {
        const TSoftObjectPtr<USoundWave> Recording{FSoftObjectPath(NarrationRecording)};
        if (USoundWave* Wave = Recording.LoadSynchronous(); Wave && Wave->GetDuration() > 0.f)
            if (UAudioComponent* Audio = SSWAudioRouting::Play2D(this, Wave, EStarshatterAudioChannel::Voice))
            {
                NarrationAudio = Audio;
                float ReadingSeconds = 0.f;
                for (const FString& Page : NarrationPages)
                    ReadingSeconds += MissionBriefingContent::CaptionReadSeconds(Page);
                NarrationCaptionScale = Wave->GetDuration() / ReadingSeconds;
                UE_LOG(LogTemp, Display, TEXT("[MissionBriefing] Preview playing recorded briefing %s"), *NarrationRecording);
            }
    }
    AdvanceNarration();
}

void UMissionObjectivesDlg::AdvanceNarration()
{
    UWorld* World = GetWorld();
    if (!World || !NarrationCaption || !NarrationPages.IsValidIndex(NarrationPage))
    {
        StopNarration();
        return;
    }

    const FString& Page = NarrationPages[NarrationPage++];
    NarrationCaption->SetText(FText::FromString(Page));
    const float ReadingSeconds = MissionBriefingContent::CaptionReadSeconds(Page) * NarrationCaptionScale;
    World->GetTimerManager().SetTimer(NarrationTimer, this, &UMissionObjectivesDlg::AdvanceNarration, ReadingSeconds, false);
}

void UMissionObjectivesDlg::StopNarration()
{
    if (UWorld* World = GetWorld())
        World->GetTimerManager().ClearTimer(NarrationTimer);
    if (UAudioComponent* Audio = NarrationAudio.Get())
        Audio->Stop();
    NarrationAudio.Reset();
    NarrationCaptionScale = 1.f;
    NarrationPages.Reset();
    NarrationPage = 0;
}

void UMissionObjectivesDlg::NativeDestruct()
{
    StopNarration();
    NarrationCaption.Reset();
    if (Rehearsal)
        Rehearsal->SetPreviewActive(false);
    Super::NativeDestruct();
}
