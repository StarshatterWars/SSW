// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/App.h"
#include "Framework/Application/SlateApplication.h"
#include "RHI.h"

namespace NeoStackNativeChat
{
// NonNullRHI classifies discovery. This runtime guard also rejects direct or
// custom runner invocation before it can create a zero-geometry Slate fixture.
inline bool RequireNativeChatRendering(FAutomationTestBase& Test)
{
	if (FSlateApplication::IsInitialized() && FApp::CanEverRender() && !GUsingNullRHI) return true;
	Test.AddError(TEXT("This native Slate test requires real widget drawing and a non-null RHI. Run it in the render inventory; NullRHI/headless execution is not a pass or skip."));
	return false;
}
}
#endif
