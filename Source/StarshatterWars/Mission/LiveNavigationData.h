#pragma once
#include "CoreMinimal.h"
#include "MissionNavObjectListObject.h"

// Value snapshots only: map and list never own or retain simulation objects.
struct FLiveNavigationContact
{
    uint32 Id = 0;
    FString Name, ClassName, DesignName, System, Sector;
    FVector Location = FVector::ZeroVector;
    FLinearColor Color = FLinearColor::White;
    EMissionNavObjectType Type = EMissionNavObjectType::None;
    double Distance = 0;
    bool bLocal = false;
    bool bPlayer = false;
    bool bLastKnown = false;
};

// A plot is a value owned by the chart. It can never become a sensor fix.
struct FSSWChartMemory
{
    struct FSample { FLiveNavigationContact Plot; uint32 Time; };
    TMap<uint32, FSample> History;
    uint32 Observer=0;
    void Begin(uint32 Id)
    {
        if (Observer!=Id) { History.Reset(); Observer=Id; }
    }
    void Observe(const FLiveNavigationContact& Row, uint32 Stamp, const FVector& Measurement, bool Unknown=false)
    {
        if (auto* Old=History.Find(Row.Id); Old && int32(Stamp-Old->Time)<=0) return;
        FSample Sample{Row,Stamp};
        Sample.Plot.Location=Measurement;
        Sample.Plot.bLastKnown=true;
        if (Unknown) Sample.Plot.Type=EMissionNavObjectType::None;
        Sample.Plot.Color=FLinearColor(.54f,.61f,.66f,.8f);
        History.Add(Row.Id,MoveTemp(Sample));
    }
    void Append(uint32 Now,TArray<FLiveNavigationContact>& Chart)
    {
        if (History.IsEmpty()) return;
        TSet<uint32> Visible;
        for (const auto& Row : Chart) Visible.Add(Row.Id);
        for (auto It=History.CreateIterator(); It; ++It)
        {
            const auto& Sample=It.Value();
            const uint32 AgeMs=Now-Sample.Time;
            const uint32 Lifetime=Sample.Plot.Type==EMissionNavObjectType::Station ? 300000u :
                Sample.Plot.Type==EMissionNavObjectType::Starship ? 90000u : 30000u;
            if (AgeMs>=Lifetime) { It.RemoveCurrent(); continue; }
            if (Visible.Contains(It.Key())) continue;
            auto& Row=Chart.Add_GetRef(Sample.Plot);
            Row.Name+=FString::Printf(TEXT("  LAST KNOWN %us"),AgeMs/1000u);
        }
    }
};
struct FLiveNavigationWaypoint
{
    FVector Location = FVector::ZeroVector;
    FString Sector, Label;
    int32 PlanIndex = INDEX_NONE;
    bool bNext = false;
};
