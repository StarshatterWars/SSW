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

// Arm directions in performer space. The three channels use overlapping
// timing so the wrist settles after the elbow, including across phrase cuts.
struct FConcertArm
{
    FVector Upper, Lower, Wrist;
};
static FConcertArm SampleArm(double Time,int32 Member,bool Left,double Chorus)
{
    static const FConcertArm PoseKeys[] = {
        {{4,1,-24},{-2,7,-21},{-3,3,3}},       // loose
        {{6,3,-23},{-13,11,-9},{6,-8,8}},      // belt
        {{4,11,-19},{-13,10,12},{12,-12,3}},   // palm to heart
        {{6,17,-14},{-3,21,1},{-9,5,-10}},     // offer
        {{13,11,-15},{8,16,-5},{-7,12,9}},     // fan out
        {{9,10,-18},{-7,12,16},{10,-7,14}},    // shoulder
        {{8,18,1},{-2,13,18},{-6,6,13}},       // rise
        {{6,13,17},{-6,5,21},{15,-3,-10}},     // high
        {{8,-3,-23},{-9,6,-16},{3,-12,-8}},    // behind hip
        {{4,14,-18},{-15,14,2},{-7,9,1}},      // cross
    };
    static constexpr uint8 Paths[][16] = {
        {0,1,2,2,3,4,0,8,0,0,1,9,3,2,1,0},
        {1,1,0,0,4,3,2,1,0,8,0,5,2,9,1,1},
        {8,0,4,3,9,1,1,0,0,2,5,3,4,0,0,8},
        {0,0,1,2,1,0,8,8,0,3,4,4,3,9,1,0},
        {1,2,6,7,6,3,4,0,1,9,3,4,3,5,2,1},
        {8,0,3,4,4,3,1,0,8,1,2,6,7,6,5,1}
    };
    const double Clock=Time+(Left ? -.10 : .09)*FMath::Sin(.94*Time+Member)+.071*FMath::Sin(Time*1.53+Member)+.044*FMath::Sin(Time*2.87+Member*.7);
    const auto Curve=[&](FVector FConcertArm::*Channel,double Lag)
    {
        const double U=(Clock-Lag)*2.+64.;
        const int32 K=FMath::FloorToInt(U);
        const double T=U-K;
        const auto Sample=[&](int32 I)
        {
            const int32 Verse=(Member+(Left?0:2)+(I/16)%3)%4;
            const int32 Hook=4+((Left?0:1)+(Member/2)+(I/16))%2;
            return FMath::Lerp(PoseKeys[Paths[Verse][I%16]].*Channel,
                PoseKeys[Paths[Hook][I%16]].*Channel,Chorus);
        };
        const FVector A=Sample(K-1), B=Sample(K), C=Sample(K+1), D=Sample(K+2);
        // A uniform cubic B-spline carries velocity and acceleration through each key.
        const double R=1.-T;
        return (A*(R*R*R)+B*(4.-6.*T*T+3.*T*T*T)+C*(4.-6.*R*R+3.*R*R*R)+D*(T*T*T))/6.;
    };
    return {Curve(&FConcertArm::Upper,0.),Curve(&FConcertArm::Lower,.085),Curve(&FConcertArm::Wrist,.16)};
}

// Use directions, not donor bone lengths. Sample on the song clock so seeking and
// re-entering the club give the same pose without ticking four extra source meshes.
#include "AfterglowGestures.inl"

template <int32 Count>
void BlendVocalTake(const int8 (&Samples)[Count][6], double Seconds, double Weight,
    FVector& Upper, FVector& Lower)
{
    const double Frame = FMath::Clamp(Seconds*12., 0., double(Count-1));
    const int32 A = FMath::Min(int32(Frame), Count-2);
    const auto Read = [&](int32 Offset)
    {
        const auto Axis = [&](int32 I)
        {
            const int8* V = Samples[I] + Offset;
            return FVector(V[0], V[1], V[2]).GetSafeNormal();
        };
        return FMath::Lerp(Axis(A), Axis(A+1), Frame-A).GetSafeNormal();
    };
    const auto Blend = [Weight](FVector& Current, const FVector& Target)
    {
        const FQuat Change = FQuat::FindBetweenNormals(Current.GetSafeNormal(), Target);
        Current = FQuat::Slerp(FQuat::Identity, Change, Weight).RotateVector(Current);
    };
    Blend(Upper, Read(0));
    Blend(Lower, Read(3));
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
        const double Roll=FMath::Sin(Local*PI+.23*Slot);
        const double Weight=FMath::Lerp(.68*Sway+.32*FMath::Sin(Local*1.67+Slot),Roll,Hook);
        const double Shift=(3.6+2.5*Hook)*Weight;
        const double Down=.7+(1.4+1.5*Hook)*Bounce+.8*(1.-Weight*Weight);
        const auto Pelvis=Index(TEXT("pelvis"));
        if (Pelvis.IsValid())
            Pose[Pelvis].AddToTranslation(ParentRotation(Pelvis).UnrotateVector(FVector(Shift,0,-Down)));
        Rotate(TEXT("pelvis"),FRotator(1.1*Weight,-3.4*FMath::Sin(PI*(Local-.115)+Slot*.23),.7*Roll).Quaternion());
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
            const double FreeFoot=FMath::SmoothStep(.04,.93,-Side*Weight);
            const double Toe=(.4+.6*Hook)*FreeFoot*(1.-FMath::SmoothStep(3.,28.,Speed));
            const FVector Offset = Position-FootTarget+FVector(-Side*6.5*Toe,4.*Toe,0.);
            const double Lift = Cycle>1. ? FMath::Sin(PI*(Cycle-1.))*FMath::Min(5.,Speed*.12) : 0.;
            const double Bend = Down+Lift+Toe*2.4;
            const double Knee = FMath::Sqrt(FMath::Max(0.,46.*Bend-.25*Offset.SizeSquared()));
            Aim(Thigh,Calf,FVector(Side*1.8+(Offset.X-Shift)*.47,Knee-1.3+Offset.Y*.47,-44.+Bend*.47));
            Aim(Calf,Foot,FVector(Side*1.1+(Offset.X-Shift)*.53,-Knee-1.3+Offset.Y*.53,-49.4+Bend*.53));
            if (FootBone.IsValid()) Rotate(Foot,Previous*ParentRotation(FootBone).Inverse());
        }
        const double Lean = (Slot==0 ? .65 : 1.) * (.85 + (Solo ? .15*Ease : 0.));
        const double Shoulder=FMath::Sin(PI*(Local-.115)+Slot*.23);
        const double Counter=FMath::Sin(PI*(Local-.24)+Slot*.23);
        const double Reach=FMath::Sin(Local*1.51+Slot*1.83+.45*Roll);
        const double Drift=FMath::Sin(Local*2.12+Slot*1.25-.35*Shoulder);
        const double Look=FMath::Sin(Local*1.12+2.*Slot)+.45*FMath::Sin(Local*2.17+Slot);

        Rotate(TEXT("spine_02"),FRotator(-2.4*Shoulder,4.*Shoulder+2.6*Reach,1.7*Breath+1.4*Drift).Quaternion());
        const double Nod = Shape(BarTime,.13,.32,.39,.71)+.55*Shape(BarTime,2.59,2.78,2.84,3.28);
        Rotate(TEXT("spine_01"),FRotator(-3.3*Sway,3.8*Sway+.19*Turn,1.6*Bounce).Quaternion());
        Rotate(TEXT("spine_03"),FRotator(-1.7*Counter,2.*Counter,1.+1.2*Breath-.8*Drift).Quaternion());
        Rotate(TEXT("clavicle_l"),FRotator(2.*Breath+2.8*Counter+1.1*Accent,3.*Reach,0.).Quaternion());
        Rotate(TEXT("clavicle_r"),FRotator(-1.6*Breath+2.4*Counter-Accent,2.7*Reach,0.).Quaternion());
        Rotate(TEXT("neck_01"),FRotator(1.8*Drift,-2.2*Reach,1.2*Counter).Quaternion());
        Rotate(TEXT("head"),FRotator(3.1*Sway+Lean*Ease*(Slot%2 ? 2.2 : -1.8),
            -3.*Sway+.81*Turn+3.7*Look,Lean*(4.*Nod-1.4*Breath-1.8*Ease)).Quaternion());
        for (int Side : {-1,1})
        {
            const bool Left = Side>0;
            if (Singer==0 && !Left)
            {
                // Lola keeps the radio mic in her right hand and raises it on her lines.
                double Raise = 0.;
                for (double Start : LolaLines)
                    Raise = FMath::Max(Raise,FMath::SmoothStep(Start-.8,Start,double(T))*(1.-FMath::SmoothStep(Start+3.65,Start+4.4,double(T))));
                Aim(TEXT("upperarm_r"),TEXT("lowerarm_r"),FVector(-3.+Raise+1.5*Shoulder,9.+7.*Raise+Breath,-23.+4.*Raise));
                Aim(TEXT("lowerarm_r"),TEXT("hand_r"),FVector(8.8-1.2*Shoulder,15.-9.*Raise+1.1*Look,6.+14.*Raise+Breath));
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
            const auto Arm=SampleArm(Local,Slot,Left,Hook);
            const double Lead=Solo ? Ease : 0.;
            // Let one arm fall naturally while the other phrases the line.
            const double Focus=FMath::Sin(.94*Local+1.65*Slot+.32*Reach);
            const double Release=(Singer==0 ? .32 : .83)*FMath::SmoothStep(-.32,.65,Side*Focus)*(1.-.4*Hook);
            const double EnergyScale=(.76+.16*Energy[Slot]+.08*Lead)*(1.-.71*Release);
            FVector Upper=FMath::Lerp(FVector(4.,1.,-24.),Arm.Upper,EnergyScale);
            FVector Lower=FMath::Lerp(Arm.Lower,FVector(-3.,6.+3.*Counter,-22.),Release);
            Upper.Y+=2.6*Side*Counter-1.6*Reach;
            Lower.Z+=1.6*Drift-1.2*Side*Shoulder;
            Lower.X+=2.4*Reach;
            Upper.X=Side*(Upper.X+.9*Shoulder);
            Upper.Y+=1.1*Breath+.8*Lead;
            Lower.X=Side*(Lower.X+.75*Weight);
            Lower.Y+=1.5*FMath::Sin(Local*2.31+Side);
            // All three takes were recorded with the mic on the right. Keep the
            // mic solve, feet, facial cues and ensemble choreography independent.
            if (Solo && Left && Ease > 0.)
            {
                const double Amount = Ease * (.76 - .19*Hook);
                switch ((Line + 2*Slot) % 4)
                {
                    case 0: BlendVocalTake(Vocal1, BarTime, Amount, Upper, Lower); break;
                    case 1: BlendVocalTake(Vocal1, BarTime + 3.83, Amount, Upper, Lower); break;
                    case 2: BlendVocalTake(Vocal3, BarTime + .4, Amount, Upper, Lower); break;
                    default:
                        BlendVocalTake(Vocal4, BarTime - 1.25,
                            Amount*Shape(BarTime,1.24,1.62,2.09,2.46), Upper, Lower);
                        break;
                }
            }
            Aim(Left ? TEXT("upperarm_l") : TEXT("upperarm_r"),Left ? TEXT("lowerarm_l") : TEXT("lowerarm_r"),Upper);
            Aim(Left ? TEXT("lowerarm_l") : TEXT("lowerarm_r"),Left ? TEXT("hand_l") : TEXT("hand_r"),Lower);
            Rotate(Left ? TEXT("hand_l") : TEXT("hand_r"),
                FRotator(Side*(Arm.Wrist.X+5.*Counter),Side*(Arm.Wrist.Y+4.*Drift),Arm.Wrist.Z+4.*Breath).Quaternion());

            // Curl toward the palm in hand space. The little finger closes first.
            static const FName Fingers[2][4][2]={
                {{TEXT("index_01_r"),TEXT("index_02_r")},{TEXT("middle_01_r"),TEXT("middle_02_r")},
                 {TEXT("ring_01_r"),TEXT("ring_02_r")},{TEXT("pinky_01_r"),TEXT("pinky_02_r")}},
                {{TEXT("index_01_l"),TEXT("index_02_l")},{TEXT("middle_01_l"),TEXT("middle_02_l")},
                 {TEXT("ring_01_l"),TEXT("ring_02_l")},{TEXT("pinky_01_l"),TEXT("pinky_02_l")}}
            };
            const auto HandIndex=Index(Left ? TEXT("hand_l") : TEXT("hand_r"));
            if (!HandIndex.IsValid()) continue;
            FQuat Rest=FQuat::Identity;
            for (auto J=HandIndex; J.IsValid(); J=Pose.GetParentBoneIndex(J))
                Rest=Bones.GetRefPoseTransform(J).GetRotation()*Rest;
            const FVector Axis=(ParentRotation(HandIndex)*Pose[HandIndex].GetRotation()*Rest.Inverse()).RotateVector(FVector::RightVector);
            for (int32 Digit=0;Digit<4;++Digit)
            {
                const double Curl=.085+.049*Digit+.16*Release+.055*FMath::Sin(3.2*Local+.22*Digit+Side);
                Rotate(Fingers[Left][Digit][0],FQuat(Axis,Side*Curl));
                Rotate(Fingers[Left][Digit][1],FQuat(Axis,Side*Curl*1.45));
            }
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


