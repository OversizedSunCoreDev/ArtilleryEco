// Copyright 2026 Oversized Sun Inc. All Rights Reserved.

#pragma once

#include <Jolt/Jolt.h>
#include <Jolt/Physics/StateRecorder.h>
#include <sstream>

/**
 * This is 90% identical to Jolt's StateRecorderImpl but we add the ability to copy these
 * 
 * Implementation of the StateRecorder class that uses a stringstream as underlying store and that implements checking if the state doesn't change upon reading
 */
class BARRAGE_API BarrageStateRecorderImpl final : public JPH::StateRecorder
{
public:
	/// Constructor
	BarrageStateRecorderImpl() = default;
	BarrageStateRecorderImpl(BarrageStateRecorderImpl &&inRHS)				: StateRecorder(inRHS), mStream(std::move(inRHS.mStream)) { }
	
	// New in Barrage: a ctor that copies
	BarrageStateRecorderImpl(const BarrageStateRecorderImpl & inRHS) : StateRecorder(inRHS), mStream(inRHS.mStream.str()) { }

	// New in Barrage: operator overloads for =
	BarrageStateRecorderImpl& operator = (const BarrageStateRecorderImpl& inOther)
	{
		SetValidating(inOther.IsValidating());
		// Notable the other ctor doesn't copy if we are in the last part, which I mimic here
		// I do not know why as that seems wrong... A good example of why ctors like that are a headache I suppose
		//SetIsLastPart(inOther.IsLastPart());
		
		// Do we want to move this? I think no...
		mStream = std::stringstream(inOther.mStream.str());
		return *this;
	};

	/// Write a string of bytes to the binary stream
	virtual void		WriteBytes(const void *inData, size_t inNumBytes) override;

	/// Rewind the stream for reading
	void				Rewind();

	/// Clear the stream for reuse
	void				Clear();

	/// Read a string of bytes from the binary stream
	virtual void		ReadBytes(void *outData, size_t inNumBytes) override;

	// See StreamIn
	virtual bool		IsEOF() const override										{ return mStream.eof(); }

	// See StreamIn / StreamOut
	virtual bool		IsFailed() const override									{ return mStream.fail(); }

	/// Compare this state with a reference state and ensure they are the same
	bool				IsEqual(BarrageStateRecorderImpl &inReference);

	/// Convert the binary data to a string
	std::string			GetData() const												{ return mStream.str(); }

	/// Get size of the binary data in bytes
	size_t				GetDataSize()												{ return size_t(mStream.tellp()); }

	std::stringstream	mStream;
};