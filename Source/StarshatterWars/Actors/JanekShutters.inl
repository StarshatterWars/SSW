// Included by JanekDeparture.inl. Components inherit the apron centimetre frame.
namespace
{
    constexpr float ShutterStep=1.f/30.f;
    JanekOperations::FHangarOpening DoorAt(int32 Index)
    {
        return JanekOperations::FHangarOpening::ForLane(Index ? -212. : -75.);
    }

    void ShutterPanels(const JanekOperations::FHangarOpening& Door,double Lift,TArray<FTransform>& Out)
    {
        // Retract each two-metre section into the overhead housing. Never
        // translate a full-height wall through the building roof.
        const int32 Columns=FMath::CeilToInt(Door.Width/8.);
        const double Pitch=Door.Width/Columns;
        for (int32 Row=0;Row<Door.Height/2.;++Row)
        {
            const double Z=FMath::Min(2.*Row+Lift,Door.Height);
            const double Span=FMath::Clamp(Door.Height-Z,.02,2.);
            for (int32 Col=0;Col<Columns;++Col)
                Out.Emplace(FRotator(0.,90.,0.),
                    FVector(Door.X,Door.Y-Door.Width*.5+Pitch*(Col+.5),Z+(Z>=Door.Height ? Row*.025 : 0.))*100.,
                    FVector(Pitch/4.,.45,Span/4.));
        }
    }
}

void AJanekStationShipActor::InstallShutters(USceneComponent& Frame,UStaticMesh& Panel)
{
    for (int32 Index=0;Index<2;++Index)
    {
        const auto Door=DoorAt(Index);
        auto* Leaf=NewObject<UInstancedStaticMeshComponent>(this);
        AddInstanceComponent(Leaf);
        Leaf->SetupAttachment(&Frame);
        Leaf->SetMobility(EComponentMobility::Movable);
        Leaf->SetStaticMesh(&Panel);
        Leaf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Leaf->SetCanEverAffectNavigation(false);
        Leaf->ComponentTags.Add(TEXT("AirfieldShutter"));
        TArray<FTransform> Parts;
        ShutterPanels(Door,0.,Parts);
        Leaf->AddInstances(Parts,false,false,false);
        Leaf->RegisterComponent();
        Shutters[Index].Leaf=Leaf;

        auto* Barrier=NewObject<UBoxComponent>(this);
        AddInstanceComponent(Barrier);
        Barrier->SetupAttachment(&Frame);
        Barrier->SetRelativeLocation(FVector(Door.X,Door.Y,Door.Height*.5)*100.);
        Barrier->SetBoxExtent(FVector(10.,Door.Width*50.,Door.Height*50.));
        Barrier->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Barrier->SetCollisionResponseToAllChannels(ECR_Ignore);
        Barrier->SetCollisionResponseToChannel(ECC_Pawn,ECR_Block);
        Barrier->SetGenerateOverlapEvents(false);
        Barrier->SetCanEverAffectNavigation(false);
        Barrier->RegisterComponent();
        Shutters[Index].Barrier=Barrier;
    }
}

bool AJanekStationShipActor::DoorClear() const
{
    const auto& Door=Shutters[Stand.Y < -100. ? 1 : 0];
    return !Door.Leaf.IsValid() || (Door.bOpening && Door.Fraction>=1.);
}

void AJanekStationShipActor::SetShutter(bool bOpen)
{
    SetLaneShutter(Stand.Y < -100. ? 1 : 0,bOpen);
}

#if WITH_DEV_AUTOMATION_TESTS
bool AJanekStationShipActor::RequestLargeBayForWalk(bool bOpen)
{
    SetLaneShutter(1,bOpen);
    const auto& Door=Shutters[1];
    if (!Door.Leaf.IsValid() || !Door.Barrier.IsValid()) return false;
    return bOpen ? Door.Fraction>=1. && Door.Barrier->GetCollisionEnabled()==ECollisionEnabled::NoCollision
                 : Door.Fraction<=0. && Door.Barrier->GetCollisionEnabled()==ECollisionEnabled::QueryOnly;
}
#endif

void AJanekStationShipActor::SetLaneShutter(int32 Index,bool bOpen)
{
    auto& Door=Shutters[Index];
    if (!Door.Leaf.IsValid() || Door.bOpening==bOpen) return;
    Door.bOpening=bOpen;
    if (!GetWorldTimerManager().IsTimerActive(ShutterTimer))
        GetWorldTimerManager().SetTimer(ShutterTimer,this,&AJanekStationShipActor::MoveShutters,ShutterStep,true);
}

void AJanekStationShipActor::MoveShutters()
{
    bool Moving=false;
    for (int32 Index=0;Index<2;++Index)
    {
        auto& State=Shutters[Index];
        auto* Leaf=State.Leaf.Get();
        auto* Barrier=State.Barrier.Get();
        const double Goal=State.bOpening ? 1. : 0.;
        if (!Leaf || !Barrier || State.Fraction==Goal) continue;
        const auto Door=DoorAt(Index);
        State.Fraction=FMath::FInterpConstantTo(State.Fraction,Goal,ShutterStep,Index ? .2 : .4);
        if (auto* Frame=Leaf->GetAttachParent()) HangarGear.Move(Index,State.Fraction,*Frame,FVector(Door.X,Door.Y,Door.Height)*100.);
        const double Lift=Door.Lift(State.Fraction);
        const bool Clear=State.Fraction>=1.;
        Leaf->SetVisibility(!Clear);
        if (!Clear)
        {
            TArray<FTransform> Parts;
            Parts.Reserve(Leaf->GetInstanceCount());
            ShutterPanels(Door,Lift,Parts);
            Leaf->BatchUpdateInstancesTransforms(0,Parts,false,true,true);
            Barrier->SetBoxExtent(FVector(10.,Door.Width*50.,(Door.Height-Lift)*50.),false);
            Barrier->SetRelativeLocation(FVector(Door.X,Door.Y,(Door.Height+Lift)*.5)*100.);
        }
        Barrier->SetCollisionEnabled(Clear ? ECollisionEnabled::NoCollision : ECollisionEnabled::QueryOnly);
        Moving|=State.Fraction!=Goal;
        if (State.Fraction==Goal)
            UE_LOG(LogTemp,Display,TEXT("Janek shutter lane=%.0f clear=%d lift=%.1f"),Door.Y,int32(Clear),Lift);
    }
    if (!Moving) GetWorldTimerManager().ClearTimer(ShutterTimer);
}
