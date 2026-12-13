// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "ProjectIndexTypes.h"
class SWidget;
class UProjectIndexManager;
namespace NeoStackNativeChat
{
// Shell-owned, nonsecret draft survives section navigation. Credentials remain
// in the short-lived page only and are never copied from saved settings.
struct FNativeIndexingDraft
{
	NeoStackProjectIndex::FSettingsView Values;
	FString Dimensions;
	bool bInitialized = false, bDirty = false;
};
TSharedRef<SWidget> BuildNativeIndexingSettings(UProjectIndexManager* Manager = nullptr,
	TSharedPtr<FNativeIndexingDraft> Draft = nullptr);
}
