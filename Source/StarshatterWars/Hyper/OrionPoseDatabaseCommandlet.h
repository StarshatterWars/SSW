#pragma once

#include "Commandlets/Commandlet.h"
#include "OrionPoseDatabaseCommandlet.generated.h"

UCLASS()
class UOrionPoseDatabaseCommandlet : public UCommandlet
{
    GENERATED_BODY()

public:
    int32 Main(const FString& Params) override;
};
