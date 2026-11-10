#pragma once

#include <algorithm>
#include <intrin.h>

#include "MashFunctions.h"
#include "Math/Vector4.h"
#include "UObject/ObjectMacros.h"


//only one live thread at a time should have access to this data and a given priority.
//as long as BOTH are true, you're good.
enum AllowedThreadPriority
{
    BusyWorker = 0,
    Ticklite,
    Thistle,
    GameThread,
    Total
};

inline thread_local AllowedThreadPriority FPA_CurrentThreadPriority = GameThread;
// Contract:
// - Fixed writer-owned heads; one writer per ID.
// - Writer publishes one vec3 and one packed band/check word.
// - Reader selects values based onn when the read was fired.
// - The top 16 bits of TSC carry a validator calculated based on the magnitude of the vector
// - No C++ synchronization guarantee is claimed here; this is a low-level, platform-specific publication surface.
template<typename ValueType>
struct FPriorityArray
{
    static constexpr uint32_t MaxWriters = AllowedThreadPriority::Total;
    
    // roughly 3.277 µs per band, widen if you need more protection over relatively fewer threadful writes.
    static constexpr uint32_t BandShift = 14;

    // Packed TSC layout:
    //   top 32 =  band bits
    //   bottom 32 : hash validator
    //this is packed so that the write is atomic. not just to save space. do not separate them.
    static constexpr uint64_t ExtractTop32  = 0xffffffff00000000ull;
    static constexpr uint64_t MaskTop32     = 0x00000000ffffffffull;

    struct alignas(16) RWHeads
    {// Preserve 32 B/head
        ValueType Vec = ValueType();
        uint64 TSC0 = 0;
    };

    alignas(64) RWHeads BandedHeads[MaxWriters];

    FORCEINLINE void Write(const ValueType& In, const uint8& MyID)
    {
        uint64 Band = __rdtsc() >> BandShift;
        RWHeads& Head = BandedHeads[MyID];
        Head.Vec = In;
        uint64 hash = GetTypeHash(Head.Vec);
        Head.TSC0 = (Band  << 32) | (hash);
    }
    
    FORCEINLINE void Write(const ValueType& In)
    {
        uint64 Band = __rdtsc() >> BandShift;
        RWHeads& Head = BandedHeads[FPA_CurrentThreadPriority];
        Head.Vec = In;
        uint64 hash = GetTypeHash(Head.Vec);
        Head.TSC0 = (Band  << 32) | (hash);
    }

    FORCEINLINE void CheckNewerCandidate(const RWHeads& Head, uint64& Newest, ValueType& CurrentCandidate) const
    {
        const uint64 Packed = Head.TSC0;
        const auto Val = Head.Vec;
        auto TestNew = (Packed & ExtractTop32) >> 32; // that shift is actually not needed but.
        const bool bValid =
            (Packed & MaskTop32)
             == GetTypeHash(Val);

        if (bValid && TestNew > Newest)
        {
            Newest = TestNew;
            CurrentCandidate = Val;
        }
    }

    // This turns out to be very very fast.
    // We measure from the highest priority that's valid
    // and if the next-lower priority is more than one band newer,
    // we'll use it. this means that we're "read-stable" once writes stop.
    FORCEINLINE ValueType Read() const
    {
        uint64 Newest = (BandedHeads[0].TSC0 & ExtractTop32) >> 32;  
        ValueType Vec = BandedHeads[0].Vec;
        for(uint32 i = 1; i < MaxWriters; ++i)
        {
            CheckNewerCandidate(BandedHeads[i], Newest, Vec);
		}
        return Vec;
    }
    
    FORCEINLINE ValueType TickAndRecord() 
    {
        const uint64 Band = (__rdtsc() >> BandShift) + 2;// this causes the value to be true into the future for a window longer than slice.
        ValueType IntendedTruth = Read();
        uint64 hash = GetTypeHash(IntendedTruth);
        auto& Head = BandedHeads[0];
        auto IntendedTSC0 = (Band  << 32) | (hash);
        do
        {
            Head.Vec = IntendedTruth;
            std::atomic_signal_fence(std::memory_order_acq_rel);//forces compiler ordering only.
            Head.TSC0 = IntendedTSC0;
        } while (IntendedTSC0 != Head.TSC0);
        return IntendedTruth;
    }
    
    // Call once at the tick boundary, after all writers are quiescent.
    static FORCEINLINE uint64_t MakeFarFutureBand()
    {
        return ((__rdtsc() >> BandShift) + 2ULL) << 32;
    }
    
    //expects something of the form const uint64 FutureBand  ((uint64)((__rdtsc() >> 14) + 2)) << 32;
    //you can use MakeFarFutureBand
    FORCEINLINE ValueType TickAndRecordQuiescent(const uint64 UpshiftedFutureBand)
    {
        uint32_t Winner = 0;
        uint64_t Packed = BandedHeads[0].TSC0;
        uint32_t Newest = uint32_t(Packed >> 32);

        for (uint32_t i = 1; i < MaxWriters; ++i)
        {
            const uint64_t Candidate = BandedHeads[i].TSC0;
            const uint32_t Band = uint32_t(Candidate >> 32);

            if (Band > Newest)
            {
                Newest = Band;
                Winner = i;
                Packed = Candidate;
            }
        }

        // One vector load, after selecting the winner.
        ValueType Result = BandedHeads[Winner].Vec;

        // Reuse the validated checksum from the winning head.
        // Unpublished heads have TSC0 == 0.
        const uint32_t Hash = Packed
            ? uint32_t(Packed)
            : uint32_t(GetTypeHash(Result));

        auto& Final = BandedHeads[0];
        Final.Vec = Result;

        std::atomic_signal_fence(std::memory_order_release);
        Final.TSC0 = UpshiftedFutureBand | Hash;

        return Result;
    }
};
