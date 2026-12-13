#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "MeshTerrainWorkerProcess.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Windows/WindowsHWrapper.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainWorkerProcessTest,
 "NeoStack.MeshTerrain.WorkerProcessOwnedLifetime",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FMeshTerrainWorkerProcessTest::RunTest(const FString& Parameters)
{
 using NSAIMeshTerrainWorkerProcess::FProcess;
 // Resolve the trusted OS binaries directly. No PATH lookup or user shell input.
 WCHAR Directory[32768]={};
 const UINT Length=::GetSystemDirectoryW(Directory,UE_ARRAY_COUNT(Directory));
 if(!TestTrue(TEXT("Windows system directory resolves"),Length>0&&Length<UE_ARRAY_COUNT(Directory)))return false;
 const FString SystemDirectory(Directory);
 const FString Cmd=FPaths::Combine(SystemDirectory,TEXT("cmd.exe"));
 const FString Ping=FPaths::Combine(SystemDirectory,TEXT("ping.exe"));
 constexpr uint64 MemoryLimit=256ull*1024ull*1024ull;
 FString Error;
 FProcess Worker;
 int32 Exit=-999;
 TestTrue(TEXT("idle poll is terminal"),Worker.Poll(Exit));
 TestEqual(TEXT("never-started exit sentinel"),Exit,-1);
 TestFalse(TEXT("idle is not running"),Worker.IsRunning());

 auto AwaitExit=[&](double MaximumSeconds)
 {
  const double Deadline=FPlatformTime::Seconds()+MaximumSeconds;
  do
  {
   if(Worker.Poll(Exit))return true;
   FPlatformProcess::SleepNoStats(.01f);
  }while(FPlatformTime::Seconds()<Deadline);
  Worker.Cancel();
  return false;
 };

 if(!TestTrue(TEXT("fixed child starts"),Worker.Start(Cmd,TEXT("/d /c exit 17"),MemoryLimit,Error)))
 {AddError(Error);return false;}
 if(!TestTrue(TEXT("fixed child exits within bounded five-second poll"),AwaitExit(5.0)))return false;
 TestEqual(TEXT("actual native child exit code"),Exit,17);
 TestFalse(TEXT("completed child is not running"),Worker.IsRunning());
 Exit=-999;
 TestTrue(TEXT("completed poll stays terminal"),Worker.Poll(Exit));
 TestEqual(TEXT("completed exit code stays stable"),Exit,17);
 Worker.Cancel();
 Worker.Poll(Exit);
 TestEqual(TEXT("cancel after completion preserves result"),Exit,17);

 const FString Missing=FPaths::Combine(SystemDirectory,
  FString::Printf(TEXT("NeoStackMissingWorker_%s.exe"),*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
 TestFalse(TEXT("nonexistent executable refuses"),Worker.Start(Missing,TEXT("/d /c exit 0"),MemoryLimit,Error));
 TestFalse(TEXT("failed creation has diagnostic"),Error.IsEmpty());
 TestFalse(TEXT("failed creation leaves no running child"),Worker.IsRunning());
 TestTrue(TEXT("failed creation is terminal"),Worker.Poll(Exit));
 TestEqual(TEXT("failed creation exit sentinel"),Exit,-1);
 TestFalse(TEXT("zero memory limit refuses"),Worker.Start(Cmd,TEXT("/d /c exit 0"),0,Error));
 TestFalse(TEXT("invalid limit has diagnostic"),Error.IsEmpty());
 TestFalse(TEXT("invalid limit starts no child"),Worker.IsRunning());

 // cmd waits for its own ping descendant (roughly29 seconds); this test cancels
 // immediately. The job scope covers both without global process enumeration.
 const FString WaitArguments=FString::Printf(TEXT("/d /s /c \"\"%s\" -n 30 127.0.0.1 >nul\""),*Ping);
 if(!TestTrue(TEXT("worker restarts after failed creation"),Worker.Start(Cmd,WaitArguments,MemoryLimit,Error)))
 {AddError(Error);return false;}
 // Let cmd launch its child; do not wait for ping's long natural lifetime.
 FPlatformProcess::SleepNoStats(.15f);
 if(!TestTrue(TEXT("fixed waiting child remains running"),Worker.IsRunning()))
 {Worker.Poll(Exit);AddError(FString::Printf(TEXT("Waiting cmd unexpectedly exited with %d"),Exit));return false;}
 TestFalse(TEXT("repeat start refuses while owned child is live"),Worker.Start(Cmd,TEXT("/d /c exit 99"),MemoryLimit,Error));
 TestFalse(TEXT("repeat-start refusal has diagnostic"),Error.IsEmpty());
 TestTrue(TEXT("refused repeat leaves original running"),Worker.IsRunning());
 Worker.Cancel();
 TestFalse(TEXT("cancel clears running child"),Worker.IsRunning());
 TestTrue(TEXT("cancel poll is terminal"),Worker.Poll(Exit));
 TestEqual(TEXT("cancel reports explicit cancellation"),Exit,static_cast<int32>(ERROR_CANCELLED));
 Worker.Cancel();
 TestTrue(TEXT("repeated cancel remains terminal"),Worker.Poll(Exit));
 TestEqual(TEXT("repeated cancel retains cancellation"),Exit,static_cast<int32>(ERROR_CANCELLED));

 if(!TestTrue(TEXT("cancelled worker can restart"),Worker.Start(Cmd,TEXT("/d /c exit 23"),MemoryLimit,Error)))
 {AddError(Error);return false;}
 TestTrue(TEXT("restarted child exits within bounded poll"),AwaitExit(5.0));
 TestEqual(TEXT("restarted child reports its own exit"),Exit,23);
 return true;
}
#endif
