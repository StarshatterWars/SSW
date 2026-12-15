#pragma once

#include "CoreMinimal.h"

// One reference for the flight deck wardrobe and both Tactical Reference views.
namespace OrionDeckRoles
{
    enum class EJob : uint8 { Director, Handler, Maintenance, Fuel, Safety, PlaneCaptain, Ordnance };
    struct FRole
    {
        EJob Job;
        const TCHAR* Colour;
        FColor Chip;
        const TCHAR* Duty;
    };

    inline const FRole Roles[] = {
        {EJob::Director, TEXT("Yellow"), FColor(255,209,32), TEXT("Aircraft directors guide fighters to the launch rail and signal arriving pilots in the recovery bay.")},
        {EJob::Handler, TEXT("Blue"), FColor(60,147,255), TEXT("Deck handlers move and secure aircraft and operate the flight elevators.")},
        {EJob::Maintenance, TEXT("Green"), FColor(57,181,104), TEXT("Maintenance crews service aircraft and the launch and recovery equipment.")},
        {EJob::Fuel, TEXT("Purple"), FColor(184,109,242), TEXT("Fuel crews manage aircraft refueling and fuel quality.")},
        {EJob::Safety, TEXT("White"), FColor::White, TEXT("Safety and inspection teams check aircraft before release. Medical personnel also wear white.")},
        {EJob::PlaneCaptain, TEXT("Brown"), FColor(172,110,68), TEXT("The plane captain looks after the assigned aircraft and coordinates its readiness.")},
        {EJob::Ordnance, TEXT("Red"), FColor(240,63,54), TEXT("Ordnance personnel and emergency response teams wear red.")}
    };

    inline const FRole& For(EJob Job)
    {
        const auto& Role = Roles[static_cast<uint8>(Job)];
        check(Role.Job == Job);
        return Role;
    }
}
