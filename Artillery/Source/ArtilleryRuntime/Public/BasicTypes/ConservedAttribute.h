// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"
#include "UObject/UnrealType.h"
#include "Structures/FixedWidthCircularBuffer.h"
#include "Structures/ConcurrencyTypes/TimeCoheredReadHead.h"

#include "ConservedAttribute.generated.h"

static constexpr uint32 CONSERVED_ATTRIBUTE_BUFFER_SIZE = HACK_CurrentMaxRollbackTicks;

/**
 * Conserved attributes record their last 128 changes.
 * THIS IS ABOUT TO CHANGE TO TICKS
 * Currently, this is for debug purposes, but we can use it with some additional features to provide a really expressive
 * model for rollback at a SUPER granular level if needed. 
 */
USTRUCT(BlueprintType)
struct ARTILLERYRUNTIME_API FConservedAttributeData
{
	GENERATED_BODY()
	
	using Buff = TFixedCircular<double, CONSERVED_ATTRIBUTE_BUFFER_SIZE>;
	virtual ~FConservedAttributeData() = default;
	Buff CurrentHistory = Buff();
	Buff BaseHistory = Buff();
	
	virtual void SetCurrentValue(double NewValue) {
		CurrentHistory[CurrentHistory.GetNextIndex(heads.CurrentHead)] = state.CurrentValue.Read();
		thread_local auto THREAD_Key = Keys.GenerateMyID();
		state.CurrentValue.Write(NewValue, THREAD_Key);
		++heads.CurrentHead;
	};

	virtual double GetCurrentValue() {
		return state.CurrentValue.Read();
	};
	
	virtual void AddToCurrentValue(double AddValue)
	{
		SetCurrentValue(state.CurrentValue.Read() + AddValue);
	}
	
	virtual double GetBaseValue() {
		return state.BaseValue;
	};
	
	virtual void SetBaseValue(float NewValue) {
		SetBaseValue(static_cast<double>(NewValue));
	};

	virtual void SetBaseValue(double NewValue) {
		BaseHistory[BaseHistory.GetNextIndex(heads.BaseHead)] = state.BaseValue;
		state.BaseValue = NewValue;
		++heads.BaseHead;
	};

	double GetPriorValue()
	{
		return CurrentHistory[CurrentHistory.GetNextIndex(heads.CurrentHead-2)]; // ugh
	}
	
	double operator*(FConservedAttributeData const& rhs) 
	{ 
		return state.CurrentValue.Read() * rhs.state.CurrentValue.Read(); // this is a double op.
	};
	
	double operator*(int const& rhs) 
	{ 
		return state.CurrentValue.Read() * rhs; // this is a double op.
	}
	
	double operator*(uint64 const& rhs) 
	{ 
		return state.CurrentValue.Read() * rhs; // this is a double op.
	}
	
	//don't call this unless you're a pool allocator.
	void zero()
	{
		heads.BaseHead = 0;
		heads.CurrentHead = 0;
		state.CurrentValue.Write(0, 0);
		state.BaseValue = 0;
	}
	
protected:
	
	struct indexes
	{
		long long volatile CurrentHead = 0;
		long long BaseHead = 0;
	};
	
	//unstruct this once changes are done to save around a meg of memory for every game.
	struct values
	{
		FTimedArray CurrentValue;
		double BaseValue = 0;
	};
	values state;
	indexes heads;
	FArrayGrouping Keys;
};