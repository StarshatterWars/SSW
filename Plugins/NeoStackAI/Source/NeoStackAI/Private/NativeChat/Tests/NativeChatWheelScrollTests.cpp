// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatWheelScroll.h"
#include "Misc/AutomationTest.h"
#include <limits>

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeWheelMapperSafetyTest, "NeoStack.NativeChat.Wheel.MapperSafety",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeWheelMapperSafetyTest::RunTest(const FString&)
{
	int32 Calls = 0;
	const auto Unused = [&Calls](int32) { ++Calls; return 64.0; };
	const auto Empty = MapNativeWheelDistance(0.0, 0, 96.0, Unused);
	TestEqual(TEXT("Empty source stays at origin"), Empty.Offset, 0.0);
	const auto NonFinite = MapNativeWheelDistance(1.25, 3, std::numeric_limits<double>::infinity(), Unused);
	TestEqual(TEXT("Non-finite input preserves an existing valid position"), NonFinite.Offset, 1.25);
	TestEqual(TEXT("Empty/non-finite input never measures widgets"), Calls, 0);
	const double Heights[] = {0.0, std::numeric_limits<double>::quiet_NaN(), -2.0, 192.0};
	const auto ZeroForward = MapNativeWheelDistance(0.0, 4, 96.0, [&Heights](int32 Index) { return Heights[Index]; });
	TestEqual(TEXT("Invalid/zero-height rows do not consume pixels"), ZeroForward.Offset, 3.5);
	TestEqual(TEXT("Each forward row is visited once"), ZeroForward.MeasuredRows, 4);
	const auto ZeroBackward = MapNativeWheelDistance(3.0, 4, -96.0, [&Heights](int32 Index) { return Heights[Index]; });
	TestEqual(TEXT("Backward zero-height run terminates at start"), ZeroBackward.Offset, 0.0);
	TestEqual(TEXT("Backward zero-height run is bounded by row count"), ZeroBackward.MeasuredRows, 3);
	const auto BeyondEnd = MapNativeWheelDistance(0.0, 32, 1e200, [](int32) { return 1.0; });
	TestEqual(TEXT("Large finite input reaches end without an unbounded loop"), BeyondEnd.Offset, 32.0);
	TestEqual(TEXT("Large finite input visits at most ItemCount"), BeyondEnd.MeasuredRows, 32);
	const auto NearBoundary = MapNativeWheelDistance(1.0 + 1e-7, 3, -1e-4, [](int32 Index) { return Index == 1 ? 1e6 : 192.0; });
	TestTrue(TEXT("A small real fraction is retained rather than snapped across the boundary"), NearBoundary.Offset > 1.0 && NearBoundary.Offset < 1.0 + 1e-7);
	// The actual SNativeTranscript/Slate geometry suite is the distance oracle;
	// this unit test covers admission and finite degenerate-height traversal.
	return true;
}
}
#endif
