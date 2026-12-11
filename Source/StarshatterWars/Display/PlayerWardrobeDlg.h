#pragma once

#include "BaseScreen.h"
#include "PlayerWardrobeDlg.generated.h"

UCLASS()
class STARSHATTERWARS_API UPlayerWardrobeDlg : public UBaseScreen
{
    GENERATED_BODY()

public:
    static TSharedRef<SWidget> BuildCatalog(const TFunction<bool(bool)>& ChangeOutfit = {},
        const TFunction<bool(bool)>& ChangeBoots = {}, const TFunction<bool(bool)>& ChangeHelmet = {},
        const TSet<FName>& OwnedClothing = {}, const TFunction<bool(FName)>& ChangeArmor = {},
        const TFunction<bool()>& WearingBoots = {}, const TFunction<bool()>& WearingHelmet = {}, const TFunction<bool()>& CanRemoveBoots = {}, const TFunction<bool(bool)>& ChangeBaseLayer = {});
    TFunction<bool(bool)> ChangeOutfit;
    TFunction<bool(bool)> ChangeBaseLayer;
    TFunction<bool(bool)> ChangeBoots;
    TFunction<bool(bool)> ChangeHelmet;
    TFunction<bool()> WearingBoots;
    TFunction<bool()> CanRemoveBoots;
    TFunction<bool()> WearingHelmet;
    TSet<FName> OwnedClothing;
    TFunction<bool(FName)> ChangeArmor;

protected:
    virtual TSharedRef<SWidget> RebuildWidget() override;
};
