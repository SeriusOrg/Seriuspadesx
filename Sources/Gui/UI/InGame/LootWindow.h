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
#include <vector>

#include <Core/Math.h>
#include <Core/RefCountedObject.h>
#include <Client/LootState.h>
#include <Gui/UI/Framework/UIElement.h>
#include <Gui/UI/Widgets/Button.h>
#include <Gui/UI/Widgets/Label.h>

namespace spades {

	namespace client {
		class ClientUI;
		class IFont;
		class IImage;
		class IRenderer;

		/**
		 * The Ztalkah loot window: the pie menu's top tile opens it on
		 * the box the eye was on. The left panel says what that box
		 * holds, the right one what this player's pockets do; a picked
		 * item and Take ask the server with /loot, and the words that
		 * come back (the mode's own sub packets) repaint both panels
		 * while the window stands. It holds no loot of its own: the
		 * wire is the only writer, the window only what the wire last
		 * said. The wheel turns each panel on its own, the panel the
		 * cursor stands over; an empty shelf is not drawn at all.
		 */
		class LootWindow : public gui::ui::UIElement {
			ClientUI* ui;
			gui::ui::UIElement* owner;

			Handle<gui::ui::Label> status_label;
			Handle<gui::ui::Label> box_header;
			Handle<gui::ui::Label> pack_header;
			Handle<gui::ui::Button> take_button;
			Handle<gui::ui::Button> send_button;
			Handle<gui::ui::Button> back_button;

			// The items the mouse picked, one a panel, 0 for none.
			std::uint8_t pendingItem = 0;
			std::uint8_t pendingPackItem = 0;
			// The last click's own row and moment: a second click on it,
			// soon, is the mouse's own word for take, put back, use or
			// wear.
			std::uint8_t lastClickItem = 0;
			int lastClickPanel = -1;
			float lastClickTime = -10.0F;

			/** One row, said afresh every frame: where it stands and
			 * what it holds. A click reads what the last frame wrote. */
			struct Row {
				AABB2 rect;
				std::uint8_t item;
			};
			std::vector<Row> boxRows, packRows;
			AABB2 boxPanel, packPanel;
			float boxOffset = 0.0F, packOffset = 0.0F;

			// Every item's own drawn stand, asked for once and kept.
			Handle<IImage> itemImage[kLootItemIdMax + 1];
			bool itemImageTried[kLootItemIdMax + 1] = {};

			Handle<IImage> ItemImage(IRenderer&, std::uint8_t item);
			void DrawRows(IRenderer&, const AABB2& panel,
			              const std::vector<LootStack>& items,
			              std::vector<Row>& rows, float& offset,
			              std::uint8_t& pending);
			// One drawn row: the tier paints it, the picture and the name
			// stand on it, a stack's own number between them; the gold
			// tier carries its own glint, on loop.
			void DrawRow(client::IFont* font, IRenderer& r,
			              const AABB2& rect, std::uint8_t item,
			              int count, bool picked);
			// The backpack's own panel: its slots stand drawn, filled
			// or not - the guns' own first, one a line, then the
			// cases two a line, an empty one saying itself.
			void DrawSlots(IRenderer&, const AABB2& panel,
			              const std::vector<LootStack>& items,
			              std::uint8_t tier, std::vector<Row>& rows,
			              float& offset, std::uint8_t& pending);
			// The words the buttons and the doubles send: a take, a put
			// back, a drop for good, a use, a wearing.
			void SayTake(std::uint8_t item);
			void SayPut(int box, std::uint8_t item);
			void SayDrop(std::uint8_t item);
			void SayUse(std::uint8_t item);
			void SayWear(std::uint8_t item);

		public:
			LootWindow(gui::ui::UIElement* owner, ClientUI* ui);
			void Run();
			void Close();
			void HotKey(const std::string& key) override;
			void MouseWheel(float delta) override;
			void MouseDown(gui::ui::MouseButton button,
			               Vector2 clientPosition) override;
			void Render() override;
		};
	} // namespace client
} // namespace spades
