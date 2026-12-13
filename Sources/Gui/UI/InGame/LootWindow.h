/*
 Copyright (c) 2026 ZeroSpades developers.

 This file is part of ZeroSpades, a fork of OpenSpades.

 OpenSpades is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.

 OpenSpades is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with OpenSpades.  If not, see <http://www.gnu.org/licenses/>.

 */

#pragma once

#include <cstdint>
#include <string>

#include <Core/Math.h>
#include <Core/RefCountedObject.h>
#include <Gui/UI/Framework/UIElement.h>
#include <Gui/UI/Widgets/Button.h>
#include <Gui/UI/Widgets/Label.h>

namespace spades {

	namespace client {
		class Client;
		class ClientUI;

		/**
		 * The Ztalkah loot window: the pie menu's top tile opens it on
		 * the box the eye was on. The left panel says what that box
		 * holds, the right one what this player's pockets do; a picked
		 * item and Take ask the server with /loot, and the words that
		 * come back (the mode's own sub packets) repaint both panels
		 * while the window stands. It holds no loot of its own: the
		 * wire is the only writer, the window only what the wire last
		 * said.
		 */
		class LootWindow : public gui::ui::UIElement {
			ClientUI* ui;
			gui::ui::UIElement* owner;

			Handle<gui::ui::Label> status_label;
			Handle<gui::ui::Label> box_header;
			Handle<gui::ui::Label> pack_header;
			Handle<gui::ui::Button> item_button[4];
			Handle<gui::ui::Label> pocket_label[5];
			Handle<gui::ui::Button> take_button;
			Handle<gui::ui::Button> leave_button;
			Handle<gui::ui::Button> back_button;
			// The shelf the mouse picked, -1 for none; and the items the
			// last frame read, so a click knows what it clicked.
			int pendingSlot = -1;
			std::uint8_t slotItems[4] = {0, 0, 0, 0};

		public:
			LootWindow(gui::ui::UIElement* owner, ClientUI* ui);
			void Run();
			void Close();
			void HotKey(const std::string& key) override;
			void Render() override;
		};
	} // namespace client
} // namespace spades
