/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#pragma once

#if defined(PLATFORM_VITA)

#include "oxygen/drawing/DrawerInterface.h"

namespace gxmdrawer
{
	struct Internal;
}


class GxmDrawer final : public DrawerInterface
{
public:
	GxmDrawer();
	~GxmDrawer();

	inline Drawer::Type getType() override  { return Drawer::Type::GXM; }
	bool wasSetupSuccessful() override;

	void updateDrawer(float deltaSeconds) override;

	void createTexture(DrawerTexture& outTexture) override;
	void refreshTexture(DrawerTexture& texture) override;
	void setupRenderWindow(SDL_Window* window) override {}
	void performRendering(const DrawCollection& drawCollection) override;
	void presentScreen() override;

private:
	gxmdrawer::Internal& mInternal;
};

#endif
