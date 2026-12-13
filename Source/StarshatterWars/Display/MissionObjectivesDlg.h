#pragma once
#include "MissionsDlg.h"
#include "MissionObjectivesDlg.generated.h"
class Mission;
UCLASS(Blueprintable)
class STARSHATTERWARS_API UMissionObjectivesDlg : public UMissionsDlg
{
    GENERATED_BODY()
public:
    void SetMissionBriefing(const Mission&,FText InTitle,FText Agent,FText AssignmentStatus,
        FSimpleDelegate OnAccept,FSimpleDelegate OnDecline,FSimpleDelegate OnClose);
protected:
    virtual void NativeDestruct() override;
private:
    UPROPERTY(Transient) TObjectPtr<class UShipBriefingPreview> Rehearsal;
    TSharedPtr<class STextBlock> NarrationCaption;
    TWeakObjectPtr<class UAudioComponent> NarrationAudio;
    FString NarrationRecording;
    float NarrationCaptionScale = 1.f;
    FString NarrationScript;
    TArray<FString> NarrationPages;
    int32 NarrationPage = 0;
    FTimerHandle NarrationTimer;
    void ToggleNarration();
    void AdvanceNarration();
    void StopNarration();
};
