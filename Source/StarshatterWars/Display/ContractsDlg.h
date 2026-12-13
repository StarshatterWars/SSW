#pragma once

#include "BaseScreen.h"
#include "NavigationDestination.h"
#include "ContractsDlg.generated.h"

UCLASS(Blueprintable)
class STARSHATTERWARS_API UContractsDlg : public UBaseScreen
{
    GENERATED_BODY()

public:
    FGuid InitialRepairJourney;
    TFunction<FText(const FNavigationDestination&,bool)> OpenChart;

protected:
    TSharedRef<SWidget> RebuildWidget() override;
};
