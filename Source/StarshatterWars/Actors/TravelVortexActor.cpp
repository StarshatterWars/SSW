#include "TravelVortexActor.h"
#include "FarcasterEffectActor.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProceduralMeshComponent.h"
#include "KismetProceduralMeshLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"
#if PLATFORM_WINDOWS || PLATFORM_MAC
#include "VortexMeshGenerator.h"
#endif
ATravelVortexActor::ATravelVortexActor()
{
    PrimaryActorTick.bCanEverTick=false; SetActorEnableCollision(false);
    TunnelMesh=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Tunnel")); SetRootComponent(TunnelMesh);
    TunnelMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);TunnelMesh->SetCastShadow(false);
    TunnelMesh->SetGenerateOverlapEvents(false);TunnelMesh->SetCanEverAffectNavigation(false);
#if PLATFORM_WINDOWS || PLATFORM_MAC
    // Server cooks construct the editor CDO. Keep the client-only plasma
    // material and its editor texture dependency out of headless packages.
    FString CookPlatform;
    const bool bServerCook = IsRunningCookCommandlet() &&
        FParse::Value(FCommandLine::Get(), TEXT("TargetPlatform="), CookPlatform) &&
        CookPlatform.EndsWith(TEXT("Server"));
    if (!IsRunningDedicatedServer() && !bServerCook)
    {
        static ConstructorHelpers::FObjectFinder<UMaterialInterface> Plasma(TEXT("/ProceduralVortexTunnel/Materials/M_PlasmaVortex.M_PlasmaVortex"));
        PackMaterial=Plasma.Object;
    }
#endif
    SetActorHiddenInGame(true);
}
bool ATravelVortexActor::Configure(float Radius,float Length)
{
    if (bBuilt) return true;
    if (!FMath::IsFinite(Radius) || !FMath::IsFinite(Length) || Radius<=0 || Length<=0 || !PackMaterial) return false;
#if PLATFORM_WINDOWS || PLATFORM_MAC
    FVortexParameters Params;Params.VortexType=EVortexType::Normal;Params.Radius=Radius;Params.Height=Length;
    Params.RadialSegments=48;Params.HeightSegments=32;Params.WaveAmplitude=Radius*.025f;Params.OrganicIntensity=Radius*.012f;
    auto* Generator=NewObject<UVortexMeshGenerator>(this);
    TArray<FVector> Vertices,Normals;TArray<int32> Triangles;TArray<FVector2D> UV;TArray<FProcMeshTangent> Tangents;
    Generator->GenerateVortexVertices(Vertices,Triangles,UV,Params);
    if(Vertices.IsEmpty() || Triangles.Num()%3 || UV.Num()!=Vertices.Num())return false;
    if (GetOwner() && GetOwner()->IsA<AFarcasterEffectActor>())
    {
        // Shape the gate once. Twist the UVs down a narrowing throat without
        // deforming the camera-centred travel mesh or rebuilding it per frame.
        for (int32 I=0; I<Vertices.Num(); ++I)
        {
            FVector& P=Vertices[I];
            const double T=FMath::Clamp(P.Z/Length+.5,0.,1.);
            const double Angle=FMath::Atan2(P.Y,P.X);
            const double Taper=.28+.72*FMath::Square(1.-T);
            const double Flute=1.+.045*FMath::Sin(5.*Angle-13.*T)*FMath::Sin(PI*T);
            P.X*=Taper*Flute;
            P.Y*=Taper*Flute;
            UV[I].X+=T*(.32+.62*T);
        }
    }
    // The traveler views the inside of the authored tunnel.
    for(int32 I=0;I<Triangles.Num();I+=3)Swap(Triangles[I+1],Triangles[I+2]);
    UKismetProceduralMeshLibrary::CalculateTangentsForMesh(Vertices,Triangles,UV,Normals,Tangents);
    TunnelMesh->CreateMeshSection_LinearColor(0,Vertices,Triangles,Normals,UV,TArray<FLinearColor>(),Tangents,false);
    Material=UMaterialInstanceDynamic::Create(PackMaterial,this);TunnelMesh->SetMaterial(0,Material);
    if (GetOwner() && GetOwner()->IsA<AFarcasterEffectActor>())
    {
        // From outside the gate the closed plasma wall projects as a solid disc.
        // Let the star field show through the streamers. A traveler inside the
        // independent flight tunnel still sees its full plasma wall.
        TunnelMesh->SetMeshSectionVisible(0,false);
        // A single additive section for all the streamers. Each winds along
        // the inside of the funnel, thinning as it recedes from the mouth.
        if (auto* Glow=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Models/Weapons/Bolt/Shared/M_BoltGlow.M_BoltGlow")))
        {
            Vertices.Reset(); Triangles.Reset(); UV.Reset(); Normals.Reset(); Tangents.Reset();
            constexpr int32 Arms=7, Segments=80;
            for (int32 Arm=0;Arm<Arms;++Arm)
            {
                for (int32 I=0;I<=Segments;++I)
                {
                    const double T=double(I)/Segments;
                    const double D=T*T*.76;
                    const double Angle=UE_DOUBLE_TWO_PI*Arm/Arms + 5.8*T + .14*FMath::Sin(Arm*3.+9.*T);
                    const double R=Radius*(.28+.72*FMath::Square(1.-D))*(.87+.045*FMath::Sin(17.*T+Arm));
                    const double Width=.046*FMath::Sin(PI*T)*(.68+.32*FMath::Cos(Arm*4.+24.*T));
                    const int32 Base=Vertices.Num();
                    for (int32 Side : {-1,1})
                    {
                        const double A=Angle+Side*Width;
                        Vertices.Add(FVector(R*FMath::Cos(A),R*FMath::Sin(A),Length*(D-.5)));
                        UV.Add(FVector2D((Side+1)*.5,T));
                    }
                    if (I) Triangles.Append({Base-2,Base,Base-1,Base-1,Base,Base+1});
                }
            }
            UKismetProceduralMeshLibrary::CalculateTangentsForMesh(Vertices,Triangles,UV,Normals,Tangents);
            TunnelMesh->CreateMeshSection_LinearColor(1,Vertices,Triangles,Normals,UV,TArray<FLinearColor>(),Tangents,false);
            TunnelMesh->SetMaterial(1,UMaterialInstanceDynamic::Create(Glow,this));
        }
    }
    bBuilt=true;return true;
#else
    return false;
#endif
}
void ATravelVortexActor::SetEnvelope(bool bArrival,float Strength,float EmissiveMultiplier)
{
    const float Amount=FMath::IsFinite(Strength)?FMath::Clamp(Strength,0.f,1.f):0.f;
    SetActorHiddenInGame(!bBuilt || Amount<.01f);
    if(!Material)return;
    const FLinearColor Main=bArrival?FLinearColor(.025f,.3f,1):FLinearColor(1,.32f,.015f);
    const FLinearColor Accent=bArrival?FLinearColor(.025f,.65f,.38f):FLinearColor(1,.8f,.06f);
    if(auto* Glow=Cast<UMaterialInstanceDynamic>(TunnelMesh->GetMaterial(1)))
    {
        Glow->SetVectorParameterValue(TEXT("BoltColor"),FMath::Lerp(Accent,FLinearColor::White,.22f));
        Glow->SetScalarParameterValue(TEXT("GlowIntensity"),Amount*1.8f);
    }
    Material->SetVectorParameterValue(TEXT("DefaultColor1"),Main);Material->SetVectorParameterValue(TEXT("DefaultColor2"),Accent);
    Material->SetVectorParameterValue(TEXT("NoiseColor1"),Main);
    Material->SetVectorParameterValue(TEXT("NoiseColor2"),Accent);
    Material->SetVectorParameterValue(TEXT("NoiseColor3"),Main*.35f);
    Material->SetScalarParameterValue(TEXT("EmissiveStrength"),Amount*2.f*EmissiveMultiplier);
}
