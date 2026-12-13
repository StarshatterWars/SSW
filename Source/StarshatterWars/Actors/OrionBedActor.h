#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionBedActor.generated.h"

class UAnimSequence;
class APawn;
class APlayerController;
class UCanvas;
class UCanvasRenderTarget2D;
class USpotLightComponent;
class UStaticMesh;
class UStaticMeshComponent;
class UMaterialInstanceDynamic;
class AOrionReadyRoomTerminal;

UCLASS(Abstract, Blueprintable)
class STARSHATTERWARS_API AOrionPoseAnchorActor : public AActor
{
    GENERATED_BODY()

public:
    AOrionPoseAnchorActor();

    UFUNCTION(BlueprintPure, Category = "Orion|Pose")
    static FName GetFurniturePose(const UStaticMesh* Mesh);

    UFUNCTION(BlueprintPure, Category = "Orion|Pose")
    static FTransform GetFurniturePoseAnchor(const UStaticMesh* Mesh, const FTransform& Transform, float FloorZ);

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion|Pose")
    FName PoseAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion|Pose")
    TObjectPtr<UAnimSequence> PoseAnimation;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion|Pose")
    float InteractionDistance = 175.f;
};

UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionBedActor : public AOrionPoseAnchorActor
{
    GENERATED_BODY()

public:
    AOrionBedActor();
    static FTransform FitBedding(const UStaticMesh& Mesh, const FTransform& Transform,
        TConstArrayView<FVector> MattressCenters, bool bMovePillowToOppositeEnd = true);
    void ConfigureDisplays(UStaticMeshComponent& Frame);
    bool TryPressTemperatureButton(const APawn& Pawn, const APlayerController& Player, bool bExecute = true);

    UFUNCTION(BlueprintCallable, Category = "Orion|Bed")
    void SetTemperatureSetpoint(int32 Celsius);

    UFUNCTION(BlueprintCallable, Category = "Orion|Bed")
    void SetReadingLight(bool bEnabled);

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion|Bed", meta = (ClampMin = "16", ClampMax = "30"))
    int32 TemperatureSetpoint = 22;

private:
    UFUNCTION()
    void DrawTemperature(UCanvas* Canvas, int32 Width, int32 Height);

    UFUNCTION()
    void DrawOverhead(UCanvas* Canvas, int32 Width, int32 Height);

    UFUNCTION()
    void DrawClock(UCanvas* Canvas, int32 Width, int32 Height);

    void UpdateClock(uint64 UniverseSeconds);
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

    UPROPERTY(Transient)
    TObjectPtr<UCanvasRenderTarget2D> TemperatureDisplay;

    UPROPERTY(Transient)
    TObjectPtr<UCanvasRenderTarget2D> OverheadDisplay;

    UPROPERTY(Transient)
    TObjectPtr<USpotLightComponent> ReadingLight;

    UPROPERTY(Transient)
    TObjectPtr<UCanvasRenderTarget2D> ClockDisplay;

    TWeakObjectPtr<UStaticMeshComponent> BedFrame;
    bool bDayWatch = true;
};

UCLASS(Blueprintable)
class STARSHATTERWARS_API AChairActor : public AOrionPoseAnchorActor
{
    GENERATED_BODY()

public:
    AChairActor();

    UPROPERTY(EditInstanceOnly, Category = "Orion|Pose")
    TObjectPtr<AOrionReadyRoomTerminal> LinkedTerminal;
};

UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionUpholsteredSeat : public AChairActor
{
    GENERATED_BODY()

public:
    AOrionUpholsteredSeat();
    virtual void OnConstruction(const FTransform& Transform) override;

    UFUNCTION(BlueprintSetter, Category="Orion|Upholstery")
    void SetUpholsteryColor(FLinearColor Color);

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Orion|Upholstery")
    TObjectPtr<UStaticMeshComponent> SeatMesh;

    UPROPERTY(EditAnywhere, BlueprintSetter=SetUpholsteryColor, Category="Orion|Upholstery")
    FLinearColor UpholsteryColor = FLinearColor(0.061f, 0.122f, 0.148f);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Orion|Upholstery")
    FName UpholsterySlot = TEXT("Upholstery");

protected:
    virtual void BeginPlay() override;

private:
    void ApplyUpholsteryColor();
};

// Existing Blueprint and map references keep their original class.
UCLASS()
class STARSHATTERWARS_API AOrionSeatActor : public AChairActor
{
    GENERATED_BODY()
};
