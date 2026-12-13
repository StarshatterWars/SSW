#include "MeshTerrainWorkerProcess.h"
#include "Misc/Paths.h"

#if WITH_NSAI_MESHTERRAIN_INTEGRATION && PLATFORM_WINDOWS
// Core's wrapper scopes the Windows SDK macros through Pre/PostWindowsApi.
#include "Windows/WindowsHWrapper.h"
#endif

namespace NSAIMeshTerrainWorkerProcess
{
struct FProcess::FImpl
{
 int32 LastExitCode=-1;
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && PLATFORM_WINDOWS
 HANDLE Process=nullptr;
 HANDLE Thread=nullptr;
 HANDLE Job=nullptr;
 bool Assigned=false;

 void CloseHandles()
 {
  if(Thread){::CloseHandle(Thread);Thread=nullptr;}
  // KILL_ON_JOB_CLOSE also reaps descendants after the primary child exits.
  if(Job){::CloseHandle(Job);Job=nullptr;}
  if(Process){::CloseHandle(Process);Process=nullptr;}
  Assigned=false;
 }
 void Stop(uint32 ExitCode)
 {
  if(Process)
  {
   // Before assignment, the suspended child is terminated directly. Afterwards
   // terminate only this owned job. Direct termination is a fallback for the
   // primary child if the job API fails; closing Job still kills descendants.
   if(!Assigned || !::TerminateJobObject(Job,ExitCode))::TerminateProcess(Process,ExitCode);
   if(Thread){::CloseHandle(Thread);Thread=nullptr;}
   if(Job){::CloseHandle(Job);Job=nullptr;}
   // Bound cleanup latency even if the OS cannot finish teardown immediately.
   ::WaitForSingleObject(Process,5000);
  }
  CloseHandles();
  LastExitCode=static_cast<int32>(ExitCode);
 }
#endif
};

FProcess::FProcess():Impl(MakeUnique<FImpl>()){}
FProcess::~FProcess(){Cancel();}

bool FProcess::Start(const FString& Executable,const FString& Arguments,uint64 MemoryLimitBytes,FString& Error)
{
 Error.Reset();
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && PLATFORM_WINDOWS
 if(Impl->Process){Error=TEXT("Worker process already owns a child; poll or cancel before restarting");return false;}
 auto ContainsNul=[](const FString& Text){for(int32 I=0;I<Text.Len();++I)if(Text[I]==0)return true;return false;};
 if(Executable.IsEmpty()||FPaths::IsRelative(Executable)||Executable.Contains(TEXT("\""))||ContainsNul(Executable)||ContainsNul(Arguments)||MemoryLimitBytes==0||MemoryLimitBytes>uint64(TNumericLimits<SIZE_T>::Max()))
 {Error=TEXT("Worker requires an absolute executable, valid command text and a positive representable memory limit");return false;}
 const uint64 CommandLength=uint64(Executable.Len())+uint64(Arguments.Len())+3;
 if(CommandLength>=32767){Error=TEXT("Worker command exceeds the Windows command-line limit");return false;}
 Impl->LastExitCode=-1;
 auto Fail=[&](const TCHAR* Operation,DWORD Code)
 {
  Error=FString::Printf(TEXT("Worker %s failed (Windows error %lu)"),Operation,static_cast<unsigned long>(Code));
  Impl->Stop(ERROR_CANCELLED);
  Impl->LastExitCode=-1;
  return false;
 };
 Impl->Job=::CreateJobObjectW(nullptr,nullptr);
 if(!Impl->Job)return Fail(TEXT("job creation"),::GetLastError());
 JOBOBJECT_EXTENDED_LIMIT_INFORMATION Limits={};
 Limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE|JOB_OBJECT_LIMIT_JOB_MEMORY;
 Limits.JobMemoryLimit=static_cast<SIZE_T>(MemoryLimitBytes);
 if(!::SetInformationJobObject(Impl->Job,JobObjectExtendedLimitInformation,&Limits,sizeof(Limits)))return Fail(TEXT("job memory-limit configuration"),::GetLastError());

 // Windows console hosts (cmd.exe) exit1 when their own argv[0] carries
 // forward slashes; normalize every path to the native separator first.
 FString NativeExecutable=Executable;FPaths::MakePlatformFilename(NativeExecutable);
 FString Command=FString::Printf(TEXT("\"%s\"%s%s"),*NativeExecutable,Arguments.IsEmpty()?TEXT(""):TEXT(" "),*Arguments);
 TArray<TCHAR> MutableCommand=Command.GetCharArray();
 FString WorkingDirectory=FPaths::GetPath(NativeExecutable);FPaths::MakePlatformFilename(WorkingDirectory);
 STARTUPINFOW Startup={};Startup.cb=sizeof(Startup);
 PROCESS_INFORMATION Child={};
 // No inherited handles, breakaway flags, shell or visible console. Assignment
 // occurs before ResumeThread so no child code can escape the job restrictions.
 if(!::CreateProcessW(*NativeExecutable,MutableCommand.GetData(),nullptr,nullptr,false,
      CREATE_SUSPENDED|CREATE_NO_WINDOW,nullptr,*WorkingDirectory,&Startup,&Child))
  return Fail(TEXT("process creation"),::GetLastError());
 Impl->Process=Child.hProcess;Impl->Thread=Child.hThread;
 if(!::AssignProcessToJobObject(Impl->Job,Impl->Process))return Fail(TEXT("job assignment"),::GetLastError());
 Impl->Assigned=true;
 if(::ResumeThread(Impl->Thread)==DWORD(-1))return Fail(TEXT("process resume"),::GetLastError());
 ::CloseHandle(Impl->Thread);Impl->Thread=nullptr;
 return true;
#else
 Error=TEXT("Bounded Mesh Terrain workers require the enabled Windows integration");
 return false;
#endif
}

bool FProcess::Poll(int32& ExitCode)
{
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && PLATFORM_WINDOWS
 if(Impl->Process)
 {
  const DWORD Wait=::WaitForSingleObject(Impl->Process,0);
  if(Wait==WAIT_TIMEOUT)return false;
  if(Wait!=WAIT_OBJECT_0)
  {
   Impl->Stop(ERROR_CANCELLED);
   Impl->LastExitCode=-1;
  }
  else
  {
   DWORD Code=0;
   Impl->LastExitCode=::GetExitCodeProcess(Impl->Process,&Code)?static_cast<int32>(Code):-1;
   Impl->CloseHandles();
  }
 }
#endif
 ExitCode=Impl->LastExitCode;
 return true;
}

void FProcess::Cancel()
{
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && PLATFORM_WINDOWS
 if(Impl->Process||Impl->Job)Impl->Stop(ERROR_CANCELLED);
#endif
}

bool FProcess::IsRunning() const
{
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && PLATFORM_WINDOWS
 return Impl->Process && ::WaitForSingleObject(Impl->Process,0)==WAIT_TIMEOUT;
#else
 return false;
#endif
}
}
