// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "LuaPropertyTableTestObject.generated.h"

USTRUCT()
struct FNeoStackPropertyTestRow
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category="Test") int32 Count=7;
	UPROPERTY(EditAnywhere, Category="Test") FString Label=TEXT("original");
};

USTRUCT()
struct FNeoStackPropertyTestNested
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category="Test") FNeoStackPropertyTestRow Row;
	UPROPERTY(EditAnywhere, Category="Test") TArray<FNeoStackPropertyTestRow> Rows;
	UPROPERTY(EditAnywhere, Category="Test") TMap<FName,FNeoStackPropertyTestRow> ByName;
};

/** Reflection-only fixture; no gameplay dependencies or runtime behavior. */
UCLASS()
class NEOSTACKAI_API UNeoStackLuaPropertyTableTestObject : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category="Test") int32 Scalar=1;
	UPROPERTY(VisibleAnywhere, Category="Test") int32 ReadOnly=13;
	int32 GetNativeValue() const { return NativeValue; }
	void SetNativeValue(int32 Value) { ++NativeSetterCalls; NativeValue=FMath::Clamp(Value,0,10); }
	UPROPERTY(EditAnywhere, Getter=GetNativeValue, Setter=SetNativeValue, Category="Test") int32 NativeValue=1;
	UPROPERTY(VisibleAnywhere, Category="Test") int32 NativeSetterCalls=0;
	UPROPERTY(EditAnywhere, Category="Test") FNeoStackPropertyTestNested Nested;
	UPROPERTY(EditAnywhere, Category="Test") TArray<FNeoStackPropertyTestRow> Rows;
	UPROPERTY(EditAnywhere, Category="Test") TMap<FName,FNeoStackPropertyTestRow> ByName;
	UPROPERTY(EditAnywhere, Category="Test") TSet<FName> Names;
};
