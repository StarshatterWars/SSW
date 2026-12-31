#include "PilotFlightReplay.h"
#include "NativeFlightAdapter.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "Drive.h"

namespace
{
FVector PilotAxes(const FVector& V) { return FVector(V.Z,V.X,V.Y); }
}

void FSSWPilotFrame::Capture(Ship& Vessel,const FVector& Visual,const FString& Sector,double Time,int64 Processed)
{
    const auto* Design=Vessel.Design();
    if (!Design || !Vessel.CanUseManualFlight() || Vessel.InTransition() || Vessel.IsAutoTrackEngaged() ||
        Vessel.IsDead() || Vessel.IsDying() || Vessel.GetMass()<=0.)
    { ShipId=0; return; }
    const auto S=FNativeFlightAdapter::Capture(Vessel);
    ShipId=Vessel.GetObjID(); Ack=Processed; Stamp=Time; Region=Sector;
    Origin=Visual; Position=S.cam.Pos(); Velocity=S.velocity; Cruise=S.arcade_velocity;
    Forward=S.cam.vpn(); Up=S.cam.vup();
    Spin=FVector(S.dp,S.dy,S.dr); Damping=FVector(S.dp_drg,S.dy_drg,S.dr_drg);
    Vessel.GetAngularRates(Rates.Z,Rates.X,Rates.Y);
    Thrusters=FVector(Design->trans_x,Design->trans_y,Design->trans_z);
    Air=Vessel.IsAirborne();
    Rotation=FVector(S.dp_acc*(Air?-1.:1.),S.dy_acc,S.dr_acc);
    for(int32 I=0;I<3;++I) Rotation[I]=Rates[I]!=0.?FMath::Clamp(Rotation[I]/Rates[I],-1.,1.):0.;
    Model=Ship::GetFlightModel()>=2?2:(Air && !Ship::GetFlightModel() && !Vessel.IsStarship()?1:0);
    Mass=S.mass; Drag=S.drag; Gravity=S.g_accel; Density=S.Do; Lift=S.CL; Resistance=S.CD; Stall=S.stall;
    DampLCA=S.bAirborneLCADamping;
    Power=Boost=Spool=BoostSpool=0;
    if (auto* Engine=Vessel.GetMainDrive(); Engine && Engine->IsPowerOn())
    {
        Spool=Engine->GetThrottle(); BoostSpool=Engine->GetAugmenterThrottle();
        const double Rated=Spool*Engine->MaxThrust()+BoostSpool*Engine->MaxAugmenter();
        const double Factor=Rated>0.?FMath::Clamp(S.thrust/Rated,0.,100.):1.;
        Power=Engine->MaxThrust()*Factor; Boost=Engine->MaxAugmenter()*Factor;
    }
}

void FSSWPilotReplay::Advance(const FSSWPilotFrame& F,ssw::prediction::Move Command,double Seconds)
{
    const auto Axis=[&](int I){return Command.Id?FMath::Clamp((int32((Command.Axes>>(10*I))&1023)-511)/511.,-1.,1.):0.;};
    const double Request=Command.Id?Command.Throttle/255.:F.Spool;
    const double Target=Command.Id && F.Model==2?Request*Request:Request;
    const bool Augment=Command.Id?(Command.Axes&(1ull<<60))!=0:F.BoostSpool>0;
    for(double Left=Seconds;Left>1.e-8;)
    {
        const double Dt=FMath::Min(Left,1./60.);
        Left-=Dt;
        for(int I=0;I<3;++I)
        {
            const double Value=Command.Id?Axis(I):F.Rotation[I];
            const double Limit=Dt*(Value*Demand[I]>=0. && FMath::Abs(Value)>FMath::Abs(Demand[I])?6.:18.);
            Demand[I]+=FMath::Clamp(Value-Demand[I],-Limit,Limit);
        }
        Body.dp_acc=Demand.X*F.Rates.X*(F.Air?-1.:1.);
        Body.dy_acc=Demand.Y*F.Rates.Y; Body.dr_acc=Demand.Z*F.Rates.Z;
        Body.trans_x=Axis(3)*F.Thrusters.X;
        Body.trans_y=Axis(4)*F.Thrusters.Y;
        Body.trans_z=Axis(5)*F.Thrusters.Z;
        Spool+=FMath::Clamp(Target-Spool,-1.2*Dt,1.2*Dt);
        Boost+=FMath::Clamp((Augment && Spool>=.5?1.:0.)-Boost,-1.2*Dt,1.2*Dt);
        Body.thrust=Spool*F.Power+Boost*F.Boost;
        Body.AngularFrame(Dt,FVector::ZeroVector);
        if(F.Model==2) Body.ArcadeStep(Dt);
        else if(F.Model==1) Body.AtmosphericStep(Dt);
        else Body.InertialStep(Dt);
    }
}

bool FSSWPilotReplay::Present(const FSSWPilotFrame& F,double Now,double Latency,FVector& Point,FQuat& Facing)
{
    if (!F.ShipId || !FMath::IsFinite(F.Stamp) || !FMath::IsFinite(Now) ||
        !FMath::IsFinite(Latency) || F.Stamp<0. || F.Mass<=0.) return false;
    if (Hull!=F.ShipId || Region!=F.Region)
    {
        *this=FSSWPilotReplay{};
        Hull=F.ShipId; Region=F.Region;
    }
    // Reject stale frames before advancing the previous orientation or touching the pose.
    if (Now<Last || F.Ack<History.Ack || F.Stamp<History.Sample) return false;
    const bool Fresh=F.Stamp>History.Sample;
    const double Dt=Last<0.?0.:Now-Last;
    const bool Smooth=Last>=0. && Dt<.25 && Now-Arrival<.5;
    if (Fresh)
    {
        if (Smooth)
        {
            // Continue from the last presented pose with the same thrust, drag
            // and turn integration used between arrivals. Linear extrapolation
            // here created a correction even on a perfectly predicted turn.
            const FVector PreviousPosition=Body.cam.Pos();
            const FQuat Previous=FRotationMatrix::MakeFromXZ(PilotAxes(Body.cam.vpn()),PilotAxes(Body.cam.vup())).ToQuat();
            Advance(F,Preview.Id && Preview.Time==Now?Preview:History.Latest(),Dt);
            Point=LastPoint+PilotAxes(Body.cam.Pos()-PreviousPosition);
            const FQuat Continued=FRotationMatrix::MakeFromXZ(PilotAxes(Body.cam.vpn()),PilotAxes(Body.cam.vup())).ToQuat();
            Facing=LastFacing*Previous.Inverse()*Continued;
        }
        Body=FNativeFlightState{};
        Body.cam.SetOrientation(FVector::CrossProduct(F.Up,F.Forward).GetSafeNormal(),F.Up,F.Forward);
        Body.cam.MoveTo(F.Position);
        Body.velocity=F.Velocity; Body.arcade_velocity=F.Cruise;
        Body.dp=F.Spin.X; Body.dy=F.Spin.Y; Body.dr=F.Spin.Z;
        Body.dp_drg=F.Damping.X; Body.dy_drg=F.Damping.Y; Body.dr_drg=F.Damping.Z;
        Body.mass=F.Mass; Body.drag=F.Drag; Body.g_accel=F.Gravity; Body.Do=F.Density;
        Body.CL=F.Lift; Body.CD=F.Resistance; Body.stall=F.Stall; Body.bAirborneLCADamping=F.DampLCA;
        Demand=F.Rotation; Spool=F.Spool; Boost=F.BoostSpool;
        if (!History.Replay(F.Ack,F.Stamp,Now,Latency,[&](auto Move,double Duration){Advance(F,Move,Duration);})) return false;
        Arrival=Now;
    }
    else if (Now-Arrival>.4) return false;
    else Advance(F,Preview.Id && Preview.Time==Now?Preview:History.Latest(),Dt);
    Last=Now;
    const FVector Predicted=F.Origin+PilotAxes(Body.cam.Pos()-F.Position);
    const FQuat Aim=FRotationMatrix::MakeFromXZ(PilotAxes(Body.cam.vpn()),PilotAxes(Body.cam.vup())).ToQuat();
    if (Predicted.ContainsNaN() || Aim.ContainsNaN()) { *this=FSSWPilotReplay{}; return false; }
    if(Fresh)
    {
        // Continue the previous visual pose across corrections, except on a teleport.
        const bool Blend=Smooth && FVector::DistSquared(Point,Predicted)<1000.*1000.;
        Offset=Blend?Point-Predicted:FVector::ZeroVector;
        Correction=Blend?Facing*Aim.Inverse():FQuat::Identity;
    }
    const double Weight=FMath::Exp(-18.*Dt);
    Offset*=Weight;
    Correction=FQuat::Slerp(FQuat::Identity,Correction,Weight);
    Point=Predicted+Offset;
    Facing=Correction*Aim;
    LastPoint=Point; LastFacing=Facing;
    return true;
}
