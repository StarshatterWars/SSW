#pragma once
#include "CoreMinimal.h"
#include "MentorCircuit.h"

// Course labels change. Keep persisted IDs stable for journals, rewards and save games.
namespace TrainingLessons
{
    inline constexpr int Basic[] = {101, MentorCircuit::MissionId, 102, 103, 104};
    inline constexpr int Order[] = {101, MentorCircuit::MissionId, 102, 103, 104, 105, 106, 107};
    inline constexpr const TCHAR* Codes[] = {TEXT("T1"), TEXT("T2"), TEXT("T3"), TEXT("T4"), TEXT("T5"), TEXT("AT1"), TEXT("AT2"), TEXT("AT3")};
    static_assert(UE_ARRAY_COUNT(Order) == UE_ARRAY_COUNT(Codes));
    inline bool IsLesson(int Id) { return (Id >= 101 && Id <= 107) || Id == MentorCircuit::MissionId; }
    template<class State> bool Passed(const State& Pilot)
    {
        for (int Id : Basic)
            if (!Pilot.HasCompletedMission(1, Id)) return false;
        return true;
    }
}
