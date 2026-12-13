// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class SWidget;
namespace NeoStackNativeChat
{
class FNativeStudioState;
struct FNativeStudioField;
TSharedRef<SWidget> BuildNativeStudioFileInput(const TSharedRef<FNativeStudioState>& State, const FString& Model, const FNativeStudioField& Field);
}
