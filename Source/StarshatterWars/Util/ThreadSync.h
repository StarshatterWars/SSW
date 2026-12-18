/*  Project Starshatter Wars
    Fractal Dev Games
    Copyright (C) 2024. All Rights Reserved.

    SUBSYSTEM:    Foundation
    FILE:         ThreadSync.h
    AUTHOR:       Carlos Bott
*/

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"

class STARSHATTERWARS_API ThreadSync
{
    FCriticalSection sync;
public:
    void acquire() { sync.Lock(); }
    void release() { sync.Unlock(); }
};

class AutoThreadSync
{
public:
    AutoThreadSync(ThreadSync& s) : sync(s) { sync.acquire(); }
    ~AutoThreadSync() { sync.release(); }
private:
    ThreadSync& sync;
};
