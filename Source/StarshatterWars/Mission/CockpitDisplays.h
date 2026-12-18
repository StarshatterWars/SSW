#pragma once
#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
class AFighterActor;
class SFighterHUDDetails;
class UWidgetComponent;
class UStaticMeshComponent;
class UMaterialInterface;
class UTexture2D;
// Local presentation only. Widgets read the same sampled HUD data as the external view.
class FCockpitDisplays
{
public:
    ~FCockpitDisplays();
    void Update(AFighterActor* Fighter, TSharedRef<SFighterHUDDetails> HUD, bool Visible);
    bool IsActive() const;
    bool HasActiveCombiner() const;
    bool HandleGearClick();
    bool HandleControlClick();
    void Clear();
private:
    TWeakObjectPtr<UWidgetComponent> ControlSurface;
    TSharedPtr<class SCockpitMiniControls> ControlWidget;
    TWeakObjectPtr<UStaticMeshComponent> Mesh;
    TOptional<FVector> MountedScale;
    bool bWasAbsoluteScale = false;
    TArray<TWeakObjectPtr<UWidgetComponent>> Panels;
    TStrongObjectPtr<UMaterialInterface> OriginalHUD;
    int32 OriginalHUDSlot = INDEX_NONE;
    TStrongObjectPtr<UMaterialInterface> OriginalCanopy;
    int32 CanopySlot = INDEX_NONE;
    TStrongObjectPtr<UTexture2D> Blank;
};
