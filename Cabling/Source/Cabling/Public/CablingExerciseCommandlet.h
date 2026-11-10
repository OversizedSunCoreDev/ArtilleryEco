// Copyright 2025 Oversized Sun Inc. All Rights Reserved.
#pragma once

#include "Commandlets/Commandlet.h"
#include "CablingExerciseCommandlet.generated.h"

UCLASS()
class UCablingExerciseCommandlet : public UCommandlet
{
	GENERATED_BODY()
public:
	UCablingExerciseCommandlet();
	int32 Main(const FString& Params) override;
};
