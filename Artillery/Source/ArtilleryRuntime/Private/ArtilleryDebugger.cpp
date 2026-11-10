#include "ArtilleryRuntime/Public/Debugging/ArtilleryDebugger.h"

#include "ABarragePlayerController.h"
#include "ArtilleryGameSim.h"
#include "FArtilleryGun.h"
#include "imgui.h"
#include "implot.h"

static TAutoConsoleVariable<bool> CVarEnableImGuiArtilleryOverview(
	TEXT("imgui.Enable.Artillery.Overview"),
	false,
	TEXT(""),
	ECVF_Default
);

static TAutoConsoleVariable<int32> CVarEnableImGuiArtilleryInput(
	TEXT("imgui.Enable.Artillery.Input"),
	0,
	TEXT("Enable or Disable ImGui Rendering.\n0: Off\n1: On"),
	ECVF_Default
);

static TAutoConsoleVariable<int32> CVarEnableImGuiArtilleryNetwork(
	TEXT("imgui.Enable.Artillery.Network"),
	0,
	TEXT("Enable or Disable ImGui Rendering.\n0: Off\n1: On"),
	ECVF_Default
);

static TAutoConsoleVariable<int32> CVarEnableImGuiArtilleryMemoryRollbackDebug(
	TEXT("imgui.Enable.Artillery.RollbackDebug"),
	0,
	TEXT(""),
	ECVF_Default
);

TArray<FInputStreamDebugData> ArtilleryDebugger::ServerInputStreamDebugData;
TArray<FInputMismatchEvent> ArtilleryDebugger::MismatchHistory;

void ArtilleryDebugger::CaptureInputDebugData()
{
    if (!DispatchOwner->ArtilleryAsyncWorldSim.ContingentInputECSLinkage)
    {
        return;
    }

    InputStreamDebugData.Empty();

    InputProcessingStats.TotalPlayers = 0;
    InputProcessingStats.TotalProcessedInputs = 0;
    InputProcessingStats.LocomotionBufferSize = 0;
    InputProcessingStats.AbilityEventsCount = 0;
    InputProcessingStats.CurrentSequenceNumber = DispatchOwner->ArtilleryAsyncWorldSim.SeqNumber;
    InputProcessingStats.BurstDropDetected = DispatchOwner->burstDropDetected;
    InputProcessingStats.MissedInputCount = 0;

    ABarragePlayerController* LocalPC = Cast<ABarragePlayerController>(DispatchOwner->GetWorld()->GetFirstPlayerController());
    const bool bIsValidPC = (LocalPC != nullptr);
    const bool bIsServer   = (bIsValidPC && LocalPC->HasAuthority());
    const bool bIsLocal    = (bIsValidPC && LocalPC->IsLocalController());

    for (auto& Pair : DispatchOwner->ArtilleryAsyncWorldSim.ContingentInputECSLinkage->SessionPlayerToStreamMapping)
    {
        const PlayerKey pkey = Pair.Key;
        const InputStreamKey skey = Pair.Value;

        TSharedPtr<UCanonicalInputStreamECS::FConservedInputStream> stream =
            DispatchOwner->ArtilleryAsyncWorldSim.ContingentInputECSLinkage->GetStream(skey);

        FInputStreamDebugData StreamData;
        StreamData.PlayerID = pkey;
        StreamData.StreamKey = skey;
        StreamData.IsValid  = stream.IsValid();

        if (stream.IsValid())
        {
            StreamData.HighestInput       = stream->highestInput;
            StreamData.PendingInputs      = (StreamData.HighestInput > StreamData.LastProcessedInput)
                                              ? (StreamData.HighestInput - StreamData.LastProcessedInput)
                                              : 0;
            StreamData.ProcessedThisTick  = 0;
            StreamData.MissedInputs       = 0;

            if (stream->highestInput > 0)
            {
	            std::optional<FArtilleryShell> LastInput = stream->peek(stream->highestInput - 1);
                if (LastInput.has_value())
                {
                    StreamData.LastRawInputAsString = FString::Printf(TEXT("0x%016llX"), LastInput->MyInputActions);
                	StreamData.LastRawInputPacketValue = LastInput->MyInputActions;
                }
            }
        }
        else
        {
            StreamData.HighestInput       = 0;
            StreamData.LastProcessedInput = 0;
            StreamData.PendingInputs      = 0;
            StreamData.ProcessedThisTick  = 0;
            StreamData.MissedInputs       = 0;
            StreamData.LastRawInputAsString       = TEXT("N/A");
        	StreamData.LastRawInputPacketValue = 0;
        }

        InputStreamDebugData.Add(StreamData);
        InputProcessingStats.TotalPlayers++;
    }

    if (bIsServer)
    {
        ServerInputStreamDebugData = InputStreamDebugData;
    }

    if (!bIsServer && bIsLocal && ServerInputStreamDebugData.Num() > 0)
    {
        CompareRawInputs();
    }
}

void ArtilleryDebugger::Initialize(UArtilleryDispatch* InDispatchOwner)
{
	NetworkDebug = MakeShared<ArtilleryNetworkDebug>();
	DispatchOwner = InDispatchOwner;
	check(DispatchOwner.Get());

	UWorld* World = DispatchOwner->GetWorld();
	NetworkDebug->Initialize(
			World->GetSubsystem<UBristleconeWorldSubsystem>(),
			World->GetSubsystem<UCablingWorldSubsystem>(),
			World->GetSubsystem<UCanonicalInputStreamECS>());
}

void ArtilleryDebugger::Draw(float DeltaTime)
{
	
	if (CVarEnableImGuiArtilleryNetwork.GetValueOnGameThread() != 0)
	{
		NetworkDebug->Update(DeltaTime);
		NetworkDebug->Draw();
	}

	DrawImGuiOverview();
	
	DrawImGuiInputDebug();
}

void ArtilleryDebugger::DrawImGuiOverview()
{
	if (!CVarEnableImGuiArtilleryOverview->GetBool())
	{
		return;
	}
	
	const ImGui::FScopedContext ScopedContext;
	if (!ScopedContext)
	{
		return;
	}
	
	ImGui::SetNextWindowSize(ImVec2(700, 500), ImGuiCond_FirstUseEver);
	
	const bool bIsOnScreen = ImGui::Begin("Artillery Overview");
	ON_SCOPE_EXIT
	{
		ImGui::End();
	};
	if (!bIsOnScreen)
	{
		return;
	}
	



	UArtilleryDispatch* DispatchOwnerPtr = DispatchOwner.Get();
	if (!DispatchOwnerPtr)
	{
		ImGui::Text("ArtilleryDebugger::DispatchOwner is invalid!");
		return;
	}

	DispatchOwnerPtr->ArtilleryAsyncWorldSim.QueueFunctionFromAnyThreadAndWait([=]
	{
		TSharedPtr<FArtilleryGameSim> GameSim = DispatchOwnerPtr->ArtilleryAsyncWorldSim.GetOrCreateGameSim();
		if (GameSim)
		{
			auto OldestSequence = GameSim->GetOldestStoredSequence();
			ImGui::Text("Current sequence: %ul", OldestSequence);
			ImGui::SameLine();
			int32 RollbackTo = OldestSequence; 
			ImGui::InputInt("Rollback to: ", &RollbackTo);
			ImGui::SameLine();
			if (ImGui::Button("Rollback"))
			{
				GameSim->RollbackAndResimulate(RollbackTo);
			}	
		}


		const AttrCuckoo& AttributeMapping = DispatchOwnerPtr->GetAttributeSetToDataMapping();

		const TMap<FSkeletonKey, TSharedPtr<FArtilleryGun>>& GunsByKey = DispatchOwnerPtr->GetGunByKeyMap();

		const TMap<FSkeletonKey, Attr3MapPtr>& VectorMapping = DispatchOwnerPtr->GetVectorSetToDataMapping();

		
		// @todo this might miss things that don't have float atributes?
		int32 IncrementingIndex = 0;
		AttributeMapping.cvisit_all([&](const auto& AttribeMapElem)
		{
			FSkeletonKey Key = AttribeMapElem.first;
			const AttrMapPtr& Attribute = AttribeMapElem.second;
			IncrementingIndex++;
			ImGui::PushID(IncrementingIndex);
			ON_SCOPE_EXIT
			{
				ImGui::PopID();
			};
			
			ImGui::Separator();
			
			FAnsiString NodeName = {};

			switch (GET_SK_TYPE(Key))
			{
			case SKELLY::SFIX_GunOrAbilityInstance:
			case SKELLY::SFIX_GunOrAbilityPrototypeKey:
			{
				const TSharedPtr<FArtilleryGun>* FoundGunPtr = GunsByKey.Find(Key);
				if (*FoundGunPtr)
				{
					auto& GunName = (*FoundGunPtr)->MyGunKey.GunDefinitionID;
					NodeName = FAnsiString::Printf("%ls, (%s)", *GunName.ToString(), *Key.PrettyPrintAnsi());

				}
				break;
			}
			case SKELLY::SFIX_ActorOrActorlike:
			{
				auto FoundPtr = DispatchOwnerPtr->TransformDispatch->GetActorKineByObjectKey(Key);
				if (FoundPtr)
				{
					const AActor* ActorPtr = FoundPtr->MySelf.Get();
					if (ActorPtr)
					{
						
						NodeName = FAnsiString::Printf("%ls, (%s)", *ActorPtr->GetActorNameOrLabel(), *Key.PrettyPrintAnsi());
					}
				}
				break;
			}
			default: ;
			}

			
			if (NodeName.IsEmpty())
			{
				NodeName = Key.PrettyPrintAnsi();
			}
			
			if (ImGui::TreeNode(*NodeName))
			{
				ON_SCOPE_EXIT
				{
					ImGui::TreePop();
				};
				
				if (ImGui::BeginTable("Attribute Table", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
				{
					ImGui::TableSetupColumn("Attribute", ImGuiTableColumnFlags_WidthFixed, 250.0f);
					ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
					ImGui::TableHeadersRow();

					for (auto& [AttributeKey, AttributeData] : *Attribute)
					{
						ImGui::TableNextRow();
						ImGui::TableNextColumn();
						ImGui::TextUnformatted(TCHAR_TO_ANSI(*StaticEnum<E_AttribKey>()->GetNameStringByValue(static_cast<uint64>(AttributeKey))));
						ImGui::TableNextColumn();
						ImGui::Text("%f", AttributeData->GetCurrentValue());
					}

					const TSharedPtr<TMap<E_VectorAttrib, TSharedPtr<FConservedVector>>>* VectorAttributes = VectorMapping.Find(Key);
					
					if (VectorAttributes && *VectorAttributes)
					{
						for (auto& [AttributeKey, AttributeData] : **VectorAttributes)
						{
							ImGui::TableNextRow();
							ImGui::TableNextColumn();
							ImGui::TextUnformatted(TCHAR_TO_ANSI(*StaticEnum<E_VectorAttrib>()->GetNameStringByValue(static_cast<uint64>(AttributeKey))));
							ImGui::TableNextColumn();
							ImGui::Text("%s", TCHAR_TO_ANSI(*AttributeData->CurrentValue.ToCompactString()));
						}
						
					}
					ImGui::EndTable();
				}
				
			}
		});
	});
	
}

void ArtilleryDebugger::DrawImGuiInputDebug()
{
	if (CVarEnableImGuiArtilleryInput.GetValueOnGameThread() == 0)
	{
		return;
	}

	CaptureInputDebugData();

	const ImGui::FScopedContext ScopedContext;
	if (!ScopedContext)
		return;

	static bool bShowWindow = true;
	ImGui::SetNextWindowSize(ImVec2(700, 500), ImGuiCond_FirstUseEver);

	ImGui::Begin("Input Debug");

	ImGuiTreeNodeFlags TreeFlags = ImGuiTreeNodeFlags_DefaultOpen;
	if (ImGui::TreeNodeEx("Input Overview", TreeFlags))
	{
		
		for (int32 i = 0; i < InputStreamDebugData.Num(); ++i)
		{

			const FInputStreamDebugData& Data = InputStreamDebugData[i];
			
			ImGui::Text("Player key: %s", *FAnsiString(StaticEnum<E_PlayerKEY>()->GetNameStringByValue((int64)Data.PlayerID)));
		
			// This is mainly to prevent leaking the include here as otherwise yeah it would be easier to just use the real type 
			FArtilleryShell Shell = FArtilleryShell{.MyInputActions = Data.LastRawInputPacketValue};

			ImGui::PushID(i);
			
			// Represent it as a bitset instead of a decimal to be nice (Yeah it's a nasty std include... oh well)
			std::bitset<64> AsBitset = (Data.LastRawInputPacketValue);
			ImGui::Text("Input Debug %s", AsBitset.to_string().c_str());
			
			const float LeftX = Shell.GetStickLeftX();
			const float LeftY = Shell.GetStickLeftY();
			const float RightX = Shell.GetStickRightX();
			const float RightY = Shell.GetStickRightY();
			ImGui::Text("LeftX: %f", LeftX);
		
			ImGui::ProgressBar((LeftX + 1.0f) * .5f );
			ImGui::ProgressBar((RightX+ 1.0f) * .5f);

			float YValues[2] = {LeftY, RightY}; 
			ImGui::PlotHistogram("Y Left/Right", YValues, 2, 0, NULL, -1.0f, 1.0f, ImVec2(0, 20.f));
		
			ImGui::TextUnformatted("Buttons:");
		
			// index is 0 - 19
			for (int32 buttonIndex = 0; buttonIndex < 19; ++buttonIndex)
			{
				ImGui::SameLine();
				bool Value = Shell.GetInputActionByIndex(buttonIndex);
				if (Value)
				{
					// Green
					ImGui::TextColored(ImColor{ 0.0f, 0.50f, 0.0f, 1.0f }, "O");
				}
				else
				{
					// Red
					ImGui::TextColored(ImColor { 1.0f, 0.0f, 0.0f, 1.0f }, "O");
				}
			}
			
			
			if (Data.PlayerID == E_PlayerKEY::CABLE)
			{
				static bool bCompareWithBaseline = false;
				ImGui::Checkbox("Compare with baseline engine", &bCompareWithBaseline);
				if (bCompareWithBaseline)
				{
					ImGui::TextDisabled("(Note that this is very oversimplified and a better tool would use actual realtime timestamps intead of just using the most recent element)");
					APlayerController* LocalPC = GEngine->GetFirstLocalPlayerController(DispatchOwner->GetWorld());
					if (LocalPC)
					{
						float EngineX, EngineY;
						LocalPC->GetInputMouseDelta(EngineX,EngineY);
						ImGui::Text("Mouse X: %f", EngineX);
						ImGui::ProgressBar(FMath::Abs(EngineX) * .25f);
						ImGui::Text("Mouse Y: %f", EngineY);
						ImGui::ProgressBar(FMath::Abs(EngineY) * .25f);
						
						constexpr int32 HistogramNum = 128;
						static float HistogramEngineMouseX[HistogramNum];
						static float HistogramCablingMouseX[HistogramNum];

						// Record when right click is held
						if (Shell.GetInputActionByIndex(Intents::LTriggerIndex))
						{
							static int32 HistogramIndex = 0;
							{
								HistogramEngineMouseX[HistogramIndex] = EngineX;
							}
							{
								HistogramCablingMouseX[HistogramIndex] = Shell.GetStickRightX();
							}
							
							HistogramIndex++;
							HistogramIndex %= HistogramNum;
						}
						
						if (ImPlot::BeginPlot("Line Plots")) {
							ImPlot::SetupAxes("time","value");
							ImPlot::SetNextMarkerStyle(ImPlotMarker_Cross);
							ImPlot::PlotLine("Engine", HistogramEngineMouseX, HistogramNum, 1000);
							ImPlot::SetNextMarkerStyle(ImPlotMarker_Cross);
							ImPlot::PlotLine("Cabling", HistogramCablingMouseX, HistogramNum, 1000);
							ImPlot::EndPlot();
						}
					}
				}
			}

		
		
			ImGui::PopID();
		}
		
		ImGui::TreePop();
	}

	if (ImGui::TreeNodeEx("Mismatch List", TreeFlags))
	{
		if (MismatchHistory.Num() == 0)
		{
			ImGui::Text("No mismatches recorded.");
		}
		else
		{
			// Only display the last x mismatch events (adjust x as needed)
			static const int32 NumEventsToDisplay = 10;
			int32 StartIndex = FMath::Max(0, MismatchHistory.Num() - NumEventsToDisplay);

			// Iterate in reverse order (latest events first)
			for (int32 EventIndex = MismatchHistory.Num() - 1; EventIndex >= StartIndex; --EventIndex)
			{
				const FInputMismatchEvent& Event = MismatchHistory[EventIndex];
				ImGui::Text("Event #%d at %.2f sec", EventIndex, Event.TimeSeconds);

				// For each player in this event, print each field mismatch
				for (const FPlayerInputCompare& PlayerCompare : Event.MismatchedPlayers)
				{
					for (const FRawInputValue& Field : PlayerCompare.InputValues)
					{
						// Only show entries that don't match
						if (!Field.IsMatch)
						{
							ImGui::Text("Player %d | %s: Client = %s, Server = %s",
							            static_cast<int>(PlayerCompare.PlayerID),
							            TCHAR_TO_UTF8(*Field.InputName),
							            TCHAR_TO_UTF8(*Field.ClientValue),
							            TCHAR_TO_UTF8(*Field.ServerValue));
						}
					}
				}
				
				ImGui::Separator();
			}
		}
		
		ImGui::TreePop();
	}

	ImGui::End();
}

void ArtilleryDebugger::CompareRawInputs()
{
    RawInputComparisons.Empty();

    ABarragePlayerController* LocalPC = Cast<ABarragePlayerController>(DispatchOwner->GetWorld()->GetFirstPlayerController());
    if (!LocalPC || !LocalPC->IsLocalController() || ServerInputStreamDebugData.Num() == 0)
    {
        return;
    }

    for (const FInputStreamDebugData& LocalEntry : InputStreamDebugData)
    {
        const FInputStreamDebugData* ServerEntryPtr = ServerInputStreamDebugData.FindByPredicate(
            [&LocalEntry](const FInputStreamDebugData& Elem)
            {
                return (Elem.PlayerID == LocalEntry.PlayerID) &&
                       (Elem.StreamKey == LocalEntry.StreamKey);
            }
        );

        if (!ServerEntryPtr || LocalEntry.PlayerID != LocalPC->TrueName)
        {
            continue;
        }

        bool bHighestMatch = (LocalEntry.HighestInput == ServerEntryPtr->HighestInput);
        bool bRawInputMatch = (LocalEntry.LastRawInputAsString == ServerEntryPtr->LastRawInputAsString);
        bool bSequenceMatches = bHighestMatch && bRawInputMatch;

        if (!bSequenceMatches)
        {
            FPlayerInputCompare PlayerCompare;
            PlayerCompare.PlayerID = LocalEntry.PlayerID;

            {
                FRawInputValue Value;
                Value.SequenceNumber = LocalEntry.HighestInput; // for reference
                Value.InputName      = TEXT("HighestInput");
                Value.ClientValue    = FString::FromInt(LocalEntry.HighestInput);
                Value.ServerValue    = FString::FromInt(ServerEntryPtr->HighestInput);
                Value.IsMatch        = bHighestMatch;
                PlayerCompare.InputValues.Add(Value);
            }

            {
                FRawInputValue Value;
                Value.SequenceNumber = 0;
                Value.InputName      = TEXT("LastRawInput");
                Value.ClientValue    = LocalEntry.LastRawInputAsString;
                Value.ServerValue    = ServerEntryPtr->LastRawInputAsString;
                Value.IsMatch        = bRawInputMatch;
                PlayerCompare.InputValues.Add(Value);
            }

            RawInputComparisons.Add(PlayerCompare);
        }
    }

    if (RawInputComparisons.Num() > 0)
    {
        FInputMismatchEvent NewEvent;
        NewEvent.TimeSeconds = DispatchOwner->GetWorld() ? DispatchOwner->GetWorld()->GetTimeSeconds() : 0.f;
        NewEvent.MismatchedPlayers = RawInputComparisons;

        MismatchHistory.Add(NewEvent);

        const int32 MaxHistoryEntries = 50;
        if (MismatchHistory.Num() > MaxHistoryEntries)
        {
            int32 OverBy = MismatchHistory.Num() - MaxHistoryEntries;
            MismatchHistory.RemoveAt(0, OverBy, /*bAllowShrink=*/false);
        }
    }
}
