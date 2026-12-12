#include "GuildCareerProgression.h"

#include "GameStructs.h"

namespace
{
bool IsActiveCareer(const FGuildOrganization& Guild, FName Identity, FName Empire)
{
    return !Identity.IsNone() && Guild.Kind == EGuildKind::Career && !Guild.bDisbanded &&
        Guild.Empire == Empire && Guild.Members.Contains(Identity);
}

FName CareerEmpire(const FS_PlayerGameInfo& Pilot)
{
    return FName(*StaticEnum<EEMPIRE_NAME>()->GetNameStringByValue(Pilot.Empire));
}
}

int32 GuildCareerProgression::RequiredExperience(int32 Rank)
{
    // Earth & Beyond Master Data Tables, Guild Exp, levels 1 through 10.
    const int32 Bounded = FMath::Clamp(Rank, 0, MaxLevel);
    return 1000 * Bounded * Bounded;
}

int32 GuildCareerProgression::Level(int32 Experience)
{
    int32 Rank = 0;
    while (Rank < MaxLevel && Experience >= RequiredExperience(Rank + 1))
        ++Rank;
    return Rank;
}

FName GuildCareerProgression::PilotIdentity(const FGuid& Id)
{
    return Id.IsValid() ? FName(*(TEXT("GuildPilot/") + Id.ToString(EGuidFormats::Digits))) : NAME_None;
}

bool GuildCareerProgression::Award(FS_PlayerGameInfo& Pilot, EGuildCareer Career, int32 Experience)
{
    if (Experience <= 0 || !Pilot.Guilds.LocalPilot.IsValid())
        return false;
    const FName Identity = PilotIdentity(Pilot.Guilds.LocalPilot);
    const FName Empire = CareerEmpire(Pilot);
    for (const auto& Pair : Pilot.Guilds.Organizations)
    {
        const auto& Guild = Pair.Value;
        if (Guild.Career != Career || !IsActiveCareer(Guild, Identity, Empire))
            continue;
        int32& Total = Pilot.Guilds.CareerExperience.FindOrAdd(Guild.Definition);
        const int32 Updated = static_cast<int32>(FMath::Clamp<int64>(int64(FMath::Max(0, Total)) + Experience,
            0, RequiredExperience(MaxLevel)));
        if (Updated == Total)
            return false;
        Total = Updated;
        return true;
    }
    return false;
}

void GuildCareerProgression::AwardMission(FS_PlayerGameInfo& Pilot, EMissionType Mission)
{
    switch (Mission)
    {
    case EMissionType::INTEL: case EMissionType::SCOUT: case EMissionType::RECON:
        Award(Pilot, EGuildCareer::Explorer, 2500);
        break;
    case EMissionType::CARGO: case EMissionType::TRANSPORT:
        Award(Pilot, EGuildCareer::Hauler, 2500);
        break;
    case EMissionType::DEFEND: case EMissionType::ESCORT: case EMissionType::ESCORT_FREIGHT:
    case EMissionType::ESCORT_SHUTTLE: case EMissionType::ESCORT_STRIKE: case EMissionType::BLOCKADE:
        Award(Pilot, EGuildCareer::Security, 2500);
        break;
    case EMissionType::PATROL: case EMissionType::AIR_PATROL: case EMissionType::INTERCEPT:
    case EMissionType::SWEEP: case EMissionType::AIR_INTERCEPT: case EMissionType::AIR_SWEEP:
    case EMissionType::STRIKE: case EMissionType::ASSAULT: case EMissionType::FLEET:
    case EMissionType::BOMBARDMENT: case EMissionType::FLIGHT_OPS: case EMissionType::TRAINING:
        Award(Pilot, EGuildCareer::Pilot, 2500);
        break;
    default:
        break;
    }
}

FGuildCharacterAttributes GuildCareerProgression::Attributes(const FS_PlayerGameInfo& Pilot)
{
    FGuildCharacterAttributes Result;
    if (!Pilot.Guilds.LocalPilot.IsValid())
        return Result;
    const FName Identity = PilotIdentity(Pilot.Guilds.LocalPilot);
    const FName Empire = CareerEmpire(Pilot);
    for (const auto& Pair : Pilot.Guilds.Organizations)
    {
        const auto& Guild = Pair.Value;
        if (!IsActiveCareer(Guild, Identity, Empire))
            continue;
        const int32 Rank = Level(Pilot.Guilds.CareerExperience.FindRef(Guild.Definition));
        switch (Guild.Career)
        {
        case EGuildCareer::Pilot: case EGuildCareer::Security:
            Result.Dexterity = FMath::Max(Result.Dexterity, Rank);
            break;
        case EGuildCareer::Miner: case EGuildCareer::Industrialist: case EGuildCareer::Explorer:
            Result.Intelligence = FMath::Max(Result.Intelligence, Rank);
            break;
        case EGuildCareer::Trader: case EGuildCareer::Hauler:
            Result.Charisma = FMath::Max(Result.Charisma, Rank);
            break;
        }
    }
    return Result;
}
