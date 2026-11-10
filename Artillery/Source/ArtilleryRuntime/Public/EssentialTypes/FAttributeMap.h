// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "CoreTypes.h"

#include "ArtilleryCommonTypes.h"
#include "ArtilleryDispatch.h"
#include "FAttributeMap.generated.h"

USTRUCT(BlueprintType)
struct ARTILLERYRUNTIME_API FAttributeMap
{
	GENERATED_BODY()
	
	// AttrMapPtr MyAttributes;
	FSkeletonKey ParentKey;
	UArtilleryDispatch* MyDispatch = nullptr;
	
	// Separate weakptr juse used for when we are in the dtor
	TWeakObjectPtr<UArtilleryDispatch> MyDispatchWeak;

	bool ReadyToUse = false;

	// Don't use this default constructor, this is a bad
	FAttributeMap()
	{
	}

	FAttributeMap(FSkeletonKey ParentKeyIn, UArtilleryDispatch* MyDispatchIn, const TMap<AttribKey, double>& DefaultAttributesIn)
	{
		Initialize(ParentKeyIn, MyDispatchIn, DefaultAttributesIn);
	}

	void Initialize(FSkeletonKey ParentKeyIn, UArtilleryDispatch* MyDispatchIn, const TMap<AttribKey, double>& DefaultAttributesIn)
	{
		ParentKey = ParentKeyIn;

		MyDispatch = MyDispatchIn;
		MyDispatchWeak = MyDispatchIn;


		MyDispatch->RegisterOrAddAttributes(ParentKey, DefaultAttributesIn);

		ReadyToUse = true;
	}

	void Add(const TMap<AttribKey, double>& DefaultAttributesIn)
	{
		// for(auto& [Key, Value] : DefaultAttributesIn)
		// {
		// 	TSharedPtr<FConservedAttributeData>& NewData = MyAttributes->Add(Key, MakeShareable(new FConservedAttributeData));
		// 	NewData->SetBaseValue(Value);
		// 	NewData->SetCurrentValue(Value);
		// }

		MyDispatch->RegisterOrAddAttributes(ParentKey, DefaultAttributesIn);

		ReadyToUse = true;
	}
	
	
	~FAttributeMap()
	{
		if (ReadyToUse)
		{
			if (auto MyDispatchPtr = MyDispatchWeak.Get()) 
			{
				MyDispatchPtr->DeregisterAttributes(ParentKey);
			}
		}
	}
};