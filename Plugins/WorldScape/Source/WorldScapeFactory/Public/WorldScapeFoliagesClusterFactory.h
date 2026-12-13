// Copyright 2021 IOLACORP STUDIO. All Rights Reserved

#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "AssetTypeCategories.h"
#include <WorldScapeFoliages/Public/WorldScapeFoliagesCluster.h>

#include "WorldScapeFoliagesClusterFactory.generated.h"

UCLASS()
class WORLDSCAPEFACTORY_API UWorldScapeFoliagesClusterFactory : public UFactory
{
	GENERATED_BODY()

public:
	UWorldScapeFoliagesClusterFactory();
	// Begin UFactory Interface
	virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	// End UFactory Interface
};