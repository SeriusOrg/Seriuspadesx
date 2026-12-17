/*
 Copyright (c) 2013 yvt

 This file is part of OpenSpades.

 OpenSpades is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.

 OpenSpades is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with OpenSpades.	 If not, see <http://www.gnu.org/licenses/>.

 */

namespace spades {
	// The loot mode wears the grenade's whole view skin from its
	// own file next door, StalkahView.as: this factory is this
	// file's only word, handing the mode its moment at the
	// tool's birth.
	IGrenadeSkin@ CreateViewGrenadeSkin(Renderer@ r, AudioDevice@ dev) {
#if DRESSES
		if (WeaponDressTier(4) >= 1)
			return ViewRPGSkin(r, dev);
#endif
		return StalkahViewGrenadeSkin(r, dev);
	}
}
