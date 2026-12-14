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
// at every word; the window asks nothing itself. Every item wears its
// own picture: the guns their skins, everything else the dev block lit
// in the tint that says what it is. An empty shelf draws nothing.

#include "LootWindow.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <Core/Bitmap.h>
#include <Core/Debug.h>
#include <Core/FileManager.h>
#include <Core/VoxelModel.h>
#include <Gui/SkinPreviewScene.h>
#include <Gui/UI/Framework/UIManager.h>
#include <Gui/UI/Widgets/Button.h>
#include <Gui/UI/Widgets/DrawUtils.h>
#include <Gui/UI/Widgets/Label.h>
#include <Gui/UI/Widgets/VoxelModelPreview.h>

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

			const float w =
			  std::min(manager->screenWidth - 32.0F, 950.0F);
			const float h =
			  std::min(manager->screenHeight - 48.0F, 610.0F);
			const AABB2 contents((manager->screenWidth - w) * 0.5F,
			                     (manager->screenHeight - h) * 0.5F, w, h);
			const float gap = 48.0F;
			const float panelW = (w - 40.0F - gap) * 0.5F;
			const float panelY = contents.min.y + 64.0F;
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
				line->text = "Backpack";
				line->shadowColor = MakeVector4(0, 0, 0, 0.4F);
				line->textScale = 0.9F;
				line->alignment = MakeVector2(0.5F, 0.0F);
				line->SetBounds(AABB2(contents.min.x, contents.min.y + 34, w, 20));
				status_label = line.GetPointerOrNull();
				AddChild(status_label.GetPointerOrNull());
			}
			{
				auto line = Handle<gui::ui::Label>::New(manager);
				line->text = "-";
				line->shadowColor = MakeVector4(0, 0, 0, 0.4F);
				line->SetBounds(AABB2(contents.min.x + 20.0F, panelY,
				                      panelW, 20));
				box_header = line.GetPointerOrNull();
				AddChild(box_header.GetPointerOrNull());
			}
			{
				auto line = Handle<gui::ui::Label>::New(manager);
				line->text = "Backpack";
				line->shadowColor = MakeVector4(0, 0, 0, 0.4F);
				line->SetBounds(AABB2(contents.min.x + 20.0F + panelW + gap,
				                      panelY, panelW, 20));
				pack_header = line.GetPointerOrNull();
				AddChild(pack_header.GetPointerOrNull());
			}
			{
				auto button = Handle<Button>::New(manager);
				button->caption = "-";
				button->SetBounds(AABB2(contents.min.x + 20.0F,
				                        contents.max.y - 44.0F, 110.0F, 30.0F));
				button->activated = [this](UIElement&) {
					if (pendingBoxIndex < 0)
						return;
					const int index = pendingBoxIndex;
					pendingBoxIndex = -1;
					SayTake(index);
				};
				take_button = button.GetPointerOrNull();
				AddChild(take_button.GetPointerOrNull());
			}
			{
				auto button = Handle<Button>::New(manager);
				button->caption = "-";
				button->SetBounds(AABB2(contents.max.x - 312.0F,
				                        contents.max.y - 44.0F, 150.0F, 30.0F));
				// The same button two ways: beside a named box it hands a
				// picked thing back to it; with no box named it says the
				// thing is gone for good. The lambda borrows the
				// constructor's own ui, not the member behind it: a
				// capture says so before it does.
				button->activated = [this, ui](UIElement&) {
					if (pendingPackIndex < 0)
						return;
					Client* c = ui->client;
					if (c == nullptr)
						return;
					const int index = pendingPackIndex;
					pendingPackIndex = -1;
					const int box = c->GetLootContainerIndex();
					if (box >= 0)
						SayPut(box, index);
					else
						SayDrop(index);
				};
				send_button = button.GetPointerOrNull();
				AddChild(send_button.GetPointerOrNull());
			}
			{
				auto button = Handle<Button>::New(manager);
				button->caption = "Back";
				button->hotKeyText = "[Esc]";
				button->SetBounds(AABB2(contents.max.x - 150,
				                        contents.max.y - 44, 130, 30));
				button->activated = [this](UIElement&) { Close(); };
				back_button = button.GetPointerOrNull();
				AddChild(back_button.GetPointerOrNull());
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
				// The picked rows come back first; only a bare Escape
				// leaves the box.
				if (pendingBoxIndex >= 0 || pendingPackIndex >= 0) {
					pendingBoxIndex = -1;
					pendingPackIndex = -1;
				} else {
					Close();
				}
			} else {
					UIElement::HotKey(key);
			}
		}

		void LootWindow::MouseWheel(float delta) {
			// The panel the cursor stands over is the one the wheel
			// turns; the two shelves scroll each on its own.
			const float x = GetManager().mouseCursorPosition.x;
			float& offset = x < packPanel.min.x ? boxOffset : packOffset;
			offset = std::max(0.0F, offset - delta * 48.0F);
		}

		void LootWindow::MouseDown(gui::ui::MouseButton button,
		                           Vector2 clientPosition) {
			if (button == gui::ui::MouseButton::Right) {
				// The right hand's own word leaves the loot the
				// same way the Back word does.
				Close();
				return;
			}
			if (button == gui::ui::MouseButton::Left) {
				// One row a panel: a click picks its item, and a second
				// click on it, soon, is the double, the mouse's own
				// word for take, put back, use or wear.
				int panel = -1;
				std::uint8_t item = 0;
				int index = -1;
				for (const Row& row : boxRows) {
					if (row.rect.Contains(clientPosition)) {
						panel = 0;
						item = row.item;
						index = row.index;
						break;
					}
				}
				if (panel < 0) {
					for (const Row& row : packRows) {
						if (row.rect.Contains(clientPosition)) {
							panel = 1;
							item = row.item;
							index = row.index;
							break;
						}
					}
				}
				const float now = GetManager().time;
				if (panel >= 0) {
					if (index == lastClickIndex && panel == lastClickPanel &&
					    now - lastClickTime < 0.5F) {
						// The double: a box's row is taken; a backpack's
						// row is handed back to the box the loot stands on,
						// and with no box named a gun is worn at its own
						// word and the goods are used. The slot's own word
						// names the copy: two of a kind stand apart.
						if (panel == 0) {
							SayTake(index);
						} else {
							Client* c = ui->client;
							if (c != nullptr) {
								const int box = c->GetLootContainerIndex();
								if (box >= 0)
									SayPut(box, index);
								else if (LootIsGun(item))
									SayWear(index);
								else
									SayUse(index);
							}
						}
						pendingBoxIndex = -1;
						pendingPackIndex = -1;
					} else if (panel == 0) {
						pendingBoxIndex = index;
						pendingPackIndex = -1;
					} else {
						pendingPackIndex = index;
						pendingBoxIndex = -1;
					}
					lastClickIndex = index;
					lastClickPanel = panel;
					lastClickTime = now;
						return;
				}
				// A click on bare panel puts a picked one back.
				pendingBoxIndex = -1;
				pendingPackIndex = -1;
			}
			UIElement::MouseDown(button, clientPosition);
		}

		Handle<IImage> LootWindow::ItemImage(IRenderer& r,
		                                     std::uint8_t item) {
			if (item == 0 || item > kLootItemIdMax)
				return nullptr;
			if (itemImageTried[item])
				return itemImage[item];
			itemImageTried[item] = true;
			try {
				std::unique_ptr<gui::ui::VoxelModelPreview> preview;
				const char* model_path = LootItemModel(item);
				if (model_path != nullptr) {
					// A gun wears its own skin, the store page's way.
					auto stream = FileManager::OpenForReading(model_path);
					if (stream) {
						auto model = VoxelModel::LoadKV6(*stream);
						stream.reset();
						if (model) {
							// The model's own stand: the ammo turns its
							// nose to the tile's upper-right corner, the rest
							// stand as they were drawn.
							gui::SkinPreviewScene scene;
							gui::SkinPreviewPart part;
							part.model = model;
							part.matrix = LootItemModelPose(item);
							scene.parts.push_back(part);
							preview = std::make_unique<
							  gui::ui::VoxelModelPreview>(scene);
						}
					}
				} else {
					// Everything else wears the dev block: a cube the
					// tint lights, white the bandages, green the medkit,
					// yellow and red the ammo, blue the backpacks.
					auto model = Handle<VoxelModel>::New(10, 10, 10);
					for (int y = 0; y < 10; ++y)
						for (int x = 0; x < 10; ++x)
							model->GetSolidBitsAt(x, y) = 0x3FFULL;
					// The constructor leaves the colours unread: every
					// voxel is written, for the tint only lights the ones
					// that stand at black.
					for (int z = 0; z < 10; ++z)
						for (int y = 0; y < 10; ++y)
							for (int x = 0; x < 10; ++x)
								model->GetColor(x, y, z) = 0;
					Vector3 tint;
					if (LootItemTint(item, tint)) {
						gui::SkinPreviewScene scene;
						gui::SkinPreviewPart part;
						part.model = model;
						part.customColor = tint;
						scene.parts.push_back(part);
						preview =
						  std::make_unique<gui::ui::VoxelModelPreview>(scene);
					}
				}
				if (preview && !preview->IsEmpty()) {
					auto pixels = preview->Rasterize(64, 64, 0.8F);
					auto bitmap =
					  Handle<Bitmap>::New(pixels.data(), 64, 64);
					itemImage[item] = r.CreateImage(*bitmap);
				}
			} catch (const std::exception& e) {
				// A picture that cannot be drawn must not block the
				// shelf; said once, for this runs every frame.
				static bool complained = false;
				if (!complained) {
					complained = true;
					SPLog("Ztalkah: a loot picture could not be built: %s",
				      e.what());
				}
			}
			return itemImage[item];
		}

		void LootWindow::SayTake(int index) {
			Client* c = ui->client;
			if (c == nullptr)
				return;
			const int box = c->GetLootContainerIndex();
			if (box < 0)
				return;
			ui->GetHelper().SayGlobal("/loot " + std::to_string(box) +
			                          " " + std::to_string(index));
		}

		void LootWindow::SayPut(int box, int index) {
			ui->GetHelper().SayGlobal("/loot put " + std::to_string(box) +
			                          " " + std::to_string(index));
		}
		
		void LootWindow::SayDrop(int index) {
			ui->GetHelper().SayGlobal("/loot drop " +
			                          std::to_string(index));
		}
		
		void LootWindow::SayUse(int index) {
			ui->GetHelper().SayGlobal("/loot use " +
			                          std::to_string(index));
		}
		
		void LootWindow::SayWear(int index) {
			ui->GetHelper().SayGlobal("/loot wear " +
			                          std::to_string(index));
		}

		void LootWindow::DrawRow(client::IFont* font, IRenderer& r,
		                         const AABB2& rect, std::uint8_t item,
		                         int count, bool picked) {
			const std::uint8_t tier = LootItemTier(item);
			// The tier paints the tile: grey the plain goods, green,
			// blue and purple the higher rungs, gold the fifth - and a
			// picked row lifts its colour, the mouse's own word over
			// the tier's.
			Vector4 back = LootTierColor(tier);
			if (picked) {
				back.x = std::min(1.0F, back.x + 0.15F);
				back.y = std::min(1.0F, back.y + 0.15F);
				back.z = std::min(1.0F, back.z + 0.15F);
				back.w = std::min(1.0F, back.w + 0.1F);
			}
			SetColorNP(r, back);
			r.DrawImage(nullptr, rect);
			if (tier == 5) {
				// The gold's own glint: a band of light crosses the
				// tile and comes round again, the clock the manager
				// keeps saying where it stands.
				const float span = rect.GetWidth() + 28.0F;
				const float phase =
				  std::fmod(GetManager().time, 2.4F) / 2.4F;
				const float centre =
				  rect.min.x - 14.0F + phase * span;
				for (int band = -1; band <= 1; ++band) {
					const float x0 = std::max(
					  rect.min.x, centre + band * 4.0F - 2.0F);
					const float x1 = std::min(
					  rect.max.x, centre + band * 4.0F + 2.0F);
					if (x1 <= x0)
						continue;
					SetColorNP(r, MakeVector4(1, 1, 1,
					                       band == 0 ? 0.32F
					                                 : 0.12F));
					r.DrawImage(nullptr,
					               AABB2(x0, rect.min.y, x1 - x0,
					                     rect.GetHeight()));
				}
			}
			SetColorNP(r,
			           picked ? MakeVector4(0.95F, 0.95F, 0.95F, 0.9F)
			                  : MakeVector4(0.7F, 0.7F, 0.7F, 0.45F));
			r.DrawOutlinedRect(rect.min.x, rect.min.y,
			                   rect.max.x, rect.max.y);
			Handle<IImage> img = ItemImage(r, item);
			if (img) {
				SetColorNP(r, MakeVector4(1, 1, 1, 1));
				r.DrawImage(img, AABB2(rect.min.x + 3.0F,
				                       rect.min.y + 3.0F, 36.0F, 36.0F));
			}
			if (font == nullptr)
				return;
			std::string text = LootItemName(item);
			if (text.empty())
				text = "?";
			const float scale = 0.9F;
			const Vector2 textSize = font->Measure(text) * scale;
			float x = rect.min.x + 46.0F;
			// A stack's own count stands between the picture and the
			// name, the name's own size.
			if (count > 1) {
				const std::string number = "x" + std::to_string(count);
				const Vector2 numberSize = font->Measure(number) * scale;
				font->DrawShadow(
				  number,
				  MakeVector2(
				    x, rect.min.y + (42.0F - numberSize.y) * 0.5F),
				  scale, MakeVector4(1, 1, 1, 1),
				  MakeVector4(0, 0, 0, 0.4F));
				x += numberSize.x + 10.0F;
			}
			font->DrawShadow(
			  text,
			  MakeVector2(x,
			              rect.min.y + (42.0F - textSize.y) * 0.5F),
			  scale, MakeVector4(1, 1, 1, 1),
			  MakeVector4(0, 0, 0, 0.4F));
		}

		void LootWindow::DrawRows(IRenderer& r, const AABB2& panel,
		                         const std::vector<SlottedStack>& items,
		                         std::vector<Row>& rows, float& offset,
		                         int& pending) {
			// The panel's own slate, a shade under the window's grey,
			// so the two shelves read as two things apart.
			SetColorNP(r, MakeVector4(0.13F, 0.13F, 0.13F, 0.9F));
			r.DrawImage(nullptr, panel);
			SetColorNP(r, MakeVector4(0.6F, 0.6F, 0.6F, 0.4F));
			r.DrawOutlinedRect(panel.min.x, panel.min.y,
			                   panel.max.x, panel.max.y);

			rows.clear();
			// The shelves stand apart: the weapons' own first, each
			// on a whole line of its own and no space between them,
			// then the goods two a line, half tiles with a breath
			// between them; the goods that pile share one tile with
			// their own number.
			std::vector<SlottedStack> weapons, goods;
			for (const SlottedStack& thing : items) {
				if (LootIsWeaponShelf(thing.stack.item)) {
					weapons.push_back(thing);
					continue;
				}
				if (LootIsEquipment(thing.stack.item))
					goods.push_back(thing);
			}

			const float caseGap = 6.0F;
			const float zoneGap = 20.0F;
			const float stride = 42.0F + caseGap;
			const float innerTop = panel.min.y + 30.0F;
			const float innerH = panel.max.y - 8.0F - innerTop;
			const float caseW =
			  (panel.GetWidth() - 20.0F - caseGap) * 0.5F;
			const float goodsH =
			  goods.empty()
			    ? 0.0F
			    : (goods.size() + 1) / 2 * stride - caseGap;
			const float totalH =
			  weapons.size() * 42.0F +
			  (weapons.empty() || goods.empty() ? 0.0F : zoneGap) +
			  goodsH;
			const float maxOffset = std::max(0.0F, totalH - innerH);
			offset = std::min(std::max(0.0F, offset), maxOffset);

			auto* font = GetFont();
			float y = innerTop - offset;
			for (const auto& slot : weapons) {
				if (y > panel.max.y - 8.0F - 42.0F)
					break;
				const AABB2 rect(panel.min.x + 10.0F, y,
				                 panel.GetWidth() - 20.0F, 42.0F);
				rows.push_back(Row{rect, slot.stack.item, slot.index});
				DrawRow(font, r, rect, slot.stack.item, slot.stack.count,
				         pending == slot.index);
				y += 42.0F;
			}
			if (!goods.empty()) {
				if (!weapons.empty())
					y += zoneGap;
				for (std::size_t k = 0; k < goods.size(); ++k) {
					const float gy = y + (k / 2) * stride;
					if (gy > panel.max.y - 8.0F - 42.0F)
						break;
					const AABB2 rect(
					  panel.min.x + 10.0F +
					    (k % 2) * (caseW + caseGap),
					  gy, caseW, 42.0F);
					rows.push_back(Row{rect, goods[k].stack.item, goods[k].index});
					DrawRow(font, r, rect, goods[k].stack.item,
					         goods[k].stack.count,
					         pending == goods[k].index);
				}
			}
		}

		void LootWindow::DrawSlots(IRenderer& r, const AABB2& panel,
		                         const std::vector<LootStack>& items,
		                         std::uint8_t tier,
		                         std::vector<Row>& rows, float& offset,
		                         int& pending) {
			// The panel's own slate, as the shelves' one.
			SetColorNP(r, MakeVector4(0.13F, 0.13F, 0.13F, 0.9F));
			r.DrawImage(nullptr, panel);
			SetColorNP(r, MakeVector4(0.6F, 0.6F, 0.6F, 0.4F));
			r.DrawOutlinedRect(panel.min.x, panel.min.y,
			                   panel.max.x, panel.max.y);

			rows.clear();
			// A gun the pockets keep stands on a whole line of its
			// own, the worn one first and no space between them; the
			// cases the backpack carries stand two a line, half
			// tiles; the goods that pile share one case.
			std::vector<SlottedStack> guns;
			std::vector<SlottedStack> cases(LootItemSlots(tier));
			int next_case = 0;
			for (std::size_t i = 0; i < items.size(); ++i) {
				const LootStack& thing = items[i];
				if (LootIsGun(thing.item)) {
					guns.push_back(
					    SlottedStack{static_cast<int>(i), thing});
				} else if (LootIsEquipment(thing.item) &&
				           next_case <
				               static_cast<int>(cases.size())) {
					cases[next_case] =
					    SlottedStack{static_cast<int>(i), thing};
					++next_case;
				}
			}

			// The guns' own zone stands first, the cases' under it a
			// wider gap apart; the guns pack tight, the cases two a
			// line with a breath between them.
			const float caseGap = 6.0F;
			const float zoneGap = 20.0F;
			const float stride = 42.0F + caseGap;
			const float innerTop = panel.min.y + 30.0F;
			const float innerH = panel.max.y - 8.0F - innerTop;
			const float caseW =
			  (panel.GetWidth() - 20.0F - caseGap) * 0.5F;
			const float casesH =
			  ((cases.size() + 1) / 2) * stride - caseGap;
			// The weapon's own slots stand drawn to the backpack's
			// own tier, the bare ones saying themselves: the
			// window says what the body still has room to carry.
			const std::size_t gunSlots =
			  std::max<std::size_t>(LootWeaponSlots(tier), guns.size());
			const float totalH =
			  gunSlots * 42.0F +
			  (cases.empty() ? 0.0F : zoneGap) +
			  casesH;
			const float maxOffset = std::max(0.0F, totalH - innerH);
			offset = std::min(std::max(0.0F, offset), maxOffset);

			auto* font = GetFont();
			float y = innerTop - offset;
			for (std::size_t k = 0; k < gunSlots; ++k) {
				if (y > panel.max.y - 8.0F - 42.0F)
					break;
				const AABB2 rect(panel.min.x + 10.0F, y,
				                 panel.GetWidth() - 20.0F, 42.0F);
				if (k >= guns.size()) {
					// The bare weapon slot, drawn and dim as the
					// empty cases, saying itself.
					SetColorNP(r,
					             MakeVector4(0.18F, 0.18F, 0.18F, 0.5F));
					r.DrawImage(nullptr, rect);
					SetColorNP(r,
					             MakeVector4(0.45F, 0.45F, 0.45F, 0.35F));
					r.DrawOutlinedRect(rect.min.x, rect.min.y,
					                   rect.max.x, rect.max.y);
					if (font != nullptr) {
						const Vector2 size =
						  font->Measure("Empty") * 0.8F;
						font->DrawShadow(
						  "Empty",
						  MakeVector2(
						    rect.min.x +
						      (rect.GetWidth() - size.x) * 0.5F,
						    y + (42.0F - size.y) * 0.5F),
						  0.8F, MakeVector4(0.55F, 0.55F, 0.55F, 0.8F),
						  MakeVector4(0, 0, 0, 0.4F));
					}
					y += 42.0F;
					continue;
				}
				const LootStack& gun = guns[k].stack;
				rows.push_back(Row{rect, gun.item, guns[k].index});
				DrawRow(font, r, rect, gun.item, gun.count,
				         pending == guns[k].index);
				y += 42.0F;
			}
			if (!cases.empty()) {
				y += zoneGap;
				for (std::size_t k = 0; k < cases.size(); ++k) {
					const float cy = y + (k / 2) * stride;
					if (cy > panel.max.y - 8.0F - 42.0F)
						break;
					const AABB2 rect(
					  panel.min.x + 10.0F +
					    (k % 2) * (caseW + caseGap),
					  cy, caseW, 42.0F);
					if (cases[k].stack.item == 0) {
						// An empty case stands drawn and dim, saying
						// itself: the player reads what the backpack
						// still has room for.
						SetColorNP(r,
						             MakeVector4(0.18F, 0.18F, 0.18F, 0.5F));
						r.DrawImage(nullptr, rect);
						SetColorNP(r,
						             MakeVector4(0.45F, 0.45F, 0.45F, 0.35F));
						r.DrawOutlinedRect(rect.min.x, rect.min.y,
						                   rect.max.x, rect.max.y);
						if (font != nullptr) {
							const Vector2 size =
							  font->Measure("Empty") * 0.8F;
							font->DrawShadow(
							  "Empty",
							  MakeVector2(
							    rect.min.x +
							      (rect.GetWidth() - size.x) * 0.5F,
							    cy + (42.0F - size.y) * 0.5F),
							  0.8F, MakeVector4(0.55F, 0.55F, 0.55F, 0.8F),
							  MakeVector4(0, 0, 0, 0.4F));
						}
						continue;
					}
					rows.push_back(Row{rect, cases[k].stack.item, cases[k].index});
					DrawRow(font, r, rect, cases[k].stack.item,
					         cases[k].stack.count,
					         pending == cases[k].index);
				}
			}
		}

		void LootWindow::Render() {
			auto& r = GetManager().GetRenderer();
			const float sw = GetManager().screenWidth,
			          sh = GetManager().screenHeight;
			SetColorNP(r, MakeVector4(0, 0, 0, 0.55F));
			r.DrawImage(nullptr, AABB2(0, 0, sw, sh));
			const float w = std::min(sw - 32.0F, 950.0F);
			const float h = std::min(sh - 48.0F, 610.0F);
			const AABB2 contents((sw - w) * 0.5F, (sh - h) * 0.5F, w, h);
			// Dark grey, not black: the page stands as a thing of its
			// own over the veil, and the panels a shade under it.
			SetColorNP(r, MakeVector4(0.22F, 0.22F, 0.22F, 0.92F));
			r.DrawImage(nullptr, contents);
			SetColorNP(r, MakeVector4(0.85F, 0.85F, 0.85F, 0.5F));
			r.DrawOutlinedRect(contents.min.x, contents.min.y,
			                   contents.max.x, contents.max.y);

			const float gap = 48.0F;
			const float panelW = (w - 40.0F - gap) * 0.5F;
			const float panelY = contents.min.y + 64.0F;
			const float panelH = contents.max.y - 52.0F - panelY;
			boxPanel = AABB2(contents.min.x + 20.0F, panelY, panelW, panelH);
			packPanel = AABB2(contents.min.x + 20.0F + panelW + gap,
			                  panelY, panelW, panelH);

			// Both panels read the loot's own words afresh every frame:
			// the wire's answer repaints the window without its asking.
			std::vector<SlottedStack> boxItems;
		std::vector<LootStack> packItems;
			std::string status = "Backpack";
			std::string boxHead = "-";
			std::uint8_t tier = 1;
			const Client* c = ui->client;
			if (c != nullptr) {
				const LootState& loot = c->GetLootState();
				tier = loot.tier;
				const int box = c->GetLootContainerIndex();
				if (box >= 0) {
					std::string name = c->GetLootContainerName();
					if (name.empty())
						name = "container";
					status = "Container: " + name;
					boxHead = "Container";
					if (loot.contentsReceived &&
					    box < static_cast<int>(loot.held.size())) {
						const std::vector<LootStack>& held = loot.held[box];
						// The box's own shelves: the weapons' first, the
						// equipment's under them, every order the wire
						// said kept - and every row says the shelf's own
						// slot, the word a double sends: two of a kind
						// stand apart.
						for (std::size_t i = 0; i < held.size(); ++i)
							if (LootIsWeaponShelf(held[i].item))
								boxItems.push_back(SlottedStack{
								    static_cast<int>(i), held[i]});
						for (std::size_t i = 0; i < held.size(); ++i)
							if (LootIsEquipment(held[i].item))
								boxItems.push_back(SlottedStack{
								    static_cast<int>(i), held[i]});
					}
				}
				// The pockets stand whole on their panel: the guns -
				// the worn one first, the wire's own order - one a
				// line, the cases under them, and the rows say the
				// slots the items stand in, the words the doubles
				// send.
				packItems = loot.pockets;
			}
			status_label->text = status;
			box_header->text = boxHead;
			pack_header->text =
			  "Backpack (tier " + std::to_string(tier) + ")";

			DrawRows(r, boxPanel, boxItems, boxRows, boxOffset,
			         pendingBoxIndex);
			DrawSlots(r, packPanel, packItems, tier, packRows,
			           packOffset, pendingPackIndex);
			take_button->caption = pendingBoxIndex >= 0 ? "Take" : "-";
			send_button->caption =
			  pendingPackIndex >= 0
			    ? (c != nullptr && c->GetLootContainerIndex() >= 0
			         ? "Send to container"
			         : "Remove permanently")
			    : "-";
			UIElement::Render();
		}

	} // namespace client
} // namespace spades
