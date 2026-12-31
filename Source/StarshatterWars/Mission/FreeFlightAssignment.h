#pragma once
#include "TrainingLessons.h"
#include "AgentAI.h"
#include "AwardInfoRegistry.h"
#include "GameStructs.h"
namespace FreeFlightAssignment
{
    inline constexpr int32 Id = 900010;
    inline bool Unlocked(int32 Rank, bool bTrainingCampaign = false, bool bTrainingComplete = false)
    { return Rank >= FMath::Max(1, UAwardInfoRegistry::RankFromName(TEXT("Ensign"))) && (!bTrainingCampaign || bTrainingComplete); } // Ensign
    inline bool Unlocked(int32 Rank, const FS_PlayerGameInfo& PilotState)
    {
        bool Complete = true;
        for (int32 Lesson : TrainingLessons::Basic)
            Complete &= PilotState.HasCompletedMission(1, Lesson);
        return Unlocked(Rank, PilotState.Campaign == 1, Complete);
    }
    inline bool IsStarted(const AgentAI& Journal, FName Pilot)
    {
        const auto Queue=Journal.GetQueue(Pilot);
        return !Queue.IsEmpty() && Queue[0].MissionId==Id && Queue[0].State==AgentAI::EState::InProgress;
    }
}
