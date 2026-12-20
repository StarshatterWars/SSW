// Orion bridge, ship-local cm. The gallery has an open centre above the plot.
static void InstallCommandAndSpineFinish(USceneComponent& Parent, const TArray<FOrionLaunchMeshGroup>& Groups,
    const TArray<FOrionLaunchLight>& Lights)
{
    if (Parent.GetOwner()->GetNetMode()==NM_DedicatedServer) return;
    enum EFinish { Graphite, Steel, Blue, Orange, Diffuser, Pipe, SupplyRing, ReturnRing, Count };
    const FName Materials[] = {TEXT("M_OrionGraphite"),TEXT("M_OrionCeilingPipe_BrushedSteel"),TEXT("M_OrionDeckBandBlue"),TEXT("M_OrionDeckBandOrange"),TEXT("M_OrionCorridorGuideNormal")};
    const FOrionLaunchMeshGroup* Sources[Count]={};
    bool bBridge=false;
    for (const auto& G : Groups)
    {
        if (!G.Mesh || G.Mesh->GetFName()!=TEXT("Cube") || !G.Materials.Num() || !G.Materials[0]) continue;
        const FName Mat=G.Materials[0]->GetFName();
        if (Mat==TEXT("M_OrionMezzanineSlate"))
            bBridge |= G.Transforms.ContainsByPredicate([](const FTransform& T)
                {return T.GetLocation().Equals(FVector(4847.5,0.,16549.),1.);});
        for (int32 I=0;I<Pipe;++I)
            if (Mat==Materials[I]) Sources[I]=&G;
    }
    if (!bBridge) return;
    TArray<FTransform> Parts[Count];
    auto Box=[&](EFinish Finish,double X,double Y,double Z,double L,double W,double H)
    {
        Parts[Finish].Emplace(FQuat::Identity,FVector(X,Y,Z),FVector(L,W,H)*.01);
    };
    UStaticMesh* Cylinder=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    Sources[Pipe]=Sources[Steel];
    Sources[SupplyRing]=Sources[Orange];
    Sources[ReturnRing]=Sources[Blue];
    const FQuat AlongShip(FVector::YAxisVector,UE_HALF_PI);
    auto ServiceRun=[&](double X,double Y,double Z,double Length,double Side)
    {
        // Paired stainless lines on a common trapeze. The smaller return is
        // identified by a blue band on its support; the tray is on the opposite side.
        const double Tray=-Y;
        const double Rise=Z>17500. ? 138. : 56.;
        for (int32 N=0;N<2;++N)
        {
            const double D=N ? 8. : 14.;
            const double Offset=Y+Side*N*19.;
            Parts[Pipe].Emplace(AlongShip,FVector(X,Offset,Z),FVector(D,D,Length)*.01);
            Parts[N ? ReturnRing : SupplyRing].Emplace(AlongShip,FVector(X-Length*.5+8.,Offset,Z),FVector(D+4.,D+4.,8.)*.01);
        }
        Box(Graphite,X,Y+Side*9.,Z-9.,9,48,4);
        Box(Blue,X,Y+Side*19.,Z-11.5,9,12,1);
        for (double Edge : {-1.,1.})
        {
            Box(Steel,X,Y+Side*9.+Edge*21.,Z+(Rise-8.)*.5,5,4,Rise+8.);
            Box(Steel,X,Tray+Edge*20.,Z,Length,3,14);
        }
        Box(Graphite,X,Tray,Z+1.,Length,38,9);
        Box(Steel,X,Tray,Z-8.,10,44,3);
        Box(Graphite,X,Tray,Z+(Rise+5.)*.5,9,10,Rise-5.);
        Parts[Pipe].Emplace(AlongShip,FVector(X,Tray,Z-5.),FVector(5.,5.,Length)*.01);
    };
    // Match the actual underside of a room slab. Skip open voids, alert
    // fixtures and mezzanines with different overheads. All geometry shares
    // the existing finish batches and none of it needs a new light or tick.
    TMap<int32,TArray<FBox>> Roofs;
    for (const auto& G : Groups)
    {
        if (!G.Mesh || G.Mesh->GetFName()!=TEXT("Cube") || G.Materials.IsEmpty() ||
            !G.Materials[0] || G.Materials[0]->GetFName()!=TEXT("M_OrionCorridorCeilingCharcoal")) continue;
        for (const FTransform& T : G.Transforms)
        {
            const FBox Slab = G.Mesh->GetBoundingBox().TransformBy(T);
            if (Slab.GetSize().Z < 21. && Slab.GetSize().X > 250. && Slab.GetSize().Y > 250.)
                Roofs.FindOrAdd(FMath::RoundToInt(Slab.Min.Z)).Add(Slab);
        }
    }
    const FQuat Across(FVector::XAxisVector,UE_HALF_PI);
    for (const auto& Light : Lights)
    {
        const bool Mess = !Light.bAlertLight && Light.Intensity==5500.f && Light.Radius==770.f;
        const bool Rest = !Light.bAlertLight && Light.Intensity==1850.f && Light.Radius==610.f &&
            Light.Position.X < -82700. && Light.Position.X > -83500.;
        if (!IsRoomOverhead(Light) && !Mess && !Rest) continue;
        FVector P = Light.Position;
        if (Mess) P.Y+=FMath::Sign(P.Y)*120.;
        const auto* Level = Roofs.Find(FMath::RoundToInt(P.Z+(Rest ? 36. : Mess ? 56. : 58.)));
        if (!Level) continue;
        const auto* Slab = Level->FindByPredicate([&](const FBox& B)
        {
            return P.X-116.>B.Min.X && P.X+116.<B.Max.X && P.Y-245.>B.Min.Y && P.Y+245.<B.Max.Y;
        });
        if (!Slab) continue;
        const double X=P.X,Y=P.Y,Z=Slab->Min.Z;
        if (!Rest) Box(Graphite,X,Y,Z-5.,76,390,10);
        for (double Side : {-1.,1.})
        {
            Box(Steel,X+Side*36.,Y,Z-9.,4,390,6);
            if (!Rest) Box(Diffuser,X+Side*15.,Y,Z-10.6,20,367,1.4);
            Box(Graphite,X,Y+Side*89.,Z-12.,69,5,2);
            Box(Steel,X,Y+Side*185.,Z-5.,226,6,10);
            Box(Steel,X-90.+Side*17.,Y,Z-7.,3,480,14);
        }
        Box(Graphite,X-90.,Y,Z-6.,32,480,10);
        for (int32 N=0;N<2;++N)
        {
            const double D=N ? 7. : 11.;
            Parts[Pipe].Emplace(Across,FVector(X+79.+20.*N,Y,Z-15.),FVector(D,D,480)*.01);
            Parts[ReturnRing].Emplace(Across,FVector(X+79.+20.*N,Y-185.,Z-15.),FVector(D+3.,D+3.,9)*.01);
        }
    }
    // Follow the continuous Deck 11 ceiling kit, in ship-local centimetres.
    constexpr int32 Modules=180;
    constexpr double Step=(69743.+73700.)/Modules;
    for (int32 I=0;I<Modules;++I)
        ServiceRun(-73700.+(I+.5)*Step,155.,60.,Step,1.);
    // Centreline fixtures locate upper runs. Omit gaps around lift shafts.
    for (const auto& Light : Lights)
    {
        const double Pitch=SpinePitchCm(Light);
        if (!Pitch) continue;
        const FVector P=Light.Position;
        if (Pitch==1800.)
        {
            const double Min=P.X<-41500. ? -43300. : P.X-Pitch*.5;
            const double Max=P.X+Pitch*.5;
            ServiceRun((Min+Max)*.5,155.,P.Z-18.,Max-Min,1.);
        }
        else ServiceRun(P.X,155.,P.Z-18.,Pitch,1.);
    }
    // Each run stays on its own floor slab. Joints stop at the gallery guard.
    auto Deck=[&](double X,double Y,double Z,double L,double W,int32 NX,int32 NY)
    {
        for (int32 I=1;I<NX;++I)
            Box(Graphite,X+L*(double(I)/NX-.5),Y,Z+.10,1.8,W,.24);
        for (int32 I=1;I<NY;++I)
            Box(Graphite,X,Y+W*(double(I)/NY-.5),Z+.15,L,1.6,.26);
    };
    Deck(4850,0,16560,6880,7800,20,24);
    for (double S : {-1.,1.})
    {
        Deck(4850,S*2910,17360,5100,1000,15,3);
        Deck(4850+S*3000,0,17360,880,6800,3,20);
        for (double Floor : {16560.,17360.})
        {
            const bool Upper=Floor>17000.;
            const double Lane=S*(Upper?3260.:3660.);
            const double Roof=Upper?17950.:17338.;
            const double Strip=S*(Upper?3094.:3218.);
            Box(Graphite,4800,Lane,Floor+.14,6050,18,.38);
            Box(Blue,4800,Lane,Floor+.38,6048,6,.24);
            for (int32 I=0;I<5;++I)
            {
                const double X=2400.+I*1200.;
                // Flush hatch rim, latch recesses and station index bars.
                const double Y=Lane-S*93.;
                Box(Graphite,X,Y,Floor+.17,136,86,.4);
                Box(Steel,X,Y,Floor+.42,128,78,.2);
                for (double Edge : {-1.,1.})
                    Box(Graphite,X+Edge*49.,Y,Floor+.58,6,23,.18);
                for (int32 J=0;J<3;++J)
                    Box(Steel,X+90.+J*12.,Lane,Floor+.54,6,18,.16);
                // Support existing luminaire strips without changing their flux.
                const double Drop=Upper?58.:12.;
                Box(Graphite,X,Strip,Roof-Drop*.5,820,58,Drop);
                for (double Edge : {-1.,1.})
                    Box(Steel,X,Strip+Edge*27.,Roof-Drop,820,4,5);
                const double Duct=Strip-S*328.;
                const double Vent=Upper ? 17855. : Roof-12.;
                Box(Graphite,X,Duct,(Roof+Vent)*.5,720,96,Roof-Vent);
                for (int32 J=-4;J<=4;++J)
                    Box(Steel,X+J*64.,Duct,Vent-3.,12,82,6);
                Box(Steel,X-575.,S*2910.,Upper ? 17900. : Roof-8.,22,990,Upper ? 100. : 16.);
            }
        }
        for (int32 I=0;I<10;++I)
        {
            const double X=1970.+I*640.;
            ServiceRun(X,S*(S>0 ? 1460. : 1820.),17812.,640.,S);
            ServiceRun(X,S*(S>0 ? 2540. : 2930.),17285.,640.,S);
        }
        // Suspended longitudinal service rails and cross members over the open chart.
        for (double Offset : {820.,2100.})
        {
            Box(Graphite,4800,S*Offset,17896.,6400,68,108);
            Box(Steel,4800,S*Offset,17839.,6400,26,7);
            Box(Blue,4800,S*Offset,17834.,6400,10,4);
        }
        for (int32 I=0;I<9;++I)
            Box(Graphite,2000.+I*700.,S*1200.,17899.,30,2400,102);
    }
    for (int32 I=0;I<Count;++I)
    {
        if (!Sources[I] || (I>=Pipe && !Cylinder)) continue;
        auto* Batch=NewObject<UInstancedStaticMeshComponent>(Parent.GetOwner());
        Batch->SetMobility(EComponentMobility::Movable);
        Batch->SetupAttachment(&Parent);
        Batch->SetStaticMesh(I>=Pipe ? Cylinder : Sources[I]->Mesh.Get());
        Batch->SetMaterial(0,Sources[I]->Materials[0]);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Batch->SetGenerateOverlapEvents(false);
        Batch->SetCanEverAffectNavigation(false);
        Batch->SetCastShadow(false);
        Batch->SetAffectDistanceFieldLighting(false);
        Batch->SetAffectDynamicIndirectLighting(false);
        Batch->SetUseConservativeBounds(true);
        Batch->SetCullDistances(4000,6000);
        Batch->AddInstances(Parts[I],false,false,false);
        Batch->RegisterComponent();
    }
}
