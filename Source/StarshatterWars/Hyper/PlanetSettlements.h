#pragma once
#include "CoreMinimal.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "ProceduralMeshComponent.h"
#include "GameStructs.h"
#include "JanekSurfaceGrade.h"
#include "WorldScapeRoot.h"
#include "WSClimateTable.h"

namespace PlanetSettlements
{
inline FVector ToLocal(const FVector& P) { return FVector(P.Y, -P.X, P.Z); }

inline void Reserve(AWorldScapeRoot& Globe, const TArray<FNamedBodyLocation>& Sites, double Radius)
{
    if (!Globe.SurfaceClimateTable || Sites.IsEmpty()) return;
    auto Local=MakeShared<FWSClimateTable,ESPMode::ThreadSafe>(*Globe.SurfaceClimateTable);
    for (const auto& Site: Sites)
        if (!Site.Position.IsNearlyZero())
        {
            const FVector Point=ToLocal(Site.Position).GetSafeNormal()*Radius;
            Local->ProtectedSites.Add(Point);
            if (Site.Type==ELocationType::City &&
                (Site.Name==TEXT("Janek Port") || Site.Name==TEXT("Canyon Exchange")))
                Local->PortCentre=Point;
        }
    // Each live planet owns its published foliage mask.
    Local->Districts=MakeShared<FWSSettlementMask,ESPMode::ThreadSafe>();
    Globe.SurfaceClimateTable=Local;
}

inline int32 CityRings(int64 Population)
{
    if (Population<1000000) return 0;
    return FMath::Clamp(FMath::RoundToInt(FMath::Sqrt(double(Population)/800000.)),1,8);
}

// General planet and moon scenes have no active runway argument. Reserve every
// catalogued airbase in globe-local metres before considering generated lots.
struct FAirfieldClearance
{
    TArray<FVector,TInlineAllocator<4>> Centres;

    FAirfieldClearance(const TArray<FNamedBodyLocation>& Sites,double Radius,const FVector& Runway)
    {
        if (!Runway.IsZero()) Centres.Add(Runway);
        for (const auto& Site:Sites)
            if (Site.Type==ELocationType::Airbase && !Site.Position.IsNearlyZero())
                Centres.AddUnique(ToLocal(Site.Position).GetSafeNormal()*Radius);
    }

    bool Allows(const FVector& Point,double LotHalfWidth) const
    {
        // Circumscribed radii protect the corners regardless of surface orientation.
        const double LimitSq=FMath::Square(1.415*(JanekSurfaceGrade::BaseExclusionHalfWidth+LotHalfWidth));
        for (const FVector& Centre:Centres)
            if (FVector::DistSquared(Point,Centre)<=LimitSq) return false;
        return true;
    }
};

// Each address has its own street plan, independent of the order in which
// terrain or neighbouring lots become available. Keep industry out of villages.
struct FDistrictPlan
{
    uint32 Seed;
    bool bSmall;
    int32 Width() const { return bSmall ? 2 : 5; }
    int32 Tile(int32 Index) const
    {
        const uint32 Pick=HashCombine(Seed,GetTypeHash(Index+1));
        constexpr int32 Rural[]={0,2,3,5};
        if (bSmall) return Rural[(Index==0 ? Seed : Pick>>8)%4];
        const int32 Theme=Seed%8;
        if (Index==12 || (Pick>>16)%3==0) return Theme;
        return (Pick>>8)%8;
    }
    int32 Turn(int32 Index) const { return (Seed >> (2*(Index%16))) & 3; }
};

// One bounded search per populated city when the surface is created. No economy records or ticks.
// The globe is also used as a moving orbital proxy. Only a surface scene
// needs pawn, vehicle and trace queries against the shared triangle meshes.
inline void SetSurfaceCollision(AWorldScapeRoot& Globe, bool bGround)
{
    const auto Mode = bGround ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision;
    for (auto* Component : Globe.GetComponentsByTag(UInstancedStaticMeshComponent::StaticClass(),TEXT("SurfaceSettlements")))
    {
        auto* Group = CastChecked<UInstancedStaticMeshComponent>(Component);
        if (Group->GetCollisionEnabled() != Mode) Group->SetCollisionEnabled(Mode);
    }
}

inline void Place(AWorldScapeRoot& Globe, const TArray<FNamedBodyLocation>& Sites, double Radius,
    const FVector& Runway=FVector::ZeroVector)
{
    if (Globe.GetNetMode()==NM_DedicatedServer || Sites.IsEmpty()) return;
    static const FName Tag(TEXT("SurfaceSettlements"));
    if (!Globe.GetComponentsByTag(UInstancedStaticMeshComponent::StaticClass(),Tag).IsEmpty())
    {
        if (!Runway.IsNearlyZero()) SetSurfaceCollision(Globe,true);
        return;
    }
    const FAirfieldClearance Airfields(Sites,Radius,Runway);
    TMap<int32,UInstancedStaticMeshComponent*> Groups;
    const auto Place=[&](int32 Model,const FVector& Normal,double Height,double Scale,const FVector& Vertical,const FVector& Axis)
    {
        auto*& Group=Groups.FindOrAdd(Model);
        if (!Group)
        {
            const FString Path=Model>=4 ? FString::Printf(TEXT("/Game/Assets/Ground/Thrale/SM_ThraleTile%d.SM_ThraleTile%d"),(Model-4)%8,(Model-4)%8) :
                Model==3 ? FString(TEXT("/Game/Assets/Ground/Thrale/SM_ThralePort.SM_ThralePort")) : FString::Printf(TEXT("/Game/Models/Buildings/City0%d/SM_City0%d.SM_City0%d"),Model,Model,Model);
            auto* Mesh=LoadObject<UStaticMesh>(nullptr,*Path);
            if (!Mesh) return false;
            Group=NewObject<UInstancedStaticMeshComponent>(&Globe);
            Group->ComponentTags.Add(Tag);
            if (Model>=12) Group->ComponentTags.Add(TEXT("SatelliteTown"));
            Group->SetStaticMesh(Mesh);
            Group->SetCollisionProfileName(TEXT("BlockAll"));
            Group->SetGenerateOverlapEvents(false);
            Group->SetCanEverAffectNavigation(false);
            Group->SetCollisionEnabled(Runway.IsNearlyZero() ? ECollisionEnabled::NoCollision : ECollisionEnabled::QueryOnly);
            Group->SetCastShadow(false);
            Group->SetupAttachment(Globe.GetRootComponent());
            // Keep instance translations local to the district for GPU distance-field precision.
            Group->SetRelativeLocation(Normal*(Radius+Height));
            Globe.AddInstanceComponent(Group);
            Group->RegisterComponent();
        }
        const FQuat Rotation=FRotationMatrix::MakeFromZX(Vertical,Axis).ToQuat();
        const FVector Origin=Group->GetStaticMesh()->GetBounds().Origin;
        const FVector Offset=Rotation.RotateVector(FVector(Origin.X,Origin.Y,0))*Scale;
        return Group->AddInstance(FTransform(Rotation,Normal*(Radius+Height)-Group->GetRelativeLocation()-Offset,FVector(Scale)))!=INDEX_NONE;
    };
    const auto* Climate=Globe.SurfaceClimateTable.Get();
    auto* Mask=Climate ? Climate->Districts.Get() : nullptr;
    const bool bPublish=Mask && !Mask->Ready.Load();
    constexpr double Pitch=FWSBiomeRules::SectorMetres;
    for (const auto& Site:Sites)
    {
        if (Site.Type!=ELocationType::City || Site.Position.IsNearlyZero()) continue;
        Groups.Reset(); // Never share a mesh origin between cities on opposite sides of a planet.
        const FVector Normal=ToLocal(Site.Position).GetSafeNormal();
        const FVector Point=Normal*Radius;
        const auto Ground=Globe.GetGroundNoise(Point);
        const double Sea=Globe.bOcean ? Globe.GetGroundNoise(Point,true).Height : Ground.Height;
        FVector X,Y;
        Normal.FindBestAxisVectors(X,Y);
        const bool Large=Site.Population>=1000000;
#if WITH_DEV_AUTOMATION_TESTS
        if (FParse::Param(FCommandLine::Get(),TEXT("JanekApronProbe")))
            UE_LOG(LogTemp,Display,TEXT("DistrictQA %s population=%lld radius=%.1f sample=%.1f sea=%.1f land=%.1f portDistance=%.1f"),
                *Site.Name,int64(Site.Population),Radius,double(Globe.PlanetScaleCode),Sea,double(Ground.Height),
                Climate ? FVector::Distance(Climate->PortCentre,Point) : -1.);
#endif
        if (!Place(Large ? 2 : 1,Normal,FMath::Max(double(Ground.Height),Sea),Large ? 1.3 : 1.,Normal,X)) continue;
        if (bPublish) Mask->Cover(Point,Large ? 2600. : 1700.);
        if (!Climate || Site.Population<=0 || Radius<100.*Pitch) continue;
        const int32 Rings=CityRings(Site.Population);
        const auto Project=[&](double A,double B){return (Point+X*A+Y*B).GetSafeNormal()*Radius;};
        // Only the authored core can override unsuitable terrain. Fit a plane
        // to each new district and reject lots with uneven foundations.
        // One detailed freight quarter per major city, subject to the same runway and terrain tests.
        bool bPortPending=Large;
        const uint32 CitySeed=FCrc::StrCrc32(*Site.Name)^Climate->Rules.Seed;
        struct FPad { FVector Centre, Normal; int32 Address; };
        TArray<FPad,TInlineAllocator<9>> Pads;
        const auto Lot=[&](const FVector& P,bool Small,int32 Address)
        {
            const double Half=Small ? 460. : 1900.;
            if (!Airfields.Allows(P,Small ? 500. : Half)) return false;
            for (const auto& Other:Climate->ProtectedSites)
            {
                if (Point.Equals(Other,1.)) continue;
                const double Separation=FVector::Distance(P,Other);
                if (Separation<1500.+Half*1.415 || Separation<FVector::Distance(P,Point)+Half*1.415) return false;
            }
            const auto C=Globe.GetGroundNoise(P);
            if (C.Hole || C.WaterMask>.85) return false;
            const float Clearance=Globe.bOcean ? C.Height-Globe.GetGroundNoise(P,true).Height : 10000.f;
            const auto Habitat=Climate->Rules.Evaluate(P,C.Temperature,C.Humidity,C.Height,0);
            if (Habitat.TownSuitability(0,Clearance)<.012f) return false;
            const FVector Up=P.GetSafeNormal();
            const FVector Right=FVector::VectorPlaneProject(X,Up).GetSafeNormal();
            const FVector Forward=FVector::CrossProduct(Up,Right);
            double H[9]{};
            for (int32 I=0; I<9; ++I)
            {
                if (I==4) continue;
                const FVector Edge=(P+(Right*(I%3-1)+Forward*(I/3-1))*Half).GetSafeNormal()*Radius;
                const auto Sample=Globe.GetGroundNoise(Edge);
                if (Sample.Hole || Sample.WaterMask>.85 ||
                    (Globe.bOcean && Sample.Height-Globe.GetGroundNoise(Edge,true).Height<3.)) return false;
                H[I]=Sample.Height-C.Height;
            }
            const double DX=(H[5]-H[3])*.5, DY=(H[7]-H[1])*.5;
            const float Grade=float(FMath::Sqrt(DX*DX+DY*DY)/Half);
            if (Habitat.TownSuitability(Grade,Clearance)<.012f) return false;
            for (int32 I=0; I<9; ++I)
                if (FMath::Abs(H[I]-DX*(I%3-1)-DY*(I/3-1))>(Small ? 5. : 8.)) return false;
            const FVector Vertical=(Up-(Right*DX+Forward*DY)/Half).GetSafeNormal();
            if (!Small && bPortPending)
            {
                if (!Place(3,Up,C.Height,1.,Vertical,Right)) return false;
                bPortPending=false;
            }
            else
            {
                const FDistrictPlan Plan{HashCombine(CitySeed,GetTypeHash(Address)),Small};
                const int32 Width=Plan.Width();
                const FQuat Frame=FRotationMatrix::MakeFromZX(Vertical,Right).ToQuat();
                const FVector Centre=Up*(Radius+C.Height);
                for (int32 I=0; I<Width*Width; ++I)
                {
                    const double Mid=(Width-1)*.5;
                    const FVector Pos=Centre+Frame.RotateVector(FVector(I%Width-Mid,I/Width-Mid,0.)*400.);
                    const FVector Heading=Frame.RotateVector(FRotator(0.,90.*Plan.Turn(I),0.).Vector());
                    if (!Place((Small ? 12 : 4)+Plan.Tile(I),Pos.GetSafeNormal(),Pos.Size()-Radius,1.,Vertical,Heading)) return false;
                }
                if (Small) Pads.Add(FPad{Centre,Vertical,(Address-300)%9});
            }
            if (bPublish) Mask->Cover(P,Small ? 708. : 2600.);
            return true;
        };
        for (int32 A=-Rings;A<=Rings;++A)
        for (int32 B=-Rings;B<=Rings;++B)
            if ((A || B) && A*A+B*B<=Rings*Rings)
                Lot(Project(A*Pitch,B*Pitch),false,(A+8)*17+B+8);
        // Search nearby satellite sectors, then grow around the first usable centre.
        const double Phase=FWSBiomeRules::Cell(FIntVector::ZeroValue,FCrc::StrCrc32(*Site.Name)^Climate->Rules.Seed)*2.*UE_PI;
        for (int32 I=0; I<32; ++I)
        {
            const double Angle=Phase+I*2.399963;
            const double Distance=(Rings+2+I%5)*Pitch;
            const double A=FMath::Cos(Angle)*Distance, B=FMath::Sin(Angle)*Distance;
            if (!Lot(Project(A,B),true,300+I*9+4)) continue;
            for (int32 J=-1;J<=1;++J)
            for (int32 K=-1;K<=1;++K)
                if (J || K) Lot(Project(A+J*1000.,B+K*1000.),true,300+I*9+(J+1)*3+K+1);
            // Four 400 m blocks occupy 800 m of each kilometre cell. Keep a
            // continuous shoulder under them even when distant terrain streams out.
            // Shared boundaries use the mean of the adjoining fitted planes.
            const FVector Anchor=Pads[0].Centre;
            TArray<FVector> Vertices,Normals;
            TArray<FVector2D> UV;
            TArray<int32> Triangles;
            constexpr double Edge[]={-500.,-405.,405.,500.};
            for (const FPad& Pad : Pads)
            {
                const int32 Base=Vertices.Num();
                const int32 U=Pad.Address/3-1, V=Pad.Address%3-1;
                for (double DY : Edge)
                for (double DX : Edge)
                {
                    const double East=U*1000.+DX, North=V*1000.+DY;
                    const FVector Ray=Project(A+East,B+North).GetSafeNormal();
                    double Sum=0.;
                    int32 Count=0;
                    for (const FPad& Other : Pads)
                    {
                        if (FMath::Abs(East-(Other.Address/3-1)*1000.)>500. ||
                            FMath::Abs(North-(Other.Address%3-1)*1000.)>500.) continue;
                        Sum+=FVector::DotProduct(Other.Centre,Other.Normal)/FVector::DotProduct(Ray,Other.Normal);
                        ++Count;
                    }
                    Vertices.Add(Ray*(Sum/Count-.6)-Anchor);
                    Normals.Add(Pad.Normal);
                    UV.Emplace(East/40.,North/40.);
                }
                for (int32 Row=0;Row<3;++Row)
                for (int32 Column=0;Column<3;++Column)
                {
                    const int32 Start=Base+Row*4+Column;
                    Triangles.Append({Start,Start+4,Start+1,Start+1,Start+4,Start+5});
                }
            }
            auto* Shoulder=NewObject<UProceduralMeshComponent>(&Globe);
            Shoulder->SetupAttachment(Globe.GetRootComponent());
            Shoulder->SetRelativeLocation(Anchor);
            Shoulder->SetCastShadow(false);
            Shoulder->SetCanEverAffectNavigation(false);
            Shoulder->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Shoulder->SetGenerateOverlapEvents(false);
            Shoulder->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Maps/Ground/M_JanekGround.M_JanekGround")));
            Shoulder->CreateMeshSection(0,Vertices,Triangles,Normals,UV,{},{},false);
            Globe.AddInstanceComponent(Shoulder);
            Shoulder->RegisterComponent();
            break;
        }
    }
    if (bPublish) Mask->Ready.Store(true);
}
}
