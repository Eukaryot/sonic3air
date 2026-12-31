/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#include "sonic3air/pch.h"
#include "sonic3air/scriptimpl/ScriptImplementations.h"

#include "oxygen/application/video/VideoOut.h"
#include "oxygen/rendering/utils/Kosinski.h"
#include "oxygen/simulation/EmulatorInterface.h"
#include "oxygen/simulation/RuntimeEnvironment.h"
#include "oxygen/simulation/bindings/RendererBindings.h"

#include <lemon/program/function/FunctionWrapper.h>
#include <lemon/program/Module.h>
#include <lemon/program/ModuleBindingsBuilder.h>
#include <lemon/program/Program.h>
#include <lemon/program/function/NativeFunction.h>


namespace s3air
{

	inline EmulatorInterface& getEmulatorInterface()
	{
		return *lemon::Runtime::getActiveEnvironmentSafe<RuntimeEnvironment>().mEmulatorInterface;
	}

	void kosinskiDecompress()
	{
		EmulatorInterface& emulatorInterface = getEmulatorInterface();
		uint32& A0 = emulatorInterface.getRegister(EmulatorInterface::Register::A0);
		uint32& A1 = emulatorInterface.getRegister(EmulatorInterface::Register::A1);

		// TODO: The RAM writes here won't trigger watches, though they should
		uint8* initialPointer = emulatorInterface.getMemoryPointer(A1, false, 1);
		uint8* pointer = initialPointer;
		Kosinski::decompress(emulatorInterface, pointer, A0);

		A1 += (uint32)(pointer - initialPointer);
	}

	void writeScrollOffsetsShared(uint32 value)
	{
		EmulatorInterface& emulatorInterface = getEmulatorInterface();
		const int height = VideoOut::instance().getScreenHeight();
		for (int line = 0; line < height; ++line)
		{
			emulatorInterface.writeMemory32(0xffffe000 + line * 4, value);
		}
	}

	void writeScrollOffsets()
	{
		EmulatorInterface& emulatorInterface = getEmulatorInterface();
		const uint16 foregroundX = -(int16)emulatorInterface.readMemory16(0xffffee80);
		const uint16 backgroundX = -(int16)emulatorInterface.readMemory16(0xffffee8c);
		writeScrollOffsetsShared(((uint32)foregroundX << 16) | backgroundX);
	}

	void writeScrollOffsetsFlipped()
	{
		EmulatorInterface& emulatorInterface = getEmulatorInterface();
		const uint16 foregroundX = -(int16)emulatorInterface.readMemory16(0xffffee80);
		const uint16 backgroundX = -(int16)emulatorInterface.readMemory16(0xffffee8c);
		writeScrollOffsetsShared(((uint32)backgroundX << 16) | foregroundX);
	}

	uint32 putNybbles(uint32 input, uint16 count, uint8 value)
	{
		for (uint16 i = 0; i < count; ++i)
		{
			input = (input << 4) | value;
		}
		return input;
	}


	// TEST!
	void decompressKosinskiData(uint32 sourceAddress, uint16 targetInVRAM)
	{
		// Get the decompressed size
		EmulatorInterface& emulatorInterface = getEmulatorInterface();
		uint16 size = emulatorInterface.readMemory16(sourceAddress);
		if (size == 0xa000)
			size = 0x8000;
		uint32 inputAddress = sourceAddress + 2;

		while (size > 0)
		{
			uint8 buffer[0x1000];
			uint8* pointer = buffer;
			Kosinski::decompress(emulatorInterface, pointer, inputAddress);

			const uint16 bytes = std::min<uint16>(size, 0x1000);
			uint8* dst = emulatorInterface.getVRam() + targetInVRAM;
			const uint8* src = buffer;
			for (uint16 i = 0; i < bytes; i += 2)
			{
				dst[0] = src[1];
				dst[1] = src[0];
				src += 2;
				dst += 2;
			}

			if (size < 0x1000)
				break;

			targetInVRAM += 0x1000;
			size -= bytes;
			inputAddress += 8;	// This is needed, but why...?
		}
	}


	// The following functions are exact replacements for script functions in "nemesis.lemon" and "enigma.lemon", including the register values they leave behind.
	//  -> The script versions take long enough to cause a noticeable hitch on slow devices, e.g. when a special stage starts.

	inline void setLow8(uint32& reg, uint8 value)	 { reg = (reg & 0xffffff00) | value; }
	inline void setLow16(uint32& reg, uint16 value)  { reg = (reg & 0xffff0000) | value; }

	struct Registers
	{
		inline explicit Registers(EmulatorInterface& emulatorInterface) :
			D(&emulatorInterface.getRegister((size_t)0)), A(&emulatorInterface.getRegister((size_t)8))
		{}
		uint32* D;
		uint32* A;
	};

	// Script function "fn0016a8": Build the code table
	void nemesisBuildCodeTable()
	{
		EmulatorInterface& emulatorInterface = getEmulatorInterface();
		const Registers reg(emulatorInterface);
		uint32& D0 = reg.D[0];
		uint32& D1 = reg.D[1];
		uint32& D7 = reg.D[7];
		uint32& A0 = reg.A[0];
		const uint32 A1 = reg.A[1];

		D0 = emulatorInterface.readMemory8(A0);
		++A0;
		while ((uint8)D0 != 0xff)
		{
			setLow16(D7, (uint16)D0);
			while (true)
			{
				setLow8(D0, emulatorInterface.readMemory8(A0));
				++A0;
				if ((uint8)D0 >= 0x80)
					break;

				const uint16 codeLength = D0 & 0x0f;
				setLow16(D7, (uint16)((D7 & 0x0f) | (D0 & 0x70) | (codeLength << 8)));
				RMX_CHECK(codeLength <= 8, "Encountered invalid Nemesis compressed data at " << rmx::hexString(A0 - 1, 6), return);

				D1 = 9 - codeLength;
				setLow16(D0, (uint16)(emulatorInterface.readMemory8(A0) << D1));
				++A0;

				// Fill all table entries starting with that code
				const uint32 bytes = 1 << D1;
				uint8* pointer = emulatorInterface.getMemoryPointer(A1 + (uint16)D0, true, bytes);
				for (uint32 i = 0; i < bytes; i += 2)
				{
					pointer[i] = (uint8)(D7 >> 8);
					pointer[i + 1] = (uint8)D7;
				}
			}
		}
	}

	// Script function "fn00163c": Decompress tiles and write them to VRAM or RAM
	void nemesisDecompressTiles()
	{
		EmulatorInterface& emulatorInterface = getEmulatorInterface();
		const Registers reg(emulatorInterface);
		uint32& D0 = reg.D[0];
		uint32& D1 = reg.D[1];
		uint32& D2 = reg.D[2];
		uint32& D3 = reg.D[3];
		uint32& D4 = reg.D[4];
		uint32& D5 = reg.D[5];
		uint32& D6 = reg.D[6];
		uint32& D7 = reg.D[7];
		uint32& A0 = reg.A[0];
		const uint32 A1 = reg.A[1];
		const uint32 A3 = reg.A[3];
		uint32& A4 = reg.A[4];
		uint32& A5 = reg.A[5];

		const bool useXOR = (A3 == 0x001686 || A3 == 0x00169c);
		const bool writeToRAM = (A3 == 0x00169c && A4 != 0xc00004);
		RMX_CHECK(useXOR || A3 == 0x00167c, "Invalid variant for Nemesis data loading", return);

		const auto fetchBits = [&]()
		{
			if ((uint16)D6 < 9)
			{
				setLow16(D6, (uint16)(D6 + 8));
				setLow16(D5, (uint16)((D5 << 8) + emulatorInterface.readMemory8(A0)));
				++A0;
			}
		};

		// Script function "fn001604_gatherData"
		const auto gatherData = [&]()
		{
			setLow16(D7, (uint16)(D6 - 8));
			setLow16(D1, (uint16)((uint16)D5 >> (D7 & 0x0f)));
			if ((uint8)D1 >= 0xfc)
			{
				setLow16(D6, (uint16)(D6 - 6));
				fetchBits();

				setLow16(D6, (uint16)(D6 - 7));
				const uint16 value = (uint16)D5 >> (D6 & 0x0f);
				setLow16(D0, (value & 0x70) >> 4);
				setLow16(D1, value & 0x0f);
				fetchBits();
			}
			else
			{
				const uint16 entry = emulatorInterface.readMemory16(A1 + (uint8)D1 * 2);
				setLow16(D6, (uint16)(D6 - (int8)(entry >> 8)));
				fetchBits();

				setLow16(D0, (entry & 0xf0) >> 4);
				setLow16(D1, entry & 0x0f);
			}
		};

		if ((int16)D0 < 0)
		{
			gatherData();
		}

		while (true)
		{
			const uint16 count = std::min((uint16)D3, (uint16)(D0 + 1));
			D4 = putNybbles(D4, count, (uint8)D1);

			if (count < (uint16)D3)
			{
				setLow16(D3, (uint16)(D3 - count));
				setLow16(D0, 0xffff);
				gatherData();
			}
			else
			{
				if (useXOR)
					D2 ^= D4;
				const uint32 output = useXOR ? D2 : D4;
				if (writeToRAM)
				{
					emulatorInterface.writeMemory32(A4, output);
					A4 += 4;
				}
				else
				{
					RendererBindings::writeVDPData32(output);
				}

				D4 = 0;
				--A5;
				if ((uint16)A5 == 0)
				{
					setLow16(D0, (uint16)(D0 - (D3 - 1)));
					setLow16(D3, 0);
					return;
				}

				setLow16(D0, (uint16)(D0 - D3));
				D3 = 8;
			}
		}
	}

	// Script function "Enigma.Decompress"
	//  -> That one restores the values of all registers it changes, except for A0
	void enigmaDecompress()
	{
		EmulatorInterface& emulatorInterface = getEmulatorInterface();
		const Registers reg(emulatorInterface);
		uint32& A0 = reg.A[0];

		// The script version saves the registers on the stack, so it has the same content there afterwards
		{
			uint32 address = reg.A[7];
			for (int i = 5; i >= 1; --i)
				emulatorInterface.writeMemory32(address -= 4, reg.A[i]);
			for (int i = 7; i >= 0; --i)
				emulatorInterface.writeMemory32(address -= 4, reg.D[i]);
		}

		uint32 outputAddress = reg.A[1];
		const uint16 baseValue = (uint16)reg.D[0];
		const uint8 numInlineBits = emulatorInterface.readMemory8(A0);
		const uint8 flags = (uint8)(emulatorInterface.readMemory8(A0 + 1) << 3);
		uint16 incrementalValue = emulatorInterface.readMemory16(A0 + 2) + baseValue;
		const uint16 commonValue = emulatorInterface.readMemory16(A0 + 4) + baseValue;
		uint16 bits = emulatorInterface.readMemory16(A0 + 6);
		uint16 bitsLeft = 16;
		A0 += 8;

		const auto getMask = [&](uint16 numBits)
		{
			return emulatorInterface.readMemory16(0x001a00 + numBits * 2);
		};

		const auto output = [&](uint16 value)
		{
			emulatorInterface.writeMemory16(outputAddress, value);
			outputAddress += 2;
		};

		// Script function "fn001a22"
		const auto removeBits = [&](uint16 numBits)
		{
			bitsLeft -= numBits;
			if (bitsLeft < 9)
			{
				bitsLeft += 8;
				bits = (uint16)(bits << 8) + emulatorInterface.readMemory8(A0);
				++A0;
			}
		};

		// Script function "fn001972"
		const auto readInlineValue = [&]() -> uint16
		{
			uint16 base = baseValue;
			for (int i = 0; i < 5; ++i)
			{
				if (flags & (0x80 >> i))
				{
					--bitsLeft;
					if (bits & (1u << bitsLeft))
					{
						const uint16 flagValue = 0x8000 >> i;
						if (i == 1 || i == 2)
							base += flagValue;
						else
							base |= flagValue;
					}
				}
			}

			uint16 value = bits;
			const int difference = (int)bitsLeft - (int)numInlineBits;
			if (difference > 0)
			{
				value = ((value >> difference) & getMask(numInlineBits)) + base;
				removeBits(numInlineBits);
				return value;
			}
			else if (difference < 0)
			{
				const int missingBits = -difference;
				bitsLeft = 16 - missingBits;
				value <<= missingBits;
				const uint8 nextByte = emulatorInterface.readMemory8(A0);
				bits = (bits & 0xff00) | (uint8)((nextByte << missingBits) | (nextByte >> (8 - missingBits)));
				value += bits & getMask(missingBits);
			}
			else
			{
				bitsLeft = 16;
			}

			value = (value & getMask(numInlineBits)) + base;
			bits = emulatorInterface.readMemory16(A0);
			A0 += 2;
			return value;
		};

		while (true)
		{
			const uint16 code = (bits >> (bitsLeft - 7)) & 0x7f;
			const bool shortCode = (code < 0x40);
			removeBits(shortCode ? 6 : 7);

			const int count = ((shortCode ? (code >> 1) : code) & 0x0f) + 1;
			const int mode = code >> 4;
			if (mode <= 1)
			{
				for (int i = 0; i < count; ++i)
					output(incrementalValue++);
			}
			else if (mode <= 3)
			{
				for (int i = 0; i < count; ++i)
					output(commonValue);
			}
			else if (mode <= 6)
			{
				// Repeat the same value, or increase or decrease it each time
				uint16 value = readInlineValue();
				const int step = (mode == 4) ? 0 : (mode == 5) ? 1 : -1;
				for (int i = 0; i < count; ++i)
				{
					output(value);
					value += step;
				}
			}
			else if (count < 0x10)
			{
				for (int i = 0; i < count; ++i)
					output(readInlineValue());
			}
			else
			{
				break;
			}
		}

		// Script function "fn00195a"
		A0 -= (bitsLeft == 16) ? 2 : 1;
		A0 += (A0 & 1);
	}

}



void ScriptImplementations::registerScriptBindings(lemon::Module& module)
{
	lemon::ModuleBindingsBuilder builder(module);

	const BitFlagSet<lemon::Function::Flag> defaultFlags(lemon::Function::Flag::ALLOW_INLINE_EXECUTION);

	builder.addNativeFunction("Kosinski.Decompress", lemon::wrap(&s3air::kosinskiDecompress), defaultFlags);
	builder.addNativeFunction("WriteScrollOffsets", lemon::wrap(&s3air::writeScrollOffsets), defaultFlags);
	builder.addNativeFunction("WriteScrollOffsetsFlipped", lemon::wrap(&s3air::writeScrollOffsetsFlipped), defaultFlags);

	builder.addNativeFunction("putNybbles", lemon::wrap(&s3air::putNybbles), defaultFlags)
		.setParameters("input", "count", "value");

	builder.addNativeFunction("uncompressKosinskiData", lemon::wrap(&s3air::decompressKosinskiData), defaultFlags)
		.setParameters("sourceAddress", "targetInVRAM");
}

void ScriptImplementations::registerNativeReplacements(lemon::Program& program)
{
	static lemon::NativeFunction nemesisBuildCodeTable;
	static lemon::NativeFunction nemesisDecompressTiles;
	static lemon::NativeFunction enigmaDecompress;

	const auto addReplacement = [&](lemon::NativeFunction& function, const lemon::NativeFunction::FunctionWrapper& wrapper, const std::vector<std::string_view>& involvedFunctions)
	{
		if (nullptr == function.mFunctionWrapper)
		{
			function.setFunction(wrapper);
		}

		lemon::Program::NativeReplacement replacement;
		replacement.mNativeFunction = &function;
		for (std::string_view name : involvedFunctions)
			replacement.mInvolvedFunctions.push_back(rmx::getMurmur2_64(name));
		program.mNativeReplacements[replacement.mInvolvedFunctions[0] + lemon::Function::getVoidSignatureHash()] = replacement;
	};

	addReplacement(nemesisBuildCodeTable, lemon::wrap(&s3air::nemesisBuildCodeTable), { "fn0016a8" });
	addReplacement(nemesisDecompressTiles, lemon::wrap(&s3air::nemesisDecompressTiles), { "fn00163c", "fn001604_gatherData" });
	addReplacement(enigmaDecompress, lemon::wrap(&s3air::enigmaDecompress), { "Enigma.Decompress", "fn00195a", "fn001972", "fn001a22" });
}
