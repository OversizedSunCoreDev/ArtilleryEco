// Copyright 2026 Oversized Sun Inc. All Rights Reserved.


#include "BarrageStateRecorderImpl.h"


void BarrageStateRecorderImpl::WriteBytes(const void *inData, size_t inNumBytes)
{
	mStream.write((const char *)inData, inNumBytes);
}

void BarrageStateRecorderImpl::Rewind()
{
	mStream.seekg(0, std::stringstream::beg);
}

void BarrageStateRecorderImpl::Clear()
{
	mStream.clear();
	mStream.str({});
}

void BarrageStateRecorderImpl::ReadBytes(void *outData, size_t inNumBytes)
{
	if (IsValidating())
	{
		// Read data in temporary buffer to compare with current value
		void *data = JPH_STACK_ALLOC(inNumBytes);
		mStream.read((char *)data, inNumBytes);
		if (memcmp(data, outData, inNumBytes) != 0)
		{
			// Mismatch, print error
			UE_LOG(LogTemp, Error, TEXT("Mismatch reading %u bytes"), (uint32)inNumBytes);
			for (size_t i = 0; i < inNumBytes; ++i)
			{
				int b1 = reinterpret_cast<uint8 *>(outData)[i];
				int b2 = reinterpret_cast<uint8 *>(data)[i];
				if (b1 != b2)
					UE_LOG(LogTemp, Error, TEXT("Offset %llu: %02X -> %02X"), i, b1, b2);
			}
			ensure(false);
		}

		// Copy the temporary data to the final destination
		memcpy(outData, data, inNumBytes);
		return;
	}

	mStream.read((char *)outData, inNumBytes);
}

bool BarrageStateRecorderImpl::IsEqual(BarrageStateRecorderImpl &inReference)
{
	// Get length of new state
	mStream.seekg(0, std::stringstream::end);
	std::streamoff this_len = mStream.tellg();
	mStream.seekg(0, std::stringstream::beg);

	// Get length of old state
	inReference.mStream.seekg(0, std::stringstream::end);
	std::streamoff reference_len = inReference.mStream.tellg();
	inReference.mStream.seekg(0, std::stringstream::beg);

	// Compare size
	bool fail = reference_len != this_len;
	if (fail)
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to properly recover state, different stream length!"));
		return false;
	}

	// Compare byte by byte
	for (std::streamoff i = 0, l = this_len; !fail && i < l; ++i)
	{
		fail = inReference.mStream.get() != mStream.get();
		if (fail)
		{
			UE_LOG(LogTemp, Error, TEXT("Failed to properly recover state, different at offset %i!"), (int)i);
			return false;
		}
	}

	return true;
}