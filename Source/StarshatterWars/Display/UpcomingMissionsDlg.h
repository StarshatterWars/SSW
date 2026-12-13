#pragma once

#include "BaseScreen.h"
#include "UpcomingMissionsDlg.generated.h"

class SVerticalBox;

UCLASS(Blueprintable)
class STARSHATTERWARS_API UUpcomingMissionsDlg : public UBaseScreen
{
    GENERATED_BODY()

public:
    FSimpleDelegate OnBack;
    void RefreshMissions();

protected:
    TSharedRef<SWidget> RebuildWidget() override;
    void ReleaseSlateResources(bool bReleaseChildren) override;

private:
    TSharedPtr<SVerticalBox> Rows;
};
