#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "MeshTerrainNativeFillJobs.h"
#include "MeshTerrainWorkerMeshCodec.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainNativeFillTransportTest,"NeoStack.MeshTerrain.NativeFillRequestResponseTransport",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainNativeFillTransportTest::RunTest(const FString& Parameters)
{
 using namespace UE::Geometry;using namespace NSAIMeshTerrainNativeFillJobs;
 FDynamicMesh3 Mesh;Mesh.EnableTriangleGroups();
 for(int I=0;I<8;++I)Mesh.AppendVertex(FVector3d(100*FMath::Cos(I*PI/4),100*FMath::Sin(I*PI/4),I%2?5:-5));
 for(int I=0;I<8;++I)Mesh.AppendVertex(FVector3d(200*FMath::Cos(I*PI/4),200*FMath::Sin(I*PI/4),0));
 for(int I=0;I<8;++I){const int J=(I+1)%8;Mesh.AppendTriangle(I,J+8,J,3);Mesh.AppendTriangle(I,I+8,J+8,3);}
 Mesh.EnableAttributes();Mesh.Attributes()->EnableMaterialID();Mesh.Attributes()->SetNumWeightLayers(1);Mesh.Attributes()->GetWeightLayer(0)->SetName(TEXT("Grass"));
 FString Error;FRequest Request;Request.Options.Smooth=true;Request.Options.FillDensityScalar=1.5;Request.Options.SmoothingExteriorRegionWidth=3;Request.Options.ProjectDuringRemesh=true;
 for(int I=0;I<8;++I)Request.LoopVertices.Add(I);
 if(!TestTrue(TEXT("mesh wire encodes"),NSAIMeshTerrainWorkerMesh::Encode(Mesh,Request.MeshWire,Error))){AddError(Error);return false;}
 TArray<uint8> Bytes;
 if(!TestTrue(TEXT("request encodes"),EncodeRequest(Request,Bytes,Error))){AddError(Error);return false;}
 FRequest Decoded;
 if(!TestTrue(TEXT("request decodes"),DecodeRequest(Bytes,Decoded,Error))){AddError(Error);return false;}
 TestTrue(TEXT("request options roundtrip"),Decoded.Options.Smooth&&Decoded.Options.FillDensityScalar==1.5&&Decoded.Options.SmoothingExteriorRegionWidth==3&&Decoded.Options.ProjectDuringRemesh&&Decoded.Options.ConstrainToHoleInterior&&Decoded.Options.InteriorSmoothness==.2);
 TestTrue(TEXT("request loop roundtrip"),Decoded.LoopVertices==Request.LoopVertices);
 TestTrue(TEXT("request mesh wire roundtrip"),Decoded.MeshWire==Request.MeshWire);
 FDynamicMesh3 DecodedMesh;TestTrue(TEXT("request mesh decodes"),NSAIMeshTerrainWorkerMesh::Decode(Decoded.MeshWire,DecodedMesh,Error)&&DecodedMesh.TriangleCount()==16);
 const FRequest Sentinel=Decoded;
 auto RefuseRequest=[&](const TArray<uint8>& Bad,const TCHAR* Label){Error.Reset();const bool Ok=DecodeRequest(Bad,Decoded,Error);return TestFalse(Label,Ok)&&TestFalse(TEXT("request refusal has diagnostic"),Error.IsEmpty())&&TestTrue(TEXT("request refusal atomic"),Decoded.LoopVertices==Sentinel.LoopVertices&&Decoded.MeshWire==Sentinel.MeshWire);};
 for(int N=0;N<Bytes.Num();N+=FMath::Max(1,Bytes.Num()/48)){TArray<uint8> Truncated;Truncated.Append(Bytes.GetData(),N);if(!RefuseRequest(Truncated,TEXT("truncated request refuses")))return false;}
 {TArray<uint8> Trailing=Bytes;Trailing.Add(7);if(!RefuseRequest(Trailing,TEXT("trailing request bytes refuse")))return false;}
 {TArray<uint8> Bad=Bytes;Bad[0]^=1;if(!RefuseRequest(Bad,TEXT("wrong request magic refuses")))return false;}
 {TArray<uint8> Bad=Bytes;Bad[8]=255;if(!RefuseRequest(Bad,TEXT("unknown option flags refuse")))return false;}
 {TArray<uint8> Bad=Bytes;for(int B=0;B<8;++B)Bad[12+B]=B==7?0x7f:(B==6?0xf8:0);if(!RefuseRequest(Bad,TEXT("NaN option refuses")))return false;}
 {TArray<uint8> Bad=Bytes;Bad[49]=4;if(!RefuseRequest(Bad,TEXT("oversized loop count refuses")))return false;}
 {TArray<uint8> Bad=Bytes;Bad[52]=Bad[56];if(!RefuseRequest(Bad,TEXT("duplicate loop vertex refuses")))return false;}
 {FRequest Invalid=Request;Invalid.Options.FillDensityScalar=0;TArray<uint8> Out;TestFalse(TEXT("invalid native option refuses encode"),EncodeRequest(Invalid,Out,Error));TestTrue(TEXT("refused encode leaves output empty"),Out.IsEmpty());}
 {FRequest Invalid=Request;Invalid.LoopVertices={0,1};TArray<uint8> Out;TestFalse(TEXT("short loop refuses encode"),EncodeRequest(Invalid,Out,Error));}
 {FRequest Invalid=Request;Invalid.Options.InteriorSmoothness=std::numeric_limits<double>::infinity();TArray<uint8> Out;TestFalse(TEXT("nonfinite native option refuses encode"),EncodeRequest(Invalid,Out,Error));}
 FResponse Success;Success.bSucceeded=true;Success.CapTriangles={16,17,18,19,20,21};Success.MeshWire=Request.MeshWire;
 TArray<uint8> ResponseBytes;
 if(!TestTrue(TEXT("success response encodes"),EncodeResponse(Success,ResponseBytes,Error))){AddError(Error);return false;}
 FResponse DecodedResponse;
 if(!TestTrue(TEXT("success response decodes"),DecodeResponse(ResponseBytes,DecodedResponse,Error))){AddError(Error);return false;}
 TestTrue(TEXT("success response roundtrip"),DecodedResponse.bSucceeded&&DecodedResponse.Error.IsEmpty()&&DecodedResponse.CapTriangles==Success.CapTriangles&&DecodedResponse.MeshWire==Success.MeshWire);
 FResponse Failure;Failure.Error=TEXT("Native smooth filler returned failure é");TArray<uint8> FailureBytes;
 if(!TestTrue(TEXT("failure response encodes"),EncodeResponse(Failure,FailureBytes,Error))){AddError(Error);return false;}
 if(!TestTrue(TEXT("failure response decodes"),DecodeResponse(FailureBytes,DecodedResponse,Error))){AddError(Error);return false;}
 TestTrue(TEXT("failure response roundtrip"),!DecodedResponse.bSucceeded&&DecodedResponse.Error==Failure.Error&&DecodedResponse.CapTriangles.IsEmpty()&&DecodedResponse.MeshWire.IsEmpty());
 {FResponse Bad;Bad.bSucceeded=true;TArray<uint8> Out;TestFalse(TEXT("success without mesh refuses encode"),EncodeResponse(Bad,Out,Error));}
 {FResponse Bad;Bad.bSucceeded=true;Bad.MeshWire=Request.MeshWire;Bad.CapTriangles={1,1};TArray<uint8> Out;TestFalse(TEXT("duplicate cap provenance refuses encode"),EncodeResponse(Bad,Out,Error));}
 {FResponse Bad;TArray<uint8> Out;TestFalse(TEXT("failure without diagnostic refuses encode"),EncodeResponse(Bad,Out,Error));}
 const FResponse ResponseSentinel=DecodedResponse;
 auto RefuseResponse=[&](const TArray<uint8>& Bad,const TCHAR* Label){Error.Reset();const bool Ok=DecodeResponse(Bad,DecodedResponse,Error);return TestFalse(Label,Ok)&&TestFalse(TEXT("response refusal has diagnostic"),Error.IsEmpty())&&TestTrue(TEXT("response refusal atomic"),DecodedResponse.Error==ResponseSentinel.Error&&DecodedResponse.MeshWire==ResponseSentinel.MeshWire);};
 for(int N=0;N<ResponseBytes.Num();N+=FMath::Max(1,ResponseBytes.Num()/48)){TArray<uint8> Truncated;Truncated.Append(ResponseBytes.GetData(),N);if(!RefuseResponse(Truncated,TEXT("truncated response refuses")))return false;}
 {TArray<uint8> Bad=ResponseBytes;Bad[8]=2;if(!RefuseResponse(Bad,TEXT("unknown response status refuses")))return false;}
 {TArray<uint8> Bad=ResponseBytes;Bad[8]=0;if(!RefuseResponse(Bad,TEXT("failure status with payload refuses")))return false;}
 {TArray<uint8> Bad=ResponseBytes;Bad.Add(0);if(!RefuseResponse(Bad,TEXT("trailing response bytes refuse")))return false;}
 {TArray<uint8> Bad=FailureBytes;Bad[16]=0;if(!RefuseResponse(Bad,TEXT("NUL in diagnostic refuses")))return false;}
 {TArray<uint8> Bad=FailureBytes;Bad[12]=0;if(!RefuseResponse(Bad,TEXT("empty failure diagnostic refuses")))return false;}
 const FString Executable=WorkerExecutable();
 TestFalse(TEXT("UnrealEditor-Cmd worker executable resolves beside the editor"),Executable.IsEmpty());
 TestTrue(TEXT("worker executable exists"),!Executable.IsEmpty()&&IFileManager::Get().FileExists(*Executable));
 return true;
}
#endif
