#pragma once
#include "CoreMinimal.h"

// All distances are metres on the reference sphere in planet-local coordinates.
// Sample adjacent cells in 3D to avoid longitude seams and polar singularities.
struct FWSBiomeRules
{
    enum class EKind : uint8 { Other, Canopy, Grass, Fern, Litter, Fungi, Stone, Moss, Lichen };
    struct FPatch
    {
        float Forest, Meadow, Marsh, Upland, Dry;
        float Canopy, Clearing, WetHollow, Outcrop;

        float Density(EKind Kind) const
        {
            switch(Kind)
            {
            case EKind::Canopy: return Forest*Canopy;
            case EKind::Fern: return (.8f*Forest+.2f*Meadow+Marsh)*WetHollow;
            case EKind::Grass: return (Meadow+Forest*Clearing+.45f*Marsh)*(1.f-Outcrop);
            case EKind::Litter: return Forest*(.2f+.8f*Canopy);
            case EKind::Fungi: return Forest*Canopy*WetHollow;
            case EKind::Stone: return .22f+.78f*Outcrop;
            case EKind::Lichen: return (Upland+Forest+.55f*Meadow)*(.3f+.7f*Outcrop);
            case EKind::Moss: return (Forest+Marsh+.4f*Meadow)*(.25f+.75f*WetHollow);
            default: return 1.f;
            }
        }
        float TownSuitability(float MaxGrade, float Clearance) const
        {
            if (MaxGrade>.09f || Clearance<3.f || Marsh>.45f || Outcrop>.72f) return 0.f;
            return (Meadow+Forest*Clearing+.3f*Dry+.1f*Upland)*(1.f-Outcrop)*(1.f-MaxGrade/.1f);
        }
    };
    uint32 Seed=0;
    bool bForest=false, bMeadow=false, bMarsh=false, bUpland=false, bDry=false;
    TMap<FName,EKind> Species;
    static constexpr double SectorMetres=4096.;

    static uint32 Mix(uint32 V)
    {
        V ^= V>>16; V*=0x7feb352du; V ^= V>>15; V*=0x846ca68bu;
        return V^(V>>16);
    }

    static float Cell(FIntVector CellId,uint32 Salt)
    {
        return float(Mix(Salt ^ uint32(CellId.X)*0x9e3779b1u ^ uint32(CellId.Y)*0x85ebca77u ^
            uint32(CellId.Z)*0xc2b2ae3du)>>8)*(1.f/16777216.f);
    }

    float Field(const FVector& Point,double Size,uint32 Salt) const
    {
        const FVector Grid=Point/Size;
        const FIntVector I=FIntVector(FMath::FloorToInt(Grid.X),FMath::FloorToInt(Grid.Y),FMath::FloorToInt(Grid.Z));
        const auto Smooth=[](float V){ return V*V*(3.f-2.f*V); };
        const float X=Smooth(float(Grid.X-I.X)),Y=Smooth(float(Grid.Y-I.Y)),Z=Smooth(float(Grid.Z-I.Z));
        const auto Row=[&](int32 B,int32 C)
        {
            return FMath::Lerp(Cell(I+FIntVector(0,B,C),Seed^Salt),Cell(I+FIntVector(1,B,C),Seed^Salt),X);
        };
        return FMath::Lerp(FMath::Lerp(Row(0,0),Row(1,0),Y),FMath::Lerp(Row(0,1),Row(1,1),Y),Z);
    }

    struct FFields { float Water,Soil,Clearing; };
    FFields Fields(const FVector& Point,float Moisture) const
    {
        return {FMath::Clamp(Moisture+.54f*(Field(Point,SectorMetres,17)-.5f),0.f,1.f),
            Field(Point,176.,53),FMath::SmoothStep(.38f,.7f,Field(Point,83.,113))};
    }

    FPatch Evaluate(const FVector& Point,float Warmth,float Moisture,float Height,float Slope) const
    {
        return EvaluateFields(Fields(Point,Moisture),Warmth,Height,Slope);
    }

    FPatch EvaluateFields(const FFields& F,float Warmth,float Height,float Slope,bool Upper=false) const
    {
        const auto Unit=[](float A){return FMath::Clamp(A,0.f,1.f);};
        const float Water=F.Water;
        const float Highland=Unit(Height/2800.f+Slope*2.f);
        const float Cold=Unit((.52f-Warmth)*4.f);
        const float Woody=FMath::SmoothStep(.36f,.72f,Water);
        const float Swamp=FMath::SmoothStep(.68f,.91f,Water)*Unit(1.f-Highland*5.f);
        const float Alpine=FMath::Max(Cold,FMath::SmoothStep(.33f,.83f,Highland));
        const float Arid=1.f-FMath::SmoothStep(.11f,.42f,Water);
        const float Productive=(1.f-Alpine)*(Upper ? 1.f : 1.f-Swamp)*(1.f-Arid);
        FPatch P{};
        P.Forest=bForest ? Woody*Productive : 0.f;
        P.Meadow=bMeadow ? (1.f-Woody)*Productive : 0.f;
        P.Marsh=bMarsh ? Swamp*(1.f-Alpine) : 0.f;
        P.Upland=bUpland ? Alpine : 0.f;
        P.Dry=bDry ? Arid*(1.f-Alpine)*(1.f-Swamp) : 0.f;
        // Omitted habitats leave unpopulated ground. Never renormalize a
        // trace of forest into full cover on a planet without grasslands.
        const float Soil=F.Soil;
        P.Outcrop=FMath::SmoothStep(.49f,.85f,1.f-Soil+Slope*1.7f);
        P.WetHollow=Unit(Water+.7f*(Soil-.5f)-Slope*2.f);
        P.Clearing=F.Clearing;
        P.Canopy=(1.f-P.Clearing)*(1.f-P.Outcrop);
        return P;
    }

    float Draw(const FVector& Point,EKind Kind) const
    {
        const FIntVector Site(FMath::FloorToInt(Point.X*4.),FMath::FloorToInt(Point.Y*4.),FMath::FloorToInt(Point.Z*4.));
        return Cell(Site,Seed^Mix(uint32(Kind)));
    }

    // Slope increases exposure and reduces wetness. Removing the swamp penalty
    // from productive land gives a conservative bound as marsh transitions to
    // woodland. Rock and lichen can increase with slope and always get sampled.
    bool NeedsSlope(const FFields& F,EKind Kind,float T,float Height,float Random) const
    {
        if (Kind==EKind::Other || Kind==EKind::Stone || Kind==EKind::Lichen) return true;
        return Random<EvaluateFields(F,T,Height,0.f,true).Density(Kind);
    }

    bool Accept(const FVector& Point,EKind Kind,float T,float H,float Height,float Slope) const
    {
        return Kind==EKind::Other || Draw(Point,Kind)<Evaluate(Point,T,H,Height,Slope).Density(Kind);
    }
};
