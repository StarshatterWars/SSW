#include "WorldPresentationScale.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldPresentationScaleTest,
    "Starshatter.Presentation.WorldScale.Framing",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWorldPresentationScaleTest::RunTest(const FString&)
{
    using namespace SSWWorldPresentation;

    const FVector RegionOrigin(700000, -800000, 400000);
    const FVector Camera(0, 2, -20);
    const FVector HullEdge(5, 0, 0);
    const FVector LegacyOffset = ProjectRegionPoint(RegionOrigin, HullEdge, LegacyUnitsPerMeter)
        - ProjectRegionPoint(RegionOrigin, Camera, LegacyUnitsPerMeter);
    const FVector FullSizeOffset = ProjectRegionPoint(RegionOrigin, HullEdge, FullSizeUnitsPerMeter)
        - ProjectRegionPoint(RegionOrigin, Camera, FullSizeUnitsPerMeter);

    TestTrue(TEXT("Hull and camera separation grows by 100"), FullSizeOffset.Equals(LegacyOffset * 100));
    TestTrue(TEXT("Screen projection at unchanged FOV is preserved"),
        FVector2D(FullSizeOffset.Y, FullSizeOffset.Z) / FullSizeOffset.X ==
        FVector2D(LegacyOffset.Y, LegacyOffset.Z) / LegacyOffset.X);
    TestTrue(TEXT("Region origin stays in its own coordinate space"),
        ProjectRegionPoint(RegionOrigin, FVector::ZeroVector, FullSizeUnitsPerMeter).Equals(RegionOrigin));
    return true;
}
#endif
