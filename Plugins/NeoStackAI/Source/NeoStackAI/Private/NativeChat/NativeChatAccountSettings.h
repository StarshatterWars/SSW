// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class SWidget;
class FJsonValue;
namespace NeoStackNativeChat
{
TSharedRef<SWidget> BuildNativeAccountSettings();
struct FNativeAccountSummary
{
	FText Plan, Usage, Credits, CreditTotal;
	FString Reset;
};
struct FNativeAccountOrganization { FString Id, Name, Role; };
// Only recognized display fields are retained. Missing usage is never interpreted as zero.
FNativeAccountSummary ParseNativeAccountSummary(const FString& Json);
bool ParseNativeAccountOrganizations(const TArray<TSharedPtr<FJsonValue>>& Values, TArray<TSharedPtr<FNativeAccountOrganization>>& Out);
}
