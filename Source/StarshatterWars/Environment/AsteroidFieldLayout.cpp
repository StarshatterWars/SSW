#include "AsteroidFieldLayout.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
using FBeltMap = TMap<FString, TArray<FSSWBeltRock>>;

FBeltMap LoadSSWBeltCatalog(TMap<FString,uint32>* Seeds=nullptr)
{
    FString Document;
    TSharedPtr<FJsonObject> Root;
    if (!FFileHelper::LoadFileToString(Document, *(FPaths::ProjectContentDir()/TEXT("GameData/Galaxy/asteroid_fields.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Document), Root) || !Root) return {};
    FBeltMap Result;
    for (const auto& Pair : Root->Values)
    {
        const TSharedPtr<FJsonObject>* Field = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
        double Version = 0;
        if (!Pair.Value->TryGetObject(Field) || !(*Field)->TryGetNumberField(TEXT("layoutVersion"), Version) ||
            Version != 1 || !(*Field)->TryGetArrayField(TEXT("rocks"), Rows)) return {};
        uint32 Seed=0;
        if (!(*Field)->TryGetNumberField(TEXT("seed"),Seed)) return {};
        if (Seeds) Seeds->Add(FString(*Pair.Key),Seed);
        auto& Rocks = Result.Add(FString(*Pair.Key));
        Rocks.Reserve(Rows->Num());
        for (const auto& Row : *Rows)
        {
            const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
            if (!Row->TryGetArray(Values) || Values->Num() != 4) return {};
            double V[4];
            for (int32 Axis = 0; Axis < 4; ++Axis)
                if (!(*Values)[Axis]->TryGetNumber(V[Axis]) || !FMath::IsFinite(V[Axis])) return {};
            if (V[3] <= 0) return {};
            Rocks.Add(FSSWBeltRock{FVector(V[0],V[1],V[2]),V[3]});
        }
    }
    return Result;
}
}

const TArray<FSSWBeltRock>* FindBakedAsteroids(const FString& Region)
{
    static const FBeltMap Belts = LoadSSWBeltCatalog();
    return Belts.Find(Region);
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Crc.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWBeltMigration, "SSW.Universe.BeltMigration",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSSWBeltMigration::RunTest(const FString&)
{
    TMap<FString,uint32> Seeds;
    const auto Belts = LoadSSWBeltCatalog(&Seeds);
    TestEqual(TEXT("Migrated fields"), Belts.Num(), 23);
    int32 Total = 0;
    for (const auto& Pair : Belts)
    {
        FRandomStream Random(static_cast<int32>(Seeds.FindChecked(Pair.Key)));
        VisitAsteroidField(*Pair.Key, Pair.Value.Num(), [&](const FVector& P, int32 Index, double Mass)
        {
            const double X = Random.FRandRange(-491520.,491520.);
            const double Y = Random.FRandRange(-49152.,49152.);
            const double Z = Random.FRandRange(-491520.,491520.);
            const double M = Random.FRandRange(1.e7,1.e8);
            if (!P.Equals(FVector(X,Y,Z),1.e-6) || FMath::Abs(Mass-M)>1.e-6)
                AddError(FString::Printf(TEXT("%s rock %d differs"), *Pair.Key, Index));
            ++Total;
        });
    }
    TestEqual(TEXT("Migrated rocks"), Total, 1168);
    return true;
}
#endif
