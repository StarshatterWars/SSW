#pragma once

#include "GameFramework/GameModeBase.h"
#include "SSWSessionLobbyGameMode.h"
#include "FractalVerseState.h"
#include "FractalVerseSession.h"
#include "RegionalWeather.h"
#include "FractalVerseGameMode.generated.h"

// One time stamp per regional sample. Retain double positions even far from the origin.
// Only presentation rates and unit axes travel as floats. Native prediction uses OwnerMotion.
USTRUCT()
struct FFractalVersePose
{
    GENERATED_BODY()
    UPROPERTY() int64 Id=0;
    UPROPERTY() FVector Position=FVector::ZeroVector;
    UPROPERTY() FVector Velocity=FVector::ZeroVector;
    UPROPERTY() FVector Heading=FVector::ForwardVector;
    UPROPERTY() FVector Up=FVector::UpVector;

    bool NetSerialize(FArchive& Ar, UPackageMap*, bool& Success)
    {
        Ar << Id << Position.X << Position.Y << Position.Z;
        for (FVector* V : {&Velocity,&Heading,&Up})
        {
            FVector3f Compact(*V);
            Ar << Compact.X << Compact.Y << Compact.Z;
            if (Ar.IsLoading()) *V=FVector(Compact);
        }
        Success=!Ar.IsError();
        return true;
    }
};

template<> struct TStructOpsTypeTraits<FFractalVersePose> : TStructOpsTypeTraitsBase2<FFractalVersePose>
{
    enum { WithNetSerializer=true };
};


// The owning pilot sees the authoritative region only. No client-supplied subscription.
USTRUCT()
struct FFractalVerseRegionFrame
{
    GENERATED_BODY()
    UPROPERTY() FString System;
    UPROPERTY() FString Region;
    UPROPERTY() FVector Origin = FVector::ZeroVector;
    UPROPERTY() FRegionalWeather WeatherSample;
    UPROPERTY() double SampleTime=0.;
    UPROPERTY() TArray<FFractalVersePose> Poses;
    UPROPERTY() TArray<FSSWReplicatedShipState> Ships;
    UPROPERTY() TArray<FSSWReplicatedProjectileState> Shots;
};
UCLASS()
class STARSHATTERWARS_API AFractalVerseController : public ASSWSessionLobbyController
{
    GENERATED_BODY()
public:
    AFractalVerseController();
    void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    const FRegionalWeather& RegionalWeather() const { return LocalFrame.WeatherSample; }
    void PublishRegion(FFractalVerseRegionFrame Frame);
    bool HasRegionAccess() const { return CanSendNetworkCommand(); }
    const FString& FlightRegion() const { return LocalFrame.Region; }
    const FString& FlightSystem() const { return LocalFrame.System; }
    void BeginPlay() override;
    void Tick(float DeltaSeconds) override;
    void EndPlay(const EEndPlayReason::Type) override;
    UFUNCTION(Server, Reliable) void ServerAuthenticate(const FString& ProductUserId, const FString& IdToken);
    UFUNCTION(Server, Reliable) void ServerLogout();
    int64 AppliedFlightId() const override;
    UFUNCTION(Server, Reliable) void ServerShipCommand(FName Action);
    UFUNCTION(Client, Unreliable) void ClientShip(const FFractalVerseShipView& View, const FSSWPilotFrame& Motion);

    UFUNCTION(Client, Reliable) void ClientAuthRequired();
    UFUNCTION(Client, Reliable) void ClientPilot(const FFractalVersePilotView& Pilot);
    UFUNCTION(Server, Reliable) void ServerRequestStatus(double SentSeconds);
    UFUNCTION(Client, Reliable) void ClientStatus(const FFractalVerseStatus& Status, double SentSeconds);
    UFUNCTION(Server, Reliable) void ServerTransfer(const FFractalVerseTransfer& Command);
    UFUNCTION(Client, Reliable) void ClientTransferResult(FGuid Request, bool bAccepted, const FString& Reason);
private:
    UPROPERTY(ReplicatedUsing=OnRep_LocalFrame) FFractalVerseRegionFrame LocalFrame;
    UFUNCTION() void OnRep_LocalFrame();
    double LastWeatherTrace=-1.;
    bool bAwaitingGameState = false;
    void RequestStatus();
    bool CanUseNetworkFlight() const override;
    bool ShouldPollFlightInput() const override;
    void TickFlightProbe();
    double ProbeStart=0,ProbeLastInput=0,ProbeLastLog=0;
    bool bProbeMovement=false,bProbeDamage=false,bProbeComplete=false;
#if !UE_BUILD_SHIPPING
    double MouseTestStart = 0;
    FVector MouseStartHeading = FVector::ZeroVector;
    FVector MouseYawHeading = FVector::ZeroVector;
#endif
    bool CanSendNetworkCommand() const override;
    bool UsesVerifiedPilotIdentity() const override { return true; }
    void ServerFlightInput_Implementation(uint64 PackedControls,uint8 Throttle,int64 Sequence,int64 HullId) override;
    void ServerFireSecondary_Implementation() override;
    void ServerTargetCommand_Implementation(FName Action) override;
    void ServerSensorCommand_Implementation(FName Action) override;
    void ServerSelfDestruct_Implementation() override;
    double LastShipCommand=-100;
    TSharedPtr<class SWidget> ConnectionReview;
    FFractalVerseSession Session;
    bool bRefreshRequested = false;
    uint32 AuthenticationEpoch = 0;
    bool bProofSent = false;
    bool bVerificationPending = false;
    int32 AuthenticationAttempts = 0;
    double LastAuthentication = -100;
    FDelegateHandle LoginStatusHandle;
    FTimerHandle StatusTimer;
    double LastShipSnapshot = -100;
    int64 LastSentFlightAck = 0;
    FName ControlledPrincipal;
    double LastRequest = -100;
    double LastTransfer = -100;
};

UCLASS()
class STARSHATTERWARS_API AFractalVerseGameMode : public AGameMode
{
    GENERATED_BODY()
public:
    AFractalVerseGameMode();
    bool SetPause(APlayerController*, FCanUnpause = FCanUnpause()) override { return false; }
    void InitGame(const FString& MapName,const FString& Options,FString& ErrorMessage) override;
    void PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage) override;
};
