// ReSharper disable CppMemberFunctionMayBeConst
#include "ArtilleryDispatch.h"
#include "FArtilleryGun.h"
#include "RequestRouter.h"
#include "ABarragePlayerController.h"
#include "Engine/GameInstance.h"
#include "GameFramework/GameState.h"
#include <FTEntityFinalTickResolver.h>
#include <FTGunFinalTickResolver.h>
#include <FTJumpTimer.h>
#include "imgui.h"

#include "InventoryDispatch.h"
// #ifdef WITH_EDITOR
// #include "Editor.h"
// #endif
#include "FTApplyForceOnExpire.h"
#include "LocomotionParams.h"
#include "FTProjectileFinalTickResolver.h"
#include "ModularGameplayTags.h"
#include "NiagaraParticleDispatch.h"
#include "StaticAssetLoader.h"
#include "Threads/FArtilleryStateTreesThread.h"
#include "Threads/FArtilleryTicklitesThread.h"

bool UArtilleryDispatch::RegistrationImplementation()
{
#if WITH_EDITOR
	ArtilleryDebugger = MakeShared<class ArtilleryDebugger>();
#endif
	
	GameplayTagContainerToDataMapping.Init();
	UE_LOG(LogTemp, Warning, TEXT("ArtilleryDispatch:Subsystem: Online"));
	RequestRouter = MakeShareable(new FRequestRouter());
	TransformUpdateQueue = BarrageDispatch->GameTransformPump;
	ArtilleryAsyncWorldSim.CablingControlStream = InputStreamECS->getNewStreamConstruct(APlayer::CABLE);
	ArtilleryAsyncWorldSim.BristleconeControlStream = InputStreamECS->getNewStreamConstruct(APlayer::ECHO);
	UE_LOG(LogTemp, Warning, TEXT("ArtilleryDispatch:Subsystem: World beginning play"));
	// getting input from Bristle
	UseNetworkInput.store(true);
	UBristleconeWorldSubsystem* NetworkAndControls = GetWorld()->GetSubsystem<UBristleconeWorldSubsystem>();
	HoldOpen = BarrageDispatch->JoltGameSim;
	ArtilleryTicklitesWorker_LockstepToWorldSim.DispatchOwner = this;
	ArtilleryTicklitesWorker_LockstepToWorldSim.StartTicklitesApply = StartTicklitesApply;
	ArtilleryTicklitesWorker_LockstepToWorldSim.StartTicklitesSim = StartTicklitesSim;
	ArtilleryTicklitesWorker_LockstepToWorldSim.RequestRouter = RequestRouter;
	ArtilleryAIWorker_LockstepToWorldSim.DispatchOwner = this;
	ArtilleryAIWorker_LockstepToWorldSim.RunAheadStateTrees = StartRunAhead;
	ArtilleryAIWorker_LockstepToWorldSim.EnemyRegisterHook = EnemyRegisterHook;
	ArtilleryAIWorker_LockstepToWorldSim.RequestRouter = RequestRouter;
	ArtilleryAsyncWorldSim.RequestRouter = RequestRouter;
	ArtilleryAsyncWorldSim.StartTicklitesApply = StartTicklitesApply;
	ArtilleryAsyncWorldSim.StartTicklitesSim = StartTicklitesSim;
	ArtilleryAsyncWorldSim.StartRunAhead = StartRunAhead;
	ArtilleryAsyncWorldSim.PostRunFrameProcessingLoop = PostRunFrameProcessingLoop;
	ArtilleryAsyncWorldSim.InputRingBuffer = MakeShareable(new PacketQ(256));
	UCablingWorldSubsystem* DirectLocalInputSystem = GetWorld()->GetSubsystem<UCablingWorldSubsystem>();
	ArtilleryAsyncWorldSim.InputSwapSlot = MakeShareable(new IncQ(256));
	DirectLocalInputSystem->DestructiveChangeLocalOutboundQueue(ArtilleryAsyncWorldSim.InputSwapSlot);
	ArtilleryAsyncWorldSim.ContingentInputECSLinkage = InputStreamECS;

	//IF YOU REMOVE THIS. EVERYTHING EXPLODE. IN A BAD WAY.
	//TARRAY IS A VALUE TYPE. SO IS TRIPLEBUFF I THINK.
	RequestorQueue_Abilities_TripleBuffer = MakeShareable(new BufferedEvents());
	ArtilleryAsyncWorldSim.RequestorQueue_Abilities_TripleBuffer = RequestorQueue_Abilities_TripleBuffer;

	RequestorQueue_Locomos = MakeShareable(new BufferedMoveEvents());
	//OH BOY. REFERENCE TIME. GWAHAHAHA.
	ArtilleryAsyncWorldSim.Locomos_BufferNotThreadSafe = RequestorQueue_Locomos;
	
	GunToFiringFunctionMapping = MakeShareable(new TMap<FGunKey, FArtilleryFireGunFromDispatch>());
	GunToFiringFunctionMapping->Empty();
	ThreadSetup();

	WorldSim_Thread->Create(&ArtilleryAsyncWorldSim, TEXT("ARTILLERY_WORLDSIM_ONLINE."));
	WorldSim_AI_Thread->Create(&ArtilleryAIWorker_LockstepToWorldSim, TEXT("ARTILLERY_AISIM_ONLINE."));
	Ticklite_Thread->Create(&ArtilleryTicklitesWorker_LockstepToWorldSim,TEXT("ARTILLERY_TICKLITES_ONLINE."));
	//Inventory is obligated to exist by now, because it depends on artillery.
	Inventory = GetWorld()->GetSubsystem<UInventoryDispatch>();
	// In the editor we can listen to pausing and resuming to flip a bool on the artillery async world sim runner
// #if WITH_EDITOR
// 	FEditorDelegates::PausePIE.AddWeakLambda(this, [this](bool bIsSimulating) 
// 	{
// 		if (!bIsSimulating) 
// 		{
// 			ArtilleryAsyncWorldSim.bPaused = true;
// 			UE_LOG(LogTemp, Log, TEXT("Pausing artillery sim from unreal being paused"))
// 		}
// 	});
// 	FEditorDelegates::ResumePIE.AddWeakLambda(this, [this](bool bIsSimulating) 
// 	{
// 	if (!bIsSimulating) 
// 	{
// 		ArtilleryAsyncWorldSim.bPaused = false;
// 		UE_LOG(LogTemp, Log, TEXT("Unpausing artillery sim from unreal being unpaused"))
// 	}
// });
// #endif
	
	return true;
}

void UArtilleryDispatch::StoreArtilleryState(FArtilleryDataBuffer& State)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UArtilleryDispatch::StoreArtilleryState)
	
	auto& DispatchStateStruct = State.GenericData.Emplace_GetRef(TInstancedStruct<FArtilleryGenericData>::Make<FArtilleryDispatchState>({}));
	FArtilleryDispatchState& StateStruct = DispatchStateStruct.GetMutable<FArtilleryDispatchState>();
	
	
	StateStruct.AttributeSetToDataMapping.Reserve(AttributeSetToDataMapping.size());
	AttributeSetToDataMapping.cvisit_all([&](const std::pair<FSkeletonKey, AttrMapPtr>& Pair)
	{
		if (ensure(Pair.second))
		{
			AttributeMap* NewAttributeMap = new AttributeMap();
			NewAttributeMap->Reserve(Pair.second->Num());
			for (auto& [Key, OldPtr] : *Pair.second)
			{
				if (OldPtr)
				{
							
					NewAttributeMap->Emplace(Key, MakeShared<FConservedAttributeData>(*OldPtr));
				}
				else
				{
					NewAttributeMap->Emplace(Key, nullptr);
				}
			}
					
			StateStruct.AttributeSetToDataMapping.Emplace(Pair.first, MakeShareable(NewAttributeMap));
		}
	});
	
	StateStruct.IdentSetToDataMapping.Reserve(IdentSetToDataMapping.size());
	IdentSetToDataMapping.cvisit_all([&](const std::pair<FSkeletonKey, IdMapPtr>& Pair)
	{
		if (ensure(Pair.second))
		{
			IdentityMap* NewIdentityMap = new IdentityMap();
			NewIdentityMap->Reserve(Pair.second->Num());
			for (auto& [Key, OldPtr] : *Pair.second)
			{
				if (OldPtr)
				{
							
					NewIdentityMap->Emplace(Key, MakeShared<FConservedAttributeKey>(*OldPtr));
				}
				else
				{
					NewIdentityMap->Emplace(Key, nullptr);
				}
			}
					
			StateStruct.IdentSetToDataMapping.Emplace(Pair.first, MakeShareable(NewIdentityMap));
		}
	});
	
	StateStruct.GunToFiringFunctionMapping = *GunToFiringFunctionMapping;
	StateStruct.KeyToControlliteMapping = KeyToControlliteMapping;
	StateStruct.VectorSetToDataMapping = VectorSetToDataMapping;
	StateStruct.PlayersControlStreamMap = PlayersControlStreamMap;
}

void UArtilleryDispatch::LoadArtilleryState(const FArtilleryDataBuffer& State)
{
	const TInstancedStruct<FArtilleryGenericData>* FoundStateStruct = State.GenericData.FindByPredicate(
		[](const TInstancedStruct<FArtilleryGenericData>& Value) { return Value.GetScriptStruct() == FArtilleryDispatchState::StaticStruct(); });
	
	if (!ensure(FoundStateStruct))
	{
		return;
	}
	
	const FArtilleryDispatchState* StateStruct = FoundStateStruct->GetPtr<FArtilleryDispatchState>();
	if (ensure(StateStruct))
	{
		for (auto& [Key, Attributes] : StateStruct->AttributeSetToDataMapping)
		{
			AttributeSetToDataMapping.emplace(Key, MakeShared<AttributeMap>(*Attributes));
		}
		
		for (auto& [Key, Identity] : StateStruct->IdentSetToDataMapping)
		{
			IdentSetToDataMapping.emplace(Key, MakeShared<IdentityMap>(*Identity));
		}
		
		*GunToFiringFunctionMapping = StateStruct->GunToFiringFunctionMapping;
		KeyToControlliteMapping = StateStruct->KeyToControlliteMapping;
		VectorSetToDataMapping = StateStruct->VectorSetToDataMapping;
		PlayersControlStreamMap = StateStruct->PlayersControlStreamMap;
	}
}

void UArtilleryDispatch::SetupNewPlayer(AActor* Player)
{
	// Stubbed: full implementation requires per-player Bristlecone networking (DeltaDelta port).
	// See PatchSalvage/rollback_integration.patch for the verbatim body.
	UE_LOG(LogTemp, Warning, TEXT("SetupNewPlayer called but per-player networking not yet ported"));
}

//Place at the end of the latest initialization-like phase.
void UArtilleryDispatch::REGISTER_ENTITY_FINAL_TICK_RESOLVER(const ActorKey& Self)
{
	StructureFullTL(Ticklite, EntityFinalTickResolver, TLEntityFinalTickResolver, Self);
	this->RequestAddTicklite(Ticklite, FINAL_TICK_RESOLVE);
}


void UArtilleryDispatch::REGISTER_GUN_FINAL_TICK_RESOLVER(const FGunKey& Self, const FArtilleryGun* ExistCheck)
{
	StructureFullTL(Ticklite, GunFinalTickResolver, TLGunFinalTickResolver, Self, ExistCheck);
	this->RequestAddTicklite(Ticklite, FINAL_TICK_RESOLVE);
}

void UArtilleryDispatch::INITIATE_JUMP_TIMER(const FSkeletonKey& Self)
{
	StructureFullTL(Ticklite, TL_JumpTimer, FTJumpTimer, Self);
	this->RequestAddTicklite(Ticklite, Normal);
}

//TODO: switch bop to use a deadliner!!!!
void UArtilleryDispatch::Bop(FSkeletonKey Target, uint16 TicksFromNow, FVector ForceAppliedOnce, PhysicsInputType ForceType)
{
	StructureFullTL(Ticklite, TL_Bop, FTDelayedForce, Target, ForceAppliedOnce, TicksFromNow, ForceType);
	this->RequestAddTicklite(Ticklite, Normal);
}

void UArtilleryDispatch::SetProjectileDispatch(ITickHeavy* ReferenceToSubsystem)
{
	check(ArtilleryAsyncWorldSim.GetOrCreateGameSim())
	ArtilleryAsyncWorldSim.GetOrCreateGameSim()->SetProjectileDispatch(ReferenceToSubsystem);
}

void UArtilleryDispatch::SetParticleDispatch(ITickHeavy* ReferenceToSubsystem)
{
	check(ArtilleryAsyncWorldSim.GetOrCreateGameSim())
	ArtilleryAsyncWorldSim.GetOrCreateGameSim()->SetParticleDispatch(ReferenceToSubsystem);
}

void UArtilleryDispatch::SetSkeletalMeshDispatch(ITickHeavy* ReferenceToSubsystem)
{
	ArtilleryTicklitesWorker_LockstepToWorldSim.SkeletalMeshSystemPointer = ReferenceToSubsystem;
}

void UArtilleryDispatch::SetEventLogSystem(ITickHeavy* ReferenceToSubsystem)
{
	check(ArtilleryAsyncWorldSim.GetOrCreateGameSim())
	ArtilleryAsyncWorldSim.GetOrCreateGameSim()->SetEventLogDispatch(ReferenceToSubsystem);
}

//allows you to get tombstoned fibs.
FBLet UArtilleryDispatch::GetFBLetByObjectKey(FSkeletonKey Target, ArtilleryTime Now)
{
	UBarrageDispatch* PhysicsECSPillar = UWorld::GetSubsystem<UBarrageDispatch>(GetWorld());
	return PhysicsECSPillar ? PhysicsECSPillar->GetShapeRef(Target) : FBLet();
}

void UArtilleryDispatch::ThreadSetup()
{
	UBarrageDispatch* PhysicsECSPillar = GetWorld()->GetSubsystem<UBarrageDispatch>();
	if (PhysicsECSPillar)
	{
		PhysicsECSPillar->GrantClientFeed();
	}

	if (RequestRouter)
	{
		RequestRouter->Feed();
	}
}

void UArtilleryDispatch::FinishAndCleanupThreadsAndTicklites()
{
	IsReady = false;
	if (__IsWorldRecordFullyReady)
	{
		___LIVING->IsReady = false;
	}
	
	// IF the sim is running we NEED to wait for one simulation to finish. We cannot just randomly delete things ituses
	if (ArtilleryAsyncWorldSim.IsInitialized() && ArtilleryAsyncWorldSim.IsRunning())
	{
		if (ArtilleryAsyncWorldSim.bPaused == false)
		{
			// Pause the sim, then wait a bit for it to ACTUALLY be not running
			ArtilleryAsyncWorldSim.bPaused =true;
			if (!PostRunFrameProcessingLoop->Wait(FTimespan::FromSeconds(8.f)))
			{
				ensureMsgf(false, TEXT("UArtilleryDispatch::FinishAndCleanupThreadsAndTicklites PostRunFrameProcessingLoop wait timed out. "
						   "This means we did not correctly guess the sim is running or the frame took more than 8 entire seconds (very bad) unless it's during editor startup or a breakpoint."));
			}
		}
	}
	
	StartTicklitesSim->Trigger();
	ArtilleryAIWorker_LockstepToWorldSim.Stop();
	ArtilleryTicklitesWorker_LockstepToWorldSim.Stop();
	ArtilleryTicklitesWorker_LockstepToWorldSim.Exit();
	ArtilleryAIWorker_LockstepToWorldSim.Exit();
	StartTicklitesApply->Trigger();
	StartRunAhead->Trigger();
	PostRunFrameProcessingLoop->Trigger();
	//We have to wait on worldsim, but we actually can just hard kill ticklites.

	if (Ticklite_Thread.IsValid())
	{
		//otoh, we need to hard kill the ticklites, so far as I can tell, and keep rolling. This should actually generally
		//not proc.
		Ticklite_Thread->Kill();
		Ticklite_Thread.Reset();
	}
	if (WorldSim_AI_Thread.IsValid())
	{
		WorldSim_AI_Thread->Kill((true));
		WorldSim_AI_Thread.Reset();
	}
	ArtilleryAsyncWorldSim.Stop();
	ArtilleryAsyncWorldSim.Exit();

	//we save the world sim for last. this means we'll always have a thread to cycle the events, in case we miss our timing.
	if (WorldSim_Thread.IsValid())
	{
		//if we don't wait, this will crash when ECS facts are referenced. That's just... uh... the facts.
		WorldSim_Thread->Kill();
		WorldSim_Thread.Reset();
	}

	HoldOpen.Reset();
	GameplayTagContainerToDataMapping.Empty();
	
	if (RequestorQueue_Abilities_TripleBuffer)
	{
		RequestorQueue_Abilities_TripleBuffer->Reset();
	}
	if (RequestorQueue_Locomos)
	{
		RequestorQueue_Locomos->Empty();
	}
	if (GunToFiringFunctionMapping)
	{
		GunToFiringFunctionMapping->Empty();
	}
	
	AttributeSetToDataMapping.clear();
	IdentSetToDataMapping.clear();
	GameplayTagContainerToDataMapping.Empty();
	KeyToControlliteMapping.Empty();
	VectorSetToDataMapping.Empty();
	GunByKey.Empty();
}

void UArtilleryDispatch::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UOrdinatePillar>()->REGISTERLORD(OrdinateSeqKey, this, this);
	
	BarrageDispatch = Collection.InitializeDependency<UBarrageDispatch>();
	TransformDispatch = Collection.InitializeDependency<UTransformDispatch>();
	InputStreamECS = Collection.InitializeDependency<UCanonicalInputStreamECS>();
}

void UArtilleryDispatch::PostInitialize()
{
#if WITH_EDITOR
	if (ArtilleryDebugger.IsValid())
	{
		ArtilleryDebugger->Initialize(this);
	}
#endif
	Super::PostInitialize();
}

void UArtilleryDispatch::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
}

void UArtilleryDispatch::OnWorldEndPlay(UWorld& InWorld) {
	Super::OnWorldEndPlay(InWorld);
	
	// Why Endplay and not deinit?
	// If we trigger cleaning up the artillery worker threads on deinit they might race against other subsystems trying to destroy things in their deinit (barrage etc)  
	// In the future we might need a more explicit way of saying this must finish first
	FinishAndCleanupThreadsAndTicklites();
}

void UArtilleryDispatch::Deinitialize()
{
	Super::Deinitialize();
	
	// If the world never began play, it can't end play!
	if (!GetWorld()->HasBegunPlay()) 
	{
		FinishAndCleanupThreadsAndTicklites();
	}
}

AttrMapPtr UArtilleryDispatch::GetAttribSetShadowByObjectKey(const FSkeletonKey& Target, ArtilleryTime Now) const
{
	AttrMapPtr In;
	AttributeSetToDataMapping.visit(Target, [&In](auto& a) { In = a.second; });
	return In ? In : nullptr;
}

IdMapPtr UArtilleryDispatch::GetIdSetShadowByObjectKey(const FSkeletonKey& Target, ArtilleryTime Now) const
{
	IdMapPtr In;
	//->visit(Key, [&Tags](auto& a) { Tags = a.second; })
	IdentSetToDataMapping.visit(Target, [&In](auto& a) { In = a.second; });// ->find(Target, In);
	return In ? In : nullptr;
}

Attr3MapPtr UArtilleryDispatch::GetVectorSetShadowByObjectKey(const FSkeletonKey& Target, ArtilleryTime Now) const
{
	return VectorSetToDataMapping.FindChecked(Target);
}

//this approach is risky for determinism, because, again, the thread accumulator map's ordering is random.
//to fix this, we'll need to enforce orderings in a LOT of places OR sort by time then order by target, I think.
void UArtilleryDispatch::ProcessRequestRouterGameThread()
{
	if (__IsWorldRecordFullyReady && RequestRouter)
	{
		for (FRequestRouter::GameFeedMap& FeedMap : RequestRouter->GameThreadAcc)
		{
			TSharedPtr<FRequestRouter::GameThreadRequestQ> HoldOpenQueue;
			if (FeedMap.Queue && ((HoldOpenQueue = FeedMap.Queue)) && FeedMap.That != std::thread::id())
			//if there IS a thread.
			{
				FRequestGameThreadThing Request;
				while (HoldOpen && HoldOpenQueue->Dequeue(Request))
				{
					//PINPOINT: YAGAMETHREADBOYRUNNETHREQUESTSHERE
					switch (Request.GetType())
					{
					case ArtilleryRequestType::FireAGun:
						{
							// Guns have moved to the artillery thread! Good for them!!!
							// (FArtilleryBusyWorker::ProcessRequestRouterBusyWorkerThread)
							ensure(false);
						}
						break;
					// *****************
					// * Particle Handling
					// *****************
					case ArtilleryRequestType::ParticleSystemActivateOrDeactivate:
						{
							UNiagaraParticleDispatch* ParticleDispatch = GetWorld()->GetSubsystem<
								UNiagaraParticleDispatch>();
							FParticleID PID(Request.SourceOrSelf);
							if (Request.ActivateIfPossible)
							{
								ParticleDispatch->ActivateInternal(PID);
							}
							else
							{
								ParticleDispatch->DeactivateInternal(PID);
							}
						}
						break;
					case ArtilleryRequestType::SpawnParticleSystemAttached:
						{
							FSkeletonKey AttachToKey = Request.SourceOrSelf;

							if (Request.ActivateIfPossible)
							{
								UArtilleryProjectileDispatch* ProjectileDispatch = GetWorld()->GetSubsystem<
									UArtilleryProjectileDispatch>();
								TWeakObjectPtr<USceneComponent> SceneComp = ProjectileDispatch->
									GetSceneComponentForProjectile(Request.SourceOrSelf);
								if (SceneComp.IsValid())
								{
									FBoneKey AttachToAsBoneKey = MAKE_BONEKEY(SceneComp.Get());

									TransformDispatch->RegisterSceneCompToShadowTransform(
										AttachToAsBoneKey, SceneComp.Get());
									AttachToKey = AttachToAsBoneKey;
								}
							}

							UNiagaraParticleDispatch* ParticleDispatch = GetWorld()->GetSubsystem<
								UNiagaraParticleDispatch>();
							[[maybe_unused]] FParticleID PID = ParticleDispatch->SpawnAttachedNiagaraSystem(
								*Request.ThingName.ToString(),
								AttachToKey,
								NAME_None,
								EAttachLocation::Type::SnapToTarget);
						}
						break;
					case ArtilleryRequestType::GetAnUnboundGun:
						{
							// Guns have moved to the artillery thread! Good for them!!!
							// (FArtilleryBusyWorker::ProcessRequestRouterBusyWorkerThread)
							ensure(false);						
						}
						break;
					case ArtilleryRequestType::SpawnParticleSystemAtLocation:
						{
						UWorld* World = GetWorld();
						if (!World) break;

						UNiagaraParticleDispatch* ParticleDispatch = World->GetSubsystem<UNiagaraParticleDispatch>();

						if (!IsValid(ParticleDispatch))
						{
							break;
						}

						if (Request.ThingName.IsNone())
						{
							break;
						}
						FString AssetPath = Request.ThingName.ToString();

						[[maybe_unused]] FParticleID PID = ParticleDispatch->SpawnFixedNiagaraSystem(
							AssetPath,
							Request.ThingVector,
							Request.ThingRotator,
							FVector(1.0f));
					}
						break;
					// *****************
					// * Mesh Handling
					// *****************
					case ArtilleryRequestType::SpawnInstancedStaticMesh:
						{
							UArtilleryProjectileDispatch* ProjectileDispatch = GetWorld()->GetSubsystem<
								UArtilleryProjectileDispatch>();
							ProjectileDispatch->CreateProjectileInstance(
								Request.SourceOrSelf,
								Request.Gun,
								Request.ThingName,
								FTransform(Request.ThingVector),
								Request.ThingVector3,
								Request.ThingVector2.X,
								true,
								true,
								Request.Layer,
								Request.CanExpire,
								Request.TicksDuration,
								Request.WithPhysicsIfApplicable);
							AddTagToEntity(Request.SourceOrSelf, InitState_GameplayReady);
						}
						break;
					default:
						UE_LOG(
							LogTemp,
							Fatal,
							TEXT(
								"ArtilleryDispatch::ProcessRequestRouterGameThread: Received Request Router request for unimplemented request type: [%d]. Skipping, but this should never happen."
							),
							Request.GetType());
					}
				}
			}
		}
	}
}

void UArtilleryDispatch::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
#ifdef WITH_EDITOR
	if (ArtilleryDebugger.IsValid())
	{
		ArtilleryDebugger->Draw(DeltaTime);
	}
#endif
	
	// both transform dispatch and gamesim must be ready. Otherwise, let the queue build up.
	if (ensure(TransformDispatch))
	{
		if (ensure(TransformDispatch)) 
		{
			TransformDispatch->ApplyTransformUpdates(BarrageDispatch->GameTransformPump);
		}
	}
	//dumbfire it with the ol' skibidi

	//TODO: this can be moved to the artillery worker thread with some changes to how we do instanced meshes
	//specifically, by putting meshes into a free list when we "delete" their associated gameplay entity, projectile or otherwise
	//and then "allocating" from that free list, we can then move resizing the pool of available instances onto the manager tick.
	//this split likely needs a bit of hemming and hawing to ensure determinism, but I think it's tractable.
	ProcessRequestRouterGameThread();
}

TStatId UArtilleryDispatch::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UArtilleryDispatch, STATGROUP_Tickables);
}

// TODO - Rename to ConjureGun, not renaming right now
FGunKey UArtilleryDispatch::GetGun(const FName& GunDefinitionID, const FSkeletonKey& ProbableOwner)
{
	const UWorld* World = GetWorld();
	if (World != nullptr)
	{
		const UGameInstance* GameInst = World->GetGameInstance();
		if (GameInst != nullptr)
		{
			UStaticGunLoader* Arsenal = GameInst->GetSubsystem<UStaticGunLoader>();
			if (Arsenal && Arsenal->CommonNameToProperNameMapping.Contains(GunDefinitionID))
			{
				TSharedPtr<FArtilleryGun> FreshBakedGun = Arsenal->GetNewInstanceUninitialized(GunDefinitionID);
				if (FreshBakedGun)
				{
					FreshBakedGun->UpdateProbableOwner(ProbableOwner);
					FreshBakedGun->MyDispatch = UArtilleryDispatch::Get(GetWorld());
					//TODO find an alternative that's truly deterministic and doesn't suck ten million bees. we need a ticker that's monotonic
					// do we? or can we achieve outcome determinism without it? I think we can...
					FGunKey Key = FGunKey(GunDefinitionID, FRequestRouter::HashDownTo32(ProbableOwner + ++monotonkey));
					//TODO: replace with probable owner?

					FreshBakedGun->Initialize(Key, false);
					if (FreshBakedGun->ReadyToFire)
					{
						GunByKey.Add(Key, FreshBakedGun);
						// TODO - add tooling to toggle messages like this as we are starting to see enough of them that it affects framerate
						// UE_LOG(LogTemp, Warning,
						// 	   TEXT(
						// 		   "UArtilleryDispatch::GetGun: Gun Definition ID [%s] is valid! New instance created. (Probable Owner = [%llu])"
						// 	   ), *(GunDefinitionID), ProbableOwner.Obj);
						return Key;
					}
					return DefaultGunKey;
				}
				// UE_LOG(LogTemp, Warning,
				//        TEXT(
				// 	       "UArtilleryDispatch::GetGun: Gun Definition ID [%s] is invalid! Instance could not be created. Check that your GunDefinitionID matches the entry in GunDefinitions. (Probable Owner = [%llu])"
				//        ), *(GunDefinitionID), ProbableOwner.Obj);
			}
		}
	}
	return FGunKey();
}

FGunKey UArtilleryDispatch::RegisterExistingGun(const TSharedPtr<FArtilleryGun>& ToBind,
                                                const ActorKey& ProbableOwner)
{
	//TODO: see if this code path needs to evolve to do more sophisticated management of the gunkey itself
	ToBind->UpdateProbableOwner(ProbableOwner);
	GunByKey.Add(ToBind->MyGunKey, ToBind);
	return ToBind->MyGunKey;
}

bool UArtilleryDispatch::IsGunLive(FSkeletonKey Key)
{
	if (__IsWorldRecordFullyReady)
	{
		if ( !IsReadyForFinishDestroy() && IsInitialized() 
			 && GunByKey.Num() > 0 
			 && IsReady)
		{
			return GunByKey.IsEmpty() ? false : GunByKey.Contains(Key);
		}
	}
	return false;
}

bool UArtilleryDispatch::IsActorTransformAlive(ActorKey Key) const
{
	if (__IsWorldRecordFullyReady)
	{
		return TransformDispatch ? TransformDispatch->GetActorKineByObjectKey(Key) != nullptr : false;
	}
	return false;
}

//returns false if already released.
bool UArtilleryDispatch::ReleaseGun(const FGunKey& Key)
{
	//We know it. We have known it. We continue to know it.
	//See you soon, Chief.
	if (__IsWorldRecordFullyReady)
	{
		TSharedPtr<FArtilleryGun> tracker = nullptr;
		if (GunByKey.RemoveAndCopyValue(Key, tracker))
		{
			PooledGuns.Add(Key.GunDefinitionID, tracker);
			return true;
		}
	}
	return false;
}

TSharedPtr<FArtilleryGun> UArtilleryDispatch::GetPointerToGun(const FGunKey& GunToGet) const
{
	const TSharedPtr<FArtilleryGun>* Gun = GunByKey.Find(GunToGet);
	return Gun != nullptr ? *Gun : nullptr;
}

void UArtilleryDispatch::QueueResim(FGunKey Key, ArtilleryTime Time) const
{
	if (ActionsToReconcile && ActionsToReconcile.IsValid())
	{
		ActionsToReconcile->Enqueue(std::pair(Key, Time));
	}
}

AttrMapPtr UArtilleryDispatch::GetAttribMap(const FSkeletonKey Owner) const
{
	AttrMapPtr result;
	return AttributeSetToDataMapping.visit(Owner, [&result](auto& a) { result = a.second; }) ? result : nullptr;
}

AttrPtr UArtilleryDispatch::AddAttrib(const FSkeletonKey Owner, AttribKey Attrib, float AttribValue)
{
	// For now this will overwrite the value of any existing attribute.

	AttrMapPtr AttributeMap;
	if (AttributeSetToDataMapping.visit(Owner, [&AttributeMap](auto& a) { AttributeMap = a.second; }) && AttributeMap != nullptr)
	{
		AttrPtr& NewAttrPtr = AttributeMap->Add(Attrib, MakeShareable(new FConservedAttributeData()));
		NewAttrPtr->SetBaseValue(AttribValue);
		NewAttrPtr->SetCurrentValue(AttribValue);
		return NewAttrPtr;
	}
	return nullptr;
}

//Do not swap this to a ref, because a ref is a ref. If you want a no copy op, first off,
//our keys are the same size as a pointer so unless your code is guaranteed to inline, it's
//not more efficient and may be less efficient. second, use GetAttribRequired. it's for that.
//finally, the expensive part here is actually the shared ptr creation. if you're going to fiddle with this,
//just ask me for the hazard pointer implementation --JMK
AttrPtr UArtilleryDispatch::GetAttrib(const FSkeletonKey Owner, AttribKey Attrib) const
{
	AttrMapPtr AttributeMap;

	AttributeSetToDataMapping.visit(Owner, [&AttributeMap](auto& a) { AttributeMap = a.second; });
	if (AttributeMap != nullptr)
	{
		TSharedPtr<FConservedAttributeData>* AttributeData = AttributeMap->Find(Attrib);
		return AttributeData != nullptr ? *AttributeData : nullptr;
	}
	return nullptr;
}

//GetAttribRequired should ONLY be used where the lifecycle of the key's owner will not cause the ref'd mem
//to be deleted, where it can be inlined, and where the attribute is guaranteed to exist even if it not
//yet guaranteed to be set.
AttrPtr inline UArtilleryDispatch::GetAttribRequired(const FSkeletonKey& Owner, AttribKey Attrib) const
{
	AttrMapPtr AttributeMap;
	AttributeSetToDataMapping.visit(Owner, [&AttributeMap](auto& a) { AttributeMap = a.second; });
	if (AttributeMap != nullptr)
	{
		TSharedPtr<FConservedAttributeData>* AttributeData = AttributeMap->Find(Attrib);
		checkf(AttributeData != nullptr,
		       TEXT("UArtilleryDispatch::GetAttribRequired: Required Attribute [%d] for key [%lld] was not found."),
		       Attrib, Owner.Obj);
		return *AttributeData;
	}
	return nullptr;
}

IdentPtr UArtilleryDispatch::GetIdent(const FSkeletonKey Owner, Ident Attrib) const
{
	if (Owner != 0)
	{
		IdMapPtr In;
		IdentSetToDataMapping.visit(Owner, [&In](auto& a) { In = a.second; });
		if (In != nullptr)
		{
			IdentPtr* Identity = In.Get()->Find(Attrib);
			return Identity != nullptr ? *Identity : nullptr;
		}
	}
	return nullptr;
}

IdentPtr UArtilleryDispatch::GetOrAddIdent(const FSkeletonKey Owner, Ident Attrib)
{
	if (Owner != 0)
	{
		IdMapPtr In;
		IdentSetToDataMapping.visit(Owner, [&In](auto& a) { In = a.second; });
		if (In != nullptr)
		{
			IdentPtr* Identity = In.Get()->Find(Attrib);
			return Identity != nullptr ? *Identity : nullptr;
		}
		IdMapPtr NewIDMap = MakeShareable(new IdentityMap());
		IdentSetToDataMapping.insert_or_assign(Owner, NewIDMap);
		return NewIDMap->Add(Attrib);
	}
	return nullptr;
}

//MUTABLE ACCESS TO THE RELATIONSHIPS OF A KEY.
//Necessary, but be like me: demure. looking respectfully. creating a god damn mess.
IdMapPtr UArtilleryDispatch::GetRelationships(const FSkeletonKey Owner) const
{
	if (Owner != 0)
	{
		IdMapPtr In;
		IdentSetToDataMapping.visit(Owner, [&In](auto& a) { In = a.second; });
		if (In != nullptr)
		{
			return In;
		}
	}
	return nullptr;
}

Attr3Ptr UArtilleryDispatch::GetVecAttr(const FSkeletonKey Owner, Attr3 Attrib) const
{
	const Attr3MapPtr* IDMap = VectorSetToDataMapping.Find(Owner);
	if (IDMap != nullptr)
	{
		Attr3Ptr* Identity = IDMap->Get()->Find(Attrib);
		return Identity != nullptr ? *Identity : nullptr;
	}
	return nullptr;
}


UArtilleryDispatch::~UArtilleryDispatch()
{
	if (std::shared_ptr<WorldRecord> mandius = MyWorldState.lock()) //despair lol
	{
		mandius->IsReady = false;
		mandius->IsReady = true;
	}

	IsReady = false;
	//These should NEVER come up. Deinit always runs before decon, but just in case, we do want to handle it here.
	if (WorldSim_Thread)
	{
		ArtilleryAsyncWorldSim.Exit();
		StartTicklitesSim->Trigger();
		WorldSim_Thread->Kill();
	}
	if (Ticklite_Thread)
	{
		ArtilleryTicklitesWorker_LockstepToWorldSim.Exit();
		StartTicklitesApply->Trigger();
		StartTicklitesSim->Trigger();
		WorldSim_Thread->Kill();
	}
	if (WorldSim_AI_Thread)
	{
		ArtilleryAIWorker_LockstepToWorldSim.Exit();
		StartTicklitesApply->Trigger();
		StartTicklitesSim->Trigger();
		WorldSim_AI_Thread->Kill(true);
	}
	WorldSim_Thread = nullptr;
	WorldSim_AI_Thread = nullptr;
	Ticklite_Thread = nullptr;
}

void UArtilleryDispatch::AddTagToEntity(const FSkeletonKey Owner, const FGameplayTag& TagToAdd)
{
	GameplayTagContainerToDataMapping.Add(Owner, TagToAdd);
}

void UArtilleryDispatch::AddTagToEntity(const FSkeletonKey Owner, const FNativeGameplayTag& TagToAdd)
{
	if (Inventory->SetsByTag.contains(TagToAdd))
	{
		FInventoryResultSet LiveSet;
		Inventory->SetsByTag.visit(TagToAdd, [&LiveSet](auto& a) { LiveSet = a.second; });
		LiveSet.UnderlyingKeys.emplace(Owner);
		LiveSet.Bloomlike.Add(Owner); //we have to add to both or it'll cause false negatives. 
		LiveSet.Dirtied_AllowsFalseFalses = true;
	}
	GameplayTagContainerToDataMapping.Add(Owner, TagToAdd);
	
}


void UArtilleryDispatch::RemoveTagFromEntity(const FSkeletonKey Owner, const FGameplayTag& TagToRemove)
{
	GameplayTagContainerToDataMapping.Remove(Owner, TagToRemove);
}

void UArtilleryDispatch::RemoveTagFromEntity(const FSkeletonKey Owner, const FNativeGameplayTag& TagToRemove)
{
	if (Inventory->SetsByTag.contains(TagToRemove))
	{
		FInventoryResultSet LiveSet;
		Inventory->SetsByTag.visit(TagToRemove, [&LiveSet](auto& a) { LiveSet = a.second; });
		LiveSet.UnderlyingKeys.erase(Owner);
		//LiveSet.Bloomlike does not support remove
		//instead, it will be rebuilt eventually. this only causes false positives.
		LiveSet.Dirtied_AllowsFalseFalses = true;
	}
	GameplayTagContainerToDataMapping.Remove(Owner, TagToRemove);
}

bool UArtilleryDispatch::DoesEntityHaveTag(const FSkeletonKey Owner, const FGameplayTag& TagToCheck) const
{
	return GameplayTagContainerToDataMapping.Find(Owner, TagToCheck);
}

void UArtilleryDispatch::Deregister(const FGunKey& Key)
{
	if (__IsWorldRecordFullyReady)
	{
		GunToFiringFunctionMapping->Remove(Key);
		GunByKey.Remove(Key);
		//TODO: add the rest of the wipe here?
	}
}

void UArtilleryDispatch::RegisterControllite(const FSkeletonKey& in, Machlet LaputanMachine)
{
	//for now, you can't remove these. right now, this is ONLY used by the player, but this will proliferate and fuck us
	KeyToControlliteMapping.Add(in, LaputanMachine); //I spill my drink.
}

void UArtilleryDispatch::RegisterOrAddAttributes(FSkeletonKey in, const TMap<AttribKey, double>& NewAttributes)
{
	if (__IsWorldRecordFullyReady)
	{
		// This appears to return zero if none was found but the docs are... entirely unclear and pretend you can make this a bool which doesn't actually compile! yay
		auto FoundSize = 
		AttributeSetToDataMapping.visit(in,
            [&](std::pair<FSkeletonKey, AttrMapPtr>& Pair)
            {
                if (!ensure(Pair.second))
                {
                	return;
                }
            	
				for(auto& [Key, Value] : NewAttributes)
				{
					//merge them, we must, not merely append.
					auto possible = Pair.second->Find(Key);
					if (possible && *possible)
					{
						(*possible)->SetCurrentValue(Value);
					}
					else
					{
						//TODO: swap this to loading values from a data table, and REMOVE this fallback.
						//If we want defaults, those defaults should ALSO live in a data table, that way when a defaulting bug screws us
						//maybe we can fix it without going through a full cert using a data only update.
						auto& NewlyAddedAttribute = Pair.second->Add(Key, MakeShareable(new FConservedAttributeData));
						NewlyAddedAttribute->SetBaseValue(Value);
						NewlyAddedAttribute->SetCurrentValue(Value);
					}
				}
            });
		
		if (!FoundSize)
		{
			
			TSharedRef<AttributeMap> NewAttributeMap = MakeShared<AttributeMap>();
			for(auto& [Key, Value] : NewAttributes)
			{
				//TODO: swap this to loading values from a data table, and REMOVE this fallback.
				//If we want defaults, those defaults should ALSO live in a data table, that way when a defaulting bug screws us
				//maybe we can fix it without going through a full cert using a data only update.
				auto& NewlyAddedAttribute = NewAttributeMap->Add(Key, MakeShareable(new FConservedAttributeData));
				NewlyAddedAttribute->SetBaseValue(Value);
				NewlyAddedAttribute->SetCurrentValue(Value);
			}
			AttributeSetToDataMapping.emplace(in, NewAttributeMap);
		}
	}
}

void UArtilleryDispatch::RegisterOrAddRelationships(FSkeletonKey in, IdMapPtr Relationships)
{
	if (__IsWorldRecordFullyReady && IsReady)
	{
		IdMapPtr Extant;
		IdentSetToDataMapping.visit(in, [&Extant](auto& a) { Extant = a.second; });
		if (!Extant)
		{
			//we still perform insert OR assign for a lot of Threading Reasons.
			//it might exist by the time we get here.
			//it shouldn't in any of our existing use cases..
			//POTENTIAL BUG
			//TODO: swap to single atomic lambda
			IdentSetToDataMapping.insert_or_assign(in, Relationships);
		}
		else
		{
			if (Relationships)
			{
				for (auto& proposed : *Relationships)
				{
					//merge them, we must, not merely append.
					auto& possible = Extant->FindOrAdd(proposed.Key);
					if (possible)
					{
						possible->SetCurrentValue(proposed.Value->CurrentValue);
					}
					else
					{
						possible = proposed.Value;
					}
				}
			}
		}
	}
}

void UArtilleryDispatch::RegisterOrAddVecAttribs(FSkeletonKey in, Attr3MapPtr Vectors)
{
	auto Extant = VectorSetToDataMapping.Find(in);
	if (Extant && *Extant && Vectors)
	{
		for (auto& proposed : *Vectors)
		{
			//merge them, we must, not merely append.
			auto& possible = (*Extant)->FindOrAdd(proposed.Key);
			if (possible != nullptr && possible.IsValid())
			{
				possible->SetCurrentValue(proposed.Value->CurrentValue);
			}
			else
			{
				possible = proposed.Value;
			}
		}
	}
	else
	{
		VectorSetToDataMapping.Add(in, Vectors);
	}
}

FConservedTags UArtilleryDispatch::RegisterOrAddGameplayTags(FSkeletonKey in, GameplayTagContainerPtrInternal GameplayTags)
{
	if (!GameplayTagContainerToDataMapping.SkeletonKeyExists(in))
	{
		FConservedTags TerrorModuleOnline = GameplayTagContainerToDataMapping.NewTagContainer(in);
		if (__IsWorldRecordFullyReady && GameplayTags)
		{
			for (const FGameplayTag& tag : GameplayTags->GetGameplayTagArray())
			{
				GameplayTagContainerToDataMapping.Add(in, tag);
			}
		}
		RequestRouter->TagReferenceModel(in, GetShadowNow(), TerrorModuleOnline);
		return TerrorModuleOnline; // this is the only good way to get a fast reference.
	}
	if (__IsWorldRecordFullyReady && GameplayTags)
	{
		auto PreviousTerrorModuleAlreadyOnline = GameplayTagContainerToDataMapping.GetReference(in);
		for (const FGameplayTag& tag : GameplayTags->GetGameplayTagArray())
		{
			GameplayTagContainerToDataMapping.Add(in, tag); 
		}
		//This feels overly finicky.
		return PreviousTerrorModuleAlreadyOnline; // I think this works, because the ref module should be online.
	}
	return nullptr; //yer jacked bb. this shouldn't happen. but if it does...
}

FConservedTags UArtilleryDispatch::GetExistingConservedTags(FSkeletonKey in)
{
	if (__IsWorldRecordFullyReady)
	{
		return GameplayTagContainerToDataMapping.GetReference(in);
	}
	return nullptr;
}

FConservedTags UArtilleryDispatch::GetOrRegisterConservedTags(FSkeletonKey in, bool& outExisting)
{
	if (std::shared_ptr<WorldRecord> ___LIVING = MyWorldState.expired() || this == nullptr ? nullptr : MyWorldState.lock();
		GEngine && ___LIVING != nullptr 
		&& ___LIVING->SubsystemsReady == true)
	{
		FConservedTags GetExistingConservedTagsResult = GetExistingConservedTags(in);
		outExisting = GetExistingConservedTagsResult != nullptr;
		return outExisting
			       ? GetExistingConservedTagsResult
			       : RegisterOrAddGameplayTags(in, nullptr);
	}
	return nullptr;
}

void UArtilleryDispatch::DeregisterGameplayTags(FSkeletonKey in)
{
	if (__IsWorldRecordFullyReady && IsReady)
	{
		GameplayTagContainerToDataMapping.Erase(in);
	}
	RequestRouter->NoTagReferenceModel(in, GetShadowNow());
}

void UArtilleryDispatch::DeregisterAttributes(FSkeletonKey in)
{
	if (__IsWorldRecordFullyReady && IsReady)
	{
		AttributeSetToDataMapping.erase(in);
	}
}

void UArtilleryDispatch::DeregisterRelationships(FSkeletonKey in)
{
	if (__IsWorldRecordFullyReady && IsReady)
	{
		IdentSetToDataMapping.erase(in);
	}
}

void UArtilleryDispatch::DeregisterVecAttribs(FSkeletonKey in)
{
	if (__IsWorldRecordFullyReady)
	{
		VectorSetToDataMapping.Remove(in);
	}
}

void UArtilleryDispatch::RunGuns()
{
	if (__IsWorldRecordFullyReady && RequestorQueue_Abilities_TripleBuffer && RequestorQueue_Abilities_TripleBuffer->IsDirty())
	//Sort is not stable. Sortedness appears to be lost for operations I would not expect.
	{
		RequestorQueue_Abilities_TripleBuffer->SwapReadBuffers();
		for (TTuple<long, EventBufferInfo>& GunToRun : RequestorQueue_Abilities_TripleBuffer->Read())
		{
			auto Del = GunToFiringFunctionMapping->Find(GunToRun.Value.GunKey);
			if (Del)
			{
				TotalFirings += Del->
					ExecuteIfBound(
						GunByKey.FindRef(GunToRun.Value.GunKey),
						false,
						GunToRun.Value);
			}
		}
		RequestorQueue_Abilities_TripleBuffer->Read().Reset();
	}
}

//this needs work and extension.
//TODO: add smear support.
void UArtilleryDispatch::RunLocomotions()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UArtilleryDispatch::RunLocomotions)

	if (__IsWorldRecordFullyReady && RequestorQueue_Locomos)
	{

		//Sort is not stable. Sortedness appears to be lost for operations I would not expect.
		for (LocomotionParams& Params : *RequestorQueue_Locomos)
		{
			if (Params.parent != Params.parent.Invalid())
			{
				IArtilleryControllite** SpanningLinkage = KeyToControlliteMapping.Find(Params.parent);
				if (SpanningLinkage != nullptr)
				{
					(*SpanningLinkage)->ArtilleryTick(Params.previousIndex, Params.currentIndex, false, false);
					++TotalFirings;
				}
			}
		}
		RequestorQueue_Locomos->Empty(); // if we can't make 'em, we don't want to toss them yet.
	}
}

void UArtilleryDispatch::RunEnemySim(uint64_t CurrentTick) const
{
	[[maybe_unused]] bool Updated = EnemyUpdateHook.ExecuteIfBound(CurrentTick);
}

void UArtilleryDispatch::RunGunFireTimers()
{
}

//this peeks the various queues of things to do in the future, such as the velocity queue or the gun timer queues
//it also checks the local sorted list, allowing us to manage timers in amortized log(n) time in the worst case.
//normally a design like this isn't practical, but since we can allocate a thread to the process of maintaining the sort
//and only push events ready to go, there's only one thread touching the sorted sets, allowing us to go totally lockfree
//in exchange for some extra copy ops that we'd have needed to incur anyway to allow data shadowing.
//this is one of the huge advantages to the data shadowing scheme, namely, it turns weakness into strength.
//this always gets called from the busy worker, and populates the velocity and gun events stacks. eventually, those
//will be obsoleted to some extent and at least some of the events can be run immediately on the artillery busy worker thread
//thanks again to data shadowing, which ensures that in a race condition, _both values are stored_
void UArtilleryDispatch::CheckFutures()
{
}

void UArtilleryDispatch::RERunGuns()
{
	if (__IsWorldRecordFullyReady && ActionsToReconcile && ActionsToReconcile.IsValid())
	{
		
	}
}

void UArtilleryDispatch::RERunLocomotions()
{
	
}

void UArtilleryDispatch::LoadGunData()
{
	FString AccumulatePath = FPaths::Combine(FPaths::ProjectPluginsDir(), "Artillery", "Data", "GunData");
}

//unused atm, but will be the way to ask for an eventish or triggered gun to fire, probably.
void UArtilleryDispatch::QueueFire(FGunKey Key, ArtilleryTime Time)
{
	if (__IsWorldRecordFullyReady)
	{
		ActionsToOrder.Enqueue(std::pair(Key, Time));
	}
}
