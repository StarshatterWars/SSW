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
        // The pose follows the shared song clock. Phrase offsets, held poses and
        // release times differ per singer without accumulating timing drift.
        constexpr double Delay[] = {0.,.092,-.051,.143};
        constexpr double Energy[] = {.84,.92,1.13,1.04};
        constexpr int32 Lines[] = {1,0,1,3,2,1,0,2,3,3,0,1,2,0,3,2,1,2,0,1,3,3,0,1,2,0,3,2,1,0,3};
        const int32 Slot = FMath::Clamp(Singer,0,3);
        const int32 Line = FMath::Clamp(int32(T/4.f),0,30);
        const double BarTime = double(T)-4.*Line;
        const bool Solo = Lines[Line]==Slot;
        const auto Shape=[](double Clock,double In,double Top,double Hold,double Out)
        {
            return FMath::SmoothStep(In,Top,Clock)*(1.-FMath::SmoothStep(Hold,Out,Clock));
        };
        const double Local = T-Delay[Slot]*(1.-.68*Hook);
        const double Phrase = FMath::Fmod(Local+8.,8.);
        const double Beat = FMath::Fmod(Local+2.,1.);
        const double Breath = FMath::Sin(Local*(1.45+.075*Slot)+Slot);
        const double Ease = Shape(BarTime,0.,.56,3.34,4.);
        const double Turn = Solo ? 0. : FMath::Clamp((Lines[Line]-Slot)*5.4,-12.,12.)*
            Shape(BarTime,.05,.65,1.17+Slot*.19,2.06+Slot*.19);
        const double Slow = Shape(Phrase,.08,.89,1.53,2.42)-Shape(Phrase,2.55,3.3,3.9,4.7)
            +.66*Shape(Phrase,4.86,5.42,5.7,6.12)-.81*Shape(Phrase,6.17,6.78,7.15,7.98);
        const double Sway=Energy[Slot]*FMath::Lerp(Slow,.76*FMath::Sin(PI*Local)+.21*Slow,Hook);
        const double Accent=Shape(Beat,0.,.13,.17,.44)+.59*Shape(Beat,.51,.64,.7,.93);
        const double Bounce=Accent*(.45+.55*Hook)+.16*(1.+Breath);
        const double Shift=(2.85+1.25*Hook)*Sway;
        const double Down=.55+(1.1+Hook)*Bounce+.42*FMath::Abs(Sway);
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
        const double Lean = (Slot==0 ? .65 : 1.) * (Solo ? 1. : .85);
        const double Nod = Shape(BarTime,.13,.32,.39,.71)+.55*Shape(BarTime,2.59,2.78,2.84,3.28);
        Rotate(TEXT("spine_01"),FRotator(-3.3*Sway,3.8*Sway+.19*Turn,1.6*Bounce).Quaternion());
        Rotate(TEXT("spine_03"),FRotator(-1.6*Sway,2.*Sway,1.+1.2*Breath).Quaternion());
        Rotate(TEXT("clavicle_l"),FRotator(1.7*Breath+.7*Accent,0.,0.).Quaternion());
        Rotate(TEXT("clavicle_r"),FRotator(-1.3*Breath-Accent,0.,0.).Quaternion());
        Rotate(TEXT("head"),FRotator(3.1*Sway+Lean*Ease*(Slot%2 ? 2.2 : -1.8),
            -5.*Sway+.81*Turn,Lean*(4.*Nod-1.4*Breath-1.8*Ease)).Quaternion());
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
            // Left and right arms alternate between a relaxed hand, a chest
            // gesture and a reach. Sustain the refrain before settling.
            const double GestureTime = FMath::Fmod(Phrase+(Left ? .0 : 4.)+8.,8.);
            const double Point = Shape(GestureTime,.15,.92,1.48,2.45);
            const double Open = Shape(GestureTime,2.65,3.32,3.64,4.52);
            const double Echo = Shape(GestureTime,5.23,5.77,6.15,7.53);
            const double Strength = (.74+.2*Hook+.22*Ease*(Solo ? 1. : 0.))*Energy[Slot];
            const double Reach = Hook*Shape(GestureTime,.62,1.22,1.61,2.24);
            const double Draw = Strength*(Point+.79*Open+.36*Echo);
            const double Sweep = Open*(Slot%2 ? .73 : 1.)+.24*Echo;
            const FVector Upper(Side*(4.+7.*Sweep+1.3*Sway),1.5+11.*Draw+5.*Reach,-23.+14.*Draw+22.*Reach);
            const FVector Lower(-Side*(3.+10.*Draw-11.*Reach-10.*Sweep),10.+6.*Sweep+2.*Breath,-19.+32.*Draw+9.*Reach);
            Aim(Left ? TEXT("upperarm_l") : TEXT("upperarm_r"),Left ? TEXT("lowerarm_l") : TEXT("lowerarm_r"),Upper);
            Aim(Left ? TEXT("lowerarm_l") : TEXT("lowerarm_r"),Left ? TEXT("hand_l") : TEXT("hand_r"),Lower);
            Rotate(Left ? TEXT("hand_l") : TEXT("hand_r"),
                FRotator(Side*(5.*Sway+8.*Open),Side*(8.*Point-6.*Echo),5.*Breath).Quaternion());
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


