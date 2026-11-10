// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "SkeletonTypes.h"
#include "Templates/SubclassOf.h"
#include "UObject/UnrealType.h"
#include "Engine/DataTable.h"
#include "Containers/CircularBuffer.h"
#include "Structures/ConcurrencyTypes/PriorityReadHead.h"
#include "ConservedVector.generated.h"

static constexpr uint32 CONSERVED_VECTOR_ATTRIBUTE_BUFFER_SIZE = HACK_CurrentMaxRollbackTicks;

/**
 * Conserved attributes record their last 20 changes.
 * Currently, this is for debug purposes, but we can use it with some additional features to provide a really expressive
 * model for rollback at a SUPER granular level if needed. 
 */
USTRUCT(BlueprintType)
struct ARTILLERYRUNTIME_API FConservedVector
{
	GENERATED_BODY()
	virtual ~FConservedVector() = default;
	using Buff = TFixedCircular<FVector3d, CONSERVED_VECTOR_ATTRIBUTE_BUFFER_SIZE>;
	Buff CurrentHistory = Buff();


	virtual void SetCurrentValue(FVector3d NewValue) {
		CurrentHistory[CurrentHistory.GetNextIndex(CurrentHead)] = CurrentValue;
		CurrentValue = NewValue;
		++CurrentHead;
	};
	
	FVector3d CurrentValue = FVector3d::ZeroVector;
	uint64_t CurrentHead = 0;
};

USTRUCT()
struct ARTILLERYRUNTIME_API FProposedConservedVector
{
	GENERATED_BODY()
	
	FPriorityArray<FVector3d> Head = {};
	virtual ~FProposedConservedVector() = default;
	using Buff = TFixedCircular<FVector3d, CONSERVED_VECTOR_ATTRIBUTE_BUFFER_SIZE>;
	Buff CurrentHistory = Buff();


	virtual void SetCurrentValue(FVector3d& NewValue, AllowedThreadPriority& MyThreadPriority) {
		Head.Write(NewValue, MyThreadPriority);
	};
	
	static FORCEINLINE void CloseTickUncontested(
	 FProposedConservedVector& Vector,
	 const uint64 HistorySlot,
	 const uint64 UpshiftedFutureBand)
	{
		auto& Heads = Vector.Head.BandedHeads;
		uint32 Winner = 0;
		uint64 Packed = Heads[0].TSC0;
		uint32 Newest = uint32(Packed >> 32);

		for (uint32 i = 1; i < FPriorityArray<FVector3d>::MaxWriters; ++i)
		{
			const uint64 Candidate = Heads[i].TSC0;
			const uint32 Band = uint32(Candidate >> 32);
			if (Band > Newest)
			{
				Newest = Band;
				Winner = i;
				Packed = Candidate;
			}
		}
		// Head zero is frequently already the winner after a prior finalization.
		// Avoid copying a 24-byte vector onto itself in that case.
		if (Winner != 0)
			Heads[0].Vec = Heads[Winner].Vec;

		// The writer is quiescent: reuse the checksum that was published with
		// the chosen head. An unpublished head (packed == 0) needs an initial hash.
		const uint32 Hash = Packed
			? uint32(Packed)
			: uint32(GetTypeHash(Heads[0].Vec));

		std::atomic_signal_fence(std::memory_order_release);
		Heads[0].TSC0 = UpshiftedFutureBand | uint64(Hash);

		Vector.CurrentHistory[
			Vector.CurrentHistory.GetNextIndex(HistorySlot)] = Heads[0].Vec;
	};
	FVector3d CurrentValue()
	{
		return Head.Read();	
	};
	
	FVector3d Recall(ArtilleryTime Tick)
	{
		return CurrentHistory[Tick];
	}
	
	void RollbackTo(ArtilleryTime Tick)
	{
		Head.Write(CurrentHistory[Tick-1], AllowedThreadPriority::BusyWorker);
	}
	
	//don't call this unless you're a pool allocator.
	void zero()
	{
		Head.Write({});
	}

};