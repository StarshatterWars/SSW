#include "MeshTerrainNativeFillJobs.h"
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "MeshTerrainHoleFillBinding.h"
#include "MeshTerrainTopologyBinding.h"
#include "MeshTerrainConversionBinding.h"
#include "MeshTerrainImportBinding.h"
#include "MeshTerrainNativeCapAttributes.h"
#include "MeshTerrainWorkerMeshCodec.h"
#include "MeshTerrainWorkerProcess.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "MeshBoundaryLoops.h"
#include "Editor.h"
#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Guid.h"
#include "Serialization/Archive.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace NSAIMeshTerrainNativeFillJobs
{
namespace
{
constexpr uint32 RequestMagic=0x52574D4E,ResponseMagic=0x53574D4E,Version=1;
constexpr uint32 MaxWire=64*1024*1024,MaxFile=MaxWire+1024*1024,MaxLoop=512,MaxCap=131072,MaxErrorBytes=4096;
struct FByteWriter
{
 TArray<uint8> Data;bool OK=true;
 void U32(uint32 V){for(int I=0;I<4;++I)Data.Add(uint8(V>>(8*I)));}
 void I32(int32 V){U32(uint32(V));}
 void F64(double V){OK=OK&&FMath::IsFinite(V);uint64 Bits=0;FMemory::Memcpy(&Bits,&V,8);for(int I=0;I<8;++I)Data.Add(uint8(Bits>>(8*I)));}
 void Bytes(const TArray<uint8>& V){U32(uint32(V.Num()));Data.Append(V);}
 void Text(const FString& V){FTCHARToUTF8 UTF8(*V);const uint32 N=FMath::Min<uint32>(uint32(UTF8.Length()),MaxErrorBytes);U32(N);for(uint32 I=0;I<N;++I)Data.Add(uint8(UTF8.Get()[I]));}
};
struct FByteReader
{
 const TArray<uint8>& Data;uint64 Offset=0;bool OK=true;
 explicit FByteReader(const TArray<uint8>& In):Data(In){}
 bool Room(uint64 N){OK=OK&&Offset+N<=uint64(Data.Num());return OK;}
 uint32 U32(){if(!Room(4))return 0;uint32 V=0;for(int I=0;I<4;++I)V|=uint32(Data[Offset++])<<(8*I);return V;}
 int32 I32(){return int32(U32());}
 double F64(){if(!Room(8))return 0;uint64 Bits=0;for(int I=0;I<8;++I)Bits|=uint64(Data[Offset++])<<(8*I);double V=0;FMemory::Memcpy(&V,&Bits,8);OK=OK&&FMath::IsFinite(V);return V;}
 bool Bytes(TArray<uint8>& Out,uint32 Max){const uint32 N=U32();if(!OK||N>Max||!Room(N))return false;Out.SetNumUninitialized(int32(N));if(N)FMemory::Memcpy(Out.GetData(),Data.GetData()+Offset,N);Offset+=N;return true;}
 bool Text(FString& Out){const uint32 N=U32();if(!OK||N>MaxErrorBytes||!Room(N))return false;TArray<ANSICHAR> Raw;Raw.SetNumUninitialized(int32(N)+1);for(uint32 I=0;I<N;++I){Raw[I]=ANSICHAR(Data[Offset++]);if(!Raw[I])return OK=false;}Raw[N]=0;FUTF8ToTCHAR Converted(Raw.GetData(),int32(N));Out=FString(Converted.Length(),Converted.Get());return OK;}
 bool Ints(TArray<int32>& Out,uint32 Max){const uint32 N=U32();if(!OK||N>Max||!Room(uint64(N)*4))return false;Out.SetNumUninitialized(int32(N));for(uint32 I=0;I<N;++I){Out[I]=I32();if(Out[I]<0)return OK=false;}return OK;}
 bool Done()const{return OK&&Offset==uint64(Data.Num());}
};
bool ValidOptions(const NSAIMeshTerrainNativeFillWorker::FOptions& O)
{
 return FMath::IsFinite(O.DevelopabilityTolerance)&&O.DevelopabilityTolerance>=0&&O.DevelopabilityTolerance<=1&&FMath::IsFinite(O.InteriorSmoothness)&&O.InteriorSmoothness>=0&&O.InteriorSmoothness<=10
  &&FMath::IsFinite(O.FillDensityScalar)&&O.FillDensityScalar>=.01&&O.FillDensityScalar<=16&&O.RemeshingExteriorRegionWidth>=0&&O.RemeshingExteriorRegionWidth<=16&&O.SmoothingExteriorRegionWidth>=0&&O.SmoothingExteriorRegionWidth<=16&&O.SmoothingInteriorRegionWidth>=0&&O.SmoothingInteriorRegionWidth<=16;
}
bool UniqueIds(const TArray<int32>& Ids,uint32 Max)
{
 if(Ids.IsEmpty()||uint32(Ids.Num())>Max)return false;TSet<int32> Seen;for(int32 Id:Ids){if(Id<0||Seen.Contains(Id))return false;Seen.Add(Id);}return true;
}
}
bool EncodeRequest(const FRequest& R,TArray<uint8>& Out,FString& Error)
{
 Error.Reset();
 if(!ValidOptions(R.Options)||R.LoopVertices.Num()<3||!UniqueIds(R.LoopVertices,MaxLoop)||R.MeshWire.IsEmpty()||uint32(R.MeshWire.Num())>MaxWire){Error=TEXT("Worker request has invalid options, loop or mesh payload");return false;}
 FByteWriter W;W.U32(RequestMagic);W.U32(Version);const auto& O=R.Options;
 W.U32((O.Smooth?1:0)|(O.IgnoreBoundaryTriangles?2:0)|(O.OptimizeDevelopability?4:0)|(O.OptimizeTriangles?8:0)|(O.ConstrainToHoleInterior?16:0)|(O.ProjectDuringRemesh?32:0));
 W.F64(O.DevelopabilityTolerance);W.F64(O.InteriorSmoothness);W.F64(O.FillDensityScalar);W.I32(O.RemeshingExteriorRegionWidth);W.I32(O.SmoothingExteriorRegionWidth);W.I32(O.SmoothingInteriorRegionWidth);
 W.U32(uint32(R.LoopVertices.Num()));for(int32 V:R.LoopVertices)W.I32(V);W.Bytes(R.MeshWire);
 if(!W.OK){Error=TEXT("Worker request has nonfinite options");return false;}Out=MoveTemp(W.Data);return true;
}
bool DecodeRequest(const TArray<uint8>& Bytes,FRequest& Out,FString& Error)
{
 Error.Reset();auto Fail=[&](){Error=TEXT("Worker request payload is malformed, unsupported or oversized");return false;};
 if(Bytes.Num()<16||uint32(Bytes.Num())>MaxFile)return Fail();
 FByteReader R(Bytes);FRequest Req;
 if(R.U32()!=RequestMagic||R.U32()!=Version)return Fail();
 const uint32 Flags=R.U32();if(!R.OK||Flags>63)return Fail();auto& O=Req.Options;
 O.Smooth=Flags&1;O.IgnoreBoundaryTriangles=Flags&2;O.OptimizeDevelopability=Flags&4;O.OptimizeTriangles=Flags&8;O.ConstrainToHoleInterior=Flags&16;O.ProjectDuringRemesh=Flags&32;
 O.DevelopabilityTolerance=R.F64();O.InteriorSmoothness=R.F64();O.FillDensityScalar=R.F64();O.RemeshingExteriorRegionWidth=R.I32();O.SmoothingExteriorRegionWidth=R.I32();O.SmoothingInteriorRegionWidth=R.I32();
 if(!R.OK||!ValidOptions(O)||!R.Ints(Req.LoopVertices,MaxLoop)||Req.LoopVertices.Num()<3||!UniqueIds(Req.LoopVertices,MaxLoop)||!R.Bytes(Req.MeshWire,MaxWire)||Req.MeshWire.IsEmpty()||!R.Done())return Fail();
 Out=MoveTemp(Req);return true;
}
bool EncodeResponse(const FResponse& R,TArray<uint8>& Out,FString& Error)
{
 Error.Reset();
 if(R.bSucceeded&&(R.MeshWire.IsEmpty()||uint32(R.MeshWire.Num())>MaxWire||!UniqueIds(R.CapTriangles,MaxCap))){Error=TEXT("Worker success response requires bounded mesh and unique cap provenance");return false;}
 if(!R.bSucceeded&&(!R.MeshWire.IsEmpty()||!R.CapTriangles.IsEmpty()||R.Error.IsEmpty())){Error=TEXT("Worker failure response requires a diagnostic and no payload");return false;}
 FByteWriter W;W.U32(ResponseMagic);W.U32(Version);W.U32(R.bSucceeded?1:0);W.Text(R.Error);W.U32(uint32(R.CapTriangles.Num()));for(int32 T:R.CapTriangles)W.I32(T);W.Bytes(R.MeshWire);Out=MoveTemp(W.Data);return true;
}
bool DecodeResponse(const TArray<uint8>& Bytes,FResponse& Out,FString& Error)
{
 Error.Reset();auto Fail=[&](){Error=TEXT("Worker response payload is malformed, unsupported or oversized");return false;};
 if(Bytes.Num()<16||uint32(Bytes.Num())>MaxFile)return Fail();
 FByteReader R(Bytes);FResponse Resp;
 if(R.U32()!=ResponseMagic||R.U32()!=Version)return Fail();
 const uint32 Status=R.U32();if(!R.OK||Status>1)return Fail();Resp.bSucceeded=Status==1;
 if(!R.Text(Resp.Error)||!R.Ints(Resp.CapTriangles,MaxCap)||!R.Bytes(Resp.MeshWire,MaxWire)||!R.Done())return Fail();
 if(Resp.bSucceeded?(Resp.MeshWire.IsEmpty()||!UniqueIds(Resp.CapTriangles,MaxCap)):(!Resp.MeshWire.IsEmpty()||!Resp.CapTriangles.IsEmpty()||Resp.Error.IsEmpty()))return Fail();
 Out=MoveTemp(Resp);return true;
}
FString WorkerExecutable()
{
 const FString Current=FPlatformProcess::ExecutablePath();
 const FString Candidate=FPaths::ConvertRelativePathToFull(FPaths::GetPath(Current)/TEXT("UnrealEditor-Cmd.exe"));
 return IFileManager::Get().FileExists(*Candidate)?Candidate:FString();
}

// ---------------------------------------------------------------- worker child
void RunWorkerFromCommandLine()
{
 using namespace UE::Geometry;
 const TCHAR* Command=FCommandLine::Get();
 FString RequestFile,ResponseFile;
 // Disposable child: terminate immediately once the response is durable. A
 // graceful exit would continue into EditorInit, which cannot run headless.
 auto Exit=[](int32 Code){if(GLog)GLog->Flush();FPlatformMisc::RequestExitWithStatus(true,uint8(Code),TEXT("NeoStackMeshWorker"));};
 if(!FParse::Value(Command,TEXT("NeoStackMeshWorkerRequest="),RequestFile)||!FParse::Value(Command,TEXT("NeoStackMeshWorkerResponse="),ResponseFile)||RequestFile.IsEmpty()||ResponseFile.IsEmpty()){Exit(64);return;}
 FResponse Response;FString Error;TArray<uint8> Bytes;FRequest Request;FDynamicMesh3 Input,Output;TArray<int32> Cap;
 auto Fail=[&](const FString& Message){Response=FResponse();Response.Error=Message.IsEmpty()?TEXT("Worker failed without diagnostic"):Message;};
 const int64 Size=IFileManager::Get().FileSize(*RequestFile);
 if(Size<=0||Size>int64(MaxFile)||!FFileHelper::LoadFileToArray(Bytes,*RequestFile))Fail(TEXT("Worker request file missing, empty or oversized"));
 else if(!DecodeRequest(Bytes,Request,Error))Fail(Error);
 else if(!NSAIMeshTerrainWorkerMesh::Decode(Request.MeshWire,Input,Error))Fail(Error);
 else if(!NSAIMeshTerrainNativeFillWorker::Execute(Input,Request.LoopVertices,Request.Options,Output,Cap,Error))Fail(Error);
 else if(!NSAIMeshTerrainWorkerMesh::Encode(Output,Response.MeshWire,Error))Fail(Error);
 else{Response.bSucceeded=true;Response.CapTriangles=MoveTemp(Cap);}
 TArray<uint8> Encoded;
 if(!EncodeResponse(Response,Encoded,Error)){Fail(Error);Encoded.Reset();if(!EncodeResponse(Response,Encoded,Error)){Exit(66);return;}}
 const FString Temporary=ResponseFile+TEXT(".tmp");
 if(!FFileHelper::SaveArrayToFile(Encoded,*Temporary)||!IFileManager::Get().Move(*ResponseFile,*Temporary,true,true,false,true)){Exit(65);return;}
 Exit(Response.bSucceeded?0:1);
}

// ---------------------------------------------------------------- parent job
namespace
{
struct FFillJob
{
 FString Id,SourcePath,State=TEXT("queued"),Error,RequestFile,ResponseFile,LogFile,LogTail;
 NSAIMeshTerrainHoleFill::EHoleFillMethod Method=NSAIMeshTerrainHoleFill::EHoleFillMethod::Minimal;
 TWeakObjectPtr<UWorld> World;
 FTransform Transform;
 int32 MaterialCount=0;
 TArray<uint8> InputWire;
 TArray<int32> LoopVertices;
 NSAIMeshTerrainHoleFill::FHoleFillOptions Cap;
 NSAIMeshTerrainNativeFillWorker::FOptions Native;
 double TimeoutSeconds=300,StartedAt=FPlatformTime::Seconds(),FinishedAt=0;
 uint64 MemoryBytes=4ull*1024ull*1024ull*1024ull;
 NSAIMeshTerrainWorkerProcess::FProcess Process;
 int32 ExitCode=-1,OutputVertices=0,OutputTriangles=0,InputVertices=0,InputTriangles=0;
 bool bFinished=false,bCancelled=false,bReady=false,bApplied=false,bStarted=false;
 UE::Geometry::FDynamicMesh3 Output;
 TArray<int32> CapTriangles;
};
TSharedPtr<FFillJob> Job;
FTSTicker::FDelegateHandle TickHandle;
UWorld* EditorWorld(){return GEditor?GEditor->GetEditorWorldContext().World():nullptr;}
void ReadLogTail(FFillJob& J)
{
 TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*J.LogFile,FILEREAD_AllowWrite));
 if(!Reader)return;const int64 Size=Reader->TotalSize();const int32 Count=int32(FMath::Min<int64>(Size,4096));if(Count<=0)return;
 TArray<ANSICHAR> Bytes;Bytes.SetNumZeroed(Count+1);Reader->Seek(Size-Count);Reader->Serialize(Bytes.GetData(),Count);J.LogTail=UTF8_TO_TCHAR(Bytes.GetData());
}
void DeleteJobFiles(FFillJob& J)
{
 for(const FString& File:{J.RequestFile,J.ResponseFile,J.ResponseFile+TEXT(".tmp")})if(!File.IsEmpty()&&IFileManager::Get().FileExists(*File))IFileManager::Get().Delete(*File,false,true,true);
}
void Finish(FFillJob& J,const FString& State,const FString& Error={})
{
 using namespace UE::Geometry;
 J.State=State;if(!Error.IsEmpty())J.Error=Error;J.bFinished=true;J.FinishedAt=FPlatformTime::Seconds();
 J.Process.Cancel();int32 Code=-1;if(J.Process.Poll(Code)&&J.ExitCode==-1)J.ExitCode=Code;
 ReadLogTail(J);DeleteJobFiles(J);
 if(State!=TEXT("ready")&&State!=TEXT("applied")){J.Output=FDynamicMesh3();J.CapTriangles.Reset();}
}
bool ValidateResponse(FFillJob& J,const TArray<uint8>& Bytes,FString& Error)
{
 using namespace UE::Geometry;
 FResponse Response;if(!DecodeResponse(Bytes,Response,Error))return false;
 if(!Response.bSucceeded){Error=TEXT("Worker reported: ")+Response.Error;return false;}
 FDynamicMesh3 Output;if(!NSAIMeshTerrainWorkerMesh::Decode(Response.MeshWire,Output,Error))return false;
 FDynamicMesh3 Input;if(!NSAIMeshTerrainWorkerMesh::Decode(J.InputWire,Input,Error))return false;
 if(Output.VertexCount()>65536||Output.TriangleCount()>131072||Output.TriangleCount()<=Input.TriangleCount()){Error=TEXT("Worker output is oversized or did not add cap geometry");return false;}
 TSet<int32> CapIds;for(int32 T:Response.CapTriangles){if(!Output.IsTriangle(T)||CapIds.Contains(T)){Error=TEXT("Worker cap provenance references missing or duplicate triangles");return false;}CapIds.Add(T);}
 for(int32 V:J.LoopVertices)if(!Output.IsVertex(V)){Error=TEXT("Worker output dropped a boundary loop vertex");return false;}
 for(int32 T:CapIds){const FIndex3i Tri=Output.GetTriangle(T);for(int K=0;K<3;++K){const int32 E=Output.FindEdge(Tri[K],Tri[(K+1)%3]);if(E<0||Output.IsBoundaryEdge(E)){Error=TEXT("Worker cap left an open boundary edge");return false;}}}
 // Every original triangle is either retained exactly or removed/replaced by a
 // cap triangle; the native fillers never silently rewrite unrelated faces.
 int32 Retained=0;for(int32 T:Input.TriangleIndicesItr())if(Output.IsTriangle(T)&&Output.GetTriangle(T)==Input.GetTriangle(T))++Retained;
 if(Retained==0){Error=TEXT("Worker output retains none of the original triangles");return false;}
 for(int32 V:Output.VertexIndicesItr()){const FVector3d P=Output.GetVertex(V);if(!FMath::IsFinite(P.X)||!FMath::IsFinite(P.Y)||!FMath::IsFinite(P.Z)||P.GetAbsMax()>1e8){Error=TEXT("Worker output exceeds finite coordinate bounds");return false;}}
 J.Output=MoveTemp(Output);J.CapTriangles=MoveTemp(Response.CapTriangles);J.CapTriangles.Sort();J.OutputVertices=J.Output.VertexCount();J.OutputTriangles=J.Output.TriangleCount();return true;
}
bool Tick(float)
{
 if(!Job||Job->bFinished)return false;
 const TSharedPtr<FFillJob> Local=Job;FFillJob& J=*Local;
 if(J.bCancelled){Finish(J,TEXT("cancelled"),TEXT("Cancelled before any source edit"));return false;}
 if(!J.bStarted)
 {
  const FString Executable=WorkerExecutable();
  if(Executable.IsEmpty()){Finish(J,TEXT("failed"),TEXT("UnrealEditor-Cmd.exe was not found beside the running editor"));return false;}
  const FString Project=FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
  auto Quote=[](const FString& In,FString& Out){if(In.Contains(TEXT("\""))||In.Contains(TEXT("\r"))||In.Contains(TEXT("\n")))return false;Out=TEXT("\"")+In+TEXT("\"");return true;};
  FString QProject,QRequest,QResponse,QLog;
  if(!Quote(Project,QProject)||!Quote(J.RequestFile,QRequest)||!Quote(J.ResponseFile,QResponse)||!Quote(J.LogFile,QLog)){Finish(J,TEXT("failed"),TEXT("Unsupported quote/newline in worker path"));return false;}
  const FString Arguments=FString::Printf(TEXT("%s -NeoStackMeshWorker -NeoStackMeshWorkerRequest=%s -NeoStackMeshWorkerResponse=%s -nullrhi -nosplash -unattended -nopause -NoSound -NoLiveCoding -NoShaderCompile -SCCProvider=None -abslog=%s"),*QProject,*QRequest,*QResponse,*QLog);
  FString Error;if(!J.Process.Start(Executable,Arguments,J.MemoryBytes,Error)){Finish(J,TEXT("failed"),Error);return false;}
  J.bStarted=true;J.State=TEXT("running");J.StartedAt=FPlatformTime::Seconds();return true;
 }
 if(IFileManager::Get().FileExists(*J.ResponseFile))
 {
  TArray<uint8> Bytes;FString Error;const int64 Size=IFileManager::Get().FileSize(*J.ResponseFile);
  if(Size<=0||Size>int64(MaxFile)||!FFileHelper::LoadFileToArray(Bytes,*J.ResponseFile)){Finish(J,TEXT("failed"),TEXT("Worker response could not be read"));return false;}
  if(!ValidateResponse(J,Bytes,Error)){Finish(J,TEXT("failed"),Error);return false;}
  J.bReady=true;Finish(J,TEXT("ready"));return false;
 }
 int32 Code=-1;
 if(J.Process.Poll(Code)){J.ExitCode=Code;Finish(J,TEXT("failed"),FString::Printf(TEXT("Worker exited (code %d) without a response; inspect log_tail/log_path"),Code));return false;}
 if(FPlatformTime::Seconds()-J.StartedAt>J.TimeoutSeconds){Finish(J,TEXT("failed"),FString::Printf(TEXT("Worker exceeded %.0f second timeout and was terminated"),J.TimeoutSeconds));return false;}
 return true;
}
sol::table Status(sol::state& L,const FFillJob& J)
{
 using namespace NSAIMeshTerrainHoleFill;
 sol::table R=L.create_table();auto Str=[](const FString& V){return std::string(TCHAR_TO_UTF8(*V));};
 R["id"]=Str(J.Id);R["state"]=Str(J.State);R["finished"]=J.bFinished;R["ready"]=J.bReady&&!J.bApplied;R["applied"]=J.bApplied;R["cancelled"]=J.bCancelled;
 R["method"]=Str(MethodName(J.Method));R["source_id"]=Str(J.SourcePath);R["error"]=Str(J.Error);R["exit_code"]=J.ExitCode;
 R["log_path"]=Str(J.LogFile);R["log_tail"]=Str(J.LogTail);R["boundary_vertices"]=J.LoopVertices.Num();
 R["input_vertex_count"]=J.InputVertices;R["input_triangle_count"]=J.InputTriangles;R["output_vertex_count"]=J.OutputVertices;R["output_triangle_count"]=J.OutputTriangles;R["cap_triangle_count"]=J.CapTriangles.Num();
 R["timeout_seconds"]=J.TimeoutSeconds;R["memory_mb"]=double(J.MemoryBytes/(1024ull*1024ull));R["saved"]=false;
 R["elapsed_seconds"]=(J.bFinished?J.FinishedAt:FPlatformTime::Seconds())-J.StartedAt;
 return R;
}
sol::object Fail(sol::state& L,FLuaSessionData& S,const TCHAR* Function,const FString& Error){S.Log(FString::Printf(TEXT("[FAIL] %s -> %s"),Function,*Error));return sol::make_object(L,sol::lua_nil);}
bool ParseNative(sol::object Table,bool Smooth,NSAIMeshTerrainNativeFillWorker::FOptions& O,FString& Error)
{
 O=NSAIMeshTerrainNativeFillWorker::FOptions();O.Smooth=Smooth;
 if(!Table.valid()||Table==sol::lua_nil)return true;
 if(!Table.is<sol::table>()){Error=TEXT("Native fill options must be a table");return false;}
 for(auto P:Table.as<sol::table>())
 {
  if(!P.first.is<std::string>()){Error=TEXT("Native fill options require string keys");return false;}
  const std::string K=P.first.as<std::string>();sol::object V=P.second;
  auto Bool=[&](bool& Out){if(!V.is<bool>()){Error=FString::Printf(TEXT("Native option %s must be boolean"),UTF8_TO_TCHAR(K.c_str()));return false;}Out=V.as<bool>();return true;};
  auto Number=[&](double& Out){if(!V.is<double>()||!FMath::IsFinite(V.as<double>())){Error=FString::Printf(TEXT("Native option %s must be a finite number"),UTF8_TO_TCHAR(K.c_str()));return false;}Out=V.as<double>();return true;};
  auto Int=[&](int32& Out){double D;if(!Number(D)||D!=FMath::FloorToDouble(D)||D<0||D>16){Error=FString::Printf(TEXT("Native option %s must be an integer0..16"),UTF8_TO_TCHAR(K.c_str()));return false;}Out=int32(D);return true;};
  bool Handled=true;
  if(!Smooth)
  {
   if(K=="ignore_boundary_triangles")Handled=Bool(O.IgnoreBoundaryTriangles);else if(K=="optimize_developability")Handled=Bool(O.OptimizeDevelopability);else if(K=="optimize_triangles")Handled=Bool(O.OptimizeTriangles);else if(K=="developability_tolerance")Handled=Number(O.DevelopabilityTolerance);
   else{Error=TEXT("Unknown minimal option ")+FString(UTF8_TO_TCHAR(K.c_str()));return false;}
  }
  else
  {
   if(K=="constrain_to_hole_interior")Handled=Bool(O.ConstrainToHoleInterior);else if(K=="interior_smoothness")Handled=Number(O.InteriorSmoothness);else if(K=="fill_density_scalar")Handled=Number(O.FillDensityScalar);else if(K=="project_during_remesh")Handled=Bool(O.ProjectDuringRemesh);
   else if(K=="remeshing_exterior_region_width")Handled=Int(O.RemeshingExteriorRegionWidth);else if(K=="smoothing_exterior_region_width")Handled=Int(O.SmoothingExteriorRegionWidth);else if(K=="smoothing_interior_region_width")Handled=Int(O.SmoothingInteriorRegionWidth);
   else{Error=TEXT("Unknown smooth option ")+FString(UTF8_TO_TCHAR(K.c_str()));return false;}
  }
  if(!Handled)return false;
 }
 if(!ValidOptions(O)){Error=TEXT("Native fill options require tolerance0..1, smoothness0..10, density.01..16 and ring counts0..16");return false;}
 return true;
}
}
sol::object Queue(sol::state& L,FLuaSessionData& S,const FString& Path,sol::table Options)
{
 using namespace UE::Geometry;
 using namespace UE::MeshPartition;
 using namespace NSAIMeshTerrainHoleFill;
 auto Bad=[&](const FString& E){return Fail(L,S,TEXT("mesh_terrain_source fill_hole"),E);};
 if(!IsInGameThread())return Bad(TEXT("Requires the game thread"));
 FHoleFillOptions Cap;FString Error;
 if(!ParseCapOptions(Options,{"minimal","smooth","timeout_seconds","memory_mb"},Cap,Error))return Bad(Error);
 if(Cap.Method!=EHoleFillMethod::Minimal&&Cap.Method!=EHoleFillMethod::Smooth)return Bad(TEXT("Worker queue requires method minimal or smooth"));
 if(Cap.PlaneToleranceSpecified||Cap.CenterAttributesSpecified)return Bad(TEXT("plane_tolerance and center_attributes are invalid for worker methods"));
 const bool Smooth=Cap.Method==EHoleFillMethod::Smooth;
 sol::object MinimalTable=Options["minimal"],SmoothTable=Options["smooth"],Timeout=Options["timeout_seconds"],Memory=Options["memory_mb"];
 if((MinimalTable.valid()&&MinimalTable!=sol::lua_nil&&Smooth)||(SmoothTable.valid()&&SmoothTable!=sol::lua_nil&&!Smooth))return Bad(TEXT("Supply the minimal table only with method minimal, and the smooth table only with method smooth"));
 NSAIMeshTerrainNativeFillWorker::FOptions Native;if(!ParseNative(Smooth?SmoothTable:MinimalTable,Smooth,Native,Error))return Bad(Error);
 double TimeoutSeconds=300,MemoryMb=4096;
 if(Timeout.valid()&&Timeout!=sol::lua_nil){if(!Timeout.is<double>()||!FMath::IsFinite(Timeout.as<double>())||Timeout.as<double>()<30||Timeout.as<double>()>1800)return Bad(TEXT("timeout_seconds must be30..1800"));TimeoutSeconds=Timeout.as<double>();}
 if(Memory.valid()&&Memory!=sol::lua_nil){if(!Memory.is<double>()||!FMath::IsFinite(Memory.as<double>())||Memory.as<double>()<1024||Memory.as<double>()>16384||Memory.as<double>()!=FMath::FloorToDouble(Memory.as<double>()))return Bad(TEXT("memory_mb must be an integer1024..16384"));MemoryMb=Memory.as<double>();}
 if(Job&&!Job->bFinished)return Bad(TEXT("Another native fill job is active; poll, apply or cancel it first"));
 if(!GEditor||GEditor->PlayWorld||GIsTransacting||!EditorWorld()||!EditorWorld()->GetWorldPartition())return Bad(TEXT("Requires the current World Partition editor world outside PIE/Undo"));
 auto* Source=Path.StartsWith(TEXT("/"))?FindObject<UMeshProviderModifier>(nullptr,*Path):nullptr;
 if(!IsValid(Source)||Source->GetPathName()!=Path||Source->GetClass()!=UMeshProviderModifier::StaticClass()||Source->GetWorld()!=EditorWorld()||!Source->IsRegistered()||!IsValid(Source->GetOwner()))return Bad(TEXT("Expected exact loaded registered native base source path in the current world"));
 auto* Component=Cast<UDynamicMeshComponent>(Source->GetDefaultSubobjectByName(TEXT("MeshComponent")));
 if(!Component)return Bad(TEXT("Source mesh component unavailable"));
 const int32 MaterialCount=FMath::Max(1,Component->GetNumMaterials());
 if(Cap.MaterialSlot>=MaterialCount)return Bad(TEXT("Cap material_slot must reference an existing source slot or implicit default slot0 for an empty material list"));
 NSAIMeshTerrainImport::FSourceSection Snapshot;if(!NSAIMeshTerrainConversion::StageComponent(Component,0,false,Snapshot,Error))return Bad(Error);
 const FDynamicMesh3& Mesh=Snapshot.Mesh;const FTransform Transform=Source->GetComponentTransform();
 auto* Attr=Mesh.HasAttributes()?Mesh.Attributes():nullptr;
 if(!Attr||!Attr->HasMaterialID()||!Mesh.HasTriangleGroups()||(Attr->NumNormalLayers()!=0&&Attr->NumNormalLayers()!=1&&Attr->NumNormalLayers()!=3)||Cap.UVLayers.Num()!=Attr->NumUVLayers()||Cap.PolygroupValues.Num()!=Attr->NumPolygroupLayers())return Bad(TEXT("Cap requires material/group attributes, normal layout0/1/3, and explicit values for every UV/polygroup layer"));
 for(int Layer=0;Layer<Attr->NumPolygroupLayers();++Layer){const FName Name=Attr->GetPolygroupLayer(Layer)->GetName();if(Name.IsNone()||!Cap.PolygroupValues.Contains(Name))return Bad(TEXT("Cap requires uniquely named polygroup layers and matching explicit values"));}
 if(!Mesh.IsEdge(Cap.BoundaryEdgeId)||!Mesh.IsBoundaryEdge(Cap.BoundaryEdgeId))return Bad(TEXT("Cap edge must be an existing boundary edge"));
 FMeshBoundaryLoops Boundaries(&Mesh,false);Boundaries.SpanBehavior=FMeshBoundaryLoops::ESpanBehaviors::Abort;Boundaries.FailureBehavior=FMeshBoundaryLoops::EFailureBehaviors::Abort;
 if(!Boundaries.Compute()||Boundaries.bAborted||Boundaries.bSawOpenSpans||Boundaries.bFellBackToSpansOnFailure)return Bad(TEXT("Cap requires unambiguous closed native boundary loops"));
 const int32 LoopIndex=Boundaries.FindLoopContainingEdge(Cap.BoundaryEdgeId);if(!Boundaries.Loops.IsValidIndex(LoopIndex))return Bad(TEXT("Cap boundary loop was not found"));
 const FEdgeLoop& Loop=Boundaries.Loops[LoopIndex];
 if(Loop.Vertices.Num()<3||Loop.Vertices.Num()>int32(MaxLoop)||Loop.Edges.Num()!=Loop.Vertices.Num())return Bad(TEXT("Cap loop must contain3..512 edges"));
 FVector N=Cap.Normal,X=Cap.XAxis;if(!N.Normalize()||!X.Normalize()||FMath::Abs(N.Dot(X))>1e-6)return Bad(TEXT("Cap frame must be orthogonal"));
 auto NewJob=MakeShared<FFillJob>();
 if(!NSAIMeshTerrainWorkerMesh::Encode(Mesh,NewJob->InputWire,Error))return Bad(Error);
 FRequest Request;Request.Options=Native;Request.LoopVertices=Loop.Vertices;Request.MeshWire=NewJob->InputWire;
 TArray<uint8> RequestBytes;if(!EncodeRequest(Request,RequestBytes,Error))return Bad(Error);
 NewJob->Id=FGuid::NewGuid().ToString(EGuidFormats::Digits);NewJob->SourcePath=Path;NewJob->Method=Cap.Method;NewJob->World=EditorWorld();NewJob->Transform=Transform;NewJob->MaterialCount=MaterialCount;
 NewJob->LoopVertices=Loop.Vertices;NewJob->Cap=Cap;NewJob->Native=Native;NewJob->TimeoutSeconds=TimeoutSeconds;NewJob->MemoryBytes=uint64(MemoryMb)*1024ull*1024ull;
 NewJob->InputVertices=Mesh.VertexCount();NewJob->InputTriangles=Mesh.TriangleCount();
 const FString Directory=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("NeoStackAI")/TEXT("MeshWorker"));
 IFileManager::Get().MakeDirectory(*Directory,true);
 NewJob->RequestFile=Directory/(NewJob->Id+TEXT(".request"));NewJob->ResponseFile=Directory/(NewJob->Id+TEXT(".response"));NewJob->LogFile=Directory/(NewJob->Id+TEXT(".log"));
 if(!FFileHelper::SaveArrayToFile(RequestBytes,*NewJob->RequestFile))return Bad(TEXT("Could not write worker request file"));
 Job=NewJob;FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);TickHandle=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick),0.1f);
 return sol::make_object(L,Status(L,*Job));
}
const TArray<FLuaFunctionDoc>& GetLuaDocs()
{
 static const TArray<FLuaFunctionDoc> Docs{
  {TEXT("source:fill_hole({method='minimal'|'smooth',boundary_edge_id,frame,material_slot,triangle_group,polygroup_values,uv_layers,color,minimal?,smooth?,timeout_seconds?,memory_mb?})"),TEXT("Queue the native minimal (developability-optimized) or smooth (remeshed/constrained) hole filler in one disposable UnrealEditor-Cmd worker process with a job memory limit and timeout (default300s/4096MB). The source is snapshotted; nothing is edited until mesh_terrain_edit_apply. minimal={ignore_boundary_triangles?,optimize_developability?,optimize_triangles?,developability_tolerance?} and smooth={constrain_to_hole_interior?,interior_smoothness?,fill_density_scalar?,project_during_remesh?,remeshing_exterior_region_width?,smoothing_exterior_region_width?,smoothing_interior_region_width?} mirror the native settings. Unrestricted smooth may modify neighboring geometry. Native new vertices receive native attribute defaults; explicit cap material/group/UV/color are applied on apply. Only one job at a time; the latest job is retained after completion."),TEXT("job table or nil")},
  {TEXT("mesh_terrain_edit_status(id)"),TEXT("Latest host-owned native fill job status: state queued/running/ready/applied/failed/cancelled, ready flag, counts, worker exit code and bounded log tail. A ready job holds validated worker output that has not touched the source."),TEXT("job table or nil")},
  {TEXT("mesh_terrain_edit_apply(id)"),TEXT("Commit a ready job to its source through the same staged, transactional, Undo-capable path as synchronous caps. Refuses if the source geometry, transform, materials or world changed since queueing, if the cap attributes cannot be applied, or if the result intersects existing geometry. Returns method,source_id,changed,saved=false,boundary_vertices,added_triangle_ids,added_vertex_ids,modified_triangle_count."),TEXT("result table or nil")},
  {TEXT("mesh_terrain_edit_cancel(id)"),TEXT("Cancel a queued/running job (terminates the worker job object) or discard a ready job without editing the source."),TEXT("boolean")}
 };return Docs;
}
void BindLua(sol::state& L,FLuaSessionData& S)
{
 using namespace UE::Geometry;
 using namespace UE::MeshPartition;
 using namespace NSAIMeshTerrainHoleFill;
 L.set_function("mesh_terrain_edit_status",[&L,&S](const std::string& Id)->sol::object{
  if(!Job||Job->Id!=UTF8_TO_TCHAR(Id.c_str()))return Fail(L,S,TEXT("mesh_terrain_edit_status"),TEXT("Unknown job id"));
  if(!Job->bFinished)ReadLogTail(*Job);else DeleteJobFiles(*Job);return sol::make_object(L,Status(L,*Job));});
 L.set_function("mesh_terrain_edit_cancel",[](const std::string& Id)->bool{
  if(!Job||Job->Id!=UTF8_TO_TCHAR(Id.c_str())||Job->bApplied)return false;
  if(Job->bFinished){if(!Job->bReady)return false;Job->bReady=false;Job->bCancelled=true;Job->Output=FDynamicMesh3();Job->CapTriangles.Reset();Job->State=TEXT("cancelled");Job->Error=TEXT("Ready output discarded without editing the source");return true;}
  Job->bCancelled=true;return true;});
 L.set_function("mesh_terrain_edit_apply",[&L,&S](const std::string& Id)->sol::object{
  auto Bad=[&](const FString& E){return Fail(L,S,TEXT("mesh_terrain_edit_apply"),E);};
  if(!Job||Job->Id!=UTF8_TO_TCHAR(Id.c_str()))return Bad(TEXT("Unknown job id"));
  FFillJob& J=*Job;if(!J.bReady||J.bApplied||J.bCancelled)return Bad(TEXT("Job is not ready: state ")+J.State);
  auto* Source=FindObject<UMeshProviderModifier>(nullptr,*J.SourcePath);
  if(!IsValid(Source)||Source->GetPathName()!=J.SourcePath||Source->GetWorld()!=J.World.Get()||Source->GetWorld()!=EditorWorld())return Bad(TEXT("Source is no longer the same loaded object in the same world"));
  auto* Component=Cast<UDynamicMeshComponent>(Source->GetDefaultSubobjectByName(TEXT("MeshComponent")));
  if(!Component||FMath::Max(1,Component->GetNumMaterials())!=J.MaterialCount)return Bad(TEXT("Source materials changed since the job was queued"));
  FString Error;bool Changed=false;int32 Modified=0;TArray<int32> AddedTriangles,AddedVertices;
  const bool Ok=NSAIMeshTerrainTopology::EditSourceMesh(Source,TEXT("Apply Native Mesh Terrain Fill"),S,[&](FDynamicMesh3& Staged,const FTransform& Transform,FString& E)
  {
   TArray<uint8> Now;if(!NSAIMeshTerrainWorkerMesh::Encode(Staged,Now,E))return false;
   if(Now!=J.InputWire){E=TEXT("Source geometry changed since the job was queued; requeue");return false;}
   if(!Transform.Equals(J.Transform,1e-6)){E=TEXT("Source transform changed since the job was queued; requeue");return false;}
   FDynamicMesh3 Original=Staged;FDynamicMesh3 Result=J.Output;
   if(!NSAIMeshTerrainNativeCapAttributes::Apply(Result,Original,Transform,J.Cap,J.CapTriangles,E))return false;
   for(int32 V:Result.VertexIndicesItr())if(!Original.IsVertex(V))AddedVertices.Add(V);
   for(int32 T:Result.TriangleIndicesItr())if(!Original.IsTriangle(T))AddedTriangles.Add(T);else if(Result.GetTriangle(T)!=Original.GetTriangle(T))++Modified;
   for(int32 T:J.CapTriangles){const FIndex3i Tri=Result.GetTriangle(T);for(int K=0;K<3;++K){const int32 Edge=Result.FindEdge(Tri[K],Tri[(K+1)%3]);if(Edge<0||Result.IsBoundaryEdge(Edge)){E=TEXT("Applied cap did not close the selected boundary");return false;}}}
   Staged=MoveTemp(Result);return true;
  },Changed,Error);
  if(!Ok){J.bReady=false;Finish(J,TEXT("failed"),Error);return Bad(Error);}
  J.bApplied=true;J.bReady=false;J.State=TEXT("applied");J.Output=FDynamicMesh3();
  sol::table Out=L.create_table(),Tris=L.create_table(),Verts=L.create_table();int32 I=1;AddedTriangles.Sort();AddedVertices.Sort();for(int32 T:AddedTriangles)Tris[I++]=T;I=1;for(int32 V:AddedVertices)Verts[I++]=V;
  Out["method"]=std::string(TCHAR_TO_UTF8(MethodName(J.Method)));Out["source_id"]=std::string(TCHAR_TO_UTF8(*J.SourcePath));Out["changed"]=Changed;Out["saved"]=false;Out["boundary_vertices"]=J.LoopVertices.Num();
  Out["added_triangle_ids"]=Tris;Out["added_vertex_ids"]=Verts;Out["cap_triangle_count"]=J.CapTriangles.Num();Out["modified_triangle_count"]=Modified;Out["job_id"]=std::string(TCHAR_TO_UTF8(*J.Id));
  return sol::make_object(L,Out);});
}
void Shutdown()
{
 FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);TickHandle.Reset();
 if(Job){Job->Process.Cancel();DeleteJobFiles(*Job);}
 Job.Reset();
}
}
#endif
