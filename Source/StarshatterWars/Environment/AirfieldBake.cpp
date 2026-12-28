#include "AirfieldBake.h"
#include "HyperBiomes.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

FString FAirfieldBake::Path(const FSite& Field)
{
    return FPaths::ProjectContentDir()/TEXT("GameData/Galaxy/Airfields")/(FString(Field.Name)+TEXT(".bin"));
}

uint32 FAirfieldBake::Signature(const FSite& Field)
{
    uint32 Key=FCrc::StrCrc32(*FString::Printf(TEXT("SSW1/%s/%s/%d/%d/%d/%d"),Field.Region,Field.Name,Field.X,Field.Z,N,Step));
    for (const auto& B:HyperBiomes::Definitions()) Key=FCrc::StrCrc32(*B.Name.ToString(),Key);
    return Key;
}

uint8 FAirfieldBake::Density(uint8 Biome)
{
    using F=HyperBiomes::EFamily;
    switch(HyperBiomes::Definitions()[Biome].Id)
    {
    case F::Forest: return 220;
    case F::Wetland: return 170;
    case F::Grassland: return 140;
    case F::Tundra: return 55;
    case F::Alpine: return 35;
    case F::Desert: return 18;
    case F::Barren: return 12;
    default: return 0; // No land scatter on open water or gas giants.
    }
}

bool FAirfieldBake::Load(const FSite& Field)
{
    TArray<uint8> Bytes;
    constexpr int32 Size=N*N*sizeof(FCell);
    if (!FFileHelper::LoadFileToArray(Bytes,*Path(Field)) || Bytes.Num()!=Size+4) return false;
    uint32 Stored;
    FMemory::Memcpy(&Stored,Bytes.GetData()+Size,4);
    if (Stored!=FCrc::MemCrc32(Bytes.GetData(),Size,Signature(Field))) return false;
    const int32 Count=HyperBiomes::Definitions().Num();
    TArray<FCell> Parsed;
    Parsed.SetNumUninitialized(N*N);
    FMemory::Memcpy(Parsed.GetData(),Bytes.GetData(),Size);
    for (const auto& C:Parsed)
        if (!FMath::IsFinite(C.Height) || C.Primary>=Count || C.Secondary>=Count || C.Blend>128) return false;
    Cells=MoveTemp(Parsed);
    Site=&Field;
    return true;
}

const FAirfieldBake::FCell* FAirfieldBake::Find(double X,double Z) const
{
    const double U=X-Site->X,V=Z-Site->Z;
    if (!(FMath::Abs(U)<=Radius && FMath::Abs(V)<=Radius)) return nullptr;
    return &Cells[FMath::RoundToInt((V+Radius)/Step)*N+FMath::RoundToInt((U+Radius)/Step)];
}

// Caller has already tested the bounds.
double FAirfieldBake::Interpolate(double X,double Z) const
{
    const double U=(X-Site->X+Radius)/Step,V=(Z-Site->Z+Radius)/Step;
    const int32 I=FMath::Min(int32(U),N-2),J=FMath::Min(int32(V),N-2);
    const FCell* P=&Cells[J*N+I];
    return FMath::BiLerp(double(P->Height),double(P[1].Height),double(P[N].Height),double(P[N+1].Height),U-I,V-J);
}
