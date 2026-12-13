#pragma once

#include "Blueprint/UserWidget.h"
#include "TaskforceDlg.generated.h"

class CombatGroup;

FString ResolveFleetTaskForce(CombatGroup* Group);

class SVerticalBox;
enum class EActiveTimerReturnType : uint8;

UCLASS(Blueprintable)
class STARSHATTERWARS_API UTaskforceDlg : public UUserWidget
{
    GENERATED_BODY()

protected:
    TSharedRef<SWidget> RebuildWidget() override;
    void ReleaseSlateResources(bool bReleaseChildren) override;

private:
    EActiveTimerReturnType RefreshRows(double CurrentTime, float DeltaTime);

    TSharedPtr<SVerticalBox> Rows;
    FString LastSnapshot;
};
