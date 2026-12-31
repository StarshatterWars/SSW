#pragma once
#include "TrainingLessons.h"
#include "GameStructs.h"
namespace TrainingCompletion
{
    constexpr int32 RibbonFlag = 8;
    // Recover a legacy commission independently of qualification for new campaign sessions.
    inline bool Normalize(FS_PlayerGameInfo& State)
    {
        const bool Passed = TrainingLessons::Passed(State);
        if (Passed == State.bTrainingGraduate) return false;
        if (State.bTrainingGraduate && State.Rank > 0) State.bStartedAsEnsign = true;
        State.bTrainingGraduate = Passed;
        return true;
    }
    inline bool Record(FS_PlayerGameInfo& State)
    {
        for (int32 Lesson : TrainingLessons::Basic)
            if (!State.HasCompletedMission(1, Lesson)) return false;
        State.SetCampaignComplete(1, true);
        return true;
    }
}
