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

// The Ztalkah loot's own page: the pie menu's tile names the box, the
// window says what it holds and what the pockets do, and /loot asks the
// server to move a thing between the two. The wire repaints both panels
// at every word; the window asks nothing itself.

#include "LootWindow.h"

#include <algorithm>
#include <string>

#include <Gui/UI/Framework/UIManager.h>
#include <Gui/UI/Widgets/Button.h>
#include <Gui/UI/Widgets/DrawUtils.h>
#include <Gui/UI/Widgets/Label.h>

#include <Client/Client.h>
#include <Client/ClientUI.h>
#include <Client/ClientUIHelper.h>
#include <Client/Fonts.h>
#include <Client/IFont.h>
#include <Client/IRenderer.h>

namespace spades {

	namespace client {
		using gui::ui::Button;
		using gui::ui::UIElement;
		using gui::ui::UIManager;
		using gui::ui::SetColorNP;

		LootWindow::LootWindow(UIElement* owner, ClientUI* ui)
		    : UIElement(owner != nullptr ? &owner->GetManager()
		                                 : &ui->GetUIManager()),
		      ui(ui), owner(owner) {
			UIManager* manager = &GetManager();
			SetFont(manager->GetRootElement().GetFont());
			SetBounds(manager->GetRootElement().GetBounds());
			isMouseInteractive = true;

			const float w = std::min(manager->screenWidth - 32.0F, 640.0F);
			const float h = std::min(manager->screenHeight - 48.0F, 420.0F);
			const AABB2 contents((manager->screenWidth - w) * 0.5F,
			                     (manager->screenHeight - h) * 0.5F, w, h);
			{
				auto title = Handle<gui::ui::Label>::New(manager);
				title->text = "Loot";
				title->SetFont(&ui->GetFontManager().GetHeadingFont());
				title->shadowColor = MakeVector4(0, 0, 0, 0.4F);
				title->alignment = MakeVector2(0.5F, 0.0F);
				title->SetBounds(AABB2(contents.min.x, contents.min.y + 6, w, 30));
				AddChild(title.GetPointerOrNull());
			}
			{
				// The box the tile named, said under the title the store
				// page's own status line's way.
				auto line = Handle<gui::ui::Label>::New(manager);
				line->text = "Container";
				line->shadowColor = MakeVector4(0, 0, 0, 0.4F);
				line->textScale = 0.9F;
				line->alignment = MakeVector2(0.5F, 0.0F);
				line->SetBounds(AABB2(contents.min.x, contents.min.y + 34, w, 20));
				status_label = line.GetPointerOrNull();
				AddChild(status_label.GetPointerOrNull());
			}
			const float panelY = contents.min.y + 72.0F;
			const float panelW = (w - 48.0F) * 0.5F;
			{
				auto line = Handle<gui::ui::Label>::New(manager);
				line->text = "Container";
				line->shadowColor = MakeVector4(0, 0, 0, 0.4F);
				line->SetBounds(AABB2(contents.min.x + 16.0F, panelY,
				                      panelW, 20));
				box_header = line.GetPointerOrNull();
				AddChild(box_header.GetPointerOrNull());
			}
			{
				auto line = Handle<gui::ui::Label>::New(manager);
				line->text = "Backpack";
				line->shadowColor = MakeVector4(0, 0, 0, 0.4F);
				line->SetBounds(AABB2(contents.min.x + 32.0F + panelW, panelY,
				                      panelW, 20));
				pack_header = line.GetPointerOrNull();
				AddChild(pack_header.GetPointerOrNull());
			}
			// The box's four shelves: what stands on them the loot's own
			// word says, read afresh every frame the window draws.
			for (int k = 0; k < 4; ++k) {
				auto button = Handle<gui::ui::Button>::New(manager);
				button->caption = "-";
				button->SetBounds(AABB2(contents.min.x + 16.0F,
				                        panelY + 26.0F + k * 44.0F,
				                        panelW, 36.0F));
				button->activated = [this, k](UIElement&) {
					if (pendingSlot < 0 && slotItems[k] != 0)
						pendingSlot = k;
				};
				item_button[k] = button.GetPointerOrNull();
				AddChild(item_button[k].GetPointerOrNull());
			}
			// The pockets: two hands a weapon may fill, three green
			// cases the rest. Words the wire says, never the window's own.
			for (int k = 0; k < 5; ++k) {
				auto line = Handle<gui::ui::Label>::New(manager);
				line->text = "-";
				line->shadowColor = MakeVector4(0, 0, 0, 0.4F);
				line->SetBounds(AABB2(contents.min.x + 32.0F + panelW,
				                      panelY + 30.0F + k * 34.0F,
				                      panelW, 26.0F));
				pocket_label[k] = line.GetPointerOrNull();
				AddChild(pocket_label[k].GetPointerOrNull());
			}
			{
				auto button = Handle<gui::ui::Button>::New(manager);
				button->caption = "-";
				button->SetBounds(AABB2(contents.min.x + 16.0F,
				                        contents.max.y - 88.0F, 110.0F, 30.0F));
				// The lambda borrows the constructor's own ui, not the
				// member behind it: a capture says so before it does.
				button->activated = [this, ui](UIElement&) {
					if (pendingSlot < 0)
						return;
					const int slot = pendingSlot;
					pendingSlot = -1;
					Client* c = ui->client;
					if (c == nullptr)
						return;
					const int box = c->GetLootContainerIndex();
					const std::uint8_t item = slotItems[slot];
					if (box < 0 || item == 0)
						return;
					ui->GetHelper().SayGlobal("/loot " + std::to_string(box) +
					                          " " + std::to_string(item));
				};
				take_button = button.GetPointerOrNull();
				AddChild(take_button.GetPointerOrNull());
			}
			{
				auto button = Handle<gui::ui::Button>::New(manager);
				button->caption = "-";
				button->SetBounds(AABB2(contents.min.x + 134.0F,
				                        contents.max.y - 88.0F, 110.0F, 30.0F));
				button->activated = [this](UIElement&) { pendingSlot = -1; };
				leave_button = button.GetPointerOrNull();
				AddChild(leave_button.GetPointerOrNull());
			}
			{
				auto button = Handle<gui::ui::Button>::New(manager);
				button->caption = "Back";
				button->hotKeyText = "[Esc]";
				button->SetBounds(AABB2(contents.max.x - 132,
				                        contents.max.y - 44, 116, 30));
				button->activated = [this](UIElement&) { Close(); };
				AddChild(button.GetPointerOrNull());
			}
		}

		void LootWindow::Run() {
			// The window stands over whatever was under it and gives the
			// input back when it closes, the store page's own way.
			ui->SetActiveUI(this);
		}

		void LootWindow::Close() {
			Handle<LootWindow> keepAlive(this);
			ui->SetActiveUI(owner);
		}

		void LootWindow::HotKey(const std::string& key) {
			if (IsEnabled() && key == "Escape") {
				// A picked shelf comes back first; only a bare Escape
				// leaves the box.
				if (pendingSlot >= 0)
					pendingSlot = -1;
				else
					Close();
			} else {
				UIElement::HotKey(key);
			}
		}

		void LootWindow::Render() {
			auto& r = GetManager().GetRenderer();
			// The same overlay and panel the store page uses, rather than
			// a chrome of this window's own.
			const float sw = GetManager().screenWidth, sh = GetManager().screenHeight;
			SetColorNP(r, MakeVector4(0, 0, 0, 0.7F));
			r.DrawImage(nullptr, AABB2(0, 0, sw, sh));
			const float w = std::min(GetManager().screenWidth - 32.0F, 640.0F);
			const float h = std::min(GetManager().screenHeight - 48.0F, 420.0F);
			const AABB2 contents((sw - w) * 0.5F, (sh - h) * 0.5F, w, h);
			SetColorNP(r, MakeVector4(0, 0, 0, 0.5F));
			r.DrawImage(nullptr, contents);

			// Both panels read the loot's own words afresh every frame:
			// the wire's answer repaints the window without its asking.
			for (int k = 0; k < 4; ++k)
				slotItems[k] = 0;
			std::string status = "Backpack";
			std::string header = "-";
			std::string items[4] = {"-", "-", "-", "-"};
			std::string pockets[5] = {"-", "-", "-", "-", "-"};
			const Client* c = ui->client;
			if (c != nullptr) {
				const LootState& loot = c->GetLootState();
				const int box = c->GetLootContainerIndex();
				if (box < 0) {
					// The backpack alone: no box named, the shelves stay
					// empty and the pockets are the page.
					status = "Backpack";
				} else {
					std::string name = c->GetLootContainerName();
					if (name.empty())
						name = "container";
					status = "Container: " + name;
					header = "Container";
					if (loot.contentsReceived &&
					    box < static_cast<int>(loot.held.size())) {
						const std::vector<std::uint8_t>& held = loot.held[box];
						for (int k = 0;
						     k < 4 && k < static_cast<int>(held.size()); ++k) {
							slotItems[k] = held[k];
							const char* n = LootItemName(held[k]);
							items[k] = n != nullptr ? n : "?";
						}
					}
				}
				// The pockets: the spade fills a hand first, the rest the
				// green cases.
				int hands = 0, cases = 0;
				for (std::uint8_t item : loot.pockets) {
					const char* n = LootItemName(item);
					const std::string text = n != nullptr ? n : "?";
					if (item == kLootItemSpade && hands < 2) {
						pockets[hands] = text;
						++hands;
					} else if (cases < 3) {
						pockets[2 + cases] = text;
						++cases;
					}
				}
			}
			status_label->text = status;
			box_header->text = header;
			for (int k = 0; k < 4; ++k)
				item_button[k]->caption =
				  pendingSlot == k ? "> " + items[k] : items[k];
			for (int k = 0; k < 5; ++k)
				pocket_label[k]->text = pockets[k];
			take_button->caption = pendingSlot >= 0 ? "Take" : "-";
			leave_button->caption = pendingSlot >= 0 ? "Leave" : "-";
			UIElement::Render();
		}

	} // namespace client
} // namespace spades
