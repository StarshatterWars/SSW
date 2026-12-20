// Included only by the isolated standalone Orion probe. Each leg starts once
// at a checkpoint. All subsequent movement goes through the normal W input.
if (Deck==10 && OnlyLeg>=0 && OnlyLeg<=2 &&
    FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_ORION_REVIEW"))==TEXT("engineering") &&
    FPaths::ProjectSavedDir().Contains(TEXT("IsolatedUser")))
{
    if (Elapsed<6) return true;
    struct FStopQA { double X,Y,Z,Yaw; bool Board=false; };
    static TArray<FStopQA> Stops;
    static int32 Index=0, Stage=0;
    static double Since=0.;
    static bool Held=false;
    constexpr double Top=185.825;
    if (!Stops.Num())
    {
        // Report decorative panels and decks intersecting the portal even
        // when they do not participate in collision.
        for (TObjectIterator<UOrionLaunchBayLayout> Layout; Layout; ++Layout)
        {
            for (const auto& G : Layout->MeshGroups)
            {
                if (!G.Mesh || G.bHidden) continue;
                const auto Local=G.Mesh->GetBoundingBox();
                for (const FTransform& Tr:G.Transforms)
                {
                    const auto Box=Local.TransformBy(Tr);
                    if (Box.Intersect(FBox(FVector(-82050,-10,215),FVector(-81950,10,420))) ||
                        Box.IsInside(FVector(-84500,-450,185)) ||
                        Box.Intersect(FBox(FVector(-86500,500,0),FVector(-86490,510,250))))
                        UE_LOG(LogTemp,Display,TEXT("EngBounds %s solid=%d min=%s max=%s"),
                            *G.Mesh->GetName(),G.bWalkCollision,*Box.Min.ToString(),*Box.Max.ToString());
                }
            }
        }
        auto Stairs=[&](int32 From,int32 To) {
            for (int32 I=From;I>To;--I)
            {
                const double Z=I>10 ? -2400+(I-10)*(2400+Top)/8 : -5500+310*I;
                const double X=I%2 ? -83250 : -84450;
                const double Y=I%2 ? -950 : -450;
                Stops.Add({X,Y,Z,I%2 ? 180. : 0.});
                Stops.Add({-167700-X,Y,Z-(I>10 ? (2400+Top)/8 : 310),I%2 ? 90. : -90.});
            }
        };
        if (OnlyLeg==0)
        {
            Stops={{-81790,216,Top,180,true},{-81790,0,Top,180},{-82500,0,Top,90},
                {-82500,2500,Top,180},{-85500,2500,Top,-100},{-89900,2500,Top,-75},
                {-93700,2500,Top,-90},{-93700,-2500,Top,0},{-89800,-2500,Top,75},{-85000,-2500,Top,0}};
        }
        else if (OnlyLeg==1)
        {
            Stops={{-81895,220,Top,180,true},{-81895,0,Top,180},{-82500,0,Top,180},{-84450,0,Top,-90}};
            Stairs(18,10);
            Stops.Add({-85000,-950,-2400,90});
            Stops.Add({-85000,0,-2400,180});
            Stops.Add({-88700,0,-2400,160});
            Stops.Add({-92900,0,-2400,25});
        }
        else
        {
            Stairs(10,0);
            Stops.Add({-84800,-950,-5500,-90});
            Stops.Add({-84895,-4700,-5500,180,true});
            Stops.Add({-81100,-4700,-5500,0});
        }
        Place(Stops[0].X,Stops[0].Y,Stops[0].Z,Stops[0].Yaw);
        Since=Now;
        return true;
    }
    const auto& Dest=Stops[Index];
    const double Dt=Now-Since;
    const FVector Delta(Dest.X-Pos.X,Dest.Y-Pos.Y,0.);
    const double Feet=Pos.Z-P->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    auto Shot=[&](const TCHAR* Name){
        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
            FString::Printf(TEXT("Eng%d_%02d_%s.png"),OnlyLeg,Index,Name)),true,false);
    };
    auto EndWalk=[&](const TCHAR* Reason){
        Key(EKeys::W,false);
        if (Samples.Num())
        {
            Samples.Sort();
            double Total=0.; int32 Good=0;
            for (double Ms:Samples) { Total+=Ms; Good+=Ms<=1000./60.; }
            UE_LOG(LogTemp,Display,TEXT("EngWalk frames=%d fps=%.2f p95=%.2f max=%.2f good=%d unfocused=%d"),
                Samples.Num(),1000.*Samples.Num()/Total,Samples[FMath::CeilToInt(.95*Samples.Num())-1],Samples.Last(),Good,Miss);
        }
        UE_LOG(LogTemp,Display,TEXT("EngWalk %s index=%d pos=%s feet=%.1f gap=%.1f"),Reason,Index,*Pos.ToString(),Feet,Delta.Size());
        PC->ConsoleCommand(TEXT("quit"));
        return false;
    };
    // Sample a brief moving interval at native resolution on each leg.
    // Keep the rest of the inspection at the launcher's low thermal budget.
    static double Burst=0.;
    if (Stage==1 && !Burst && FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_ENGINEERING_FPS"))==TEXT("1") && Index==(OnlyLeg==2 ? 1 : 3))
    {
        PC->ConsoleCommand(TEXT("r.ScreenPercentage 100"));
        PC->ConsoleCommand(TEXT("t.MaxFPS 72"));
        Burst=Now;
    }
    if (Burst>0. && Now-Burst>=3.5)
    {
        PC->ConsoleCommand(TEXT("t.MaxFPS 15"));
        PC->ConsoleCommand(TEXT("r.ScreenPercentage 58"));
        Burst=-1.;
    }
    if (Stage==1)
    {
        if (Held && Burst>0. && Now-Burst>.35 && FApp::HasFocus())
        {
            if (Previous>0.) Samples.Add((Now-Previous)*1000.);
            Previous=Now;
        }
        else { Previous=0.; if (Held && Burst>0. && !FApp::HasFocus()) ++Miss; }
        if (Delta.Size()>45.)
        {
            static FVector Prior=FVector::ZeroVector;
            static double LastMove=0.;
            if (!Held || FVector::DistSquared(Pos,Prior)>100.)
            {
                Prior=Pos;
                LastMove=Now;
            }
            if (Now-LastMove>3. || Feet<Dest.Z-180. || Dt>40.) return EndWalk(TEXT("blocked"));
            if (Now-LastMove>1. && Now-LastMove<1.15)
            {
                Shot(TEXT("blocked"));
                // A focus transition may flush input. Reassert normal walk
                // once and still fail if the pawn cannot clear the obstacle.
                Key(EKeys::W,false);
                Key(EKeys::W,true);
                const FVector Origin=P->GetActorLocation();
                FHitResult Hit;
                if (W->SweepSingleByChannel(Hit,Origin,Origin+B.TransformVector(Delta.GetSafeNormal()*220.),
                    P->GetActorQuat(),ECC_Pawn,FCollisionShape::MakeCapsule(38.f,84.f),FCollisionQueryParams(NAME_None,false,P)))
                {
                    const auto* Mesh=Cast<UStaticMeshComponent>(Hit.GetComponent());
                    UE_LOG(LogTemp,Display,TEXT("EngHit %s %s item=%d local=%s"),
                        *GetPathNameSafe(Hit.GetComponent()),*GetNameSafe(Mesh ? Mesh->GetStaticMesh() : nullptr),
                        Hit.Item,*B.InverseTransformPosition(Hit.ImpactPoint).ToString());
                }
            }
            // Steer through the open machinery aisle on the optional
            // turning pass. Return to the centre before the far landing.
            static const bool bCurves = FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_ENGINEERING_TURNS"))==TEXT("1");
            const double Bend = bCurves && OnlyLeg==1 && Index==22 && Delta.Size()>650.
                ? 24.*FMath::Sin(Dt*1.35) : 0.;
            Look(Delta.Rotation().Yaw+Bend);
            if (!Held) { Key(EKeys::W,true); Held=true; }
            if (Last!=Elapsed)
            {
                Last=Elapsed;
                UE_LOG(LogTemp,Display,TEXT("EngMove %d %s feet=%.1f gap=%.1f"),Index,*Pos.ToString(),Feet,Delta.Size());
            }
            return true;
        }
        Key(EKeys::W,false); Held=false; Previous=0.;
        Look(Dest.Yaw); Stage=0; Since=Now;
        return true;
    }
    if (Stage==0 && Dt>(Index==0 ? 3. : .65))
    {
        UE_LOG(LogTemp,Display,TEXT("EngStop %d %s feet=%.1f dz=%.1f grounded=%d"),Index,*Pos.ToString(),Feet,Feet-Dest.Z,M->IsOnGround());
        Shot(TEXT("view")); Stage=2; Since=Now;
    }
    else if (Stage==2 && Dt>.35)
    {
        if (FMath::Abs(Feet-Dest.Z)>75. || Delta.Size()>140.) return EndWalk(TEXT("misaligned"));
        if (Dest.Board) { Key(EKeys::E,true); Stage=3; Since=Now; }
        else Stage=6;
    }
    else if (Stage==3 && Dt>.15) { Key(EKeys::E,false); Stage=4; }
    else if (Stage==4 && Dt>1.5) { Shot(TEXT("board")); Stage=5; Since=Now; }
    else if (Stage==5 && Dt>.5)
    {
        if (auto* Guide=P->FindComponentByClass<UOrionDeckGuide>()) Guide->Cancel();
        Stage=6;
    }
    if (Stage==7 && Dt>2.)
    {
        Shot(TEXT("stern"));
        Stage=8;
    }
    if (Stage==8 && Dt>3.)
    {
        const FVector Eye=B.TransformPosition(FVector(-113500.,10000.,3900.));
        const FVector Aim=B.TransformPosition(FVector(-108250.,7125.,2880.));
        if (auto* View=W->SpawnActor<ACameraActor>(Eye,(Aim-Eye).Rotation()))
            PC->SetViewTarget(View);
        Stage=9;
    }
    if (Stage==9 && Dt>5.) { Shot(TEXT("nozzle")); Stage=10; }
    if (Stage==10 && Dt>6.)
    {
        Bay->SetCorridorAlert(EOrionCorridorAlert::Red);
        Stage=11;
    }
    if (Stage==11 && Dt>7.)
    {
        Shot(TEXT("red"));
        Stage=12;
    }
    if (Stage==12 && Dt>8.)
    {
        Bay->SetCorridorAlert(EOrionCorridorAlert::Normal);
        return EndWalk(TEXT("complete"));
    }
    if (Stage==6)
    {
        if (Index+1==Stops.Num())
        {
            if (OnlyLeg==0) return EndWalk(TEXT("complete"));
            const FVector Eye=B.TransformPosition(FVector(-124500.,0.,2500.));
            const FVector Aim=B.TransformPosition(FVector(-108250.,0.,1000.));
            if (auto* View=W->SpawnActor<ACameraActor>(Eye,(Aim-Eye).Rotation()))
                PC->SetViewTarget(View);
            Stage=7;
            Since=Now;
            return true;
        }
        ++Index; Stage=1; Since=Now;
    }
    return true;
}
