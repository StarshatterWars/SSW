#include "FreightManifest.h"

#include "Game.h"
#include "Instruction.h"
#include "SimRegion.h"
#include "StarSystem.h"
#include "Misc/Crc.h"

TOptional<SSWFreightManifest::FLoad> SSWFreightManifest::Assign(
    const TArray<FSSWCargoOption>& Options, const FSSWCargoCapacity& Capacity,
    const char* ShipName, const char* Registry)
{
    struct FAvailableLoad
    {
        const FSSWCargoOption* Option;
        int32 Maximum;
    };
    TArray<FAvailableLoad, TInlineAllocator<8>> Available;
    for (const FSSWCargoOption& Option : Options)
    {
        int32 Maximum = Option.Maximum;
        if (Option.bPassengers)
            Maximum = FMath::Min(Maximum, Capacity.PassengerBerths);
        else if (Option.Unit == TEXT("t"))
        {
            if (!FMath::IsFinite(Capacity.Tonnes) || Maximum < 1)
                continue;
            Maximum = FMath::FloorToInt32(FMath::Clamp(Capacity.Tonnes, 0.0, static_cast<double>(Maximum)));
        }
        else if (Capacity.Tonnes <= 0)
            continue;

        if (!Option.Item.IsEmpty() && Option.Minimum > 0 && Maximum >= Option.Minimum)
            Available.Add({&Option, Maximum});
    }
    if (Available.IsEmpty()) return {};

    const uint32 NameSeed = FCrc::StrCrc32(ShipName);
    FRandomStream Random(static_cast<int32>(FCrc::StrCrc32(Registry, NameSeed)));
    const FAvailableLoad& Selected = Available[Random.RandRange(0, Available.Num() - 1)];
    const FSSWCargoOption& Option = *Selected.Option;
    FLoad Load;
    Load.Item = Option.Item;
    Load.Unit = Option.Unit;
    Load.Quantity = Random.RandRange(Option.Minimum, Selected.Maximum);
    Load.FinishedItem = Option.FinishedItem;
    Load.bPassengers = Option.bPassengers;
    return Load;
}

void SSWFreightManifest::FLoad::CaptureOrigin(SimRegion& Region, const FVector& Position)
{
    if (Origin.IsSet()) return;

    FEndpoint Endpoint;
    if (const StarSystem* System = Region.GetSystem())
        Endpoint.System = UTF8_TO_TCHAR(System->GetName());
    Endpoint.Sector = UTF8_TO_TCHAR(Region.GetName());
    Endpoint.RegionPosition = Position;
    Origin = MoveTemp(Endpoint);
}

void SSWFreightManifest::FLoad::CaptureDestination(Instruction& LastWaypoint)
{
    if (Destination.IsSet() || !LastWaypoint.GetRegionName()[0]) return;

    FEndpoint Endpoint;
    if (SimRegion* Region = LastWaypoint.GetRegion())
        if (const StarSystem* System = Region->GetSystem())
            Endpoint.System = UTF8_TO_TCHAR(System->GetName());
    Endpoint.Sector = UTF8_TO_TCHAR(LastWaypoint.GetRegionName());
    Endpoint.Site = UTF8_TO_TCHAR(LastWaypoint.GetTargetName());
    // Read the authored position without resolving or modifying the live route.
    Endpoint.RegionPosition = OtherHand(LastWaypoint.GetRLoc().BaseLocation());
    Destination = MoveTemp(Endpoint);
}

bool SSWFreightManifest::CanResolve(double DistanceMetres, double SensorRangeMetres)
{
    constexpr double MaxScanDistanceMetres = 25000.0;
    constexpr double ScanRangeFraction = 0.25;
    return FMath::IsFinite(DistanceMetres) && DistanceMetres >= 0.0 &&
        FMath::IsFinite(SensorRangeMetres) && SensorRangeMetres > 0.0 &&
        DistanceMetres <= FMath::Min(MaxScanDistanceMetres, SensorRangeMetres * ScanRangeFraction);
}
