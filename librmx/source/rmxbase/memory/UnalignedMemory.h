/*
*	rmx Library
*	Copyright (C) 2008-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#pragma once


#include "rmxbase/base/Types.h"



#include <cstring>


namespace rmx
{
	// Write to a memory address without any alignment requirements
	//  -> A direct write through a casted pointer is not safe on ARM, where the compiler may use instructions that don't support misaligned addresses
	template<typename T>
	FORCE_INLINE void writeMemoryUnaligned(void* pointer, T value)
	{
		memcpy(pointer, &value, sizeof(T));
	}

#if !defined(__vita__)
	template<typename T>
	T readMemoryUnaligned(const void* pointer) { return *(T*)pointer; }

	template<typename T>
	T readMemoryUnalignedSwapped(const void* pointer) { return swapBytes<T>(*(T*)pointer); }
#else
	// With a fixed size, the compiler turns memcpy into plain unaligned load instructions (supported by the Cortex-A9), without any function call
	template<typename T>
	FORCE_INLINE T readMemoryUnaligned(const void* pointer)
	{
		T val;
		memcpy(&val, pointer, sizeof(T));
		return val;
	}

	template<typename T>
	FORCE_INLINE T readMemoryUnalignedSwapped(const void* pointer)
	{
		T val;
		memcpy(&val, pointer, sizeof(T));
		return swapBytes<T>(val);
	}
#endif

#if defined(__arm__) && !defined(__vita__)
	template<> uint16 readMemoryUnaligned(const void* pointer);
	template<> uint32 readMemoryUnaligned(const void* pointer);
	template<> uint64 readMemoryUnaligned(const void* pointer);

	template<> uint16 readMemoryUnalignedSwapped(const void* pointer);
	template<> uint32 readMemoryUnalignedSwapped(const void* pointer);
	template<> uint64 readMemoryUnalignedSwapped(const void* pointer);
#endif
}
