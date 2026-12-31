#include "RegionalBelt.h"
#include "Asteroid.h"
#include "AsteroidFieldLayout.h"
#include "Dom/JsonObject.h"
#include "SimRegion.h"
#include "Ship.h"
#include "ShipDesign.h"

bool RegionalBelt::RestoreHold(Ship& Vessel,const FJsonObject& Inventory,const FString& Hold,const FString& Pilot)
{
    FString Id,Owner,Mineral;
    double Version=0.,Balance=0.;
    if (!Inventory.TryGetStringField(TEXT("hold"),Id) || Id!=Hold ||
        !Inventory.TryGetNumberField(TEXT("version"),Version) || !FMath::IsFinite(Version) ||
        Version<0. || Version>9007199254740991. || Version!=FMath::FloorToDouble(Version) ||
        !Inventory.TryGetNumberField(TEXT("tonnes"),Balance) || !FMath::IsFinite(Balance) || Balance<0.) return false;
    // A missing hold has no claim on pre-existing mission cargo.
    if (Version==0.) return Balance==0. && Vessel.GetMinedOreTonnes()==0.;
    if (!Inventory.TryGetStringField(TEXT("actor"),Owner) || Owner!=Pilot ||
        !Inventory.TryGetStringField(TEXT("mineral"),Mineral) || Mineral.IsEmpty() || !Vessel.Design()) return false;
    const double Capacity=Vessel.Design()->CargoCapacity.Tonnes-(Vessel.GetCourierPackage()?Vessel.GetCourierPackage()->Tonnes:0.);
    if (Balance>FMath::Min(Capacity,double(MAX_int32))) return false;
    if (const auto& Cargo=Vessel.GetCargoManifest(); Cargo &&
        (Cargo->Unit!=TEXT("t") || Cargo->Item!=Mineral || Cargo->bPassengers)) return false;
    const double Delta=Balance-Vessel.GetMinedOreTonnes();
    if (Delta>0.) Vessel.LoadMinedOre(Mineral,Delta,false);
    else if (Delta<0.) Vessel.UnloadMinedOre(-Delta,false);
    return FMath::IsNearlyEqual(Balance,Vessel.GetMinedOreTonnes(),1.e-8);
}

bool RegionalBelt::Apply(SimRegion& Region, const FJsonObject& Frame, const FString& World, const FString& Version)
{
    FString Id, Catalog;
    if (World.IsEmpty() || Version.IsEmpty() || !Frame.TryGetStringField(TEXT("worldId"),Id) || Id!=World ||
        !Frame.TryGetStringField(TEXT("catalogVersion"),Catalog) || Catalog!=Version) return false;
    const FString Name=UTF8_TO_TCHAR(Region.GetName());
    const auto* Layout=FindBakedAsteroids(Name);
    const TSharedPtr<FJsonObject>* System=nullptr;
    const TSharedPtr<FJsonObject>* Status=nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Bodies=nullptr;
    if (!Layout || !Frame.TryGetObjectField(TEXT("system"),System) ||
        !Frame.TryGetObjectField(TEXT("beltStatus"),Status) || !(*System)->TryGetArrayField(TEXT("bodies"),Bodies)) return false;
    for (const auto& Body:*Bodies)
    {
        const TArray<TSharedPtr<FJsonValue>>* Regions=nullptr;
        const TSharedPtr<FJsonObject>* Node=nullptr;
        if (!Body->TryGetObject(Node) || !(*Node)->TryGetArrayField(TEXT("regions"),Regions)) return false;
        for (const auto& Entry:*Regions)
        {
            FString Label;
            if (!Entry->TryGetObject(Node) || !(*Node)->TryGetStringField(TEXT("name"),Label)) return false;
            if (Label!=Name) continue;
            const TSharedPtr<FJsonObject> *Field=nullptr,*Info=nullptr,*Scales=nullptr;
            const TArray<TSharedPtr<FJsonValue>>* Rows=nullptr;
            double Schema=0;
            if (!(*Node)->TryGetObjectField(TEXT("asteroidField"),Field) ||
                !(*Field)->TryGetNumberField(TEXT("layoutVersion"),Schema) || Schema!=1 ||
                !(*Field)->TryGetStringField(TEXT("id"),Id) || !(*Field)->TryGetArrayField(TEXT("rocks"),Rows) ||
                Rows->Num()!=Layout->Num() || !(*Status)->TryGetObjectField(Id,Info) ||
                !(*Info)->TryGetObjectField(TEXT("radiusScale"),Scales)) return false;
            // Reject reordered contacts before mutating even one simulation object.
            for (int32 I=0; I<Rows->Num(); ++I)
            {
                const TArray<TSharedPtr<FJsonValue>>* Data=nullptr;
                if (!(*Rows)[I]->TryGetArray(Data) || Data->Num()!=4) return false;
                const auto& Local=(*Layout)[I];
                for (int32 J=0; J<4; ++J)
                {
                    double N=0;
                    if (!(*Data)[J]->TryGetNumber(N) || !FMath::IsNearlyEqual(N,J==3?Local.Mass:Local.Offset[J],1.e-6)) return false;
                }
            }
            TArray<double> Fractions;
            Fractions.Init(1.,Layout->Num());
            for (const auto& Pair:(*Scales)->Values)
            {
                const FString Key(Pair.Key);
                int32 Index=0;
                double Radius=0;
                if (!LexTryParseString(Index,*Key) || FString::FromInt(Index)!=Key || !Fractions.IsValidIndex(Index) ||
                    !Pair.Value->TryGetNumber(Radius) || !FMath::IsFinite(Radius) || Radius<0 || Radius>1) return false;
                Fractions[Index]=Radius*Radius*Radius;
            }
            for (ListIter<Asteroid> It=Region.GetRoids(); ++It;)
            {
                if (!It.value() || !Fractions.IsValidIndex(It->GetContactId())) continue;
                const double Restored=It->ReturnExtractedOre(TNumericLimits<double>::Max());
                const double Full=It->GetResource().AmountTonnes;
                const double Amount=Full*(1.-Fractions[It->GetContactId()]);
                if (Restored>0 || Amount>0) It->ExtractOre(Amount);
            }
            return true;
        }
    }
    return false;
}
