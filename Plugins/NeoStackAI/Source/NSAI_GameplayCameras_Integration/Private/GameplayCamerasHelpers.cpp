#ifndef WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
#define WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION 0
#endif
#if WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.

#include "GameplayCamerasExtensionBinding.h"

#include "Lua/LuaPropertyHelper.h"
#include "Lua/NeoPlaytestWorld.h"

#include "Build/CameraBuildLog.h"
#include "Build/CameraBuildStatus.h"
#include "Core/BaseCameraObject.h"
#include "Core/BlendCameraNode.h"
#include "Core/CameraAsset.h"
#include "Core/CameraDirector.h"
#include "Core/CameraEvaluationContext.h"
#include "Core/CameraEvaluationContextStack.h"
#include "Core/CameraNode.h"
#include "Core/CameraNodeEvaluator.h"
#include "Core/CameraPose.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraRigAssetReference.h"
#include "Core/CameraRigEvaluationInfo.h"
#include "Core/CameraRigInstanceID.h"
#include "Core/CameraRigTransition.h"
#include "Core/CameraShakeAsset.h"
#include "Core/CameraSystemEvaluator.h"
#include "Core/CameraVariableAssets.h"
#include "Core/ObjectTreeGraphObject.h"
#include "Core/ObjectTreeGraphRootObject.h"
#include "Core/RootCameraNode.h"
#include "Core/ShakeCameraNode.h"
#include "GameFramework/GameplayCameraComponent.h"
#include "GameFramework/GameplayCameraComponentBase.h"
#include "GameFramework/GameplayCameraRigComponent.h"
#include "GameFramework/GameplayCameraSystemActor.h"
#include "GameFramework/GameplayCameraSystemComponent.h"
#include "GameFramework/GameplayCamerasPlayerCameraManager.h"
#include "GameFramework/IGameplayCameraSystemHost.h"
#include "Nodes/Blends/SimpleBlendCameraNode.h"
#if !UE_VERSION_OLDER_THAN(5, 8, 0)
#include "Build/CameraBuildContext.h"
#endif

#include "ActorFactories/ActorFactory.h"
#include "AssetRegistry/AssetData.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Factories/Factory.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "Kismet/GameplayStatics.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

namespace NSAIGameplayCameras
{

const TCHAR* CameraAssetFactoryPath = TEXT("/Script/GameplayCamerasEditor.CameraAssetFactory");
const TCHAR* CameraRigAssetFactoryPath = TEXT("/Script/GameplayCamerasEditor.CameraRigAssetFactory");
const TCHAR* CameraRigProxyAssetFactoryPath = TEXT("/Script/GameplayCamerasEditor.CameraRigProxyAssetFactory");
const TCHAR* CameraShakeAssetFactoryPath = TEXT("/Script/GameplayCamerasEditor.CameraShakeAssetFactory");
const TCHAR* CameraVariableCollectionFactoryPath = TEXT("/Script/GameplayCamerasEditor.CameraVariableCollectionFactory");
const TCHAR* GameplayCameraActorFactoryPath = TEXT("/Script/GameplayCamerasEditor.GameplayCameraActorFactory");
const TCHAR* GameplayCameraRigActorFactoryPath = TEXT("/Script/GameplayCamerasEditor.GameplayCameraRigActorFactory");

// ============================================================================
// Graph context
// ============================================================================

const TCHAR* GraphKindName(EGraphKind Kind)
{
	switch (Kind)
	{
	case EGraphKind::RigNodeTree: return TEXT("nodes");
	case EGraphKind::RigTransitions: return TEXT("transitions");
	case EGraphKind::ShakeNodeTree: return TEXT("nodes");
	case EGraphKind::CameraSharedTransitions: return TEXT("transitions");
	}
	return TEXT("nodes");
}

IObjectTreeGraphRootObject* AsRootObject(UObject* Asset)
{
	// The overrides are protected on the concrete classes and public on the interface; the
	// editor performs the same cast (CameraRigCameraNodeGraphSchema.cpp:72).
	if (UCameraRigAsset* Rig = Cast<UCameraRigAsset>(Asset)) return static_cast<IObjectTreeGraphRootObject*>(Rig);
	if (UCameraShakeAsset* Shake = Cast<UCameraShakeAsset>(Asset)) return static_cast<IObjectTreeGraphRootObject*>(Shake);
	if (UCameraAsset* Camera = Cast<UCameraAsset>(Asset)) return static_cast<IObjectTreeGraphRootObject*>(Camera);
	return nullptr;
}

bool MakeGraphContext(UObject* Asset, const FString& GraphKeyword, FGraphContext& Out, FString& Error)
{
	Out = FGraphContext();
	if (!Asset)
	{
		Error = TEXT("asset is no longer valid; call open_asset() again");
		return false;
	}
	const bool bTransitions = GraphKeyword.Equals(TEXT("transitions"), ESearchCase::IgnoreCase);
	const bool bNodes = GraphKeyword.IsEmpty() || GraphKeyword.Equals(TEXT("nodes"), ESearchCase::IgnoreCase);
	if (!bTransitions && !bNodes)
	{
		Error = FString::Printf(TEXT("unknown graph '%s' (expected 'nodes' or 'transitions')"), *GraphKeyword);
		return false;
	}
	Out.RootAsset = Asset;
	if (Asset->IsA<UCameraRigAsset>())
	{
		Out.Kind = bTransitions ? EGraphKind::RigTransitions : EGraphKind::RigNodeTree;
		Out.GraphName = bTransitions ? UCameraRigAsset::TransitionsGraphName : UCameraRigAsset::NodeTreeGraphName;
		return true;
	}
	if (Asset->IsA<UCameraShakeAsset>())
	{
		if (bTransitions)
		{
			Error = TEXT("camera shakes have no transitions graph");
			return false;
		}
		Out.Kind = EGraphKind::ShakeNodeTree;
		Out.GraphName = NAME_None;   // UCameraShakeAsset ignores the graph name (CameraShakeAsset.cpp:111-135)
		return true;
	}
	if (Asset->IsA<UCameraAsset>())
	{
		if (bNodes && !GraphKeyword.IsEmpty())
		{
			Error = TEXT("camera assets have no node graph; use 'transitions'");
			return false;
		}
		Out.Kind = EGraphKind::CameraSharedTransitions;
		Out.GraphName = UCameraAsset::SharedTransitionsGraphName;
		return true;
	}
	Error = FString::Printf(TEXT("%s is not a camera rig, camera shake or camera asset"), *Asset->GetPathName());
	return false;
}

// ============================================================================
// Factories
// ============================================================================

UClass* FindEditorClass(const TCHAR* ObjectPath)
{
	// GameplayCamerasEditor loads PostEngineInit; never resolve at module startup.
	FModuleManager::Get().LoadModule(TEXT("GameplayCamerasEditor"));
	return FindObject<UClass>(nullptr, ObjectPath);
}

UObject* CreateAssetWithFactory(const TCHAR* FactoryPath, UClass* AssetClass, UObject* Outer, FName Name,
	EObjectFlags Flags, UClass* CameraDirectorClass, FString& Error)
{
	UClass* FactoryClass = FindEditorClass(FactoryPath);
	if (!FactoryClass || !FactoryClass->IsChildOf(UFactory::StaticClass()))
	{
		Error = UnsupportedReason(FactoryPath, TEXT("5.6"));
		return nullptr;
	}
	if (!AssetClass || !Outer)
	{
		Error = TEXT("asset class and outer are required");
		return nullptr;
	}
	UFactory* Factory = NewObject<UFactory>(GetTransientPackage(), FactoryClass, NAME_None, RF_Transient);
	if (CameraDirectorClass)
	{
		FClassProperty* DirectorProperty = CastField<FClassProperty>(FactoryClass->FindPropertyByName(TEXT("CameraDirectorClass")));
		if (!DirectorProperty)
		{
			Error = TEXT("reflection contract changed: CameraAssetFactory no longer exposes 'CameraDirectorClass'");
			return nullptr;
		}
		if (DirectorProperty->MetaClass && !CameraDirectorClass->IsChildOf(DirectorProperty->MetaClass))
		{
			Error = FString::Printf(TEXT("%s is not a camera director class"), *CameraDirectorClass->GetPathName());
			return nullptr;
		}
		DirectorProperty->SetObjectPropertyValue_InContainer(Factory, CameraDirectorClass);
	}
	// ConfigureProperties (CameraAssetFactory.cpp:38-52) opens a modal picker: never call it.
	UObject* Created = Factory->FactoryCreateNew(AssetClass, Outer, Name, Flags, nullptr, GWarn);
	if (!Created)
	{
		Error = FString::Printf(TEXT("%s::FactoryCreateNew returned null"), *FactoryClass->GetName());
	}
	return Created;
}

// ============================================================================
// Class resolution
// ============================================================================

static bool IsUsableClass(const UClass* Class)
{
	if (!Class) return false;
	if (Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)) return false;
	const FString Name = Class->GetName();
	return !Name.StartsWith(TEXT("SKEL_")) && !Name.StartsWith(TEXT("REINST_")) && !Name.StartsWith(TEXT("TRASHCLASS_"));
}

UClass* ResolveClass(const FString& NameOrPath, UClass* BaseClass, const TCHAR* Suffix, FString& Error)
{
	const FString Trimmed = NameOrPath.TrimStartAndEnd();
	if (Trimmed.IsEmpty())
	{
		Error = TEXT("class name is required");
		return nullptr;
	}
	auto Accept = [&](UClass* Candidate) -> UClass*
	{
		if (!Candidate) return nullptr;
		if (!IsUsableClass(Candidate))
		{
			Error = FString::Printf(TEXT("%s is abstract or deprecated"), *Candidate->GetPathName());
			return nullptr;
		}
		if (BaseClass && !Candidate->IsChildOf(BaseClass))
		{
			Error = FString::Printf(TEXT("%s is not a %s"), *Candidate->GetPathName(), *BaseClass->GetName());
			return nullptr;
		}
		return Candidate;
	};
	if (Trimmed.StartsWith(TEXT("/")))
	{
		UClass* Loaded = LoadObject<UClass>(nullptr, *Trimmed);
		if (!Loaded)
		{
			Error = FString::Printf(TEXT("class '%s' not found"), *Trimmed);
			return nullptr;
		}
		return Accept(Loaded);
	}
	FString Bare = Trimmed;
	if (Bare.Len() > 1 && Bare[0] == TEXT('U') && FChar::IsUpper(Bare[1]))
	{
		Bare = Bare.Mid(1);
	}
	const FString WithSuffix = Suffix ? Bare + Suffix : Bare;
	UClass* DisplayNameMatch = nullptr;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* Candidate = *It;
		if (!IsUsableClass(Candidate)) continue;
		if (BaseClass && !Candidate->IsChildOf(BaseClass)) continue;
		const FString CandidateName = Candidate->GetName();
		if (CandidateName.Equals(Bare, ESearchCase::IgnoreCase) || CandidateName.Equals(WithSuffix, ESearchCase::IgnoreCase))
		{
			return Candidate;
		}
		if (!DisplayNameMatch && Candidate->HasMetaData(TEXT("DisplayName"))
			&& Candidate->GetMetaData(TEXT("DisplayName")).Equals(Bare, ESearchCase::IgnoreCase))
		{
			DisplayNameMatch = Candidate;
		}
	}
	if (DisplayNameMatch)
	{
		return DisplayNameMatch;
	}
	Error = FString::Printf(TEXT("class '%s' not found (tried %s, %s and DisplayName)"), *Trimmed, *Bare, *WithSuffix);
	return nullptr;
}

UClass* ResolveCameraNodeClass(const FString& NameOrPath, FString& Error)
{
	return ResolveClass(NameOrPath, UCameraNode::StaticClass(), TEXT("CameraNode"), Error);
}

UClass* ResolveDirectorClass(const FString& NameOrPath, FString& Error)
{
	return ResolveClass(NameOrPath, UCameraDirector::StaticClass(), TEXT("CameraDirector"), Error);
}

UClass* ResolveVariableClass(const FString& TypeName, FString& Error)
{
	return ResolveClass(TypeName, UCameraVariableAsset::StaticClass(), TEXT("CameraVariable"), Error);
}

FString CameraNodeAlias(const UClass* Class)
{
	if (!Class) return FString();
	if (Class->HasMetaData(TEXT("DisplayName")))
	{
		return Class->GetMetaData(TEXT("DisplayName"));
	}
	FString Name = Class->GetName();
	Name.RemoveFromEnd(TEXT("CameraNode"));
	return Name;
}

FString CameraNodeCategories(const UClass* Class)
{
	return Class ? Class->GetMetaData(TEXT("CameraNodeCategories")) : FString();
}

// ============================================================================
// Connectable rules
// ============================================================================

bool IsConnectableClass(const FGraphContext& Ctx, const UClass* Class)
{
	if (!Class) return false;
	switch (Ctx.Kind)
	{
	case EGraphKind::RigNodeTree:
		// CameraRigCameraNodeGraphSchema.cpp:30-32
		if (Class->IsChildOf(UBlendCameraNode::StaticClass())) return false;
		return Class->IsChildOf(UCameraNode::StaticClass()) || Class->IsChildOf(UCameraRigAsset::StaticClass());
	case EGraphKind::ShakeNodeTree:
		// CameraShakeCameraNodeGraphSchema.cpp:37-39
		return Class->IsChildOf(UShakeCameraNode::StaticClass())
			|| Class->IsChildOf(USimpleFixedTimeBlendCameraNode::StaticClass())
			|| Class->IsChildOf(UCameraShakeAsset::StaticClass());
	case EGraphKind::RigTransitions:
		// CameraRigTransitionGraphSchemaBase.cpp:85-87 (+ root object)
		return Class->IsChildOf(UCameraRigTransition::StaticClass())
			|| Class->IsChildOf(UCameraRigTransitionCondition::StaticClass())
			|| Class->IsChildOf(UBlendCameraNode::StaticClass())
			|| Class->IsChildOf(UCameraRigAsset::StaticClass());
	case EGraphKind::CameraSharedTransitions:
		// CameraSharedTransitionGraphSchema.cpp:19-20 on top of the transition base classes
		return Class->IsChildOf(UCameraRigTransition::StaticClass())
			|| Class->IsChildOf(UCameraRigTransitionCondition::StaticClass())
			|| Class->IsChildOf(UBlendCameraNode::StaticClass())
			|| Class->IsChildOf(UCameraAsset::StaticClass());
	}
	return false;
}

static bool MakeLinkProperty(const FGraphContext& Ctx, FProperty* Property, FLinkProperty& Out)
{
	if (!Property) return false;
	if (Property->HasAnyPropertyFlags(CPF_Deprecated)) return false;
	if (Property->GetBoolMetaData(TEXT("ObjectTreeGraphHidden"))) return false;   // ObjectTreeGraphConfig.cpp:97-100
	if (FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
	{
		if (!IsConnectableClass(Ctx, ObjectProperty->PropertyClass)) return false;
		Out.Property = Property;
		Out.ObjectProperty = ObjectProperty;
		Out.ArrayProperty = nullptr;
		Out.TargetClass = ObjectProperty->PropertyClass;
		return true;
	}
	if (FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
	{
		FObjectProperty* Inner = CastField<FObjectProperty>(ArrayProperty->Inner);
		if (!Inner || !IsConnectableClass(Ctx, Inner->PropertyClass)) return false;
		Out.Property = Property;
		Out.ObjectProperty = nullptr;
		Out.ArrayProperty = ArrayProperty;
		Out.TargetClass = Inner->PropertyClass;
		return true;
	}
	return false;
}

void GetLinkProperties(const FGraphContext& Ctx, UClass* Class, TArray<FLinkProperty>& Out)
{
	if (!Class) return;
	for (TFieldIterator<FProperty> It(Class); It; ++It)
	{
		FLinkProperty Link;
		if (MakeLinkProperty(Ctx, *It, Link))
		{
			Out.Add(Link);
		}
	}
}

bool IsLinkProperty(const FGraphContext& Ctx, const FProperty* Property)
{
	FLinkProperty Link;
	return MakeLinkProperty(Ctx, const_cast<FProperty*>(Property), Link);
}

bool FindLinkProperty(const FGraphContext& Ctx, UObject* Parent, const FString& Name, FLinkProperty& Out, FString& Error)
{
	if (!Parent)
	{
		Error = TEXT("parent is required");
		return false;
	}
	TArray<FLinkProperty> Links;
	GetLinkProperties(Ctx, Parent->GetClass(), Links);
	for (const FLinkProperty& Link : Links)
	{
		if (Link.Property->GetName().Equals(Name, ESearchCase::IgnoreCase))
		{
			Out = Link;
			return true;
		}
	}
	FString Available;
	for (const FLinkProperty& Link : Links)
	{
		Available += (Available.IsEmpty() ? TEXT("") : TEXT(", ")) + Link.Property->GetName() + (Link.IsArray() ? TEXT("[]") : TEXT(""));
	}
	Error = FString::Printf(TEXT("'%s' is not a connectable property of %s (available: %s)"),
		*Name, *Parent->GetClass()->GetName(), Available.IsEmpty() ? TEXT("none") : *Available);
	return false;
}

// ============================================================================
// Node bookkeeping
// ============================================================================

void CollectGraphObjects(const FGraphContext& Ctx, TArray<UObject*>& Out)
{
	IObjectTreeGraphRootObject* Root = AsRootObject(Ctx.RootAsset);
	if (!Root) return;
	TSet<UObject*> Objects;
	Root->GetConnectableObjects(Ctx.GraphName, Objects);
	for (UObject* Object : Objects)
	{
		if (Object) Out.AddUnique(Object);
	}
}

void GetChildLinks(const FGraphContext& Ctx, UObject* Parent, TArray<FChildLink>& Out)
{
	if (!Parent) return;
	TArray<FLinkProperty> Links;
	GetLinkProperties(Ctx, Parent->GetClass(), Links);
	for (const FLinkProperty& Link : Links)
	{
		if (Link.ObjectProperty)
		{
			FChildLink Child;
			Child.PropertyName = Link.Property->GetName();
			Child.Child = Link.ObjectProperty->GetObjectPropertyValue_InContainer(Parent);
			Out.Add(Child);
		}
		else if (Link.ArrayProperty)
		{
			FScriptArrayHelper Helper(Link.ArrayProperty, Link.ArrayProperty->ContainerPtrToValuePtr<void>(Parent));
			FObjectProperty* Inner = CastFieldChecked<FObjectProperty>(Link.ArrayProperty->Inner);
			for (int32 Index = 0; Index < Helper.Num(); ++Index)
			{
				FChildLink Child;
				Child.PropertyName = Link.Property->GetName();
				Child.Index = Index;
				Child.Child = Inner->GetObjectPropertyValue(Helper.GetRawPtr(Index));
				Out.Add(Child);
			}
		}
	}
}

void CollectReachableObjects(const FGraphContext& Ctx, TArray<UObject*>& Out)
{
	CollectGraphObjects(Ctx, Out);
	TArray<UObject*> Pending;
	Pending.Add(Ctx.RootAsset);
	Pending.Append(Out);
	TSet<UObject*> Visited;
	while (Pending.Num() > 0)
	{
		UObject* Current = Pending.Pop(EAllowShrinking::No);
		if (!Current || Visited.Contains(Current)) continue;
		Visited.Add(Current);
		TArray<FChildLink> Children;
		GetChildLinks(Ctx, Current, Children);
		for (const FChildLink& Child : Children)
		{
			if (Child.Child && Child.Child != Ctx.RootAsset)
			{
				Out.AddUnique(Child.Child);
				Pending.Add(Child.Child);
			}
		}
	}
}

FString GetObjectId(const UObject* Object)
{
	return Object ? Object->GetName() : FString();
}

bool IsRegistered(const FGraphContext& Ctx, const UObject* Object)
{
	TArray<UObject*> Objects;
	CollectGraphObjects(Ctx, Objects);
	return Objects.Contains(const_cast<UObject*>(Object));
}

UObject* FindGraphObject(const FGraphContext& Ctx, const FString& Id)
{
	const FString Trimmed = Id.TrimStartAndEnd();
	if (Trimmed.IsEmpty()) return nullptr;
	if (Trimmed.Equals(TEXT("root"), ESearchCase::IgnoreCase) || Trimmed == Ctx.RootAsset->GetPathName())
	{
		return Ctx.RootAsset;
	}
	TArray<UObject*> Objects;
	CollectReachableObjects(Ctx, Objects);
	for (UObject* Object : Objects)
	{
		if (Object->GetName().Equals(Trimmed, ESearchCase::IgnoreCase) || Object->GetPathName() == Trimmed)
		{
			return Object;
		}
	}
	return nullptr;
}

UObject* CreateGraphObject(const FGraphContext& Ctx, UClass* Class, int32 X, int32 Y)
{
	IObjectTreeGraphRootObject* Root = AsRootObject(Ctx.RootAsset);
	if (!Root || !Class) return nullptr;
	// FObjectTreeGraphSchemaAction_NewNode::CreateObject (ObjectTreeGraphSchema.cpp:1534-1537)
	UObject* Object = NewObject<UObject>(Ctx.RootAsset, Class, NAME_None, RF_Transactional);
	Root->AddConnectableObject(Ctx.GraphName, Object);   // Modify() on the asset inside
	if (IObjectTreeGraphObject* GraphObject = Cast<IObjectTreeGraphObject>(Object))
	{
		GraphObject->OnGraphNodeMoved(Ctx.GraphName, X, Y, false);
	}
	return Object;
}

bool SetLink(UObject* Parent, const FLinkProperty& Link, UObject* Child, TOptional<int32> Index, bool bInsert, FString& Error)
{
	if (!Parent || !Link.Property)
	{
		Error = TEXT("invalid link");
		return false;
	}
	if (Child && Link.TargetClass && !Child->GetClass()->IsChildOf(Link.TargetClass))
	{
		Error = FString::Printf(TEXT("%s expects a %s, got %s"), *Link.Property->GetName(), *Link.TargetClass->GetName(), *Child->GetClass()->GetName());
		return false;
	}
	// Every refusal happens before PreEditChange so a failed call never leaves an unmatched PreEditChange.
	if (Link.ArrayProperty && Index.IsSet())
	{
		FScriptArrayHelper RangeCheck(Link.ArrayProperty, Link.ArrayProperty->ContainerPtrToValuePtr<void>(Parent));
		if (Index.GetValue() < 0 || Index.GetValue() > RangeCheck.Num())
		{
			Error = FString::Printf(TEXT("index %d out of range for %s (size %d)"), Index.GetValue(), *Link.Property->GetName(), RangeCheck.Num());
			return false;
		}
	}
	// ObjectTreeGraphSchema.cpp:895-929
	Parent->PreEditChange(Link.Property);
	Parent->Modify();
	if (Link.ObjectProperty)
	{
		Link.ObjectProperty->SetObjectPropertyValue_InContainer(Parent, Child);
	}
	else
	{
		FScriptArrayHelper Helper(Link.ArrayProperty, Link.ArrayProperty->ContainerPtrToValuePtr<void>(Parent));
		FObjectProperty* Inner = CastFieldChecked<FObjectProperty>(Link.ArrayProperty->Inner);
		int32 Slot = INDEX_NONE;
		if (!Index.IsSet() || Index.GetValue() == Helper.Num())
		{
			Slot = Helper.AddValue();
		}
		else if (bInsert)
		{
			Helper.InsertValues(Index.GetValue(), 1);
			Slot = Index.GetValue();
		}
		else
		{
			Slot = Index.GetValue();
		}
		Inner->SetObjectPropertyValue(Helper.GetRawPtr(Slot), Child);
	}
	FPropertyChangedEvent Event(Link.Property, EPropertyChangeType::ValueSet);
	Parent->PostEditChangeProperty(Event);
	return true;
}

bool WouldCreateCycle(const FGraphContext& Ctx, UObject* Parent, UObject* Child)
{
	if (!Parent || !Child) return false;
	if (Parent == Child) return true;
	TArray<UObject*> Pending;
	Pending.Add(Child);
	TSet<UObject*> Visited;
	while (Pending.Num() > 0)
	{
		UObject* Current = Pending.Pop(EAllowShrinking::No);
		if (!Current || Visited.Contains(Current)) continue;
		Visited.Add(Current);
		TArray<FChildLink> Children;
		GetChildLinks(Ctx, Current, Children);
		for (const FChildLink& Link : Children)
		{
			if (Link.Child == Parent) return true;
			if (Link.Child) Pending.Add(Link.Child);
		}
	}
	return false;
}

int32 ClearLinksTo(const FGraphContext& Ctx, UObject* Node)
{
	if (!Node) return 0;
	TArray<UObject*> Owners;
	CollectReachableObjects(Ctx, Owners);
	Owners.AddUnique(Ctx.RootAsset);
	int32 Cleared = 0;
	for (UObject* Owner : Owners)
	{
		if (Owner == Node) continue;
		TArray<FLinkProperty> Links;
		GetLinkProperties(Ctx, Owner->GetClass(), Links);
		for (const FLinkProperty& Link : Links)
		{
			FString Error;
			if (Link.ObjectProperty)
			{
				if (Link.ObjectProperty->GetObjectPropertyValue_InContainer(Owner) == Node)
				{
					if (SetLink(Owner, Link, nullptr, TOptional<int32>(), false, Error)) ++Cleared;
				}
			}
			else if (Link.ArrayProperty)
			{
				FScriptArrayHelper Helper(Link.ArrayProperty, Link.ArrayProperty->ContainerPtrToValuePtr<void>(Owner));
				FObjectProperty* Inner = CastFieldChecked<FObjectProperty>(Link.ArrayProperty->Inner);
				for (int32 Index = 0; Index < Helper.Num(); ++Index)
				{
					if (Inner->GetObjectPropertyValue(Helper.GetRawPtr(Index)) == Node)
					{
						// Array slots are nulled, not removed, so sibling pin indices stay stable (editor parity).
						if (SetLink(Owner, Link, nullptr, Index, false, Error)) ++Cleared;
					}
				}
			}
		}
	}
	return Cleared;
}

bool RemoveGraphObject(const FGraphContext& Ctx, UObject* Node, int32& OutCleared, FString& Error)
{
	OutCleared = 0;
	if (!Node)
	{
		Error = TEXT("node is required");
		return false;
	}
	if (Node == Ctx.RootAsset)
	{
		Error = TEXT("the asset itself cannot be removed from its own graph");
		return false;
	}
	IObjectTreeGraphRootObject* Root = AsRootObject(Ctx.RootAsset);
	if (!Root)
	{
		Error = TEXT("asset does not own a node graph");
		return false;
	}
	const bool bRegistered = IsRegistered(Ctx, Node);
	Node->Modify();
	OutCleared = ClearLinksTo(Ctx, Node);
	if (bRegistered)
	{
		Root->RemoveConnectableObject(Ctx.GraphName, Node);   // Modify() on the asset inside
	}
	return true;
}

bool FindParentLink(const FGraphContext& Ctx, UObject* Node, UObject*& OutParent, FChildLink& OutLink)
{
	OutParent = nullptr;
	if (!Node) return false;
	TArray<UObject*> Owners;
	CollectReachableObjects(Ctx, Owners);
	Owners.Insert(Ctx.RootAsset, 0);
	for (UObject* Owner : Owners)
	{
		if (Owner == Node) continue;
		TArray<FChildLink> Children;
		GetChildLinks(Ctx, Owner, Children);
		for (const FChildLink& Link : Children)
		{
			if (Link.Child == Node)
			{
				OutParent = Owner;
				OutLink = Link;
				return true;
			}
		}
	}
	return false;
}

// ============================================================================
// Position / comment
// ============================================================================

bool GetNodePosition(const FGraphContext& Ctx, UObject* Node, int32& X, int32& Y)
{
	X = 0; Y = 0;
	IObjectTreeGraphObject* GraphObject = Cast<IObjectTreeGraphObject>(Node);
	if (!GraphObject) return false;
	GraphObject->GetGraphNodePosition(Ctx.GraphName, X, Y);
	return true;
}

bool SetNodePosition(const FGraphContext& Ctx, UObject* Node, int32 X, int32 Y)
{
	IObjectTreeGraphObject* GraphObject = Cast<IObjectTreeGraphObject>(Node);
	if (!GraphObject) return false;
	Node->Modify();
	GraphObject->OnGraphNodeMoved(Ctx.GraphName, X, Y, true);
	return true;
}

FString GetNodeComment(const FGraphContext& Ctx, UObject* Node)
{
	IObjectTreeGraphObject* GraphObject = Cast<IObjectTreeGraphObject>(Node);
	return GraphObject ? GraphObject->GetGraphNodeCommentText(Ctx.GraphName) : FString();
}

bool SetNodeComment(const FGraphContext& Ctx, UObject* Node, const FString& Comment)
{
	IObjectTreeGraphObject* GraphObject = Cast<IObjectTreeGraphObject>(Node);
	if (!GraphObject || !GraphObject->HasAnySupportFlags(Ctx.GraphName, EObjectTreeGraphObjectSupportFlags::CommentText)) return false;
	Node->Modify();
	GraphObject->OnUpdateGraphNodeCommentText(Ctx.GraphName, Comment);
	return true;
}

// ============================================================================
// Property staging
// ============================================================================

bool IsCameraParameterStruct(const FProperty* Property)
{
	const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
	if (!StructProperty || !StructProperty->Struct) return false;
	if (!StructProperty->Struct->GetName().EndsWith(TEXT("CameraParameter"))) return false;
	return StructProperty->Struct->FindPropertyByName(TEXT("Value")) != nullptr;
}

bool IsSettableProperty(const FGraphContext& Ctx, const FProperty* Property)
{
	if (!Property) return false;
	if (Property->HasAnyPropertyFlags(CPF_Deprecated | CPF_EditConst | CPF_Transient)) return false;
	if (!Property->HasAnyPropertyFlags(CPF_Edit)) return false;
	if (IsLinkProperty(Ctx, Property)) return false;
	return true;
}

bool StageEdit(const FGraphContext& Ctx, UClass* Class, UObject* Probe, const FString& PropertyName,
	const FString& SubProperty, const FString& Text, FStagedEdit& Out, FString& Error)
{
	Out = FStagedEdit();
	if (!Class || !Probe)
	{
		Error = TEXT("invalid staging probe");
		return false;
	}
	FProperty* Property = NeoLuaProperty::FindPropertyByName(Class, PropertyName);
	if (!Property)
	{
		Error = FString::Printf(TEXT("unknown property '%s' on %s (use camera_node_types() to inspect settable properties)"), *PropertyName, *Class->GetName());
		return false;
	}
	if (IsLinkProperty(Ctx, Property))
	{
		Error = FString::Printf(TEXT("'%s' is a node link; use connect()/disconnect() instead of configure()"), *Property->GetName());
		return false;
	}
	if (!IsSettableProperty(Ctx, Property))
	{
		Error = FString::Printf(TEXT("'%s' is not editable on %s"), *Property->GetName(), *Class->GetName());
		return false;
	}
	FProperty* Target = Property;
	void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Probe);
	FProperty* Inner = nullptr;
	if (IsCameraParameterStruct(Property))
	{
		const FStructProperty* StructProperty = CastFieldChecked<FStructProperty>(Property);
		const FString SubName = SubProperty.IsEmpty() ? TEXT("Value") : SubProperty;
		Inner = StructProperty->Struct->FindPropertyByName(FName(*SubName));
		if (!Inner || !(SubName.Equals(TEXT("Value"), ESearchCase::IgnoreCase) || SubName.Equals(TEXT("Variable"), ESearchCase::IgnoreCase)))
		{
			Error = FString::Printf(TEXT("camera parameter '%s' accepts 'value' or 'variable', not '%s'"), *Property->GetName(), *SubName);
			return false;
		}
		Target = Inner;
		ValuePtr = Inner->ContainerPtrToValuePtr<void>(ValuePtr);
	}
	else if (!SubProperty.IsEmpty())
	{
		Error = FString::Printf(TEXT("'%s' is not a camera parameter; pass a plain value"), *Property->GetName());
		return false;
	}
	FString ImportError;
	if (!NeoLuaProperty::SetPropertyValueFromStringSafe(Target, ValuePtr, Probe, Text, ImportError))
	{
		Error = FString::Printf(TEXT("invalid value for '%s': %s"), *PropertyName, *ImportError);
		return false;
	}
	// A camera parameter's Variable is a typed TObjectPtr (UVector3dCameraVariable for an
	// FVector3dCameraParameter, Core/CameraParameters.h:222). FObjectPropertyBase::ImportText_Internal
	// returns the buffer even when ParseObjectPropertyValue nulls the value on a bad cast or an
	// unresolved path (PropertyBaseObject.cpp:387-405), so the import "succeeds" with a null variable.
	// Refuse that here so a wrong-typed collection variable never silently unbinds the parameter.
	if (const FObjectPropertyBase* ObjectInner = CastField<FObjectPropertyBase>(Inner))
	{
		const FString Trimmed = Text.TrimStartAndEnd();
		const bool bClearing = Trimmed.IsEmpty() || Trimmed.Equals(TEXT("None"), ESearchCase::IgnoreCase);
		if (!bClearing && ObjectInner->GetObjectPropertyValue(ValuePtr) == nullptr)
		{
			const UObject* Given = FindObject<UObject>(nullptr, *Trimmed);
			const FString Expected = ObjectInner->PropertyClass ? ObjectInner->PropertyClass->GetName() : TEXT("CameraVariableAsset");
			if (Given)
			{
				Error = FString::Printf(TEXT("camera parameter '%s' expects a %s; '%s' is a %s (create the variable with type=\"%s\")"),
					*Property->GetName(), *Expected, *Trimmed, *Given->GetClass()->GetName(),
					*Expected.Replace(TEXT("CameraVariable"), TEXT("")));
			}
			else
			{
				Error = FString::Printf(TEXT("camera parameter '%s': variable '%s' could not be resolved as a %s"), *Property->GetName(), *Trimmed, *Expected);
			}
			return false;
		}
	}
	Out.Property = Property;
	Out.InnerProperty = Inner;
	Out.Text = Text;
	return true;
}

void ApplyEdits(UObject* Target, const TArray<FStagedEdit>& Edits)
{
	if (!Target || Edits.Num() == 0) return;
	Target->Modify();
	for (const FStagedEdit& Edit : Edits)
	{
		Target->PreEditChange(Edit.Property);
		void* ValuePtr = Edit.Property->ContainerPtrToValuePtr<void>(Target);
		FProperty* Leaf = Edit.Property;
		if (Edit.InnerProperty)
		{
			ValuePtr = Edit.InnerProperty->ContainerPtrToValuePtr<void>(ValuePtr);
			Leaf = Edit.InnerProperty;
		}
		FString ImportError;
		NeoLuaProperty::SetPropertyValueFromStringSafe(Leaf, ValuePtr, Target, Edit.Text, ImportError);
		FPropertyChangedEvent Event(Edit.Property, EPropertyChangeType::ValueSet);
		Target->PostEditChangeProperty(Event);
	}
}

FString ExportPropertyText(const FProperty* Property, const void* ValuePtr)
{
	FString Text;
	if (Property && ValuePtr)
	{
		Property->ExportTextItem_Direct(Text, ValuePtr, nullptr, nullptr, PPF_None);
	}
	return Text;
}

// ============================================================================
// Build
// ============================================================================

FString BuildStatusName(ECameraBuildStatus Status)
{
	switch (Status)
	{
	case ECameraBuildStatus::Clean: return TEXT("Clean");
	case ECameraBuildStatus::CleanWithWarnings: return TEXT("CleanWithWarnings");
	case ECameraBuildStatus::WithErrors: return TEXT("WithErrors");
	case ECameraBuildStatus::Dirty: return TEXT("Dirty");
	}
	return TEXT("Unknown");
}

FString BuildStatusName(const UObject* Asset)
{
	if (const IHasCameraBuildStatus* HasStatus = Cast<IHasCameraBuildStatus>(const_cast<UObject*>(Asset)))
	{
		return BuildStatusName(HasStatus->GetBuildStatus());
	}
	return TEXT("Unknown");
}

FBuildOutcome BuildAsset(UObject* Asset)
{
	using namespace UE::Cameras;
	FBuildOutcome Outcome;
	if (!Asset)
	{
		Outcome.Error = TEXT("asset is no longer valid");
		return Outcome;
	}
	UCameraRigAsset* Rig = Cast<UCameraRigAsset>(Asset);
	UCameraAsset* Camera = Cast<UCameraAsset>(Asset);
	UCameraShakeAsset* Shake = Cast<UCameraShakeAsset>(Asset);
	if (!Rig && !Camera && !Shake)
	{
		Outcome.Error = FString::Printf(TEXT("%s is not buildable"), *Asset->GetPathName());
		return Outcome;
	}
	Asset->Modify();
	FCameraBuildLog Log;
#if UE_VERSION_OLDER_THAN(5, 8, 0)
	// 5.6-5.7: BuildCameraRig(FCameraBuildLog&) (UE_5.7 CameraRigAsset.h:113, CameraAsset.h:120, CameraShakeAsset.h:67)
	if (Rig) Rig->BuildCameraRig(Log);
	else if (Camera) Camera->BuildCamera(Log);
	else if (Shake) Shake->BuildCameraShake(Log);
#else
	// 5.8: FCameraBuildContext(FCameraBuildLog&, ECameraBuildReason) (Build/CameraBuildContext.h:25-33)
	FCameraBuildContext Context(Log, ECameraBuildReason::UserAction);
	if (Rig) Rig->BuildCameraRig(Context);
	else if (Camera) Camera->BuildCamera(Context);
	else if (Shake) Shake->BuildCameraShake(Context);
#endif
	for (const FCameraBuildLogMessage& Message : Log.GetMessages())
	{
		FBuildMessage Out;
		switch (Message.Severity)
		{
		case EMessageSeverity::Error: Out.Severity = TEXT("error"); break;
		case EMessageSeverity::Warning:
		case EMessageSeverity::PerformanceWarning: Out.Severity = TEXT("warning"); break;
		default: Out.Severity = TEXT("info"); break;
		}
		Out.Text = Message.Text.ToString();
		Out.ObjectPath = Message.Object ? Message.Object->GetPathName() : FString();
		Outcome.Messages.Add(Out);
	}
	Outcome.Status = BuildStatusName(Asset);
	Outcome.bOk = !Log.HasErrors();
	if (!Outcome.bOk)
	{
		Outcome.Error = TEXT("build reported errors");
	}
	return Outcome;
}

// ============================================================================
// Actors
// ============================================================================

AActor* PlaceActorWithFactory(const TCHAR* FactoryPath, UObject* Asset, UWorld* World, const FTransform& Transform, FString& Error)
{
	if (!World || !World->GetCurrentLevel())
	{
		Error = TEXT("no editor world");
		return nullptr;
	}
	UClass* FactoryClass = FindEditorClass(FactoryPath);
	if (!FactoryClass || !FactoryClass->IsChildOf(UActorFactory::StaticClass()))
	{
		Error = UnsupportedReason(FactoryPath, TEXT("5.6"));
		return nullptr;
	}
	UActorFactory* Factory = NewObject<UActorFactory>(GetTransientPackage(), FactoryClass, NAME_None, RF_Transient);
	FText Reason;
	if (!Factory->CanCreateActorFrom(FAssetData(Asset), Reason))
	{
		Error = Reason.ToString();
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transactional;
	// UActorFactory::CreateActor (Engine/Source/Editor/UnrealEd/Classes/ActorFactories/ActorFactory.h:65) runs
	// PreSpawnActor/SpawnActor/PostSpawnActor; SpawnActor binds CameraReference/CameraRigReference
	// (GameplayCameraActorFactory.cpp:29-40, GameplayCameraRigActorFactory.cpp:29-40).
	AActor* Actor = Factory->CreateActor(Asset, World->GetCurrentLevel(), Transform, Params);
	if (!Actor)
	{
		Error = FString::Printf(TEXT("%s::CreateActor returned null"), *FactoryClass->GetName());
	}
	return Actor;
}

UGameplayCameraComponentBase* FindCameraComponent(AActor* Actor)
{
	return Actor ? Actor->FindComponentByClass<UGameplayCameraComponentBase>() : nullptr;
}

FString GetComponentAssetPath(const UGameplayCameraComponentBase* Component, FString& OutKind)
{
	OutKind.Empty();
	if (const UGameplayCameraComponent* CameraComponent = Cast<UGameplayCameraComponent>(Component))
	{
		OutKind = TEXT("camera_asset");
		const UCameraAsset* Asset = CameraComponent->CameraReference.GetCameraAsset();
		return Asset ? Asset->GetPathName() : FString();
	}
	if (const UGameplayCameraRigComponent* RigComponent = Cast<UGameplayCameraRigComponent>(Component))
	{
		OutKind = TEXT("camera_rig");
		const UCameraRigAsset* Rig = RigComponent->CameraRigReference.GetCameraRig();
		return Rig ? Rig->GetPathName() : FString();
	}
	return FString();
}

// ============================================================================
// PIE readback
// ============================================================================

bool IsActiveRigReadbackSupported()
{
#if UE_VERSION_OLDER_THAN(5, 7, 0)
	// FRootCameraNodeEvaluator::GetActiveCameraRigInfo has no export macro in 5.6 (UE_5.6 RootCameraNode.h:134).
	return false;
#else
	return true;
#endif
}

static FString LayerName(ECameraRigLayer Layer)
{
	if (const UEnum* Enum = StaticEnum<ECameraRigLayer>())
	{
		return Enum->GetNameStringByValue(static_cast<int64>(Layer));
	}
	return FString();
}

static void ReadHost(IGameplayCameraSystemHost* Host, FHostReadback& Out)
{
	using namespace UE::Cameras;
	Out.bHasCameraSystem = Host && Host->HasCameraSystem();
	if (!Out.bHasCameraSystem) return;
	TSharedPtr<FCameraSystemEvaluator> Evaluator = Host->GetCameraSystemEvaluator();
	if (!Evaluator.IsValid()) return;
	Out.ContextCount = Evaluator->GetEvaluationContextStack().NumContexts();
	const FCameraSystemEvaluationResult& Result = Evaluator->GetEvaluatedResult();
	Out.bEvaluatedValid = Result.bIsValid;
	Out.EvaluatedLocation = Result.CameraPose.GetLocation();
	Out.EvaluatedRotation = FRotator(Result.CameraPose.GetRotation());
	Out.EvaluatedFieldOfView = Result.CameraPose.GetFieldOfView();
#if !UE_VERSION_OLDER_THAN(5, 7, 0)
	FRootCameraNodeEvaluator* RootEvaluator = Evaluator->GetRootNodeEvaluator();
	if (RootEvaluator && RootEvaluator->HasAnyActiveCameraRig())
	{
		FCameraRigEvaluationInfo Info;
		RootEvaluator->GetActiveCameraRigInfo(Info);
		Out.bHasActiveRig = Info.CameraRig != nullptr || Info.InstanceID.IsValid();
		Out.ActiveRig = Info.CameraRig ? Info.CameraRig->GetPathName() : FString();
		Out.ActiveLayer = LayerName(Info.InstanceID.GetLayer());
		Out.bInstanceValid = Info.InstanceID.IsValid();
		if (Info.EvaluationContext.IsValid() && Info.EvaluationContext->GetCameraAsset())
		{
			Out.ActiveCameraAsset = Info.EvaluationContext->GetCameraAsset()->GetPathName();
		}
		if (Info.LastResult)
		{
			Out.bActivePoseValid = Info.LastResult->bIsValid;
			Out.ActiveLocation = Info.LastResult->CameraPose.GetLocation();
			Out.ActiveRotation = FRotator(Info.LastResult->CameraPose.GetRotation());
			Out.ActiveFieldOfView = Info.LastResult->CameraPose.GetFieldOfView();
			Out.ActiveFocalLength = Info.LastResult->CameraPose.GetFocalLength();
			Out.ActiveTargetDistance = Info.LastResult->CameraPose.GetTargetDistance();
		}
	}
#endif
}

static bool ActorMatchesFilter(const AActor* Actor, const FString& Filter)
{
	if (Filter.IsEmpty() || !Actor) return Filter.IsEmpty();
	return Actor->GetName().Equals(Filter, ESearchCase::IgnoreCase)
		|| Actor->GetActorNameOrLabel().Equals(Filter, ESearchCase::IgnoreCase)
		|| Actor->GetPathName() == Filter;
}

FActiveRigReadback ReadActiveRigs(const TOptional<int32>& PIEInstance, int32 PlayerIndex, const FString& ActorFilter)
{
	FActiveRigReadback Readback;
	Readback.bSupported = IsActiveRigReadbackSupported();
	UWorld* World = UE::NeoStack::Playtest::ResolvePIEWorld(PIEInstance);
	if (!World)
	{
		Readback.Error = TEXT("No active Play In Editor session. Call playtest_start() first.");
		return Readback;
	}
	APlayerController* PlayerController = UGameplayStatics::GetPlayerController(World, PlayerIndex);
	Readback.PlayerController = PlayerController ? PlayerController->GetName() : FString();
	IGameplayCameraSystemHost* ActiveHost = nullptr;
#if !UE_VERSION_OLDER_THAN(5, 8, 0)
	// IGameplayCameraSystemHost::FindActiveHost is exported from 5.8 (IGameplayCameraSystemHost.h:58).
	if (PlayerController)
	{
		ActiveHost = IGameplayCameraSystemHost::FindActiveHost(PlayerController);
	}
#endif
	TSet<IGameplayCameraSystemHost*> Seen;
	auto AddHost = [&](IGameplayCameraSystemHost* Host, UObject* HostObject, const TCHAR* HostType, const AActor* Owner)
	{
		if (!Host || !HostObject || Seen.Contains(Host)) return;
		Seen.Add(Host);
		FHostReadback Entry;
		Entry.HostPath = HostObject->GetPathName();
		Entry.HostType = HostType;
		Entry.OwnerActor = Owner ? Owner->GetActorNameOrLabel() : FString();
		Entry.bActiveForPlayer = (ActiveHost != nullptr && ActiveHost == Host);
		ReadHost(Host, Entry);
		Readback.Hosts.Add(MoveTemp(Entry));
	};
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Actor = *It;
		if (!ActorMatchesFilter(Actor, ActorFilter)) continue;
		TInlineComponentArray<UGameplayCameraComponentBase*> CameraComponents;
		Actor->GetComponents(CameraComponents);
		for (UGameplayCameraComponentBase* Component : CameraComponents)
		{
			AddHost(Cast<IGameplayCameraSystemHost>(Component), Component, TEXT("component"), Actor);
		}
		if (AGameplayCameraSystemActor* SystemActor = Cast<AGameplayCameraSystemActor>(Actor))
		{
			UGameplayCameraSystemComponent* SystemComponent = SystemActor->GetCameraSystemComponent();
			AddHost(Cast<IGameplayCameraSystemHost>(SystemComponent), SystemComponent, TEXT("system_actor"), Actor);
		}
	}
	if (PlayerController && PlayerController->PlayerCameraManager && ActorFilter.IsEmpty())
	{
		APlayerCameraManager* Manager = PlayerController->PlayerCameraManager;
		AddHost(Cast<IGameplayCameraSystemHost>(Manager), Manager, TEXT("camera_manager"), Manager);
	}
	Readback.bOk = true;
	return Readback;
}

FString UnsupportedReason(const TCHAR* Feature, const TCHAR* MinVersion)
{
	return FString::Printf(TEXT("unsupported: %s is not available in this engine (Gameplay Cameras %s+ with the GameplayCamerasEditor module loaded)"),
		Feature, MinVersion);
}

} // namespace NSAIGameplayCameras

#endif // WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
