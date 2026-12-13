// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
class SWidget;
namespace NeoStackNativeChat
{
// A geometry-only fixture around the production SNativeTranscript subclass.
// No session, document, service, persistence, or mocked scroll arithmetic.
struct FNativeWheelGeometrySample
{
	bool bMarkerAvailable = false;
	bool bWasAtEndOfList = false;
	bool bHasCurrentTailBound = false;
	FVector2D ViewportSize = FVector2D::ZeroVector;
	FVector2D MarkerPosition = FVector2D::ZeroVector;
	FVector2D MarkerSize = FVector2D::ZeroVector;
	FVector2D MarkerAbsolutePosition = FVector2D::ZeroVector;
	double LayoutScale = 1.0;
	int32 ConstructedRows = 0;
	uint64 GenerationCount = 0, BackfillCorrections = 0;
};
TSharedRef<SWidget> CreateNativeWheelGeometryForTest(const TArray<float>& Heights);
void PositionNativeWheelGeometryForTest(const TSharedRef<SWidget>& Widget, int32 RowIndex);
void PositionNativeWheelGeometryAtTailForTest(const TSharedRef<SWidget>& Widget);
void PositionNativeWheelGeometryAtOffsetForTest(const TSharedRef<SWidget>& Widget, float Offset);
FNativeWheelGeometrySample ReadNativeWheelFirstTailPaintForTest(const TSharedRef<SWidget>& Widget);
void ChangeNativeWheelGeometryStampForTest(const TSharedRef<SWidget>& Widget, int32 Kind);
FNativeWheelGeometrySample ReadNativeWheelGeometryForTest(const TSharedRef<SWidget>& Widget, int32 MarkerIndex);
}
#endif
