#pragma once
#include "CoreMinimal.h"

namespace NSAIMeshTerrainWorkerProcess
{
// Single-owner, non-thread-safe process scope. Caller supplies an absolute exe
// and already Windows-quoted arguments; no shell is involved. Poll is nonblocking.
// Child descendants share an aggregate memory limit and are killed on teardown.
class FProcess
{
public:
 FProcess();
 ~FProcess();
 FProcess(const FProcess&)=delete;
 FProcess& operator=(const FProcess&)=delete;
 FProcess(FProcess&&)=delete;
 FProcess& operator=(FProcess&&)=delete;
 bool Start(const FString& Executable,const FString& Arguments,uint64 MemoryLimitBytes,FString& Error);
 // True when terminal (including never started). ExitCode=-1 on query failure
 // or no start; Cancel uses Windows ERROR_CANCELLED. Repeated polls are stable.
 bool Poll(int32& ExitCode);
 void Cancel();
 bool IsRunning() const;
private:
 struct FImpl;
 TUniquePtr<FImpl> Impl;
};
}
