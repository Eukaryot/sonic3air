/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#pragma once

namespace lemon
{
	class Module;
}


class RendererBindings
{
public:
	static void registerBindings(lemon::Module& module);

	// Same as "VDP.writeData32" in scripts
	static void writeVDPData32(uint32 value);
};
