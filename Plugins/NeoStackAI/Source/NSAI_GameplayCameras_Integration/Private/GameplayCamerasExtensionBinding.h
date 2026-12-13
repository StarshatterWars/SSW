#pragma once

#ifndef WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
#define WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION 0
#endif

#include "CoreMinimal.h"
#include "Lua/LuaBindingRegistry.h"
#include "Misc/EngineVersionComparison.h"

namespace sol { class state; }

class AActor;
class UGameplayCameraComponentBase;
class UWorld;
class FProperty;
class FObjectProperty;
class FArrayProperty;
class IObjectTreeGraphRootObject;
enum class ECameraBuildStatus : uint8;

namespace NSAIGameplayCamerasExtension
{
	const TArray<FLuaFunctionDoc>& GetLuaDocs();
	void BindLua(sol::state& Lua, FLuaSessionData& Session);

	// Per-file binders, all called from BindLua.
	void BindAssetVerbs(sol::state& Lua, FLuaSessionData& Session);
	void BindRigVerbs(sol::state& Lua, FLuaSessionData& Session);
	void BindActorVerbs(sol::state& Lua, FLuaSessionData& Session);
}

#if WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION

/**
 * Native helpers shared by the Lua binders and the automation tests. Everything that touches
 * an asset is validate-before-mutate: staging functions never write, apply functions expect the
 * caller to have opened one FScopedTransaction for the whole verb.
 *
 * Engine references (UE 5.8, Engine/Plugins/Cameras/GameplayCameras/Source):
 *  - IObjectTreeGraphRootObject (GameplayCameras/Public/Core/ObjectTreeGraphRootObject.h:16-28) is the
 *    only editor-independent write path into a rig's node bookkeeping (AllNodeTreeObjects).
 *  - Connectable rules mirror FObjectTreeGraphConfig::IsConnectable
 *    (GameplayCamerasEditor/Private/Editors/ObjectTreeGraphConfig.cpp:70-140) and the per-graph
 *    class sets in CameraRigCameraNodeGraphSchema.cpp:26-40, CameraShakeCameraNodeGraphSchema.cpp:37-39,
 *    CameraRigTransitionGraphSchemaBase.cpp:85-87, CameraSharedTransitionGraphSchema.cpp:19-20.
 *  - Link writes mirror UObjectTreeGraphSchema::ApplyConnection (ObjectTreeGraphSchema.cpp:842-930).
 */
namespace NSAIGameplayCameras
{
	enum class EGraphKind : uint8
	{
		RigNodeTree,
		RigTransitions,
		ShakeNodeTree,
		CameraSharedTransitions
	};

	struct FGraphContext
	{
		UObject* RootAsset = nullptr;    // UCameraRigAsset, UCameraShakeAsset or UCameraAsset
		EGraphKind Kind = EGraphKind::RigNodeTree;
		FName GraphName;                 // UCameraRigAsset::NodeTreeGraphName etc.
		bool IsValid() const { return RootAsset != nullptr; }
	};

	/** Builds the context for an asset + graph keyword ("nodes" | "transitions" | ""). */
	bool MakeGraphContext(UObject* Asset, const FString& GraphKeyword, FGraphContext& Out, FString& Error);
	const TCHAR* GraphKindName(EGraphKind Kind);
	IObjectTreeGraphRootObject* AsRootObject(UObject* Asset);

	// ---- factories (GameplayCamerasEditor private classes, found by /Script path) ----
	extern const TCHAR* CameraAssetFactoryPath;
	extern const TCHAR* CameraRigAssetFactoryPath;
	extern const TCHAR* CameraRigProxyAssetFactoryPath;
	extern const TCHAR* CameraShakeAssetFactoryPath;
	extern const TCHAR* CameraVariableCollectionFactoryPath;
	extern const TCHAR* GameplayCameraActorFactoryPath;
	extern const TCHAR* GameplayCameraRigActorFactoryPath;

	/** Loads GameplayCamerasEditor by name and returns the UClass at ObjectPath, or null. */
	UClass* FindEditorClass(const TCHAR* ObjectPath);

	/**
	 * Instantiates the factory at FactoryPath, optionally sets its private 'CameraDirectorClass'
	 * FClassProperty by reflection (CameraAssetFactory.h:32-33) and calls the virtual
	 * UFactory::FactoryCreateNew. Never calls ConfigureProperties (modal class picker).
	 */
	UObject* CreateAssetWithFactory(const TCHAR* FactoryPath, UClass* AssetClass, UObject* Outer, FName Name,
		EObjectFlags Flags, UClass* CameraDirectorClass, FString& Error);

	// ---- class resolution ----
	UClass* ResolveClass(const FString& NameOrPath, UClass* BaseClass, const TCHAR* Suffix, FString& Error);
	UClass* ResolveCameraNodeClass(const FString& NameOrPath, FString& Error);
	UClass* ResolveDirectorClass(const FString& NameOrPath, FString& Error);
	UClass* ResolveVariableClass(const FString& TypeName, FString& Error);
	FString CameraNodeAlias(const UClass* Class);           // "Offset" for UOffsetCameraNode, "Sequence" for UArrayCameraNode
	FString CameraNodeCategories(const UClass* Class);      // CameraNodeCategories meta

	// ---- connectable rules ----
	struct FLinkProperty
	{
		FProperty* Property = nullptr;
		FObjectProperty* ObjectProperty = nullptr;   // set for single links
		FArrayProperty* ArrayProperty = nullptr;     // set for array links (Inner is FObjectProperty)
		UClass* TargetClass = nullptr;
		bool IsArray() const { return ArrayProperty != nullptr; }
	};
	bool IsConnectableClass(const FGraphContext& Ctx, const UClass* Class);
	void GetLinkProperties(const FGraphContext& Ctx, UClass* Class, TArray<FLinkProperty>& Out);
	bool FindLinkProperty(const FGraphContext& Ctx, UObject* Parent, const FString& Name, FLinkProperty& Out, FString& Error);
	bool IsLinkProperty(const FGraphContext& Ctx, const FProperty* Property);

	// ---- node bookkeeping ----
	/** Registered objects (AllNodeTreeObjects / AllTransitionsObjects / AllNodeObjects / AllSharedTransitionsObjects). */
	void CollectGraphObjects(const FGraphContext& Ctx, TArray<UObject*>& Out);
	/** Registered objects plus everything reachable from the root asset's links (covers unregistered nodes). */
	void CollectReachableObjects(const FGraphContext& Ctx, TArray<UObject*>& Out);
	UObject* FindGraphObject(const FGraphContext& Ctx, const FString& Id);   // "root" -> RootAsset
	FString GetObjectId(const UObject* Object);
	bool IsRegistered(const FGraphContext& Ctx, const UObject* Object);

	/** NewObject(outer=asset, RF_Transactional) + AddConnectableObject + OnGraphNodeMoved. Caller owns the transaction. */
	UObject* CreateGraphObject(const FGraphContext& Ctx, UClass* Class, int32 X, int32 Y);
	/**
	 * Writes Child into Parent.Link (Child may be null to clear). For arrays: Index unset appends,
	 * Index in range replaces (or inserts when bInsert), Index == Num appends. PreEditChange/Modify/
	 * PostEditChangeProperty exactly like ApplyConnection. Caller owns the transaction.
	 */
	bool SetLink(UObject* Parent, const FLinkProperty& Link, UObject* Child, TOptional<int32> Index, bool bInsert, FString& Error);
	bool WouldCreateCycle(const FGraphContext& Ctx, UObject* Parent, UObject* Child);
	/** Nulls every link (object or array slot) that points at Node. Returns the number cleared. */
	int32 ClearLinksTo(const FGraphContext& Ctx, UObject* Node);
	/** ClearLinksTo + RemoveConnectableObject; the object is left for GC (OnDeleteNodeFromGraph parity). */
	bool RemoveGraphObject(const FGraphContext& Ctx, UObject* Node, int32& OutCleared, FString& Error);

	struct FChildLink
	{
		FString PropertyName;
		int32 Index = INDEX_NONE;   // INDEX_NONE for single links
		UObject* Child = nullptr;   // may be null for empty slots
	};
	void GetChildLinks(const FGraphContext& Ctx, UObject* Parent, TArray<FChildLink>& Out);
	/** Parent + property + index of the first link pointing at Node, or false. */
	bool FindParentLink(const FGraphContext& Ctx, UObject* Node, UObject*& OutParent, FChildLink& OutLink);

	// ---- node position / comment through IObjectTreeGraphObject ----
	bool GetNodePosition(const FGraphContext& Ctx, UObject* Node, int32& X, int32& Y);
	bool SetNodePosition(const FGraphContext& Ctx, UObject* Node, int32 X, int32 Y);
	FString GetNodeComment(const FGraphContext& Ctx, UObject* Node);
	bool SetNodeComment(const FGraphContext& Ctx, UObject* Node, const FString& Comment);

	// ---- reflected property staging ----
	struct FStagedEdit
	{
		FProperty* Property = nullptr;        // property on the node class
		FProperty* InnerProperty = nullptr;   // 'Value' / 'Variable' inside an FCameraParameter struct, or null
		FString Text;                         // import text validated on the probe
	};
	bool IsCameraParameterStruct(const FProperty* Property);
	/** EditAnywhere, not const, not deprecated, not a graph link. */
	bool IsSettableProperty(const FGraphContext& Ctx, const FProperty* Property);
	/**
	 * Validates one edit on a transient probe of Class. SubProperty is "" (auto: Value for camera
	 * parameters), "Value" or "Variable". Returns false with Error and writes nothing on failure.
	 */
	bool StageEdit(const FGraphContext& Ctx, UClass* Class, UObject* Probe, const FString& PropertyName,
		const FString& SubProperty, const FString& Text, FStagedEdit& Out, FString& Error);
	/** Modify + PreEditChange + import + PostEditChangeProperty for every edit. Caller owns the transaction. */
	void ApplyEdits(UObject* Target, const TArray<FStagedEdit>& Edits);
	/** Current value of a property as export text (for readback). */
	FString ExportPropertyText(const FProperty* Property, const void* ValuePtr);

	// ---- build ----
	struct FBuildMessage
	{
		FString Severity;    // "error" | "warning" | "info"
		FString Text;
		FString ObjectPath;
	};
	struct FBuildOutcome
	{
		bool bOk = false;
		FString Status;      // ECameraBuildStatus name
		FString Error;
		TArray<FBuildMessage> Messages;
	};
	FString BuildStatusName(ECameraBuildStatus Status);
	FString BuildStatusName(const UObject* Asset);
	/** BuildCameraRig / BuildCamera / BuildCameraShake with FCameraBuildContext (5.8) or FCameraBuildLog (5.6-5.7). Caller owns the transaction. */
	FBuildOutcome BuildAsset(UObject* Asset);

	// ---- actors ----
	/** UActorFactory::CreateActor through the private Gameplay Cameras actor factory. Caller owns the transaction. */
	AActor* PlaceActorWithFactory(const TCHAR* FactoryPath, UObject* Asset, UWorld* World, const FTransform& Transform, FString& Error);
	UGameplayCameraComponentBase* FindCameraComponent(AActor* Actor);
	/** Camera asset or rig path bound to the component (FCameraAssetReference / FCameraRigAssetReference). */
	FString GetComponentAssetPath(const UGameplayCameraComponentBase* Component, FString& OutKind);

	// ---- PIE readback ----
	struct FHostReadback
	{
		FString HostPath;
		FString HostType;            // "component" | "system_actor" | "camera_manager"
		FString OwnerActor;
		bool bHasCameraSystem = false;
		bool bActiveForPlayer = false;   // 5.8 only (IGameplayCameraSystemHost::FindActiveHost)
		int32 ContextCount = 0;
		bool bHasActiveRig = false;
		FString ActiveRig;
		FString ActiveLayer;
		bool bInstanceValid = false;
		FString ActiveCameraAsset;
		bool bActivePoseValid = false;
		FVector ActiveLocation = FVector::ZeroVector;
		FRotator ActiveRotation = FRotator::ZeroRotator;
		float ActiveFieldOfView = 0.f;
		float ActiveFocalLength = 0.f;
		double ActiveTargetDistance = 0.0;
		bool bEvaluatedValid = false;
		FVector EvaluatedLocation = FVector::ZeroVector;
		FRotator EvaluatedRotation = FRotator::ZeroRotator;
		float EvaluatedFieldOfView = 0.f;
	};
	struct FActiveRigReadback
	{
		bool bOk = false;
		bool bSupported = true;      // false below 5.7 (FRootCameraNodeEvaluator::GetActiveCameraRigInfo not exported)
		FString Error;
		FString PlayerController;
		TArray<FHostReadback> Hosts;
	};
	bool IsActiveRigReadbackSupported();
	/** Enumerates every camera-system host in the PIE world and reads its evaluator. No PIE world -> bOk=false. */
	FActiveRigReadback ReadActiveRigs(const TOptional<int32>& PIEInstance, int32 PlayerIndex, const FString& ActorFilter);

	/** Structured "unsupported" reason for Lua results. */
	FString UnsupportedReason(const TCHAR* Feature, const TCHAR* MinVersion);
}

#endif // WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
