// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
// Engine-version shims for native chat code that must build on UE 5.5-5.8.
#include "Runtime/Launch/Resources/Version.h"
#include "Widgets/SWidget.h"
#include "Types/SlateAttributeMetaData.h"

namespace NeoStackNativeChat
{
	// UE 5.8 added SWidget::UpdateAllAttributes; it forwards to this static,
	// which exists on every supported engine.
	inline void UpdateAllAttributes(SWidget& Widget)
	{
		FSlateAttributeMetaData::UpdateAllAttributes(Widget, FSlateAttributeMetaData::EInvalidationPermission::AllowInvalidation);
	}
}
