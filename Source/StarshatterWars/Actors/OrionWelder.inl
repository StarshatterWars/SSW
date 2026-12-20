void UOrionLaunchBayComponent::LoadWeldingTools()
{
    ServiceBot = LoadObject<UStaticMesh>(nullptr,TEXT("/Game/Models/MaintenanceBot/SM_MaintenanceBot.SM_MaintenanceBot"));
    ToolStock = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
    ArcFinish = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Models/Orion/CommonRooms/M_OrionVendingStatusCyan.M_OrionVendingStatusCyan"));
    SparkFinish = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Models/Orion/CommonRooms/M_OrionVendingAmber.M_OrionVendingAmber"));
    ToolFinish = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Models/Orion/Corridors/M_OrionCeilingPipe_BrushedSteel.M_OrionCeilingPipe_BrushedSteel"));
}

// One cosmetic service station per visible bay. Nothing here changes inventory,
// simulation damage, collision, or the launching aircraft's component hierarchy.
void UOrionLaunchBayComponent::UpdateWelder(UStaticMeshComponent* Candidate)
{
    if (WeldingTarget.Get()==Candidate && (Candidate || WeldingParts.IsEmpty())) return;
    GetWorld()->GetTimerManager().ClearTimer(WeldingTimer);
    for (auto& Part : WeldingParts)
        if (Part.IsValid()) Part->DestroyComponent();
    WeldingParts.Reset();
    WeldingTarget.Reset();
    if (!Candidate || !ServiceBot || !ToolStock || !ToolFinish || !ArcFinish || !SparkFinish) return;

    // Trace the actual parked hull once on acquisition. Cache even a miss
    // until the observation changes to avoid repeated complex queries.
    WeldingTarget = Candidate;
    const FBox Box = Candidate->GetStaticMesh()->GetBoundingBox();
    const FTransform& Pose = Candidate->GetComponentTransform();
    FHitResult Hit;
    bool bFound = false;
    for (double Wing : {.48,-.48,.27,-.27})
    {
        FVector Start = Box.GetCenter()+FVector(Box.GetExtent().X*Wing,Box.GetExtent().Y*.16,0);
        Start.Z = Box.Min.Z-20.;
        FVector End = Start;
        End.Z = Box.Max.Z+20.;
        if (Candidate->LineTraceComponent(Hit,Pose.TransformPosition(Start),Pose.TransformPosition(End),
            FCollisionQueryParams(SCENE_QUERY_STAT(OrionWeld),true)))
        {
            WeldContact = GetComponentTransform().InverseTransformPosition(Hit.ImpactPoint);
            const double Underside = Candidate->GetRelativeTransform().TransformPosition(
                FVector(Box.GetCenter().X,Box.GetCenter().Y,Box.Min.Z)).Z;
            if (WeldContact.Z-Underside<54.) continue;
            bFound = true;
            break;
        }
    }
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
    if (FParse::Param(FCommandLine::Get(),TEXT("OrionDeckProbe")))
        UE_LOG(LogTemp,Display,TEXT("OrionWeld hull=%s contact=%d at %s"),
            *Candidate->GetRelativeLocation().ToString(),bFound,*WeldContact.ToString());
#endif
    if (!bFound) return;
    for (int32 I=0; I<8; ++I)
    {
        auto* Part=NewObject<UStaticMeshComponent>(GetOwner(),NAME_None,RF_Transient);
        Part->SetupAttachment(this);
        Part->SetMobility(EComponentMobility::Movable);
        Part->SetStaticMesh(I==0 ? ServiceBot.Get() : ToolStock.Get());
        if (I) Part->SetMaterial(0,I==1 ? ToolFinish.Get() : I==2 ? ArcFinish.Get() : SparkFinish.Get());
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetGenerateOverlapEvents(false);
        Part->SetCanEverAffectNavigation(false);
        Part->SetCastShadow(false);
        Part->SetAffectDistanceFieldLighting(false);
        Part->SetAffectDynamicIndirectLighting(false);
        Part->SetRelativeLocation(WeldContact);
        Part->RegisterComponent();
        WeldingParts.Add(Part);
    }
    WeldStarted=GetWorld()->GetTimeSeconds();
    AnimateWelder();
    GetWorld()->GetTimerManager().SetTimer(WeldingTimer,this,&UOrionLaunchBayComponent::AnimateWelder,.05f,true);
}

void UOrionLaunchBayComponent::AnimateWelder()
{
    if (!WeldingTarget.IsValid() || WeldingParts.ContainsByPredicate([](const auto& P){return !P.IsValid();}))
    {
        UpdateWelder(nullptr);
        return;
    }
    const double T=GetWorld()->GetTimeSeconds()-WeldStarted;
    const double Phase=FMath::Fmod(T,6.);
    const bool bArc=Phase>1. && Phase<4.8 && FMath::Fmod(Phase,1.25)>.19;
    const double Sweep=FMath::Sin(T*UE_PI/3.);
    const FVector Tip=WeldContact+FVector(5.*Sweep,0,-2.-(bArc ? 0. : 9.));
    const FVector Center=WeldContact+FVector(23.+9.*Sweep,0,-65.+3.*FMath::Sin(T*2.));
    const auto BotBounds=ServiceBot->GetBounds();
    const double Scale=32./FMath::Max(1.,BotBounds.BoxExtent.GetMax());
    const FQuat Facing=FRotator(12.+3.*Sweep,180.,3.*Sweep).Quaternion();
    WeldingParts[0]->SetRelativeTransform(FTransform(Facing,Center-Facing.RotateVector(BotBounds.Origin*Scale),FVector(Scale)));
    const FVector Arm=Center-Tip;
    WeldingParts[1]->SetRelativeTransform(FTransform(FQuat::FindBetweenNormals(FVector::UpVector,Arm.GetSafeNormal()),
        Tip+Arm*.5,FVector(.036,.036,Arm.Size()*.01)));
    for (int32 I=2; I<WeldingParts.Num(); ++I)
    {
        auto* Part=WeldingParts[I].Get();
        Part->SetVisibility(bArc);
        if (!bArc) continue;
        if (I==2)
        {
            Part->SetRelativeTransform(FTransform(FQuat(FVector::UpVector,T*8.),Tip,FVector(.055+.016*FMath::Sin(39.*T))));
            continue;
        }
        const double Age=FMath::Fmod(T+I*.061,.31);
        const FVector Velocity(102.*FMath::Cos(I*2.4),102.*FMath::Sin(I*2.4),-18.-490.*Age);
        Part->SetRelativeTransform(FTransform(FQuat::FindBetweenNormals(FVector::UpVector,
            (Velocity-FVector(0,0,490.*Age)).GetSafeNormal()),Tip+Velocity*Age,FVector(.009,.009,.053)));
    }
}
