// Copyright 2025-2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "BlueprintPropertyTestObject.generated.h"

/**
 * Reflection fixture for property-binding automation tests.
 *
 * The native accessor intentionally clamps the effective numeric value so the
 * binding tests can prove that readback and rollback use reflected accessors,
 * not the property's backing bytes.
 */
UCLASS(Transient)
class NEOSTACKAI_API UNeoStackBlueprintPropertyTestObject : public UObject
{
	GENERATED_BODY()

public:
	UNeoStackBlueprintPropertyTestObject();

	float GetClampedValue() const
	{
		return EffectiveClampedValue;
	}

	void SetClampedValue(float InValue)
	{
		++SetterCallCount;
		ClampedValue = InValue;
		EffectiveClampedValue = FMath::Clamp(InValue, 0.0f, 1.0f);
	}

	int32 GetSetterCallCount() const
	{
		return SetterCallCount;
	}

	float GetBackingClampedValue() const
	{
		return ClampedValue;
	}

	int32 GetStaticNumber(int32 Index) const
	{
		check(Index >= 0 && Index < UE_ARRAY_COUNT(StaticNumbers));
		return StaticNumbers[Index];
	}

private:
	UPROPERTY(Getter = GetClampedValue, Setter = SetClampedValue)
	float ClampedValue = -1.0f;

	UPROPERTY()
	int32 StaticNumbers[2];

	float EffectiveClampedValue = 0.25f;
	int32 SetterCallCount = 0;
};
