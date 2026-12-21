#pragma once

#include "CoreMinimal.h"
#include "Ship.h"
#include "Shield.h"
#include "Weapon.h"
#include "WeaponDesign.h"
#include "WeaponGroup.h"
#include "Widgets/Text/STextBlock.h"

namespace SSWGunnery
{
    inline FString Mount(const Weapon& Gun)
    {
        const TCHAR* Order = Gun.GetFiringOrders()==WeaponsOrders::POINT_DEFENSE ? TEXT("DEF") :
            Gun.GetFiringOrders()==WeaponsOrders::AUTO ? TEXT("AUTO") : TEXT("MAN");
        const TCHAR* State = Gun.GetOperatingAvailability()<=0. ? TEXT("Damaged") :
            !Gun.Enabled() ? TEXT("Disabled") : !Gun.IsPowerOn() ? TEXT("Offline") :
            Gun.Ammo()==0 ? TEXT("Empty") : Gun.IsDefenseCooling() ? TEXT("Cooling") :
            Gun.Locked() ? TEXT("Locked") : Gun.GetTarget() ? TEXT("Tracking") : TEXT("Standby");
        const auto* Target=Gun.GetTarget();
        const FString Track=Target ? FString::Printf(TEXT("  |  #%d"),Target->GetIdentity()) : FString();
        const FString Store=Gun.Ammo()<0 ? TEXT("Energy") : FString::Printf(TEXT("%d ready"),Gun.Ammo());
        return FString::Printf(TEXT("%02d   %hs   |   %s   |   %s   |   %s%s   |   Heat %d%%   |   %d intercepts"),
            Gun.GetIndex(),Gun.Design()?Gun.Design()->name.data():"Unknown",Order,*Store,State,*Track,
            FMath::RoundToInt(100.f*Gun.GetDefenseHeat()),Gun.GetInterceptCount());
    }

    inline FString Vessel(Ship& Hull)
    {
        TArray<FString> Rows;
        int32 Hits=0,Reserve=0;
        for (ListIter<WeaponGroup> Group=Hull.GetWeapons(); ++Group;) {
            Reserve+=Group->GetPhalanxReserve();
            for (ListIter<Weapon> Gun=Group->GetWeapons(); ++Gun;) {
                Hits+=Gun->GetInterceptCount();
                Rows.Add(Mount(*Gun.value()));
            }
        }
        if (auto* Screen=Hull.GetShield()) Rows.Insert(Screen->FacingReport(),0);
        return FString::Printf(TEXT("%hs     /     %d mounts     /     %d intercepts     /     Phalanx reserve %d\n%s"),
            Hull.GetName(),Rows.Num()-(Hull.GetShield()?1:0),Hits,Reserve,Rows.IsEmpty()?TEXT("No weapons fitted"):*FString::Join(Rows,TEXT("\n")));
    }
}

// Keep only formatted text between samples. Resolve the live hull on each refresh.
class SOrdnanceReport final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SOrdnanceReport) {}
        SLATE_ARGUMENT(TFunction<FString()>, Read)
    SLATE_END_ARGS()
    void Construct(const FArguments& Args)
    {
        Read=Args._Read;
        ChildSlot[SAssignNew(Output,STextBlock).AutoWrapText(true)
            .Font(FCoreStyle::GetDefaultFontStyle("Regular",12))
            .ColorAndOpacity(FLinearColor(.79f,.89f,1.f)).LineHeightPercentage(1.4f)];
    }
    virtual void Tick(const FGeometry& Geometry,double Time,float Delta) override
    {
        SCompoundWidget::Tick(Geometry,Time,Delta);
        if (Time<Next || !Read) return;
        Next=Time+.5;
        const FString Value=Read();
        if (Value!=Last) {Last=Value;Output->SetText(FText::FromString(Last));}
    }
private:
    TFunction<FString()> Read;
    TSharedPtr<STextBlock> Output;
    FString Last;
    double Next=0.;
};
