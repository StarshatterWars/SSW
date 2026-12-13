#pragma once

#include "Delegates/Delegate.h"

class SWidget;

TSharedRef<SWidget> MakeOrionTongitsPanel(FSimpleDelegate Close, class ANPCTongitsActor* First = nullptr, class ANPCTongitsActor* Second = nullptr);

TSharedRef<SWidget> MakeOrionMWRHandbook(FSimpleDelegate Close);

// Card numbers use the ace-low Tongits order. INDEX_NONE requests the reverse.
TSharedRef<SWidget> MakeMWRCard(int32 Id,float Width);
