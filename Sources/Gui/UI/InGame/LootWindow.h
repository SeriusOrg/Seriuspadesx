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

		// One item and the slot it stands in: the box rows say the
		// shelf's own, the pocket rows the pockets' own - the word
		// a double sends, two of a kind apart.
		struct SlottedStack {
			int index = -1;
			LootStack stack;
		};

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

			// The items the mouse picked: the box's by the slot it
			// stands in on its shelf, the pockets' by the slot they
			// stand it in - two of a kind are two copies, and the
			// words the rows send name the slot. Zero and -1 say
			// none.
			int pendingBoxIndex = -1;
			int pendingPackIndex = -1;
			// The last click's own row and moment: a second click
			// on it, soon, is the mouse's own word for take, put
			// back, use or wear. The row's own place, not its
			// item, says the same row: two of a kind are two rows.
			int lastClickIndex = -1;
			int lastClickPanel = -1;
			float lastClickTime = -10.0F;

			/** One row, said afresh every frame: where it stands and
			 * what it holds. A click reads what the last frame wrote.
			 * The index says the slot the row stands for: the
			 * shelf's own on the box panel, the pocket's own on the
			 * backpack's - the word a double sends, two of a kind
			 * apart. */
			struct Row {
				AABB2 rect;
				std::uint8_t item;
				int index;
			};
			std::vector<Row> boxRows, packRows;
			AABB2 boxPanel, packPanel;
			float boxOffset = 0.0F, packOffset = 0.0F;

			// Every item's own drawn stand, asked for once and kept.
			Handle<IImage> itemImage[kLootItemIdMax + 1];
			bool itemImageTried[kLootItemIdMax + 1] = {};

			Handle<IImage> ItemImage(IRenderer&, std::uint8_t item);
			void DrawRows(IRenderer&, const AABB2& panel,
			              const std::vector<SlottedStack>& items,
			              std::vector<Row>& rows, float& offset,
			              int& pending);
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
			              float& offset, int& pending);
			// The words the buttons and the doubles send: a take, a
			// put back, a drop for good, a use and a wearing - all
			// but the take by the slot the item stands in, two of
			// a kind apart.
			void SayTake(int index);
			void SayPut(int box, int index);
			void SayDrop(int index);
			void SayUse(int index);
			void SayWear(int index);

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
