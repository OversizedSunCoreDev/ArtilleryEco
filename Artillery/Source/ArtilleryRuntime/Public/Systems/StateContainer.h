#pragma once



#include "ArtilleryShell.h"
#include "BarrageStateRecorderImpl.h"
#include "SkeletonTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "StateContainer.generated.h"
// Forward declarations
class UBarrageDispatch;
class UArtilleryDispatch;


USTRUCT()
struct FArtilleryGenericData
{
    GENERATED_BODY()
};


// Stores the entire predicted state of one frame for rollback
USTRUCT()
struct FArtilleryDataBuffer
{
    GENERATED_BODY()
    
    FArtilleryDataBuffer() = default;

    // Manually clear out containers etc
    void Reset();
    
    // Copy containers into this one from another data buffer
    void CopyFrom(const FArtilleryDataBuffer& Other);
    

    UPROPERTY()
    uint32 SequenceNumber = 0;
    UPROPERTY()
    bool bIsValid = false;
    UPROPERTY()
    bool bIsVerified = false;
    
    ArtilleryTime TimeStamp = 0;
    
    TMap<PlayerKey, FArtilleryShell> Inputs;
    
    BarrageStateRecorderImpl PhysicsData;
    
    // Allows users to provide their own structs for serializing data in a more unreal-friendly manner
    UPROPERTY()
    TArray<TInstancedStruct<FArtilleryGenericData>> GenericData;
    
    // Raw bytes that can be used by any Artillery Object. Warning: mismatched offsets WILL explode upon read/write
    UPROPERTY()
    TArray<uint8> RawBytes;
};

class FArtilleryStateManager
{
public:
    FArtilleryStateManager(uint32 InBufferSize = 40)
    {
        BufferSize = InBufferSize;
        Ticks.Init(FArtilleryDataBuffer(), InBufferSize);
    };
    void Initialize(UWorld* World)
    {

    };
    FArtilleryDataBuffer& PrepareStoredTickAndGetRef(uint32 FrameNumber, bool bIsVerified = false)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(FArtilleryGameSim::PrepareStoredTickAndGetRef)

        if (FrameNumber >= OldestSequence + BufferSize) {
            OldestSequence = FrameNumber - BufferSize + 1;
        }

        uint32 Index = FrameNumber % BufferSize;
        
        FArtilleryDataBuffer& ReturnedRef = Ticks[Index];
        // Reset this container so we don't use stale info
        ReturnedRef.Reset();
        
        ReturnedRef.SequenceNumber = FrameNumber;
        ReturnedRef.bIsValid = true;
        ReturnedRef.bIsVerified = bIsVerified;
        SequenceRange = FMath::Max(SequenceRange, FrameNumber - OldestSequence + 1);

        if (bIsVerified)
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(Copy verified)
            VerifiedTick.CopyFrom(Ticks[Index]);
            LastVerifiedTick = FrameNumber;
        }
        //do not auto-promote the first frame stored; "verified" means the server said so or we've fallen out of recovery window,
        //and until that happens RollbackToVerified should no-op.
        
        return ReturnedRef;
    }

    FArtilleryDataBuffer* GetTick(uint32 TickNumber)
    {
        if (VerifiedTick.bIsValid && VerifiedTick.SequenceNumber == TickNumber)
        {
            return &VerifiedTick;
        }

        if (TickNumber < OldestSequence || TickNumber >= OldestSequence + SequenceRange)
        {
            return nullptr;
        }
        uint32 Index = TickNumber % BufferSize;
        FArtilleryDataBuffer* Frame = &Ticks[Index];
        return (Frame->bIsValid && Frame->SequenceNumber == TickNumber) ? Frame : nullptr;
    }

    void StoreVerified(uint32 FrameNumber)
    {
        FArtilleryDataBuffer* VerifiedFramePtr = GetTick(FrameNumber);
        if (ensure(VerifiedFramePtr))
        {
            VerifiedFramePtr->bIsVerified = true;
            VerifiedFramePtr->bIsValid = true;
            VerifiedTick = *VerifiedFramePtr;
            LastVerifiedTick = FrameNumber;
        }
    }

    void Shutdown()
    {
        Ticks.Empty();
        VerifiedTick = FArtilleryDataBuffer();
        LastVerifiedTick = 0;
    }

    bool HasVerifiedFrame() const { return VerifiedTick.bIsValid; }
    uint32 GetLastVerifiedSequence() const { return LastVerifiedTick; }
    uint32 GetOldestSequence() const { return OldestSequence; }

private:
    TArray<FArtilleryDataBuffer> Ticks;
    FArtilleryDataBuffer VerifiedTick;
    uint32 BufferSize = 20;
    uint32 OldestSequence = 0;
    uint32 SequenceRange = 0;
    uint32 LastVerifiedTick = 0;
};
