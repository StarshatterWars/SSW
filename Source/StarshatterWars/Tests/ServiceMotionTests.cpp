#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "AfterglowStage.h"
#include "AfterglowDance.h"
#include "Engine/World.h"
#include "ScopedTestWorldContext.h"
#include "Misc/ScopeExit.h"
#include "GameFramework/Actor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "ReferenceSkeleton.h"
#include "Sound/SoundWave.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "MaterialExpressionIO.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAfterglowMotionTest, "Starshatter.Orion.AfterglowGestures",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAfterglowMotionTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Host = World->SpawnActor<AActor>();
    const auto Paths = UAfterglowStage::PerformanceAssets();
    const float Lines[] = {4.f,0.f,16.f,12.f};
    for (int32 I = 0; I < 4; ++I)
    {
        auto* Mesh = NewObject<USkeletalMeshComponent>(Host);
        Mesh->SetSkeletalMeshAsset(Cast<USkeletalMesh>(Paths[I].TryLoad()));
        Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        Mesh->RegisterComponent();
        auto Wrist = [&](float Seconds)
        {
            UAfterglowDance::SampleConcertPose(Mesh, Seconds, I);
            return Mesh->GetSocketTransform(TEXT("hand_l"), RTS_Component).GetLocation();
        };
        const FVector Start = Wrist(Lines[I]);
        FVector Previous = Start;
        double Travel = 0.;
        double Largest = 0.;
        for (int32 Step = 1; Step <= 120; ++Step)
        {
            const FVector Current = Wrist(Lines[I]+Step/30.f);
            const double Delta = FVector::Dist(Previous, Current);
            Largest = FMath::Max(Delta, Largest);
            Travel += Delta;
            Previous = Current;
        }
        AddInfo(FString::Printf(TEXT("Singer %d wrist travel %.1f cm, peak step %.1f cm"), I, Travel, Largest));
        TestTrue(TEXT("Free arm moves through the solo"), Travel > 15.);
        TestTrue(TEXT("No single-frame wrist teleport"), Largest < 30.);
        TestTrue(TEXT("Seeking to the line restores the pose"), Wrist(Lines[I]).Equals(Start,.05));
        Mesh->DestroyComponent();
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAfterglowContentTest,"Starshatter.Orion.Afterglow",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FAfterglowContentTest::RunTest(const FString&)
{
    const auto Paths=UAfterglowStage::PerformanceAssets();
    UClass* Club=LoadClass<AActor>(nullptr,TEXT("/Game/Models/Orion/Quarters/BP_OrionMainOfficersClub.BP_OrionMainOfficersClub_C"));
    if (!TestNotNull(TEXT("Main officers club"),Club)) return false;
    TArray<const USkeletalMeshComponent*> Fixed;
    AActor::GetActorClassDefaultComponents(Club,Fixed);
    for (const auto* Component : Fixed)
        TestFalse(TEXT("No fixed copy of an Afterglow singer"),Paths.Contains(FSoftObjectPath(Component->GetSkeletalMeshAsset())));
    TestEqual(TEXT("Four singers and one song"),Paths.Num(),5);
    for(int32 I=0;I<4;++I)
    {
        auto* Performer=Cast<USkeletalMesh>(Paths[I].TryLoad());
        if (!TestNotNull(*Paths[I].ToString(),Performer)) continue;
        for (const TCHAR* Bone : {TEXT("pelvis"),TEXT("head"),TEXT("upperarm_l"),TEXT("lowerarm_l"),TEXT("hand_l"),
            TEXT("upperarm_r"),TEXT("lowerarm_r"),TEXT("hand_r"),TEXT("thigh_l"),TEXT("calf_l"),TEXT("foot_l"),TEXT("thigh_r"),TEXT("calf_r"),TEXT("foot_r")})
            TestTrue(Bone,Performer->GetRefSkeleton().FindBoneIndex(FName(Bone))!=INDEX_NONE);
        for (const TCHAR* Morph : {TEXT("jawOpen"),TEXT("eyeBlinkLeft"),TEXT("eyeBlinkRight"),TEXT("mouthFunnel"),TEXT("mouthSmileLeft"),TEXT("mouthSmileRight")})
            TestNotNull(Morph,Performer->FindMorphTarget(FName(Morph)));
    }
    auto* Song=Cast<USoundWave>(Paths.Last().TryLoad());
    if(TestNotNull(TEXT("Afterglow song"),Song))TestTrue(TEXT("Complete show"),FMath::IsNearlyEqual(Song->Duration,124.f,.05f));
    TestEqual(TEXT("Lead and harmony syllables"),UAfterglowStage::CueCount(),479);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FServiceMotionTest,"Starshatter.Orion.ServiceMotion",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FServiceMotionTest::RunTest(const FString&)
{
    for(const TCHAR* Name : {TEXT("CargoPod"),TEXT("MaintenanceBot")})
    {
        auto* Mesh=LoadObject<UStaticMesh>(nullptr,*FString::Printf(TEXT("/Game/Models/%s/SM_%s.SM_%s"),Name,Name,Name));
        if(!TestNotNull(Name,Mesh)) continue;
        if (!TestTrue(TEXT("Ready mesh"),Mesh->GetNumLODs()>0)) continue;
        const auto* Render=Mesh->GetRenderData();
        if (!TestNotNull(TEXT("Render data"),Render) || !Render->LODResources.Num()) continue;
        const auto& Colors=Render->LODResources[0].VertexBuffers.ColorVertexBuffer;
        int32 Fixed=0,Arm=0,Lens=0;
        for(uint32 I=0;I<Colors.GetNumVertices();++I)
        {
            const FColor C=Colors.VertexColor(I);
            if (C.R>127) ++Arm;
            else if (C.G>127) ++Lens;
            else ++Fixed;
        }
        TestTrue(TEXT("Moving arm vertices and rigid hull"),Fixed>0 && Arm>0);
        if(FString(Name)==TEXT("MaintenanceBot"))TestTrue(TEXT("Separate camera mask"),Lens>0);
        for(const auto& Slot:Mesh->GetStaticMaterials())
        {
            if (TestNotNull(TEXT("Service material"),Slot.MaterialInterface.Get()))
                TestTrue(TEXT("Animated material"),Slot.MaterialInterface->GetMaterial()->GetExpressionInputForProperty(MP_WorldPositionOffset)->IsConnected());
        }
    }
    return !HasAnyErrors();
}
#endif


