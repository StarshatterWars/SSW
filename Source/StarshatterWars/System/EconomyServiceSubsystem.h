#pragma once
#include "Subsystems/GameInstanceSubsystem.h"
#include "EconomyServiceEndpoint.h"
#include "Interfaces/IHttpRequest.h"
#include "Containers/Ticker.h"
#include "SharedPrediction.h"
#include "EconomyServiceSubsystem.generated.h"
class FJsonObject;
struct FNativeMarketCommand;
struct FNativeOwnedCommand;
struct FNpcTradeReceipt;
struct FIndustryJob;
struct FEconomyServiceStatus
{
    bool bConnected=false,bCheckpointReady=false,bNpcAuthorityActive=false;
    FString WorldId,Error;
    int64 Revision=0;
    double EconomySeconds=0,UptimeSeconds=0,PingMs=-1;
    int32 Inventories=0,Jobs=0,Freight=0,ProcessId=0;
    FDateTime LastUpdateUtc;
};
UCLASS()
class STARSHATTERWARS_API UEconomyServiceSubsystem:public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    bool ShouldCreateSubsystem(UObject* Outer)const override;
    void Initialize(FSubsystemCollectionBase&)override;
    void Deinitialize()override;
    const FEconomyServiceEndpoint& Endpoint()const{return Address;}
    const FEconomyServiceStatus& Status()const{return Cached;}
    FDateTime ProjectionReceivedUtc()const{return LastProjectionUtc;}
    bool HasCachedProjection() const;
    bool RequiresExternal()const{return bExternalRequired;}
    double PreciseWorldUtc() const { return ServerClock.Read(FPlatformTime::Seconds()); }
    int64 WorldUtc() const { return int64(PreciseWorldUtc()); }
    bool ReadCrewDuty(const FString& Carrier, int32 Post, FString& Activity, float& Dwell) const;
    bool SupportsFreightLookup() const;
    bool IsReady()const{return Cached.bConnected&&Cached.bCheckpointReady&&Cached.bNpcAuthorityActive&&bProjectionReady;}
    FString Summary()const;
    using FReply=TFunction<void(bool,TSharedPtr<FJsonObject>,const FString&)>;
    bool Command(TSharedRef<FJsonObject>,FReply,FString& Reason);
    FString NativeJourneyId(FGuid Id) const { return JourneyIds.FindRef(Id); }
    bool PublishRepairDemand(FGuid Fleet, int32 Faction, const TMap<FName,TMap<FName,double>>& Targets,
        const TMap<FName,TMap<FName,double>>& SupplyTargets);
    void RecoverFleetRepairDebits();
    bool Trade(const FNativeMarketCommand&,TFunction<bool(FText&)>&&,TFunction<void(bool,const FText&,FGuid)>&&,FText&);
    bool TradeHull(const FNativeOwnedCommand&,TFunction<bool(FText&)>&&,TFunction<void(bool,const FText&,FGuid)>&&,FText&);
    bool InstallIndustry(FIndustryJob,FName System,double Capacity,TFunction<void(bool,const FText&,FGuid)>&&,FText&);
    bool CancelIndustry(FGuid,TFunction<void(bool,const FText&,FGuid)>&&,FText&);
    FSimpleMulticastDelegate OnStatusChanged;
private:
    FEconomyServiceEndpoint Address;
    FEconomyServiceStatus Cached;
    bool bStopping=false,bPolling=false,bExternalRequired=false,bTradePending=false,bSyncPending=false,bProjectionReady=false;
    int64 ProjectedRevision=-1;
    double NextHeartbeatAt=0, NextProjectionAt=0;
    int32 HeartbeatFailures=0, ProjectionFailures=0;
    FDateTime LastProjectionUtc;
    int32 PendingTradeCursor=0, PendingIndustryCursor=0;
    bool bIndustryPending=false;
    FString ProjectionProfile,SiteSignature;
    ssw::prediction::Clock ServerClock;
    TSharedPtr<FJsonObject> ProjectionDocument;
    TMap<FGuid,FString> JourneyIds;
    TSet<FName> ProjectedOffline;
    TSharedPtr<FJsonObject> PendingRepairDemand;
    TMap<FString,FString> PublishedRepairDemand;
    FString PendingRepairScope,PendingRepairSignature,PendingRepairWorld;
    bool bRepairDemandPending=false;
    bool bRepairDebitPending=false;
    int32 RepairDebitCursor=0;
    void SynchronizeNpc();
    void ObserveTraffic();
    FTSTicker::FDelegateHandle PollHandle;
    TArray<FHttpRequestPtr> Requests;
    void Poll();
    void RetryHeartbeat(const FString&);
    void RetryProjection(const FString&);
    void Disconnected(const FString&);
    void RecoverPendingTrades();
    void RecoverIndustry();
    void SettleTrade(FNpcTradeReceipt,const FString& Profile,TFunction<void(bool,const FText&,FGuid)>&&);
    void ApplyTradeReply(const FNpcTradeReceipt&,const FString& Profile,bool,TSharedPtr<FJsonObject>,const FString&,TFunction<void(bool,const FText&,FGuid)>&&);
};
