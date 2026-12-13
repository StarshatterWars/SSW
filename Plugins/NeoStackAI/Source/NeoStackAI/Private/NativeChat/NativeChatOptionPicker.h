// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatOptions.h"
class SWidget;

namespace NeoStackNativeChat
{
// Large catalogs use a bounded virtualized popup. Stable values are committed
// only on an explicit click/Enter, never while arrow-key navigation moves.
TSharedRef<SWidget> MakeOptionPicker(const FAgentOption& Option,TFunction<void(const FString&)> OnCommit);
}
