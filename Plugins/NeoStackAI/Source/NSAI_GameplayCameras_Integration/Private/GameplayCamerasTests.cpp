#ifndef WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
#define WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION 0
#endif
#if WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Native automation tests for the Gameplay Cameras integration. Every test seeds its own assets in a
// /Temp package, never opens an asset editor and never starts PIE.

#include "GameplayCamerasExtensionBinding.h"

#include "Core/CameraAsset.h"
#include "Core/CameraDirector.h"
#include "Core/CameraNode.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraRigProxyAsset.h"
#include "Core/CameraShakeAsset.h"
#include "Core/CameraVariableAssets.h"
#include "Core/CameraVariableCollection.h"
#include "Core/ObjectTreeGraphRootObject.h"
#include "Directors/SingleCameraDirector.h"
#include "GameFramework/GameplayCameraActor.h"
#include "GameFramework/GameplayCameraComponent.h"
#include "GameFramework/GameplayCameraRigActor.h"
#include "GameFramework/GameplayCameraRigComponent.h"
#include "Nodes/Blends/SmoothBlendCameraNode.h"
#include "Nodes/Common/ArrayCameraNode.h"
#include "Nodes/Common/BoomArmCameraNode.h"
#include "Nodes/Common/OffsetCameraNode.h"

#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/EngineVersionComparison.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"

namespace
{
	UPackage* MakeTempPackage(const TCHAR* Prefix)
	{
		return CreatePackage(*FString::Printf(TEXT("/Temp/NeoStackGC_%s_%s"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	}

	void ReleaseTemp(UObject* Object)
	{
		if (!Object) return;
		Object->ClearFlags(RF_Standalone | RF_Public);
		if (UPackage* Package = Object->GetPackage())
		{
			Package->ClearFlags(RF_Standalone);
			Package->SetDirtyFlag(false);
		}
	}

	constexpr EObjectFlags TempAssetFlags = RF_Public | RF_Standalone | RF_Transactional;

	bool FactoriesAvailable(FAutomationTestBase& Test)
	{
		using namespace NSAIGameplayCameras;
		const TCHAR* Paths[] = { CameraAssetFactoryPath, CameraRigAssetFactoryPath, CameraRigProxyAssetFactoryPath, CameraShakeAssetFactoryPath, CameraVariableCollectionFactoryPath };
		for (const TCHAR* Path : Paths)
		{
			if (!FindEditorClass(Path))
			{
				Test.AddWarning(FString::Printf(TEXT("Not exercised: GameplayCamerasEditor factory %s unavailable"), Path));
				return false;
			}
		}
		return true;
	}

	UCameraRigAsset* MakeTempRig(UPackage* Package, FString& Error)
	{
		using namespace NSAIGameplayCameras;
		return Cast<UCameraRigAsset>(CreateAssetWithFactory(CameraRigAssetFactoryPath, UCameraRigAsset::StaticClass(), Package, TEXT("Rig"), TempAssetFlags, nullptr, Error));
	}
}

// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayCamerasFactoryCreateTest, "NeoStack.GameplayCameras.FactoryCreate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGameplayCamerasFactoryCreateTest::RunTest(const FString& Parameters)
{
	using namespace NSAIGameplayCameras;
	if (!FactoriesAvailable(*this)) return true;
	UPackage* Package = MakeTempPackage(TEXT("Factories"));
	FString Error;

	// Camera asset without a director.
	UObject* Camera = CreateAssetWithFactory(CameraAssetFactoryPath, UCameraAsset::StaticClass(), Package, TEXT("Camera"), TempAssetFlags, nullptr, Error);
	if (!TestNotNull(TEXT("CameraAsset created"), Camera)) { AddError(Error); return false; }
	TestTrue(TEXT("CameraAsset class"), Camera->IsA<UCameraAsset>());
	TestTrue(TEXT("CameraAsset transactional"), Camera->HasAnyFlags(RF_Transactional));
	TestNull(TEXT("No director when CameraDirectorClass is unset"), Cast<UCameraAsset>(Camera)->GetCameraDirector());

	// Camera asset with a director set through the private factory property.
	UObject* CameraWithDirector = CreateAssetWithFactory(CameraAssetFactoryPath, UCameraAsset::StaticClass(), Package, TEXT("CameraSingle"), TempAssetFlags, USingleCameraDirector::StaticClass(), Error);
	if (!TestNotNull(TEXT("CameraAsset with director created"), CameraWithDirector)) { AddError(Error); return false; }
	UCameraDirector* Director = Cast<UCameraAsset>(CameraWithDirector)->GetCameraDirector();
	TestNotNull(TEXT("Director created by FactoryCreateNew"), Director);
	if (Director)
	{
		TestTrue(TEXT("Director is USingleCameraDirector"), Director->IsA<USingleCameraDirector>());
		TestTrue(TEXT("Director outered to the camera"), Director->GetOuter() == CameraWithDirector);
	}

	// A non-director class must be refused before anything is created.
	UObject* Refused = CreateAssetWithFactory(CameraAssetFactoryPath, UCameraAsset::StaticClass(), Package, TEXT("CameraBad"), TempAssetFlags, UCameraRigAsset::StaticClass(), Error);
	TestNull(TEXT("Non-director class refused"), Refused);
	TestTrue(TEXT("Refusal names the class"), Error.Contains(TEXT("not a camera director")));

	UObject* Rig = CreateAssetWithFactory(CameraRigAssetFactoryPath, UCameraRigAsset::StaticClass(), Package, TEXT("Rig"), TempAssetFlags, nullptr, Error);
	TestTrue(TEXT("CameraRigAsset created"), Rig && Rig->IsA<UCameraRigAsset>() && Rig->HasAnyFlags(RF_Transactional));
	UObject* Proxy = CreateAssetWithFactory(CameraRigProxyAssetFactoryPath, UCameraRigProxyAsset::StaticClass(), Package, TEXT("Proxy"), TempAssetFlags, nullptr, Error);
	TestTrue(TEXT("CameraRigProxyAsset created"), Proxy && Proxy->IsA<UCameraRigProxyAsset>() && Proxy->HasAnyFlags(RF_Transactional));
	UObject* Shake = CreateAssetWithFactory(CameraShakeAssetFactoryPath, UCameraShakeAsset::StaticClass(), Package, TEXT("Shake"), TempAssetFlags, nullptr, Error);
	TestTrue(TEXT("CameraShakeAsset created"), Shake && Shake->IsA<UCameraShakeAsset>() && Shake->HasAnyFlags(RF_Transactional));
	UObject* Variables = CreateAssetWithFactory(CameraVariableCollectionFactoryPath, UCameraVariableCollection::StaticClass(), Package, TEXT("Variables"), TempAssetFlags, nullptr, Error);
	TestTrue(TEXT("CameraVariableCollection created"), Variables && Variables->IsA<UCameraVariableCollection>() && Variables->HasAnyFlags(RF_Transactional));

	for (UObject* Object : { Camera, CameraWithDirector, Rig, Proxy, Shake, Variables }) ReleaseTemp(Object);
	return true;
}

// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayCamerasRigNodeTreeTest, "NeoStack.GameplayCameras.RigNodeTree",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGameplayCamerasRigNodeTreeTest::RunTest(const FString& Parameters)
{
	using namespace NSAIGameplayCameras;
	if (!FactoriesAvailable(*this)) return true;
	if (!GEditor || !GEditor->Trans) { AddWarning(TEXT("Not exercised: no transaction buffer")); return true; }
	UPackage* Package = MakeTempPackage(TEXT("NodeTree"));
	FString Error;
	UCameraRigAsset* Rig = MakeTempRig(Package, Error);
	if (!TestNotNull(TEXT("Rig created"), Rig)) { AddError(Error); return false; }
	FGraphContext Ctx;
	if (!TestTrue(TEXT("Node tree context"), MakeGraphContext(Rig, FString(), Ctx, Error))) { AddError(Error); return false; }
	TestTrue(TEXT("Graph name is NodeTreeGraphName"), Ctx.GraphName == UCameraRigAsset::NodeTreeGraphName);

	// Refusals before any mutation.
	TestFalse(TEXT("Blend nodes are not connectable in the node tree"), IsConnectableClass(Ctx, USmoothBlendCameraNode::StaticClass()));
	TestTrue(TEXT("Offset nodes are connectable"), IsConnectableClass(Ctx, UOffsetCameraNode::StaticClass()));
	FLinkProperty Unknown;
	TestFalse(TEXT("Unknown link property refused"), FindLinkProperty(Ctx, Rig, TEXT("NotAProperty"), Unknown, Error));
	TestTrue(TEXT("Refusal lists connectable properties"), Error.Contains(TEXT("RootNode")));
	FLinkProperty RootLink;
	TestTrue(TEXT("RootNode is a link property"), FindLinkProperty(Ctx, Rig, TEXT("RootNode"), RootLink, Error));
	FLinkProperty HiddenLink;
	TestFalse(TEXT("AllNodeTreeObjects (ObjectTreeGraphHidden) is not a link"), FindLinkProperty(Ctx, Rig, TEXT("AllNodeTreeObjects"), HiddenLink, Error));

	UObject* Sequence = nullptr;
	{
		const FScopedTransaction Transaction(NSLOCTEXT("NSAITest", "GCAddRoot", "Test: add root"));
		Sequence = CreateGraphObject(Ctx, UArrayCameraNode::StaticClass(), 10, 20);
		TestTrue(TEXT("Root link set"), SetLink(Rig, RootLink, Sequence, TOptional<int32>(), false, Error));
	}
	TestTrue(TEXT("RootNode points at the sequence"), Rig->RootNode == Sequence);
	TestTrue(TEXT("Sequence registered"), IsRegistered(Ctx, Sequence));
	TestTrue(TEXT("Sequence outered to the rig"), Sequence && Sequence->GetOuter() == Rig && Sequence->HasAnyFlags(RF_Transactional));
	int32 X = 0, Y = 0;
	TestTrue(TEXT("Position readable"), GetNodePosition(Ctx, Sequence, X, Y));
	TestTrue(TEXT("Position stored"), X == 10 && Y == 20);

	UObject* Offset = nullptr;
	UObject* Boom = nullptr;
	FLinkProperty ChildrenLink;
	TestTrue(TEXT("Children is an array link"), FindLinkProperty(Ctx, Sequence, TEXT("Children"), ChildrenLink, Error) && ChildrenLink.IsArray());
	{
		const FScopedTransaction Transaction(NSLOCTEXT("NSAITest", "GCAddChildren", "Test: add children"));
		Offset = CreateGraphObject(Ctx, UOffsetCameraNode::StaticClass(), 0, 0);
		Boom = CreateGraphObject(Ctx, UBoomArmCameraNode::StaticClass(), 0, 0);
		TestTrue(TEXT("Offset appended"), SetLink(Sequence, ChildrenLink, Offset, TOptional<int32>(), false, Error));
		TestTrue(TEXT("Boom appended"), SetLink(Sequence, ChildrenLink, Boom, TOptional<int32>(), false, Error));
	}
	TArray<UObject*> Registered;
	CollectGraphObjects(Ctx, Registered);
	TestEqual(TEXT("Three registered nodes"), Registered.Num(), 3);
	UArrayCameraNode* Array = Cast<UArrayCameraNode>(Sequence);
	TestTrue(TEXT("Children order"), Array && Array->Children.Num() == 2 && Array->Children[0].Get() == Offset && Array->Children[1].Get() == Boom);
	if (Array)
	{
		FCameraNodeChildrenView View = Array->GetChildren();
		TestEqual(TEXT("GetChildren view size"), View.Num(), 2);
		TestTrue(TEXT("GetChildren order"), View.Num() == 2 && View[0].Get() == Offset && View[1].Get() == Boom);
	}
	TestTrue(TEXT("Cycle refused"), WouldCreateCycle(Ctx, Offset, Sequence));
	TestFalse(TEXT("Sibling link is not a cycle"), WouldCreateCycle(Ctx, Sequence, Boom));
	UObject* Parent = nullptr;
	FChildLink ParentLink;
	TestTrue(TEXT("Parent of Boom found"), FindParentLink(Ctx, Boom, Parent, ParentLink) && Parent == Sequence && ParentLink.Index == 1);

	// Undo/Redo the children transaction.
	TestTrue(TEXT("Undo add children"), GEditor->UndoTransaction());
	Registered.Reset();
	CollectGraphObjects(Ctx, Registered);
	TestEqual(TEXT("Undo unregistered the children"), Registered.Num(), 1);
	TestTrue(TEXT("Undo cleared the array"), Array && Array->Children.Num() == 0);
	TestTrue(TEXT("Redo add children"), GEditor->RedoTransaction());
	Registered.Reset();
	CollectGraphObjects(Ctx, Registered);
	TestEqual(TEXT("Redo re-registered the children"), Registered.Num(), 3);
	TestTrue(TEXT("Redo restored the array"), Array && Array->Children.Num() == 2 && Array->Children[0].Get() == Offset);

	// Remove clears links and unregisters.
	{
		const FScopedTransaction Transaction(NSLOCTEXT("NSAITest", "GCRemove", "Test: remove"));
		int32 Cleared = 0;
		TestTrue(TEXT("Remove offset"), RemoveGraphObject(Ctx, Offset, Cleared, Error));
		TestEqual(TEXT("One link cleared"), Cleared, 1);
	}
	TestTrue(TEXT("Array slot nulled, sibling kept"), Array && Array->Children.Num() == 2 && Array->Children[0].Get() == nullptr && Array->Children[1].Get() == Boom);
	TestFalse(TEXT("Offset unregistered"), IsRegistered(Ctx, Offset));
	int32 RootCleared = 0;
	TestFalse(TEXT("Asset itself cannot be removed"), RemoveGraphObject(Ctx, Rig, RootCleared, Error));

	ReleaseTemp(Rig);
	return true;
}

// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayCamerasConfigureRefusalTest, "NeoStack.GameplayCameras.ConfigureRefusal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGameplayCamerasConfigureRefusalTest::RunTest(const FString& Parameters)
{
	using namespace NSAIGameplayCameras;
	if (!FactoriesAvailable(*this)) return true;
	UPackage* Package = MakeTempPackage(TEXT("Configure"));
	FString Error;
	UCameraRigAsset* Rig = MakeTempRig(Package, Error);
	if (!TestNotNull(TEXT("Rig created"), Rig)) { AddError(Error); return false; }
	FGraphContext Ctx;
	MakeGraphContext(Rig, FString(), Ctx, Error);
	UOffsetCameraNode* Offset = nullptr;
	{
		const FScopedTransaction Transaction(NSLOCTEXT("NSAITest", "GCAddOffset", "Test: add offset"));
		Offset = Cast<UOffsetCameraNode>(CreateGraphObject(Ctx, UOffsetCameraNode::StaticClass(), 0, 0));
		FLinkProperty RootLink;
		FindLinkProperty(Ctx, Rig, TEXT("RootNode"), RootLink, Error);
		SetLink(Rig, RootLink, Offset, TOptional<int32>(), false, Error);
	}
	if (!TestNotNull(TEXT("Offset node"), Offset)) return false;
	UClass* Class = UOffsetCameraNode::StaticClass();
	UObject* Probe = NewObject<UObject>(GetTransientPackage(), Class, NAME_None, RF_Transient);

	// Mixed valid + invalid set: the invalid key refuses, nothing reaches the node.
	FStagedEdit Good, Bad;
	TestTrue(TEXT("Vector stages"), StageEdit(Ctx, Class, Probe, TEXT("TranslationOffset"), FString(), TEXT("(X=1,Y=2,Z=3)"), Good, Error));
	TestTrue(TEXT("Camera parameter staged into .Value"), Good.InnerProperty != nullptr && Good.InnerProperty->GetName() == TEXT("Value"));
	TestFalse(TEXT("Bad rotator refused"), StageEdit(Ctx, Class, Probe, TEXT("RotationOffset"), FString(), TEXT("bad"), Bad, Error));
	TestTrue(TEXT("Nothing written on refusal"), Offset->TranslationOffset.Value.Equals(FVector3d::ZeroVector));
	FStagedEdit UnknownEdit;
	TestFalse(TEXT("Unknown property refused"), StageEdit(Ctx, Class, Probe, TEXT("NoSuchProperty"), FString(), TEXT("1"), UnknownEdit, Error));
	TestFalse(TEXT("Sub-property on plain property refused"), StageEdit(Ctx, Class, Probe, TEXT("OffsetSpace"), TEXT("Value"), TEXT("World"), UnknownEdit, Error));
	TestFalse(TEXT("Bad camera parameter sub-key refused"), StageEdit(Ctx, Class, Probe, TEXT("TranslationOffset"), TEXT("Nope"), TEXT("1"), UnknownEdit, Error));
	UObject* ArrayProbe = NewObject<UObject>(GetTransientPackage(), UArrayCameraNode::StaticClass(), NAME_None, RF_Transient);
	TestFalse(TEXT("Link property refused by configure"), StageEdit(Ctx, UArrayCameraNode::StaticClass(), ArrayProbe, TEXT("Children"), FString(), TEXT("()"), UnknownEdit, Error));
	TestTrue(TEXT("Link refusal points at connect()"), Error.Contains(TEXT("connect")));

	// Variable binding is typed: TranslationOffset is an FVector3dCameraParameter whose Variable is a
	// TObjectPtr<UVector3dCameraVariable> (Core/CameraParameters.h:222). A Float variable must be refused
	// (the engine import would otherwise null the reference silently), a Vector3d variable binds.
	UCameraVariableCollection* Collection = NewObject<UCameraVariableCollection>(Package, TEXT("Variables"), RF_Transient);
	UFloatCameraVariable* FloatVariable = NewObject<UFloatCameraVariable>(Collection, TEXT("Height"), RF_Transient);
	UVector3dCameraVariable* VectorVariable = NewObject<UVector3dCameraVariable>(Collection, TEXT("Offset"), RF_Transient);
	FStagedEdit Mismatch, VariableBind;
	TestFalse(TEXT("Float variable refused on a Vector3d parameter"), StageEdit(Ctx, Class, Probe, TEXT("TranslationOffset"), TEXT("Variable"), FloatVariable->GetPathName(), Mismatch, Error));
	TestTrue(TEXT("Mismatch names the expected class"), Error.Contains(TEXT("Vector3dCameraVariable")) && Error.Contains(TEXT("FloatCameraVariable")));
	TestFalse(TEXT("Unresolved variable path refused"), StageEdit(Ctx, Class, Probe, TEXT("TranslationOffset"), TEXT("Variable"), TEXT("/Temp/NoSuchCollection.NoSuchCollection:Nope"), Mismatch, Error));
	TestTrue(TEXT("Vector3d variable stages"), StageEdit(Ctx, Class, Probe, TEXT("TranslationOffset"), TEXT("Variable"), VectorVariable->GetPathName(), VariableBind, Error));
	{
		const FScopedTransaction Transaction(NSLOCTEXT("NSAITest", "GCBindVariable", "Test: bind variable"));
		ApplyEdits(Offset, { VariableBind });
	}
	TestTrue(TEXT("Variable bound and readable"), Offset->TranslationOffset.Variable.Get() == VectorVariable);

	// Valid set applies with PostEditChangeProperty.
	FStagedEdit Enum, Enabled, VariableClear;
	TestTrue(TEXT("Enum stages"), StageEdit(Ctx, Class, Probe, TEXT("OffsetSpace"), FString(), TEXT("World"), Enum, Error));
	TestTrue(TEXT("Bool stages"), StageEdit(Ctx, Class, Probe, TEXT("bIsEnabled"), FString(), TEXT("False"), Enabled, Error));
	TestTrue(TEXT("Variable clears with None"), StageEdit(Ctx, Class, Probe, TEXT("TranslationOffset"), TEXT("Variable"), TEXT("None"), VariableClear, Error));
	{
		const FScopedTransaction Transaction(NSLOCTEXT("NSAITest", "GCConfigure", "Test: configure"));
		ApplyEdits(Offset, { Good, Enum, Enabled, VariableClear });
	}
	TestTrue(TEXT("TranslationOffset.Value updated"), Offset->TranslationOffset.Value.Equals(FVector3d(1, 2, 3)));
	TestTrue(TEXT("OffsetSpace updated"), Offset->OffsetSpace == ECameraNodeSpace::World);
	TestFalse(TEXT("bIsEnabled updated"), Offset->bIsEnabled);
	TestNull(TEXT("Variable cleared"), Offset->TranslationOffset.Variable.Get());
	TestTrue(TEXT("Comment stored"), SetNodeComment(Ctx, Offset, TEXT("hello")) && GetNodeComment(Ctx, Offset) == TEXT("hello"));

	ReleaseTemp(Rig);
	return true;
}

// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayCamerasBuildTest, "NeoStack.GameplayCameras.Build",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGameplayCamerasBuildTest::RunTest(const FString& Parameters)
{
	using namespace NSAIGameplayCameras;
	if (!FactoriesAvailable(*this)) return true;
	UPackage* Package = MakeTempPackage(TEXT("Build"));
	FString Error;
	UCameraRigAsset* Rig = MakeTempRig(Package, Error);
	if (!TestNotNull(TEXT("Rig created"), Rig)) { AddError(Error); return false; }
	TestEqual(TEXT("Fresh rig is Dirty"), BuildStatusName(Rig), FString(TEXT("Dirty")));
	FGraphContext Ctx;
	MakeGraphContext(Rig, FString(), Ctx, Error);
	{
		const FScopedTransaction Transaction(NSLOCTEXT("NSAITest", "GCBuildSeed", "Test: seed rig"));
		UObject* Offset = CreateGraphObject(Ctx, UOffsetCameraNode::StaticClass(), 0, 0);
		FLinkProperty RootLink;
		FindLinkProperty(Ctx, Rig, TEXT("RootNode"), RootLink, Error);
		SetLink(Rig, RootLink, Offset, TOptional<int32>(), false, Error);
	}
	FBuildOutcome RigOutcome;
	{
		const FScopedTransaction Transaction(NSLOCTEXT("NSAITest", "GCBuildRig", "Test: build rig"));
		RigOutcome = BuildAsset(Rig);
	}
	TestTrue(TEXT("Rig with Offset root builds without errors"), RigOutcome.bOk);
	TestTrue(TEXT("Rig status is Clean or CleanWithWarnings"), RigOutcome.Status == TEXT("Clean") || RigOutcome.Status == TEXT("CleanWithWarnings"));
	TestEqual(TEXT("Status matches asset"), RigOutcome.Status, BuildStatusName(Rig));
	for (const FBuildMessage& Message : RigOutcome.Messages)
	{
		AddInfo(FString::Printf(TEXT("build message [%s] %s"), *Message.Severity, *Message.Text));
	}

	// Camera asset with a Single director pointing at the rig.
	UCameraAsset* Camera = Cast<UCameraAsset>(CreateAssetWithFactory(CameraAssetFactoryPath, UCameraAsset::StaticClass(), Package, TEXT("Camera"), TempAssetFlags, USingleCameraDirector::StaticClass(), Error));
	if (!TestNotNull(TEXT("Camera created"), Camera)) { AddError(Error); return false; }
	if (USingleCameraDirector* Director = Cast<USingleCameraDirector>(Camera->GetCameraDirector()))
	{
		Director->Modify();
		Director->CameraRig = Rig;
	}
	FBuildOutcome CameraOutcome;
	{
		const FScopedTransaction Transaction(NSLOCTEXT("NSAITest", "GCBuildCamera", "Test: build camera"));
		CameraOutcome = BuildAsset(Camera);
	}
	TestTrue(TEXT("Camera builds without errors"), CameraOutcome.bOk);
	TestTrue(TEXT("Camera status reported"), !CameraOutcome.Status.IsEmpty() && CameraOutcome.Status != TEXT("Dirty"));

	// Non-buildable objects are refused with a structured error.
	const FBuildOutcome Refused = BuildAsset(Package);
	TestFalse(TEXT("Package is not buildable"), Refused.bOk);
	TestTrue(TEXT("Refusal has an error"), Refused.Error.Contains(TEXT("not buildable")));

	ReleaseTemp(Camera);
	ReleaseTemp(Rig);
	return true;
}

// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayCamerasPlaceActorsTest, "NeoStack.GameplayCameras.PlaceActors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGameplayCamerasPlaceActorsTest::RunTest(const FString& Parameters)
{
	using namespace NSAIGameplayCameras;
	if (!FactoriesAvailable(*this)) return true;
	if (!FindEditorClass(GameplayCameraActorFactoryPath) || !FindEditorClass(GameplayCameraRigActorFactoryPath))
	{
		AddWarning(TEXT("Not exercised: Gameplay Cameras actor factories unavailable"));
		return true;
	}
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World || !World->GetCurrentLevel() || GEditor->PlayWorld || !GEditor->Trans)
	{
		AddWarning(TEXT("Not exercised: needs an editor world without PIE and a transaction buffer"));
		return true;
	}
	UPackage* LevelPackage = World->GetCurrentLevel()->GetPackage();
	const bool bWasDirty = LevelPackage->IsDirty();
	UPackage* Package = MakeTempPackage(TEXT("Place"));
	FString Error;
	UCameraRigAsset* Rig = MakeTempRig(Package, Error);
	UCameraAsset* Camera = Cast<UCameraAsset>(CreateAssetWithFactory(CameraAssetFactoryPath, UCameraAsset::StaticClass(), Package, TEXT("Camera"), TempAssetFlags, USingleCameraDirector::StaticClass(), Error));
	if (!TestNotNull(TEXT("Rig created"), Rig) || !TestNotNull(TEXT("Camera created"), Camera)) { AddError(Error); return false; }

	// Camera actor, then undo removes it.
	AActor* CameraActor = nullptr;
	{
		const FScopedTransaction Transaction(NSLOCTEXT("NSAITest", "GCPlaceCamera", "Test: place camera actor"));
		World->GetCurrentLevel()->Modify();
		CameraActor = PlaceActorWithFactory(GameplayCameraActorFactoryPath, Camera, World, FTransform(FVector(0, 0, 100)), Error);
	}
	if (!TestNotNull(TEXT("Camera actor placed"), CameraActor)) { AddError(Error); ReleaseTemp(Camera); ReleaseTemp(Rig); return false; }
	AGameplayCameraActor* TypedCameraActor = Cast<AGameplayCameraActor>(CameraActor);
	TestNotNull(TEXT("Actor is AGameplayCameraActor"), TypedCameraActor);
	if (TypedCameraActor)
	{
		TestTrue(TEXT("CameraReference bound"), TypedCameraActor->GetCameraComponent()->CameraReference.GetCameraAsset() == Camera);
		FString Kind;
		TestEqual(TEXT("Helper reads the camera asset"), GetComponentAssetPath(TypedCameraActor->GetCameraComponent(), Kind), Camera->GetPathName());
		TestEqual(TEXT("Helper kind"), Kind, FString(TEXT("camera_asset")));
	}
	TestTrue(TEXT("Undo placement"), GEditor->UndoTransaction());
	bool bStillInWorld = false;
	for (TActorIterator<AActor> It(World); It; ++It) { if (*It == CameraActor) { bStillInWorld = true; break; } }
	TestFalse(TEXT("Undo removed the camera actor"), bStillInWorld);

	// Rig actor, then explicit cleanup.
	AActor* RigActor = nullptr;
	{
		const FScopedTransaction Transaction(NSLOCTEXT("NSAITest", "GCPlaceRig", "Test: place rig actor"));
		World->GetCurrentLevel()->Modify();
		RigActor = PlaceActorWithFactory(GameplayCameraRigActorFactoryPath, Rig, World, FTransform(FVector(0, 0, 200)), Error);
	}
	if (TestNotNull(TEXT("Rig actor placed"), RigActor))
	{
		AGameplayCameraRigActor* TypedRigActor = Cast<AGameplayCameraRigActor>(RigActor);
		TestNotNull(TEXT("Actor is AGameplayCameraRigActor"), TypedRigActor);
		if (TypedRigActor)
		{
			TestTrue(TEXT("CameraRigReference bound"), TypedRigActor->GetCameraRigComponent()->CameraRigReference.GetCameraRig() == Rig);
		}
		TestNotNull(TEXT("Camera component found"), FindCameraComponent(RigActor));
		World->EditorDestroyActor(RigActor, true);
	}
	else
	{
		AddError(Error);
	}

	// Wrong asset for the factory is refused by CanCreateActorFrom.
	{
		const FScopedTransaction Transaction(NSLOCTEXT("NSAITest", "GCPlaceWrong", "Test: refuse wrong asset"));
		AActor* Wrong = PlaceActorWithFactory(GameplayCameraActorFactoryPath, Rig, World, FTransform::Identity, Error);
		TestNull(TEXT("Rig refused by the camera actor factory"), Wrong);
		if (Wrong) World->EditorDestroyActor(Wrong, true);
	}

	LevelPackage->SetDirtyFlag(bWasDirty);
	ReleaseTemp(Camera);
	ReleaseTemp(Rig);
	return true;
}

// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayCamerasActiveRigReadbackGateTest, "NeoStack.GameplayCameras.ActiveRigReadbackGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGameplayCamerasActiveRigReadbackGateTest::RunTest(const FString& Parameters)
{
	using namespace NSAIGameplayCameras;
	if (GEditor && GEditor->PlayWorld)
	{
		AddWarning(TEXT("Not exercised: a PIE session is running; the no-PIE gate cannot be checked"));
		return true;
	}
#if UE_VERSION_OLDER_THAN(5, 7, 0)
	TestFalse(TEXT("Readback unsupported below 5.7"), IsActiveRigReadbackSupported());
#else
	TestTrue(TEXT("Readback supported from 5.7"), IsActiveRigReadbackSupported());
#endif
	const FActiveRigReadback Readback = ReadActiveRigs(TOptional<int32>(), 0, FString());
	TestFalse(TEXT("No PIE world -> ok=false"), Readback.bOk);
	TestTrue(TEXT("No PIE error text"), Readback.Error.Contains(TEXT("No active Play In Editor session")));
	TestEqual(TEXT("Supported flag mirrors the gate"), Readback.bSupported, IsActiveRigReadbackSupported());
	TestEqual(TEXT("No hosts without PIE"), Readback.Hosts.Num(), 0);
	TestTrue(TEXT("Unsupported reason is structured"), UnsupportedReason(TEXT("X"), TEXT("5.7")).StartsWith(TEXT("unsupported:")));
	return true;
}

#endif // WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
