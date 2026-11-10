#pragma once
#include <bit>
#include <bitset>
#include <boost/multiprecision/fwd.hpp>

#include "LCM_Config.h"

//these two have to change together or you will have a very very very bad time.
constexpr uint8 RBBWidth = 32;
//unset
struct RBBitset
{
	uint64 s[RBBWidth];
	RBBitset()
		{
		memset(s, 0, sizeof(s));
		};
};
//starts with all bits set, used for masks that we represent free-lists with. applied to the rbbitset, but out of scope for the basic block.
//however, it is layout-dependent on the rbbitset, so we define it here as a helper struct
struct alignas(64)  RBBitKill
{
	uint64 s[RBBWidth];
	RBBitKill()
	{
		memset(s, 0xFF, sizeof(s));
	};
	void FORCEINLINE Unset(unsigned long index)
	{
		const auto page = index >> 6;//6 == k/64
		s[page] &= ~(uint64_t{1}<< (index & 63));
	}
};
//This is enormously faster than almost any other solution.
struct FOccupancyTrie
{
	uint32_t MapAll = 0; //set if all
	alignas(64) RBBitset Bit = RBBitset();
	//returns -1 if full.
	auto FORCEINLINE SetFirst()
	{
		if (MapAll != UINT32_MAX)
		{
			auto to = std::countr_one(MapAll); //we don't operate on a full trie thanks to the if. so we step past all full.
			auto at = std::countr_one(Bit.s[to]);
			Bit.s[to] |= (1ull << (at));// we won't be operating on anything with 64 set bits, thanks to mapall
			auto set = std::popcount(Bit.s[to]);
			MapAll |= (set/64) << to;//no branch
			return to*64 + at;
		}
		return -1;
	}
	void FORCEINLINE Unset(long index)
	{
		const auto page = index >> 6;//6 == k/64
		Bit.s[page] &= ~(uint64_t{1}<< (index & 63));
		MapAll &= ~(uint32_t{1} << page);
	}
	// Apply the entire kill-mask, then reset it for the next rollback window.
	// Eight explicit 256-bit chunks (32 words total); no AVX2 loop.
	// MapAll retains a bit only if the corresponding kill-mask word was all ones.
	void FORCEINLINE BulkUnset(RBBitKill& Kill)
	{
		static_assert(RBBWidth == 32, "2048-bit rollback mask required");
		const __m256i Ones = _mm256_set1_epi64x(-1);
		uint32_t KeepFull = 0;
		// Bits 0..255, and so on.
		const __m256i Mask0 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Kill.s + 0));
		const __m256i Bits0 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Bit.s + 0));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Bit.s + 0), _mm256_and_si256(Bits0, Mask0));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Kill.s + 0), Ones);
		const __m256i Unchanged0 = _mm256_cmpeq_epi64(Mask0, Ones);
		KeepFull |= uint32_t(_mm256_movemask_pd(_mm256_castsi256_pd(Unchanged0))) << 0;

		const __m256i Mask4 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Kill.s + 4));
		const __m256i Bits4 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Bit.s + 4));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Bit.s + 4), _mm256_and_si256(Bits4, Mask4));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Kill.s + 4), Ones);
		const __m256i Unchanged4 = _mm256_cmpeq_epi64(Mask4, Ones);
		KeepFull |= uint32_t(_mm256_movemask_pd(_mm256_castsi256_pd(Unchanged4))) << 4;
		
		const __m256i Mask8 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Kill.s + 8));
		const __m256i Bits8 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Bit.s + 8));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Bit.s + 8), _mm256_and_si256(Bits8, Mask8));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Kill.s + 8), Ones);
		const __m256i Unchanged8 = _mm256_cmpeq_epi64(Mask8, Ones);
		KeepFull |= uint32_t(_mm256_movemask_pd(_mm256_castsi256_pd(Unchanged8))) << 8;
		
		const __m256i Mask12 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Kill.s + 12));
		const __m256i Bits12 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Bit.s + 12));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Bit.s + 12), _mm256_and_si256(Bits12, Mask12));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Kill.s + 12), Ones);
		const __m256i Unchanged12 = _mm256_cmpeq_epi64(Mask12, Ones);
		KeepFull |= uint32_t(_mm256_movemask_pd(_mm256_castsi256_pd(Unchanged12))) << 12;
		
		const __m256i Mask16 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Kill.s + 16));
		const __m256i Bits16 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Bit.s + 16));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Bit.s + 16), _mm256_and_si256(Bits16, Mask16));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Kill.s + 16), Ones);
		const __m256i Unchanged16 = _mm256_cmpeq_epi64(Mask16, Ones);
		KeepFull |= uint32_t(_mm256_movemask_pd(_mm256_castsi256_pd(Unchanged16))) << 16;
		
		const __m256i Mask20 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Kill.s + 20));
		const __m256i Bits20 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Bit.s + 20));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Bit.s + 20), _mm256_and_si256(Bits20, Mask20));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Kill.s + 20), Ones);
		const __m256i Unchanged20 = _mm256_cmpeq_epi64(Mask20, Ones);
		KeepFull |= uint32_t(_mm256_movemask_pd(_mm256_castsi256_pd(Unchanged20))) << 20;
		
		const __m256i Mask24 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Kill.s + 24));
		const __m256i Bits24 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Bit.s + 24));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Bit.s + 24), _mm256_and_si256(Bits24, Mask24));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Kill.s + 24), Ones);
		const __m256i Unchanged24 = _mm256_cmpeq_epi64(Mask24, Ones);
		KeepFull |= uint32_t(_mm256_movemask_pd(_mm256_castsi256_pd(Unchanged24))) << 24;
		
		const __m256i Mask28 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Kill.s + 28));
		const __m256i Bits28 = _mm256_load_si256(reinterpret_cast<const __m256i*>(Bit.s + 28));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Bit.s + 28), _mm256_and_si256(Bits28, Mask28));
		_mm256_store_si256(reinterpret_cast<__m256i*>(Kill.s + 28), Ones);
		const __m256i Unchanged28 = _mm256_cmpeq_epi64(Mask28, Ones);
		KeepFull |= uint32_t(_mm256_movemask_pd(_mm256_castsi256_pd(Unchanged28))) << 28;
		MapAll &= KeepFull;
	}
};

//this is a slab of memory.
//most games will end up allocating around 6 of these at start up.
template<class ValueType>
struct RollbackBlock
{
	ValueType Slab[2048];
	alignas(64)
	FOccupancyTrie BitSetTrie;
};

//Tattrib MUST be a flat data structure.
template<class TAttrib>
struct FlatPoolBlock
{
	RollbackBlock<TAttrib> Memory;
	int Register()
	{
		const int index = Memory.BitSetTrie.SetFirst();
		if (index != -1)
		{
			Memory.Slab[index].zero();
		}
		return index;
	}
	//RARELY used. generally, bulk fre is performed, hence the zero on register.
	void Deregister(int index)
	{
		Memory.Slab[index].zero();
		std::atomic_signal_fence(std::memory_order_acq_rel);//forces compiler ordering only.
		Memory.BitSetTrie.Unset(index);
	}
};