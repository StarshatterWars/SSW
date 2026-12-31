#pragma once
#include "CoreMinimal.h"
#include "NativeFlightPhysics.h"
#include "PilotInputHistory.h"
#include "PilotFlightReplay.generated.h"

class Ship;

// Owner-only. The processed sequence and the motion it describes travel together.
USTRUCT()
struct FSSWPilotFrame
{
    GENERATED_BODY()
    UPROPERTY() int64 ShipId=0;
    UPROPERTY() int64 Ack=0;
    UPROPERTY() double Stamp=-1.;
    UPROPERTY() FString Region;
    UPROPERTY() FVector Origin=FVector::ZeroVector;
    UPROPERTY() FVector Position=FVector::ZeroVector;
    UPROPERTY() FVector Velocity=FVector::ZeroVector;
    UPROPERTY() FVector Cruise=FVector::ZeroVector;
    UPROPERTY() FVector Up=FVector::UpVector;
    UPROPERTY() FVector Forward=FVector::ForwardVector;
    UPROPERTY() FVector Spin=FVector::ZeroVector;
    UPROPERTY() FVector Damping=FVector::ZeroVector;
    UPROPERTY() FVector Rates=FVector::ZeroVector;
    UPROPERTY() FVector Thrusters=FVector::ZeroVector;
    UPROPERTY() FVector Rotation=FVector::ZeroVector;
    UPROPERTY() float Drag=0;
    UPROPERTY() float Mass=1;
    UPROPERTY() float Power=0;
    UPROPERTY() float Boost=0;
    UPROPERTY() float Spool=0;
    UPROPERTY() float BoostSpool=0;
    UPROPERTY() float Gravity=0;
    UPROPERTY() float Density=0;
    UPROPERTY() float Lift=0;
    UPROPERTY() float Resistance=0;
    UPROPERTY() float Stall=0;
    UPROPERTY() uint8 Model=0;
    UPROPERTY() bool Air=false;
    UPROPERTY() bool DampLCA=false;
    void Capture(Ship& Vessel,const FVector& Visual,const FString& Sector,double Time,int64 Processed);
};

struct FSSWPilotReplay
{
    ssw::prediction::InputHistory History;
    ssw::prediction::Move Preview;
    FNativeFlightState Body;
    FVector Demand=FVector::ZeroVector, Offset=FVector::ZeroVector;
    FVector LastPoint=FVector::ZeroVector;
    FQuat LastFacing=FQuat::Identity, Correction=FQuat::Identity;
    double Spool=0., Boost=0., Last=-1., Arrival=-1.;
    int64 Hull=0;
    FString Region;
    bool Present(const FSSWPilotFrame& Frame,double Now,double Latency,FVector& Point,FQuat& Facing);
    void Advance(const FSSWPilotFrame& Frame,ssw::prediction::Move Command,double Seconds);
};
