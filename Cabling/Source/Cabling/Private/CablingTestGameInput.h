// Copyright 2025 Oversized Sun Inc. All Rights Reserved.
#pragma once
#include "CablingInputSource.h"

// Only selected when a commandlet supplies a source. Production calls GameInputCreate directly.
HRESULT MakeCablingTestGameInput(FCabling& Runner, FCablingInputSource& Source, IGameInput** Input);
