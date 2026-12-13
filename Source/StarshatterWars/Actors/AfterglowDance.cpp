#include "AfterglowDance.h"
#include "Animation/AnimInstanceProxy.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"

namespace
{
constexpr double LolaLines[] = {4.,24.,40.,52.,72.,88.,100.,116.};

double SoloBlend(double Time)
{
    double Blend=0.;
    for (double Start : LolaLines)
        Blend=FMath::Max(Blend,FMath::SmoothStep(Start-1.5,Start,Time)*(1.-FMath::SmoothStep(Start+3.75,Start+5.25,Time)));
    return Blend;
}

struct FAfterglowDanceProxy final : public FAnimInstanceProxy
{
    explicit FAfterglowDanceProxy(UAnimInstance* Instance) : FAnimInstanceProxy(Instance) {}
    float T = 0.f;
    int32 Singer = 0;
    virtual void PreUpdate(UAnimInstance* Instance, float DeltaSeconds) override
    {
        FAnimInstanceProxy::PreUpdate(Instance, DeltaSeconds);
        const auto* Dance = CastChecked<UAfterglowDance>(Instance);
        T = Dance->SongTime;
        Singer = Dance->SingerIndex;
    }
    virtual bool Evaluate(FPoseContext& Output) override
    {
        auto& Pose = Output.Pose;
        Pose.ResetToRefPose();
        const auto& Bones = Pose.GetBoneContainer();
        auto Index = [&](FName Name)
        {
            return Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Bones.GetPoseBoneIndexForBoneName(Name)));
        };
        auto ParentRotation = [&](FCompactPoseBoneIndex Bone)
        {
            FQuat Q = FQuat::Identity;
            for (auto P=Pose.GetParentBoneIndex(Bone); P.IsValid(); P=Pose.GetParentBoneIndex(P))
                Q = Pose[P].GetRotation()*Q;
            return Q;
        };
        auto Rotate = [&](FName Name, const FQuat& Change)
        {
            const auto B = Index(Name);
            if (!B.IsValid()) return;
            const FQuat Parent = ParentRotation(B);
            Pose[B].SetRotation((Parent.Inverse()*Change*Parent*Pose[B].GetRotation()).GetNormalized());
        };
        auto Aim = [&](FName Name, FName End, FVector Direction)
        {
            const auto B = Index(Name);
            const auto E = Index(End);
            if (!B.IsValid() || !E.IsValid()) return;
            const FVector Current = (ParentRotation(B)*Pose[B].GetRotation()).RotateVector(Pose[E].GetTranslation());
            Rotate(Name,FQuat::FindBetweenNormals(Current.GetSafeNormal(),Direction.GetSafeNormal()));
        };
        const double Hook = FMath::Max(FMath::SmoothStep(35.f,37.f,T)-FMath::SmoothStep(67.f,69.f,T),
            FMath::SmoothStep(83.f,85.f,T)-FMath::SmoothStep(115.f,117.f,T));
        const double Phase = PI*T + (.32-.28*Hook)*Singer;
        const double Sway = FMath::Sin(Phase);
        const double Bounce = .5-.5*FMath::Cos(4.*Phase);
        const double Shift = (2.1+1.6*Hook)*Sway;
        const double Down = .6+(1.2+Hook)*Bounce;
        const auto Pelvis=Index(TEXT("pelvis"));
        if (Pelvis.IsValid())
            Pose[Pelvis].AddToTranslation(ParentRotation(Pelvis).UnrotateVector(FVector(Shift,0,-Down)));
        // Split the bend across the upper and lower leg so the heels stay planted.
        const FVector Position=UAfterglowDance::StagePosition(T,Singer);
        const double Speed = (UAfterglowDance::StagePosition(T+.03f,Singer)-UAfterglowDance::StagePosition(T-.03f,Singer)).Size()/.06;
        for (int Side : {-1,1})
        {
            const bool Left = Side>0;
            const FName Thigh = Left ? TEXT("thigh_l") : TEXT("thigh_r");
            const FName Calf = Left ? TEXT("calf_l") : TEXT("calf_r");
            const FName Foot = Left ? TEXT("foot_l") : TEXT("foot_r");
            const auto FootBone = Index(Foot);
            const FQuat Previous = FootBone.IsValid() ? ParentRotation(FootBone) : FQuat::Identity;
            // Alternating foot plants during a four-step change of formation.
            const double Step = T/.375 + (Left ? 0. : 1.);
            const double Cycle = FMath::Fmod(Step,2.);
            const float Plant = float((FMath::FloorToDouble(Step*.5)*2.+.5-(Left ? 0. : 1.))*.375);
            const FVector FootTarget = FMath::Lerp(UAfterglowDance::StagePosition(Plant,Singer),
                UAfterglowDance::StagePosition(Plant+.75f,Singer),FMath::SmoothStep(1.,2.,Cycle));
            const FVector Offset = Position-FootTarget;
            const double Lift = Cycle>1. ? FMath::Sin(PI*(Cycle-1.))*FMath::Min(5.,Speed*.12) : 0.;
            const double Bend = Down+Lift;
            const double Knee = FMath::Sqrt(FMath::Max(0.,46.*Bend-.25*Offset.SizeSquared()));
            Aim(Thigh,Calf,FVector(Side*1.8+(Offset.X-Shift)*.47,Knee-1.3+Offset.Y*.47,-44.+Bend*.47));
            Aim(Calf,Foot,FVector(Side*1.1+(Offset.X-Shift)*.53,-Knee-1.3+Offset.Y*.53,-49.4+Bend*.53));
            if (FootBone.IsValid()) Rotate(Foot,Previous*ParentRotation(FootBone).Inverse());
        }
        Rotate(TEXT("spine_01"),FRotator(-2.8*Sway,4.*Sway,1.6*Bounce).Quaternion());
        Rotate(TEXT("spine_03"),FRotator(-1.6*Sway,4.*Sway,1.).Quaternion());
        Rotate(TEXT("head"),FRotator(3.2*Sway,-6.*Sway,-2.*Bounce).Quaternion());
        for (int Side : {-1,1})
        {
            const bool Left = Side>0;
            if (Singer==0 && !Left)
            {
                // Lola keeps the radio mic in her right hand and raises it on her lines.
                double Raise = 0.;
                for (double Start : LolaLines)
                    Raise = FMath::Max(Raise,FMath::SmoothStep(Start-.8,Start,double(T))*(1.-FMath::SmoothStep(Start+3.65,Start+4.4,double(T))));
                Aim(TEXT("upperarm_r"),TEXT("lowerarm_r"),FVector(-3.+Raise,9.+7.*Raise,-23.+4.*Raise));
                Aim(TEXT("lowerarm_r"),TEXT("hand_r"),FVector(8.8,15.-9.*Raise,6.+14.*Raise));
                const FQuat Grip = FRotationMatrix::MakeFromXY(FVector(5.,4.,4.),FVector(.56,-.61,.68)).ToQuat()
                    * FRotationMatrix::MakeFromXY(FVector(-5.,0.,-7.),FVector::RightVector).ToQuat().Inverse();
                const auto Hand = Index(TEXT("hand_r"));
                if (Hand.IsValid())
                {
                    const FQuat RestRotation = Bones.GetReferenceSkeleton().GetRefBonePose()[Bones.GetPoseBoneIndexForBoneName(TEXT("hand_r"))].GetRotation();
                    FQuat HandBasis = RestRotation;
                    const auto& Ref = Bones.GetReferenceSkeleton();
                    for (int32 J=Ref.GetParentIndex(Ref.FindBoneIndex(TEXT("hand_r"))); J!=INDEX_NONE; J=Ref.GetParentIndex(J))
                        HandBasis=Ref.GetRefBonePose()[J].GetRotation()*HandBasis;
                    Pose[Hand].SetRotation((ParentRotation(Hand).Inverse()*Grip*HandBasis).GetNormalized());
                }
                const FVector Across = Grip.RotateVector(FVector::RightVector);
                for (FName Knuckle : {FName(TEXT("index_01_r")),FName(TEXT("middle_01_r")),FName(TEXT("ring_01_r")),FName(TEXT("pinky_01_r"))})
                    Rotate(Knuckle,FQuat(Across,-.55));
                for (FName Joint : {FName(TEXT("index_02_r")),FName(TEXT("middle_02_r")),FName(TEXT("ring_02_r")),FName(TEXT("pinky_02_r"))})
                    Rotate(Joint,FQuat(Across,-.93));
                continue;
            }
            const double Cycle = PI*.5*T + (Side<0 ? PI : 0.) + Singer*.42*(1.-Hook);
            const double Rise = FMath::SmoothStep(-.38,.93,FMath::Sin(Cycle));
            const double Reach = Hook*FMath::SmoothStep(.18,.96,FMath::Sin(Cycle));
            const double Out = .5+.5*FMath::Cos(Cycle);
            Aim(Left ? TEXT("upperarm_l") : TEXT("upperarm_r"), Left ? TEXT("lowerarm_l") : TEXT("lowerarm_r"),
                FVector(Side*(5.+6.*Out),3.+9.*Rise+4.*Reach,-22.+13.*Rise+24.*Reach));
            Aim(Left ? TEXT("lowerarm_l") : TEXT("lowerarm_r"), Left ? TEXT("hand_l") : TEXT("hand_r"),
                FVector(-Side*(4.+12.*Rise-14.*Reach),10.+6.*Out, -18.+31.*Rise+8.*Reach));
        }
        return true;
    }
};
}

FVector UAfterglowDance::StagePosition(float Seconds,int32 Singer)
{
    static const FVector Travel[] = {FVector(87,-12,0),FVector(-26,0,0),FVector(26,9,0),FVector(3,4,0)};
    if (Singer<0 || Singer>=4) return FVector::ZeroVector;
    return FVector((Singer-1.5)*58.,Singer%2 ? 29. : -29.,1.) + Travel[Singer]*SoloBlend(Seconds);
}

void UAfterglowDance::EquipMicrophone(USkeletalMeshComponent* Performer)
{
    if (!Performer || !Performer->GetSkeletalMeshAsset()) return;
    const FReferenceSkeleton& Ref = Performer->GetSkeletalMeshAsset()->GetRefSkeleton();
    const int32 Hand = Ref.FindBoneIndex(TEXT("hand_r"));
    if (Hand == INDEX_NONE) return;
    auto* Cylinder = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    auto* Sphere = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    auto* Finish = LoadObject<UMaterialInterface>(nullptr,TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
    if (!Cylinder || !Sphere || !Finish) return;
    // Mesh local grip in the reference pose. Attach to the animated hand socket.
    FQuat Basis=FQuat::Identity;
    for (int32 I=Hand; I!=INDEX_NONE; I=Ref.GetParentIndex(I))
        Basis=Ref.GetRefBonePose()[I].GetRotation()*Basis;
    auto Part = [&](UStaticMesh* Shape, double Offset, FVector Scale, FLinearColor Color)
    {
        auto* Component = NewObject<UStaticMeshComponent>(Performer->GetOwner());
        Component->ComponentTags.Add(TEXT("AfterglowMic"));
        Component->SetupAttachment(Performer,TEXT("hand_r"));
        Component->SetStaticMesh(Shape);
        Component->SetMobility(EComponentMobility::Movable);
        Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Component->SetCanEverAffectNavigation(false);
        Component->SetCastShadow(false);
        Component->SetRelativeLocation(Basis.UnrotateVector(FVector(-2.4,Offset,-8.)));
        Component->SetRelativeRotation(Basis.Inverse()*FQuat::FindBetweenNormals(FVector::UpVector,FVector::RightVector));
        Component->SetRelativeScale3D(Scale);
        auto* Surface=UMaterialInstanceDynamic::Create(Finish,Component);
        Surface->SetVectorParameterValue(TEXT("Color"),Color);
        Component->SetMaterial(0,Surface);
        Component->RegisterComponent();
    };
    Part(Cylinder,-1.,FVector(.032,.032,.174),FLinearColor(.022f,.026f,.04f));
    Part(Cylinder,6.7,FVector(.038,.038,.012),FLinearColor(.04f,.75f,1.5f));
    Part(Sphere,9.25,FVector(.052,.052,.06),FLinearColor(.09f,.105f,.13f));
    Part(Cylinder,9.,FVector(.053,.053,.005),FLinearColor(.018f,.022f,.032f));
}

FAnimInstanceProxy* UAfterglowDance::CreateAnimInstanceProxy() { return new FAfterglowDanceProxy(this); }
void UAfterglowDance::DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy) { delete static_cast<FAfterglowDanceProxy*>(Proxy); }
#if WITH_EDITOR
void UAfterglowDance::SampleConcertPose(USkeletalMeshComponent* Mesh,float Seconds,int32 Singer)
{
    if (!Mesh) return;
    if (!Cast<UAfterglowDance>(Mesh->GetAnimInstance())) Mesh->SetAnimInstanceClass(StaticClass());
    if (auto* Dance=Cast<UAfterglowDance>(Mesh->GetAnimInstance()))
    {
        Dance->SongTime=Seconds;
        Dance->SingerIndex=Singer;
        Mesh->TickAnimation(1.f/30.f,false);
        Mesh->RefreshBoneTransforms();
        Mesh->MarkRenderDynamicDataDirty();
    }
}
#endif


