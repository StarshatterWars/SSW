// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "NativeChat/NativeChatJson.h"
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatFilePreview.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatJsonArgumentBoundsTest,
 "NeoStack.NativeChat.Presentation.JsonArgumentBounds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatJsonArgumentBoundsTest::RunTest(const FString&)
{
 using namespace NeoStackNativeChat;
#if PLATFORM_WINDOWS
 const FString Path = TEXT("C:/synthetic/file.cpp");
#else
 const FString Path = TEXT("/tmp/synthetic/file.cpp");
#endif
 const FString Prefix = FString::Printf(TEXT("{\"path\":\"%s\",\"extra\":"), *Path);
 auto Arrays = [&](int32 Count) { return Prefix + FString::ChrN(Count, TEXT('[')) + TEXT("0") + FString::ChrN(Count, TEXT(']')) + TEXT("}"); };
 const FString DeepArray = Arrays(10000);
 FString DeepObject = Prefix;
 for (int32 Index = 0; Index < 5000; ++Index) DeepObject += TEXT("{\"x\":");
 DeepObject += TEXT("0") + FString::ChrN(5000, TEXT('}')) + TEXT("}");
 for (const FString& Source : {DeepArray, DeepObject})
 {
  TestTrue(TEXT("Deep fixture fits the old label character cap"), Source.Len() < 65536);
  TestFalse(TEXT("Deep DOM rejected before construction"), IsNativeJsonArgumentSafe(Source));
  TestEqual(TEXT("Deep tool arguments retain safe tool-name fallback"), TranscriptToolLabel(Source, TEXT("Read")).ToString(), FString(TEXT("Read")));
 }
 TestTrue(TEXT("Depth boundary remains eligible"), IsNativeJsonArgumentSafe(Arrays(MaxNativeJsonDepth - 1)));
 TestEqual(TEXT("Bounded nested arguments still produce a useful label"), TranscriptToolLabel(Arrays(MaxNativeJsonDepth - 1), TEXT("Read")).ToString(), Path);
 TestFalse(TEXT("One container past boundary is rejected"), IsNativeJsonArgumentSafe(Arrays(MaxNativeJsonDepth)));
 const FString PreviewDeep = Arrays(2000);
 TestTrue(TEXT("Preview nesting fixture fits its character cap"), PreviewDeep.Len() <= 16 * 1024);
 TestTrue(TEXT("Deep read arguments do not expose a file action"), ExtractNativeToolFilePath(TEXT("read"), PreviewDeep).IsEmpty());

 // Serialize real escaped quotes/backslashes and many bracket characters in a
 // string. Only actual containers count toward the destruction-depth bound.
 const FString Command = TEXT("echo \"[quoted]\" \\\\ {braces} \\");
 const auto Object = MakeShared<FJsonObject>();
 Object->SetStringField(TEXT("command"), Command);
 Object->SetStringField(TEXT("path"), Path);
 Object->SetStringField(TEXT("description"), FString::ChrN(2000, TEXT('[')) + FString::ChrN(2000, TEXT('}')));
 FString Escaped;
 TestTrue(TEXT("Serialize shallow escaped-string fixture"), FJsonSerializer::Serialize(Object, TJsonWriterFactory<>::Create(&Escaped)));
 TestTrue(TEXT("Escaped quotes and string brackets stay eligible"), IsNativeJsonArgumentSafe(Escaped));
 TestEqual(TEXT("Escaped command remains exact in the label"), TranscriptToolLabel(Escaped, TEXT("Run")).ToString(), Command);
 TestEqual(TEXT("Shallow read path remains available without filesystem access"), ExtractNativeToolFilePath(TEXT("read"), Escaped), Path);
 for (const TCHAR* Invalid : {TEXT("{\"x\":[}"), TEXT("{\"x\":\"unfinished\\"), TEXT("}"), TEXT("{\"x\":[0]")})
 {
  TestFalse(TEXT("Broken container/string structure is ineligible"), IsNativeJsonArgumentSafe(Invalid));
  TestEqual(TEXT("Malformed arguments use fallback"), TranscriptToolLabel(Invalid, TEXT("Tool")).ToString(), FString(TEXT("Tool")));
 }
 const FString Flat = TEXT("\"") + FString::ChrN(65533, TEXT('x')) + TEXT("\"");
 TestTrue(TEXT("Original 65535-character eligibility retained"), IsNativeJsonArgumentSafe(Flat));
 TestFalse(TEXT("Original 65536-character exclusion retained"), IsNativeJsonArgumentSafe(Flat + TEXT(" ")));
 TestFalse(TEXT("File preview retains its smaller argument cap"), IsNativeJsonArgumentSafe(Flat, 16 * 1024));
 return true;
}
#endif
