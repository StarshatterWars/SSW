#ifndef WITH_NSAI_PYTHON_INTEGRATION
#define WITH_NSAI_PYTHON_INTEGRATION 0
#endif
#if WITH_NSAI_PYTHON_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "Lua/NeoLuaState.h"
#include "Lua/LuaBindingRegistry.h"
#include "ScopedTransaction.h"
#include "Editor/TransBuffer.h"
#include "UObject/UnrealType.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Materials/Material.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ObjectTools.h"
#include "UObject/Package.h"
#include "IPythonScriptPlugin.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPythonTransactionIsolationTest,"NeoStack.Python.TransactionIsolationAndNativeReset",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FPythonTransactionIsolationTest::RunTest(const FString& Parameters)
{
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))){AddWarning(TEXT("Dedicated fixture flag required; destructive test not exercised"));return true;}
 if(!IPythonScriptPlugin::Get()||!IPythonScriptPlugin::Get()->IsPythonAvailable())return false;
 auto* W=GEditor?GEditor->GetEditorWorldContext().World():nullptr;if(!W||GEditor->PlayWorld||GEditor->IsTransactionActive())return false;
 auto* LevelPackage=W->PersistentLevel->GetPackage();const bool LevelDirty=LevelPackage->IsDirty();auto* Actor=W->SpawnActor<AActor>();if(!Actor)return false;
 const FString OriginalLabel=Actor->GetActorLabel();TArray<FString> OwnedPaths;
 ON_SCOPE_EXIT{for(const auto& Path:OwnedPaths)if(auto* Asset=FindObject<UMaterial>(nullptr,*Path)){TWeakObjectPtr<UPackage> WeakPackage=Asset->GetPackage();ObjectTools::DeleteSingleObject(Asset,false);if(auto* LivePackage=WeakPackage.Get())LivePackage->SetDirtyFlag(false);}auto* P=Actor->GetPackage();if(W->EditorDestroyActor(Actor,true)&&P!=LevelPackage)P->SetDirtyFlag(false);LevelPackage->SetDirtyFlag(LevelDirty);};
 for(bool Isolated:{true,false})
 {
  const FString Name=TEXT("M_PythonIsolation_")+FGuid::NewGuid().ToString(EGuidFormats::Digits);auto* P=CreatePackage(*(TEXT("/Game/NeoStackSupport/")+Name));auto* Asset=NewObject<UMaterial>(P,*Name,RF_Public|RF_Standalone|RF_Transactional);FAssetRegistryModule::AssetCreated(Asset);const FString Path=Asset->GetPathName();OwnedPaths.Add(Path);
  const FString Python=FString::Printf(TEXT("import unreal\na=unreal.load_asset('%s')\nassert a is not None\na.modify()\nassert unreal.EditorAssetLibrary.delete_asset('%s')\na=None\nunreal.SystemLibrary.collect_garbage()\nprint('owned-delete-complete')"),*Path,*Path);
  const FString Script=FString::Printf(TEXT("local l=assert(open_level());local a=[[%s]];assert(l:configure('actor',a,{label='Before Python deletion'}));local out=execute_python([=[%s]=],{transaction='%s'});assert(not string.find(out,'ERROR',1,true),out);assert(l:configure('actor',a,{label='Forbidden later write'}));error('IntentionalPythonIsolationLaterFailure')"),*Actor->GetName(),*Python,Isolated?TEXT("isolated"):TEXT("segment"));
  AddExpectedError(Isolated?TEXT("IntentionalPythonIsolationLaterFailure"):TEXT("Native operation invalidated the Lua transaction"),EAutomationExpectedErrorFlags::Contains,1);
  const auto Result=FNeoLuaState::ExecuteSyncBlocking(Script);if(!TestTrue(FString::Printf(TEXT("expected safe failure: %s"),*Result.Error),!Result.bSuccess&&Result.Error.Contains(Isolated?TEXT("IntentionalPythonIsolationLaterFailure"):TEXT("Native operation invalidated the Lua transaction"))))return false;
  TestNull(TEXT("native force-deleted owned asset stays absent"),FindObject<UMaterial>(nullptr,*Path));TestEqual(TEXT("later Lua write rolled back or blocked"),Actor->GetActorLabel(),FString(TEXT("Before Python deletion")));TestFalse(TEXT("runner leaves no active transaction"),GEditor->IsTransactionActive());Actor->SetActorLabel(OriginalLabel);
 }
 // A deliberately faulty native mutator dirties an existing asset without
 // Modify. Its absent Undo record must not make surviving edits appear clean.
 const FString DirtyName=TEXT("M_UncapturedMutation_")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
 auto* DirtyPackage=CreatePackage(*(TEXT("/Game/NeoStackSupport/")+DirtyName));auto* DirtyAsset=NewObject<UMaterial>(DirtyPackage,*DirtyName,RF_Public|RF_Standalone|RF_Transactional);FAssetRegistryModule::AssetCreated(DirtyAsset);OwnedPaths.Add(DirtyAsset->GetPathName());
 auto* TwoSided=FindFProperty<FBoolProperty>(DirtyAsset->GetClass(),TEXT("TwoSided"));if(!TestNotNull(TEXT("material two-sided property"),TwoSided))return false;
 const bool PriorValue=TwoSided->GetPropertyValue_InContainer(DirtyAsset);DirtyPackage->SetDirtyFlag(false);
 {FScopedTransaction Prior(FText::FromString(TEXT("Prior uncaptured mutation history")));Actor->Modify();Actor->SetActorLabel(TEXT("Earlier independent history"));}
 const FGuid PriorGuid=GEditor->Trans->GetUndoContext(false).TransactionId;
 const FString Owner=TEXT("NativeUncapturedMutation_")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
 const auto Registration=FLuaBindingRegistry::Get().RegisterOwned(Owner,Owner,{},FLuaBindingFunc::CreateLambda([&](sol::state& Lua,FLuaSessionData&)
 {
  Lua.set_function("__native_test_uncaptured_mutation",[&](){TwoSided->SetPropertyValue_InContainer(DirtyAsset,!PriorValue);DirtyAsset->MarkPackageDirty();});
 }));
 ON_SCOPE_EXIT{FLuaBindingRegistry::Get().Unregister(Registration.RegistrationId);};
 if(!TestTrue(TEXT("scoped faulty mutator registered"),Registration.IsValid()))return false;
 AddExpectedError(TEXT("Lua segment rollback could not be verified"),EAutomationExpectedErrorFlags::Contains,1);
 AddExpectedError(TEXT("IntentionalUncapturedMutationFailure"),EAutomationExpectedErrorFlags::Contains,1);
 const auto Uncaptured=FNeoLuaState::ExecuteSyncBlocking(TEXT("__native_test_uncaptured_mutation();error('IntentionalUncapturedMutationFailure')"));
 TestTrue(TEXT("uncaptured mutation reports failure"),!Uncaptured.bSuccess&&Uncaptured.Error.Contains(TEXT("IntentionalUncapturedMutationFailure")));
 TestTrue(TEXT("unrecovered material edit survives"),TwoSided->GetPropertyValue_InContainer(DirtyAsset)==!PriorValue);
 TestTrue(TEXT("unrecovered material remains dirty"),DirtyPackage->IsDirty());
 TestTrue(TEXT("earlier Undo record untouched"),GEditor->Trans->GetUndoContext(false).TransactionId==PriorGuid);
 TestEqual(TEXT("earlier edit untouched"),Actor->GetActorLabel(),FString(TEXT("Earlier independent history")));
 if(!TestTrue(TEXT("earlier native history still undoable"),GEditor->UndoTransaction()))return false;TestEqual(TEXT("prior independent Undo restores actor label"),Actor->GetActorLabel(),OriginalLabel);
 TestTrue(TEXT("untracked material remains dirty after unrelated Undo"),DirtyPackage->IsDirty());
 return true;
}
#endif
