// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"
#include "UObject/UnrealType.h"
#include "Engine/DataTable.h"
#include "SkeletonTypes.h"
#include "Containers/CircularBuffer.h"
#include "Structures/ConcurrencyTypes/PriorityReadHead.h"
#include "ConservedKey.generated.h"

static constexpr uint32 CONSERVED_KEY_ATTRIBUTE_BUFFER_SIZE = HACK_CurrentMaxRollbackTicks;

/**
 * Conserved key attributes record their last CONSERVED_ATTRIBUTE_BUFFER_SIZE changes.
 * Currently, this is for debug purposes, but it will be necessary for rollback.
 */
USTRUCT(BlueprintType)
struct ARTILLERYRUNTIME_API FConservedAttributeKey
{
	GENERATED_BODY()
	TFixedCircular<FSkeletonKey, CONSERVED_KEY_ATTRIBUTE_BUFFER_SIZE> CurrentHistory = TFixedCircular<FSkeletonKey, CONSERVED_KEY_ATTRIBUTE_BUFFER_SIZE>();

	UPROPERTY(BlueprintReadOnly, Category = "Attribute")
	FSkeletonKey CurrentValue;

	void SetCurrentValue(FSkeletonKey NewValue) {
		CurrentHistory[CurrentHistory.GetNextIndex(CurrentHead)] = CurrentValue;
		CurrentValue = NewValue;
		++CurrentHead;
	}

	//don't call this unless you're a pool allocator.
	void zero()
	{
		CurrentValue = 0;
		CurrentHead = 0;
	}

protected:
	uint64_t CurrentHead = 0;
};

USTRUCT()
struct ARTILLERYRUNTIME_API FProposedConservedKey
{
	GENERATED_BODY()
	
	FPriorityArray<FSkeletonKey> Head = {};
	virtual ~FProposedConservedKey() = default;
	using Buff = TFixedCircular<FSkeletonKey, CONSERVED_KEY_ATTRIBUTE_BUFFER_SIZE>;
	Buff CurrentHistory = Buff();
	


	virtual void SetCurrentValue(FSkeletonKey NewValue, AllowedThreadPriority& MyThreadPriority) {
		Head.Write(NewValue, MyThreadPriority);
	};
	
	virtual void CloseTick(	uint64_t BufferWriteSlot)
	{
		auto HeadFinal = Head.TickAndRecord();
		CurrentHistory[CurrentHistory.GetNextIndex(BufferWriteSlot)] = HeadFinal;
	}
	FSkeletonKey CurrentValue()
	{
		return Head.Read();	
	};
	
	FSkeletonKey Recall(ArtilleryTime Tick)
	{
		return CurrentHistory[Tick];
	}
	
	void RollbackTo(ArtilleryTime Tick)
	{
		Head.Write(CurrentHistory[Tick-1], AllowedThreadPriority::BusyWorker);
	}

};