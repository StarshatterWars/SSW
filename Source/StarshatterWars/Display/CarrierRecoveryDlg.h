#pragma once

#include "Blueprint/UserWidget.h"
#include "RadioTraffic.h"
#include "CarrierRecoveryDlg.generated.h"

UCLASS(Blueprintable)
class STARSHATTERWARS_API UCarrierRecoveryDlg : public UUserWidget
{
    GENERATED_BODY()

public:
    TOptional<FFleetRadioReport> FocusReport;

protected:
    TSharedRef<SWidget> RebuildWidget() override;

private:
    FText DescribeRecovery() const;
};
