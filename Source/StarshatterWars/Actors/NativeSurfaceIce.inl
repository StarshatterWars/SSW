#include "SurfaceIce.h"
#include "JanekSurfaceGrade.h"

void ANativeTerrainActor::ClearIce()
{
    if (IceMesh)
    {
        IceMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        IceMesh->SetVisibility(false);
        IceMesh->ClearAllMeshSections();
    }
    IceCell=FIntPoint(MAX_int32,MAX_int32);
    IceBand=-1;
}

void ANativeTerrainActor::UpdateIce(Terrain& Model,AWorldScapeRoot* Globe,const FVector& Player,
    const FVector& Origin,double Now)
{
    const bool Native=!Globe;
    const auto* Region=Model.GetRegion();
    if (!Region || (Native ? !Region->WaterTexture().length() : !Globe->bOcean))
    {
        if (IceBand>=0) ClearIce();
        return;
    }
    const FVector Local=Player-Origin;
    constexpr double Spacing=12.;
    const FIntPoint Cell(FMath::RoundToInt(Local.X/(Spacing*8)),FMath::RoundToInt(Local.Y/(Spacing*8)));
    const FVector Anchor(Cell.X*Spacing*8,Cell.Y*Spacing*8,0.);
    auto Water=[&](FVector P)
    {
        if (Native) return 30.;
        const FVector Centre=Globe->GetActorLocation();
        const double Radius=double(Globe->PlanetScale)+Globe->GetGroundHeight(Origin+P,true);
        const double D2=(Origin+P-Centre).SizeSquared2D();
        return Radius*Radius>D2 ? Centre.Z-Origin.Z+FMath::Sqrt(Radius*Radius-D2) : -1.e8;
    };
    const double Level=Water(Anchor);
    const bool Salt=!Native && FVector::DistSquared2D(Anchor,FVector(8000.,-25000.,0.))>FMath::Square(9000.);
    auto& State=IceHistory.FindOrAdd(FString(UTF8_TO_TCHAR(Region->GetName()))+(Salt ? TEXT("/sea") : TEXT("/fresh")));
    State.Update(Now,Climate.TemperatureCelsius+(SurfaceElevationMetres-Level)*AltitudeWeather::Lapse,Salt);
    if (State.Thickness<.02 || Local.Z-Level>1200.)
    {
        if (IceBand>=0) ClearIce();
        return;
    }
    const int32 Band=State.Solid ? 1 : 0;
    if (IceMesh) IceMesh->SetWorldLocation(Origin+Anchor);
    if (IceCell==Cell && IceBand==Band) return;
    IceCell=Cell;
    IceBand=Band;

    constexpr int32 N=33;
    TArray<FVector> V,Normals;
    TArray<FVector2D> UV;
    TArray<int32> Tri;
    TBitArray<> Wet(false,N*N);
    auto IsWater=[&](const FVector& P,double H)
    {
        for (const auto& Site:FAirfieldBake::Sites)
            if (!FCString::Stricmp(UTF8_TO_TCHAR(Region->GetName()),Site.Region) &&
                FMath::Abs(P.X-Site.Z)<3500. && FMath::Abs(P.Y-Site.X)<3500.) return false;
        return SurfaceIce::Wet(Model.Height(P.Y,P.X),H,Native);
    };
    for (int32 J=0;J<N;++J)
    for (int32 I=0;I<N;++I)
    {
        const FVector Offset((I-N/2)*Spacing,(J-N/2)*Spacing,0.);
        const FVector Point=Anchor+Offset;
        const double H=Water(Point);
        Wet[J*N+I]=IsWater(Point,H);
        V.Add(Offset+FVector(0,0,H+.06));
        Normals.Add(FVector::UpVector);
        UV.Add(FVector2D(Point.X,Point.Y)/32.);
    }
    for (int32 J=0;J<N-1;++J)
    for (int32 I=0;I<N-1;++I)
    {
        const int32 K=J*N+I;
        if (!Wet[K] || !Wet[K+1] || !Wet[K+N] || !Wet[K+N+1]) continue;
        const FVector Mid=Anchor+FVector((I-N/2+.5)*Spacing,(J-N/2+.5)*Spacing,0.);
        if (IsWater(Mid,Water(Mid))) Tri.Append({K,K+N,K+1,K+1,K+N,K+N+1});
    }
    if (Tri.IsEmpty())
    {
        if (IceMesh) { IceMesh->SetVisibility(false); IceMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision); }
        return;
    }
    if (!IceMesh)
    {
        IceMesh=NewObject<UProceduralMeshComponent>(this);
        IceMesh->bUseComplexAsSimpleCollision=true;
        IceMesh->SetCanEverAffectNavigation(false);
        IceMesh->SetCastShadow(false);
        IceMesh->SetCollisionResponseToAllChannels(ECR_Block);
        IceMesh->RegisterComponent();
        IceMesh->SetWorldLocation(Origin+Anchor);
        IceMaterial=UMaterialInstanceDynamic::Create(LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Game/Maps/Ground/M_AirfieldGround.M_AirfieldGround")),this);
        if (IceMaterial) IceMesh->SetMaterial(0,IceMaterial);
    }
    if (IceMaterial)
    {
        IceMaterial->SetVectorParameterValue(TEXT("BiomeTint"),FLinearColor(.37f,.69f,.95f));
        IceMaterial->SetScalarParameterValue(TEXT("SnowPack"),State.Solid ? .76f : .26f);
        IceMaterial->SetScalarParameterValue(TEXT("SnowLine"),0.f);
    }
    TArray<FColor> Colors;
    Colors.Init(FColor::White,V.Num());
    IceMesh->CreateMeshSection(0,V,Tri,Normals,UV,Colors,TArray<FProcMeshTangent>(),State.Solid);
    IceMesh->SetCollisionEnabled(State.Solid ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
    IceMesh->SetVisibility(true);
}
