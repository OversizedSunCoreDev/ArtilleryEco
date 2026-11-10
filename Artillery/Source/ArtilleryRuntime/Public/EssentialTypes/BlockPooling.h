#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <type_traits>
#include "ConservedAttribute.h"
#include "ConservedKey.h"
#include "ConservedVector.h"
#include "Structures/RollbackBlock.h"
#include <utility>
#include <immintrin.h>
#include "Memory/IntraTickThreadblindAlloc.h"

struct InternalFlatOffset
{
	// Format [type:4][metadata:8][key:20], where key is [page:9][slot:11].
	uint32 BinaryPayload = 0;
	static constexpr uint32 MetaMask = 0x0FF00000;
	static constexpr uint32 KeyMask = 0x000FFFFF;
	static constexpr uint32 PagedOffsetFragment = 0x000007FF;
	static constexpr uint8 DataOffset = 28;
	static constexpr uint8 MetaOffset = 20;
	static constexpr uint8 CoreOffset = 11;

	enum E_Format { Invalid, Var, Key, Vect3 };

	uint32 GetIntraPageAddress() const { return BinaryPayload & PagedOffsetFragment; }
	uint32 GetKey() const { return BinaryPayload & KeyMask; }
	uint32 GetMeta() const { return (BinaryPayload & MetaMask) >> MetaOffset; }
	E_Format GetType() const { return static_cast<E_Format>(BinaryPayload >> DataOffset); }
	InternalFlatOffset() = default;

	InternalFlatOffset(E_Format archetype, uint32 twentyBitOffset)
		: BinaryPayload((uint32(archetype) << DataOffset) | twentyBitOffset)
	{
	}
};

// Owns the backing TLSF storage; allocators that borrow it must not outlive this region.
struct UnderlyingTLSFRegion
{
	static constexpr size_t meg = 1048576;
	IntraTickThreadblindAlloc<char>::TrueLifecycleManager Underlying = nullptr;
	IntraTickThreadblindAlloc<char> BaseAlloc;

	explicit UnderlyingTLSFRegion(uint16 megabytes = 64)
	{
		BaseAlloc.Size = size_t(megabytes) * meg;
		Underlying = BaseAlloc.Init();
	}
	
	~UnderlyingTLSFRegion() { delete[] Underlying; } 	// The borrowing allocators do not own this buffer. Destroy them before this region.
};

// POD-oriented grow-only page pool, with rollback-window deferred reclamation.
// BlockOffsets are BYTES from the TLSF arena's InitialPool, NOT Block indices.
// A zero table entry means "page not allocated" (TLSF's pool header occupies base).
//the next optimization step would probably be swapping the memory layout for the actual attribs around
//so that finalization can be done faster.
template <typename Type, InternalFlatOffset::E_Format Archetype>
struct BlockPooling
{
	using Block = FlatPoolBlock<Type>;
	IntraTickThreadblindAlloc<Block> UnderlyingAllocator;
	
	static constexpr uint8 BitsOfInit = 11;
	static constexpr uint8 CachePages = 32;
	static constexpr uint32 SlotsPerWord = 64;
	static constexpr uint32 SlotsPerPage = 1u << 11;
	static constexpr uint32 PrefetchDistance = 16;
	uint32 BlockOffsets[CachePages] = {};
	using AllPagesKillList = RBBitKill[CachePages];
	bool BufferFront = true;
	AllPagesKillList Buffers[2] = {};

	// All pages—including page zero—are acquired from the SAME TLSF arena.
	// The allocator's InitialPool must point to the first byte of that arena.
	UE_FORCEINLINE_HINT Block* Page(uint32 page)
	{
		auto* base = reinterpret_cast<std::byte*>(UnderlyingAllocator.InitialPool);
		return reinterpret_cast<Block*>(base + BlockOffsets[page]);
	}

	UE_FORCEINLINE_HINT const Block* Page(uint32 page) const
	{
		auto* base = reinterpret_cast<const std::byte*>(UnderlyingAllocator.InitialPool);
		return reinterpret_cast<const Block*>(base + BlockOffsets[page]);
	}

	InternalFlatOffset galloc()
	{
		for (uint32 page = 0; page < CachePages; ++page)
		{
			if (BlockOffsets[page] == 0)
			{
				// Plain tlsf_malloc guarantees only 8-byte alignment on x64.
				void* raw = tlsf_memalign(UnderlyingAllocator.UnderlyingTlsf, alignof(Block), sizeof(Block));
				if (!raw)
				{
					return {InternalFlatOffset::Invalid, 0};
				}
				const auto base = reinterpret_cast<std::uintptr_t>(UnderlyingAllocator.InitialPool);
				const auto address = reinterpret_cast<std::uintptr_t>(raw);
				const auto limit = std::numeric_limits<uint32>::max();
				const bool outOfRange = address <= base || address - base > limit ||
					UnderlyingAllocator.Size < sizeof(Block) ||
					address - base > UnderlyingAllocator.Size - sizeof(Block);
				if (outOfRange)
				{
					tlsf_free(UnderlyingAllocator.UnderlyingTlsf, raw);
					return {InternalFlatOffset::Invalid, 0};
				}
				::new(raw) Block();
				BlockOffsets[page] = uint32(address - base);
			}

			const int index = Page(page)->Register();
			if (index != -1)
			{
				return {Archetype, (page << BitsOfInit) | uint32(index)};
			}
		}
		return {InternalFlatOffset::Invalid, 0};
	}

	// Record a pending free. It cannot be reallocated until its kill mask is applied.
	void release(InternalFlatOffset target)
	{
		const uint32 key = target.GetKey();
		Buffers[BufferFront][key >> BitsOfInit].Unset(key & InternalFlatOffset::PagedOffsetFragment);
	}

	void ProcessFreeList()
	{
		for (uint32 page = 0; page < CachePages; ++page)
		{
			if (BlockOffsets[page] != 0)
			{
				Page(page)->Memory.BitSetTrie.BulkUnset(Buffers[BufferFront][page]);
			}
		}
	}

	explicit BlockPooling(const IntraTickThreadblindAlloc<Block>& allocator)
		: UnderlyingAllocator(allocator)
	{}

	static FORCEINLINE void PrefetchHead(Type* Slab, uint32 Index)
	{
		if (Index < SlotsPerPage)
		{
			_mm_prefetch(reinterpret_cast<const char*>(&Slab[Index].Head.BandedHeads[0]), _MM_HINT_T0);
		}
	}

	// Issue 8 prefetches, THEN finalize 8 objects.
	// With PrefetchHeads=false, the prefetches compile out.
	template <bool PrefetchHeads, size_t... I>
	static FORCEINLINE void FinalizeEight(Type* Slab, uint32 First, uint64 HistorySlot, uint64 FutureBand, std::index_sequence<I...>)
	{
		if constexpr (PrefetchHeads)
		{
			(PrefetchHead(Slab, First + uint32(I) + PrefetchDistance), ...);
		}
		(Type::CloseTickUncontested(Slab[First + uint32(I)], HistorySlot, FutureBand), ...);
	}

	template <bool PrefetchHeads>
	static FORCEINLINE void FinalizeOne(Type* Slab, uint32 Index, uint64 HistorySlot, uint64 FutureBand)
	{
		if constexpr (PrefetchHeads)
		{
			PrefetchHead(Slab, Index + PrefetchDistance);
		}
		Type::CloseTickUncontested(Slab[Index], HistorySlot, FutureBand);
	}

	// true:  8-way batched head prefetch +16
	// false: 8-way unrolled, no prefetch
	template <bool PrefetchHeads = true>
	FORCEINLINE void FinalizePage(int32 PageIndex, uint64 HistorySlot, uint64 FutureBand)
	{
		if (BlockOffsets[PageIndex] == 0)
		{
			return;
		}
		auto& Memory = Page(uint32(PageIndex))->Memory;
		Type* Slab = Memory.Slab;
		const auto& Trie = Memory.BitSetTrie;
		for (uint32 Word = 0; Word < RBBWidth; ++Word)
		{
			const uint32 Base = Word * SlotsPerWord;
			uint64 Bits = Trie.Bit.s[Word];
			if (!Bits)
			{
				continue;
			}
			const uint32 Runs =  std::popcount(Bits & ~(Bits << 1));
			const uint32 Count = std::popcount(Bits);
			if (Count >= 4u * Runs)
			{
				while (Bits)
				{
					const uint32 Start = std::countr_zero(Bits);
					const uint32 Length = std::countr_one(Bits >> Start);
					const uint32 First = Base + Start;
					uint32 i = 0;
					for (; i + 8 <= Length; i += 8)
					{
						FinalizeEight<PrefetchHeads>(Slab, First + i, HistorySlot, FutureBand, std::make_index_sequence<8>{});
					}
					for (; i < Length; ++i) // Handle the remaining 0-7 elements.
					{
						FinalizeOne<PrefetchHeads>(Slab, First + i, HistorySlot, FutureBand);
					}
					const uint64 Mask = (UINT64_MAX >> (64u - Length)) << Start;
					Bits &= ~Mask;
				}
			}
			else
			{
				while (Bits)
				{
					const uint32 Index = Base + std::countr_zero(Bits); // Fragmented occupancy: retain scalar CTZ path.
					FinalizeOne<PrefetchHeads>(Slab, Index, HistorySlot, FutureBand);
					Bits &= Bits - 1;
				}
			}
		}
	}
	
	// apply the adaptive finalize across pages. here's where parallelization would go.
	FORCEINLINE void FinalizeTick(const uint64 HistorySlot)
	{
		static_assert(RBBWidth * SlotsPerWord == SlotsPerPage);
		const uint64 FutureBand = MakeFutureBand();
		for (int32 PageIndex = 0; PageIndex < CachePages; ++PageIndex)
		{
			FinalizePage<true>(PageIndex, HistorySlot, FutureBand);
		}
	}
	
	static FORCEINLINE uint64 MakeFutureBand()
	{
		return ((__rdtsc() >> FPriorityArray<FVector3d>::BandShift) + 2ULL) << 32;
	}
	//since this is the client method, I've put it at the end.
	void CloseTick(ArtilleryTime tick)
	{
		if (tick % HACK_CurrentMaxRollbackTicks == 0)
		{
			BufferFront = !BufferFront;
			ProcessFreeList(); // Consume the previously retired buffer.
		}
		FinalizeTick(tick);
	}
};
