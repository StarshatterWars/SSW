#pragma once

#include "GameStructs_guilds.h"

struct FS_PlayerGameInfo;
enum class EMissionType : uint8;

struct FGuildCharacterAttributes
{
    int32 Dexterity = 0;
    int32 Intelligence = 0;
    int32 Charisma = 0;
};

namespace GuildCareerProgression
{
    inline constexpr int32 MaxLevel = 10;
    int32 RequiredExperience(int32 Level);
    int32 Level(int32 Experience);
    FName PilotIdentity(const FGuid& Id);
    bool Award(FS_PlayerGameInfo& Pilot, EGuildCareer Career, int32 Experience);
    void AwardMission(FS_PlayerGameInfo& Pilot, EMissionType Mission);
    FGuildCharacterAttributes Attributes(const FS_PlayerGameInfo& Pilot);
}
