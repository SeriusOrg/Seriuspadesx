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

// The Ztalkah loot page: the pie menu tile names the box, the window
// shows what it holds, what the pockets hold and what the body wears,
// and /loot asks the server to move a thing between them. A tile can
// also be grabbed with the left button and carried to the other
// panel: the drop sends the same /loot command the buttons do. The
// wire repaints the panels on every packet; the window itself asks
// nothing. Every item gets its own picture: the guns their skins,
// everything else the dev block lit in the tint that says what it is.
// An empty shelf draws nothing.

#include "LootWindow.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include <Core/Bitmap.h>
#include <Core/Debug.h>
#include <Core/FileManager.h>
#include <Core/Settings.h>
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
#include <Client/PlayerOutfit.h>
#include <Client/Player.h>
#include <Client/Weapon.h>
#include <Client/World.h>
#include <Training/Armory.h>

namespace spades {

	namespace client {
		using gui::ui::Button;
		using gui::ui::UIElement;
		using gui::ui::UIManager;
		using gui::ui::SetColorNP;
		SPADES_SETTING(cg_classicPlayerModels);
		namespace {
			// The loot tiles are drawn with rounded corners and a
			// border of strips, for the renderer's outline is one
			// pixel thin: these two values set the corner radius and
			// the border thickness, in pixels.
			constexpr float kTileRadius = 6.0F;
			constexpr float kTileBorder = 2.0F;

			// The tooltip's zoom line: the full aim's scale, cut
			// to one decimal at most - a whole number reads bare.
			std::string ZoomText(float zoom) {
				char b[16];
				if (zoom == std::floor(zoom))
					std::snprintf(b, sizeof(b), "x%d",
					              static_cast<int>(zoom + 0.5F));
				else
					std::snprintf(b, sizeof(b), "x%.1f", zoom);
				return std::string(b);
			}

			// The distance between a rounded corner's outer edge and
			// the corner circle at the given row of the corner band:
			// the row's two ends sit this far from the rectangle's
			// sides.
			float CornerInset(float radius, float row) {
				const float dy = radius - row - 0.5F;
				return radius -
				  std::sqrt(radius * radius - dy * dy);
			}

			// Fills a rectangle with rounded corners in the current
			// color, as horizontal strips: the rows of the two corner
			// bands are shortened by the corner circle, the rest is
			// one plain strip.
			void FillRounded(IRenderer& r, const AABB2& rect,
			                 float radius) {
				if (rect.GetWidth() <= 0.0F ||
				    rect.GetHeight() <= 0.0F)
					return;
				radius = std::min(radius, rect.GetWidth() * 0.5F);
				radius = std::min(radius, rect.GetHeight() * 0.5F);
				const int rows =
				  static_cast<int>(std::floor(radius));
				for (int i = 0; i < rows; ++i) {
					const float inset = CornerInset(radius, i);
					const float width =
					  rect.GetWidth() - inset * 2.0F;
					r.DrawImage(nullptr,
					            AABB2(rect.min.x + inset,
					                  rect.min.y + i, width,
					                  1.0F));
					r.DrawImage(nullptr,
					            AABB2(rect.min.x + inset,
					                  rect.max.y - i - 1.0F,
					                  width, 1.0F));
				}
				const float rowsF = static_cast<float>(rows);
				const float middle =
				  rect.GetHeight() - rowsF * 2.0F;
				if (middle > 0.0F)
					r.DrawImage(
					  nullptr,
					  AABB2(rect.min.x, rect.min.y + rows,
					        rect.GetWidth(), middle));
			}

			// Builds the strips a rounded rectangle's border is made
			// of: the rows outside the inner edge span their whole
			// rounded width, the corner rows between the two edges
			// keep their two end pieces, and the plain sides fill the
			// rest.
			std::vector<AABB2> FrameStrips(const AABB2& rect,
			                                float radius,
			                                float thick) {
				std::vector<AABB2> strips;
				const float width = rect.GetWidth();
				const float height = rect.GetHeight();
				if (width < thick * 2.0F || height < thick * 2.0F)
					return strips;
				radius = std::min(radius, width * 0.5F);
				radius = std::min(radius, height * 0.5F);
				const int rows =
				  static_cast<int>(std::floor(radius));
				for (int i = 0; i < rows; ++i) {
					const float inset =
					  CornerInset(radius, i);
					if (i < thick) {
						strips.push_back(
						  AABB2(rect.min.x + inset,
						        rect.min.y + i,
						        width - inset * 2.0F, 1.0F));
						strips.push_back(
						  AABB2(rect.min.x + inset,
						        rect.max.y - i - 1.0F,
						        width - inset * 2.0F, 1.0F));
						continue;
					}
					const float inner = thick +
					  CornerInset(radius - thick, i - thick);
					const float ends = inner - inset;
					if (ends <= 0.0F)
						continue;
					strips.push_back(
						  AABB2(rect.min.x + inset,
						        rect.min.y + i, ends, 1.0F));
					strips.push_back(
						  AABB2(rect.max.x - inset - ends,
						        rect.min.y + i, ends, 1.0F));
					strips.push_back(
						  AABB2(rect.min.x + inset,
						        rect.max.y - i - 1.0F,
						        ends, 1.0F));
					strips.push_back(
						  AABB2(rect.max.x - inset - ends,
						        rect.max.y - i - 1.0F,
						        ends, 1.0F));
				}
				const float rowsF = static_cast<float>(rows);
				const float middle =
				  height - rowsF * 2.0F;
				if (middle > 0.0F) {
					strips.push_back(
						  AABB2(rect.min.x, rect.min.y + rows,
						        thick, middle));
					strips.push_back(
						  AABB2(rect.max.x - thick,
						        rect.min.y + rows, thick,
						        middle));
				}
				return strips;
			}
		}

		LootWindow::LootWindow(UIElement* owner, ClientUI* ui)
		    : UIElement(owner != nullptr ? &owner->GetManager()
		                                 : &ui->GetUIManager()),
		      ui(ui), owner(owner) {
			UIManager* manager = &GetManager();
			SetFont(manager->GetRootElement().GetFont());
			SetBounds(manager->GetRootElement().GetBounds());
			isMouseInteractive = true;

			const float w = manager->screenWidth * 0.9F;
			const float h = manager->screenHeight * 0.9F;
			const AABB2 contents((manager->screenWidth - w) * 0.5F,
			                     (manager->screenHeight - h) * 0.5F, w, h);
			// Three panels of one size: the box, the backpack and
			// the loadout, the loadout as wide as the backpack it
			// stands beside.
			const float gap = 24.0F;
			const float panelW = (w - 40.0F - gap * 2.0F) / 3.0F;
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
							// The box the tile named, shown under the title like the
							// store page's status line.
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
				auto line = Handle<gui::ui::Label>::New(manager);
				line->text = "Loadout";
				line->shadowColor = MakeVector4(0, 0, 0, 0.4F);
				line->SetBounds(AABB2(contents.min.x + 20.0F +
				                      (panelW + gap) * 2.0F,
				                      panelY, panelW, 20));
				armor_header = line.GetPointerOrNull();
				AddChild(armor_header.GetPointerOrNull());
			}
			{
				auto button = Handle<Button>::New(manager);
				button->caption = "-";
				button->SetBounds(AABB2(contents.min.x + 20.0F,
				                        contents.max.y - 44.0F, 110.0F, 30.0F));
				button->activated = [this](UIElement&) {
					if (healPhase != 0 || scrapPhase != 0 || craftPhase != 0 ||
					    pendingBoxIndex < 0)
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
				// One button, two uses: with a named box it hands the
				// picked item back to it; with no box named it removes
				// the item for good. The lambda captures the
				// constructor's ui, not the member, which is only
				// assigned later.
				button->activated = [this, ui](UIElement&) {
					if (healPhase != 0 || scrapPhase != 0 || craftPhase != 0 ||
					    pendingPackIndex < 0)
						return;
					Client* c = ui->client;
					if (c == nullptr)
						return;
					const int box = c->GetLootContainerIndex();
					if (box < 0 && IsUnmountSelection()) {
						// The disabled button also guards its lambda: a
						// stale click can never discard the silencer.
						if (!CanUnmountSilencer())
							return;
						const int index = pendingPackIndex;
						pendingPackIndex = -1;
						SayUnmount(index);
						return;
					}
					const int index = pendingPackIndex;
					pendingPackIndex = -1;
					if (box >= 0) {
						SayPut(box, index);
						return;
					}
					const LootState& loot = c->GetLootState();
					if (index >= static_cast<int>(loot.pockets.size()))
						return;
					const LootStack& selected = loot.pockets[index];
					const std::uint32_t gain =
					  ScrapValue(selected.item, selected.count);
					if (gain == 0)
						return;
					scrapPhase = 1;
					scrapIndex = index;
					scrapContainer = -1;
					scrapItem = selected.item;
					scrapCount = selected.count;
					scrapGain = gain;
					pendingBoxIndex = -1;
				};
				send_button = button.GetPointerOrNull();
				AddChild(send_button.GetPointerOrNull());
			}
			{
						auto button = Handle<Button>::New(manager);
						button->caption = "Use";
						// The centre's own button: it speaks the double
						// click's word on the picked pocket row - a gun or a
						// bomb is worn or armed, a mend asks, anything else
						// is spent. Grey while no row is picked; the caption
						// names what the picked row stands for.
						button->SetBounds(AABB2(
						  (manager->screenWidth - 150.0F) * 0.5F,
						  contents.max.y - 44.0F, 150.0F, 30.0F));
						button->activated = [this, ui](UIElement&) {
							if (healPhase != 0 || scrapPhase != 0 || craftPhase != 0 ||
							    pendingPackIndex < 0)
								return;
							Client* c = ui->client;
							if (c == nullptr)
								return;
							std::uint8_t item = 0;
							for (const Row& row : packRows)
								if (row.index == pendingPackIndex)
									item = row.item;
							const int index = pendingPackIndex;
							pendingPackIndex = -1;
							pendingBoxIndex = -1;
							const int box = c->GetLootContainerIndex();
							if (box >= 0)
								SayPut(box, index);
							else
								ActOnPackRow(index, item);
						};
						use_button = button.GetPointerOrNull();
						AddChild(use_button.GetPointerOrNull());
			}
			{
				auto button = Handle<Button>::New(manager);
				button->caption = "Back";
				button->hotKeyText = "[Esc]";
				button->SetBounds(AABB2(contents.max.x - 150,
				                        contents.max.y - 44, 130, 30));
				button->activated = [this](UIElement&) {
					if (healPhase != 0 || scrapPhase != 0 || craftPhase != 0)
						return;
					Close();
				};
				back_button = button.GetPointerOrNull();
				AddChild(back_button.GetPointerOrNull());
			}
		}

		void LootWindow::Run() {
			// The window covers whatever was under it and gives the
			// input back when it closes, like the store page.
			ui->SetActiveUI(this);
		}

		void LootWindow::Close() {
			Handle<LootWindow> keepAlive(this);
			scrapPhase = 0;
			scrapIndex = -1;
			scrapContainer = -1;
			scrapItem = 0;
			scrapCount = 0;
			scrapGain = 0;
			craftPhase = 0;
			craftSelection = CraftRow{};
			craftCost = 0;
			// The body's scene goes with the page: the camera
			// returns to the player's own eye at once.
			ui->ClearLootBodyScene();
			ui->SetActiveUI(owner);
		}

		void LootWindow::HotKey(const std::string& key) {
			// A popup holds the page: no key leaves it, only its own
			// Cancel button closes the ask.
			if (healPhase != 0 || scrapPhase != 0 || craftPhase != 0)
				return;
			if (IsEnabled() && key == "Escape") {
				// The picked rows are cleared first; only a bare Escape
				// closes the window.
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
			// A popup swallows the wheel with the page.
			if (healPhase != 0 || scrapPhase != 0 || craftPhase != 0)
				return;
			// The wheel scrolls the panel the cursor is over; the two
			// shelves scroll independently, and the loadout panel
			// stands still, for it has nothing to scroll. The engine's
			// delta is positive for the wheel turning down, and the
			// offsets grow downward with the content, so the wheel
			// adds its delta.
			const float x = GetManager().mouseCursorPosition.x;
			if (x < packPanel.min.x) {
				Client* c = ui->client;
				if (c != nullptr && c->GetLootContainerIndex() < 0)
					craftOffset =
					  std::max(0.0F, craftOffset + delta * 48.0F);
				else
					boxOffset =
					  std::max(0.0F, boxOffset + delta * 48.0F);
			} else if (x < armorPanel.min.x) {
				packOffset =
				  std::max(0.0F, packOffset + delta * 48.0F);
			} else {
				UpdateHover(GetManager().mouseCursorPosition);
				return;
			}
			// The rows moved under the cursor: the pause the
			// tooltip waits on starts over on the row that stands
			// there now.
			UpdateHover(GetManager().mouseCursorPosition);
		}

		void LootWindow::UpdateHover(Vector2 clientPosition) {
			// The drag carries the tile in the hand: the tooltip
			// stands down while it travels.
			if (dragActive) {
				hoverPanel = -1;
				return;
			}
			int panel = -1;
			int index = -1;
			for (const Row& row : boxRows) {
				if (row.rect.Contains(clientPosition)) {
					panel = 0;
					index = row.index;
					break;
				}
			}
			if (panel < 0) {
				for (const Row& row : packRows) {
					if (row.rect.Contains(clientPosition)) {
						panel = 1;
						index = row.index;
						break;
					}
				}
			}
			if (panel < 0) {
				hoverPanel = -1;
				return;
			}
			// A cursor that has moved since the pause began - the
			// same six pixels that tell a drag from a click - is
			// no pause at all: the wait restarts, and with it the
			// tooltip.
			if (panel != hoverPanel || index != hoverIndex ||
			    (clientPosition - hoverSpot).GetSquaredLength() >
			      36.0F) {
				hoverPanel = panel;
				hoverIndex = index;
				hoverSpot = clientPosition;
				hoverSince = GetManager().time;
			}
		}

		void LootWindow::MouseDown(gui::ui::MouseButton button,
		                           Vector2 clientPosition) {
			// Crafting owns the page until NO, completion or a progress cancel.
			if (craftPhase != 0) {
				if (craftPhase >= 2 &&
				    button == gui::ui::MouseButton::Right) {
					SayCancel();
					craftPhase = 0;
					craftSelection = CraftRow{};
					craftCost = 0;
					return;
				}
				if (craftPhase == 1 &&
				    button == gui::ui::MouseButton::Left) {
					if (craftUseRect.Contains(clientPosition)) {
						if (craftSelection.sourceItem != 0) {
							SayUpgrade(craftSelection.sourceIndex,
							           craftSelection.sourceItem,
							           craftSelection.sourceCount,
							           craftSelection.sourceSilenced,
							           craftSelection.sourceCharm,
							           craftSelection.item);
						} else {
							SayCraft(craftSelection.item);
						}
						craftActionSerial = ui->client->GetLootState().actionSerial;
						craftPhase = 3;
						craftSince = GetManager().time;
					} else if (craftCancelRect.Contains(clientPosition)) {
						craftPhase = 0;
						craftSelection = CraftRow{};
						craftCost = 0;
					}
				}
				return;
			}
			// Recycling owns the page just as the mend's ask does.
			if (scrapPhase != 0) {
				if (scrapPhase >= 2 &&
				    button == gui::ui::MouseButton::Right) {
					SayCancel();
					scrapPhase = 0;
					scrapIndex = -1;
					scrapContainer = -1;
					scrapItem = 0;
					scrapCount = 0;
					scrapGain = 0;
					return;
				}
				if (scrapPhase == 1 &&
				    button == gui::ui::MouseButton::Left) {
					if (scrapUseRect.Contains(clientPosition)) {
						if (scrapContainer >= 0)
							SayScrapAll(scrapContainer);
						else
							SayRecycle(scrapIndex, scrapItem, scrapCount);
						scrapActionSerial = ui->client->GetLootState().actionSerial;
						scrapPhase = 3;
						scrapSince = GetManager().time;
					} else if (scrapCancelRect.Contains(clientPosition)) {
						scrapPhase = 0;
						scrapIndex = -1;
						scrapContainer = -1;
						scrapItem = 0;
						scrapCount = 0;
						scrapGain = 0;
					}
				}
				return;
			}
			// The mend's popup owns the page while it stands: the
			// page under it is grey and answers nothing, and only
			// the popup's own two buttons speak.
			if (healPhase != 0) {
				if (healPhase >= 2 &&
				    button == gui::ui::MouseButton::Right) {
					SayCancel();
					healPhase = 0;
					healIndex = -1;
					healItem = 0;
					return;
				}
				if (healPhase == 1 &&
				    button == gui::ui::MouseButton::Left) {
					if (healUseRect.Contains(clientPosition)) {
						SayUse(healIndex);
						healActionSerial = ui->client->GetLootState().actionSerial;
						healPhase = 3;
						healSince = GetManager().time;
					} else if (healCancelRect.Contains(
					             clientPosition)) {
						healPhase = 0;
					}
				}
				return;
			}
			if (button == gui::ui::MouseButton::Right) {
				// Right click leaves the loot window the same way the
				// Back button does.
				Close();
				return;
			}
			if (button == gui::ui::MouseButton::Left) {
				Client* client = ui->client;
				const int openBox =
				  client != nullptr ? client->GetLootContainerIndex() : -1;
				if (openBox >= 0 && scrapAllRect.Contains(clientPosition)) {
					if (scrapAllEnabled) {
						const LootState& loot = client->GetLootState();
						if (!loot.contentsReceived ||
						    openBox >= static_cast<int>(loot.held.size()))
							return;
						const std::vector<LootStack>& held = loot.held[openBox];
						std::uint64_t total = 0;
						for (const LootStack& thing : held)
							total += ScrapValue(thing.item, thing.count);
						if (total == 0)
							return;
						scrapPhase = 1;
						scrapIndex = -1;
						scrapContainer = openBox;
						scrapItem = kLootItemScraps;
						scrapCount = static_cast<int>(held.size());
						scrapGain = static_cast<std::uint32_t>(
						  std::min<std::uint64_t>(total, 0xFFFFFFFFull));
						pendingBoxIndex = -1;
						pendingPackIndex = -1;
					}
					return;
				}
				if (openBox < 0) {
					for (const CraftRow& row : craftRows) {
						if (!row.rect.Contains(clientPosition))
							continue;
						bool room = false;
						const bool upgrade = row.sourceItem != 0;
						const bool enabled = upgrade ? CanUpgrade(row, room)
						                             : CanCraft(row.item, room);
						if (enabled) {
							craftSelection = row;
							craftCost = client->GetLootState().scrapItems[row.item].craft;
							craftPhase = 1;
							pendingBoxIndex = -1;
							pendingPackIndex = -1;
						}
						return;
					}
				}
				// A press on a row arms the drag: it becomes a drag
				// when the cursor moves clear of the row, a plain
				// click when the button comes back up without
				// travelling.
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
				if (panel >= 0) {
					dragArmed = true;
					dragActive = false;
					dragPanel = panel;
					dragIndex = index;
					dragItem = item;
					dragOrigin = clientPosition;
					return;
				}
				// A worn helmet or vest can also be grabbed: the
				// drag hands it back to the box, as a pocket row
				// does. The panel ids 2 and 3 name the two slots.
				Client* c = ui->client;
				if (c != nullptr) {
					const LootState& loot = c->GetLootState();
					if (loot.helmet.item != 0 &&
					    helmetSlot.Contains(clientPosition)) {
						dragArmed = true;
						dragActive = false;
						dragPanel = 2;
						dragIndex = -1;
						dragItem = loot.helmet.item;
						dragOrigin = clientPosition;
						return;
					}
					if (loot.vest.item != 0 &&
					    vestSlot.Contains(clientPosition)) {
						dragArmed = true;
						dragActive = false;
						dragPanel = 3;
						dragIndex = -1;
						dragItem = loot.vest.item;
						dragOrigin = clientPosition;
						return;
					}
					// The preview's own press: the drag turns the
					// body from wherever the orbit or the pose
					// left it, and the release leaves the turn
					// where it stands.
					if (previewRect.Contains(clientPosition)) {
						previewTurn = true;
						previewOrigin = clientPosition;
						previewYawAt = previewYaw;
						return;
					}
				}
				// A click on a bare panel clears the picked rows.
				pendingBoxIndex = -1;
				pendingPackIndex = -1;
			}
			UIElement::MouseDown(button, clientPosition);
		}

		void LootWindow::MouseMove(Vector2 clientPosition) {
			// A popup holds the cursor's page: no hover moves under it.
			if (healPhase != 0 || scrapPhase != 0 || craftPhase != 0)
				return;
			// The preview's drag turns the body with the cursor, one
			// turn of the yaw for every fifty pixels travelled.
			if (previewTurn) {
				previewYaw = previewYawAt +
				             (clientPosition.x - previewOrigin.x) *
				               0.02F;
			}
			// The armed press turns into the drag once the cursor has
			// moved clear of the row it went down on, and a drag
			// drops the picked rows: the thing travels in the hand,
			// not the selection.
			if (dragArmed && !dragActive) {
				const Vector2 moved = clientPosition - dragOrigin;
				if (moved.GetSquaredLength() > 36.0F) {
					dragActive = true;
					pendingBoxIndex = -1;
					pendingPackIndex = -1;
				}
			}
			UpdateHover(clientPosition);
			UIElement::MouseMove(clientPosition);
		}

		void LootWindow::MouseUp(gui::ui::MouseButton button,
		                         Vector2 clientPosition) {
			// A popup swallows the release with the page.
			if (healPhase != 0 || scrapPhase != 0 || craftPhase != 0)
				return;
			if (button == gui::ui::MouseButton::Left && previewTurn) {
				// The turn ends where the button comes up: the
				// raster eases back to its resting pose on its own,
				// the live scene's orbit takes the body up from
				// where it stands, and the press stands for no
				// click.
				previewTurn = false;
				return;
			}
			if (button == gui::ui::MouseButton::Left && dragArmed) {
				const bool travelled = dragActive;
				const int panel = dragPanel;
				const int index = dragIndex;
				const std::uint8_t item = dragItem;
				dragArmed = false;
				dragActive = false;
				dragPanel = -1;
				dragIndex = -1;
				dragItem = 0;
				if (travelled) {
					// The drop lands the thing on the panel it was
					// carried to, with the same command the Take and
					// Send buttons send - an armor slot reads as its
					// own landing, and the worn copy it drags lands
					// on the box's shelves. Any other landing reads
					// as a cancelled drag.
					Client* c = ui->client;
					if (c != nullptr) {
						if (panel == 0 &&
						    packPanel.Contains(clientPosition)) {
							SayTake(index);
						} else if (panel == 0 &&
						           LootIsHelmet(item) &&
						           helmetSlot.Contains(
						             clientPosition)) {
							// A helmet dropped on its slot is
							// taken and worn at once, the
							// server's own swap.
							SayTake(index);
						} else if (panel == 0 &&
						           LootIsVest(item) &&
						           vestSlot.Contains(
						             clientPosition)) {
							SayTake(index);
						} else if (panel == 1 &&
						           boxPanel.Contains(
						             clientPosition)) {
							const int box =
							  c->GetLootContainerIndex();
							if (box >= 0)
								SayPut(box, index);
						} else if (panel == 1 && item == kLootItemSilencer) {
						// A pocket silencer dropped on a pocket gun asks the
						// server to fit it to that instance.
						for (const Row& row : packRows)
							if (row.rect.Contains(clientPosition) &&
							    LootIsGun(row.item)) {
								SayMount(row.index);
								break;
							}
					} else if ((panel == 2 || panel == 3) &&
						           boxPanel.Contains(
						             clientPosition)) {
							// The worn copy comes off and
							// lands on the box's shelves.
							const int box =
							  c->GetLootContainerIndex();
							if (box >= 0)
								SayUnwear(box,
								          panel == 2);
						}
					}
					return;
				}
				// The press never travelled: it is the click it
				// always was.
				HandleClick(panel, index, item);
				return;
			}
			UIElement::MouseUp(button, clientPosition);
		}

		void LootWindow::MouseCaptureLost() {
			// The window lost the mouse with a button still down: the
			// drag ends where it stands, nothing dropped, and the
			// preview's own turn comes back where it stands.
			previewTurn = false;
			dragArmed = false;
			dragActive = false;
			dragPanel = -1;
			dragIndex = -1;
			dragItem = 0;
			UIElement::MouseCaptureLost();
		}

		void LootWindow::HandleClick(int panel, int index,
		                             std::uint8_t item) {
			const float now = GetManager().time;
			if (index == lastClickIndex && panel == lastClickPanel &&
			    now - lastClickTime < 0.5F) {
				// The double click: a box row is taken; a backpack
				// row is handed back to the box the loot stands on,
					// and with no box named a gun is worn and goods are
				// used. The slot number names the copy: two of a
				// kind stand apart.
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
							ActOnPackRow(index, item);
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
		}

		void LootWindow::ActOnPackRow(int index,
		                              std::uint8_t item) {
			Client* c = ui->client;
			if (c == nullptr)
				return;
			// A gun is worn, the word the double click always
			// sent.
			if (LootIsGun(item)) {
				SayWear(index);
				return;
			}
			// A bomb's own word is the tool's turn: the grenade
			// tool takes the kind the case carries, and no round
			// trip asks the server anything.
			if (item == kLootItemGrenade ||
			    item == kLootItemSmokeGrenade ||
			    item == kLootItemMine || item == kLootItemC4) {
				if (c->GetWorld() != nullptr) {
					auto p = c->GetWorld()->GetLocalPlayer();
					if (p) {
						if (item == kLootItemSmokeGrenade)
							p->SetGrenadeKind(1);
						else if (item == kLootItemMine)
							p->SetGrenadeKind(2);
						else if (item == kLootItemC4)
							p->SetGrenadeKind(3);
						else
							p->SetGrenadeKind(0);
						pendingBoxIndex = -1;
						pendingPackIndex = -1;
					}
				}
				return;
			}
			// The mends ask before they spend: a whole body hears
			// the word and keeps the case, a hurt one the popup.
			if (item == kLootItemBandage ||
			    item == kLootItemMedkit) {
				if (c->GetWorld() != nullptr) {
					auto p = c->GetWorld()->GetLocalPlayer();
					if (p && p->GetHealth() >= 100) {
						c->ServerSentMessage(true, "HP already full");
						return;
					}
				}
				healPhase = 1;
				healIndex = index;
				healItem = item;
				pendingBoxIndex = -1;
				pendingPackIndex = -1;
				return;
			}
			SayUse(index);
		}

		void LootWindow::DrawHealPopup(IRenderer& r,
		                               client::IFont* font) {
			const float sw = GetManager().screenWidth,
			          sh = GetManager().screenHeight;
			// The page under the ask stands grey and idle: the dim
			// covers it whole, and nothing under it answers.
			SetColorNP(r, MakeVector4(0, 0, 0, 0.6F));
			r.DrawImage(nullptr, AABB2(0, 0, sw, sh));
			// The ask's own panel, set in the screen's middle.
			healRect = AABB2((sw - 360.0F) * 0.5F,
			                 (sh - 170.0F) * 0.5F, 360.0F, 170.0F);
			SetColorNP(r, MakeVector4(0.13F, 0.13F, 0.13F, 0.95F));
			FillRounded(r, healRect, kTileRadius);
			SetColorNP(r, MakeVector4(0.7F, 0.7F, 0.7F, 0.55F));
			for (const AABB2& part :
			     FrameStrips(healRect, kTileRadius, kTileBorder))
				r.DrawImage(nullptr, part);
			if (font != nullptr) {
				// The case's own name asks the question.
				const std::string name = LootItemName(healItem);
				const float scale = 0.9F;
				const Vector2 size = font->Measure(name) * scale;
				font->DrawShadow(
				  name,
				  MakeVector2(
				    (healRect.min.x + healRect.max.x - size.x) * 0.5F,
				    healRect.min.y + 34.0F),
				  scale, MakeVector4(1, 1, 1, 1),
				  MakeVector4(0, 0, 0, 0.4F));
			}
			if (healPhase == 1) {
				// The two buttons: Use takes the ask to its bar,
				// Cancel drops it where it stands.
				healUseRect = AABB2(healRect.min.x + 30.0F,
				                    healRect.max.y - 66.0F,
				                    140.0F, 36.0F);
				healCancelRect = AABB2(healRect.max.x - 170.0F,
				                      healRect.max.y - 66.0F,
				                      140.0F, 36.0F);
				auto drawAsk = [&](const AABB2& rect,
				                   const std::string& text) {
					SetColorNP(
					  r, MakeVector4(0.32F, 0.32F, 0.32F, 0.95F));
					FillRounded(r, rect, kTileRadius);
					SetColorNP(r,
					             MakeVector4(0.7F, 0.7F, 0.7F, 0.55F));
					for (const AABB2& part :
					     FrameStrips(rect, kTileRadius, kTileBorder))
						r.DrawImage(nullptr, part);
					if (font != nullptr) {
						const float scale = 0.9F;
						const Vector2 size =
						  font->Measure(text) * scale;
						font->DrawShadow(
						  text,
							MakeVector2(
							  (rect.min.x + rect.max.x - size.x) * 0.5F,
							  (rect.min.y + rect.max.y - size.y) * 0.5F),
							scale, MakeVector4(1, 1, 1, 1),
							MakeVector4(0, 0, 0, 0.4F));
					}
				};
				drawAsk(healUseRect, "Use");
				drawAsk(healCancelRect, "Cancel");
				return;
			}
			if (!SyncServerAction(3, healItem, healPhase, healSince,
			                      healActionSerial))
				return;
			// The bar: the fill lights its cells one at a time, the
			// way the pixel age drew it. The mend's own case says
			// how long the fill takes.
			const float duration =
			  healItem == kLootItemMedkit ? 10.0F : 3.0F;
			const float frac =
			  (GetManager().time - healSince) / duration;
			const AABB2 track(healRect.min.x + 30.0F,
			                  healRect.max.y - 66.0F,
			                  healRect.GetWidth() - 60.0F, 36.0F);
			SetColorNP(r, MakeVector4(0.25F, 0.25F, 0.25F, 0.9F));
			FillRounded(r, track, kTileRadius);
			const int cells = 24;
			const float gap = 2.0F;
			const float cellW =
			  (track.GetWidth() - gap * (cells + 1)) / cells;
			const int lit =
			  std::min(cells,
			           std::max(0, static_cast<int>(frac * cells)));
			for (int i = 0; i < cells; ++i) {
				const AABB2 cell(track.min.x + gap + i * (cellW + gap),
				                 track.min.y + 4.0F, cellW,
				                 track.GetHeight() - 8.0F);
				SetColorNP(
				  r, i < lit
				       ? MakeVector4(0.4F, 0.85F, 0.45F, 0.95F)
				       : MakeVector4(0.4F, 0.4F, 0.4F, 0.5F));
				r.DrawImage(nullptr, cell);
			}
			if (font != nullptr) {
				const std::string cancel = "Right clic to cancel";
				constexpr float scale = 0.75F;
				const Vector2 size = font->Measure(cancel) * scale;
				font->DrawShadow(
				  cancel,
				  MakeVector2((healRect.min.x + healRect.max.x - size.x) * 0.5F,
				              healRect.max.y - 24.0F),
				  scale, MakeVector4(1, 1, 1, 1),
				  MakeVector4(0, 0, 0, 0.4F));
			}
		}

		void LootWindow::DrawScrapPopup(IRenderer& r,
		                                client::IFont* font) {
			const float sw = GetManager().screenWidth;
			const float sh = GetManager().screenHeight;
			SetColorNP(r, MakeVector4(0, 0, 0, 0.6F));
			r.DrawImage(nullptr, AABB2(0, 0, sw, sh));
			scrapRect = AABB2((sw - 400.0F) * 0.5F,
			                  (sh - 190.0F) * 0.5F, 400.0F, 190.0F);
			SetColorNP(r, MakeVector4(0.13F, 0.13F, 0.13F, 0.95F));
			FillRounded(r, scrapRect, kTileRadius);
			SetColorNP(r, MakeVector4(0.7F, 0.7F, 0.7F, 0.55F));
			for (const AABB2& part :
			     FrameStrips(scrapRect, kTileRadius, kTileBorder))
				r.DrawImage(nullptr, part);

			const bool wholeContainer = scrapContainer >= 0;
			const std::string name =
			  wholeContainer ? "container content" : LootItemName(scrapItem);
			const std::string gain =
			  "+" + std::to_string(scrapGain) + " scraps";
			auto drawCentered = [&](const std::string& text, float y,
			                        float scale) {
				if (font == nullptr)
					return;
				const Vector2 size = font->Measure(text) * scale;
				font->DrawShadow(
				  text,
				  MakeVector2((scrapRect.min.x + scrapRect.max.x - size.x) *
				                0.5F,
				              y),
				  scale, MakeVector4(1, 1, 1, 1),
				  MakeVector4(0, 0, 0, 0.4F));
			};
			drawCentered((scrapPhase == 1 ? "Recycle " : "Recycling ") +
			               name + (scrapPhase == 1 ? " ?" : ""),
			             scrapRect.min.y + 24.0F, 0.95F);
			const bool singleItem = LootIsGun(scrapItem) ||
			  LootIsArmor(scrapItem) || LootIsBackpack(scrapItem) ||
			  scrapItem == kLootItemSpade;
			const std::string quantity =
			  wholeContainer
			    ? "Stacks : " + std::to_string(scrapCount) + "   "
			    : "Quantity : " + std::to_string(singleItem ? 1 : scrapCount) +
			        "   ";
			drawCentered((scrapPhase == 1 ? quantity : "") + gain,
			             scrapRect.min.y + 52.0F, 0.85F);

			if (scrapPhase == 1) {
				scrapUseRect = AABB2(scrapRect.min.x + 30.0F,
				                     scrapRect.max.y - 66.0F, 160.0F, 36.0F);
				scrapCancelRect = AABB2(scrapRect.max.x - 190.0F,
				                        scrapRect.max.y - 66.0F,
				                        160.0F, 36.0F);
				auto drawButton = [&](const AABB2& rect,
				                      const std::string& text) {
					SetColorNP(r, MakeVector4(0.32F, 0.32F, 0.32F, 0.95F));
					FillRounded(r, rect, kTileRadius);
					SetColorNP(r, MakeVector4(0.7F, 0.7F, 0.7F, 0.55F));
					for (const AABB2& part :
					     FrameStrips(rect, kTileRadius, kTileBorder))
						r.DrawImage(nullptr, part);
					if (font != nullptr) {
						const float scale = 0.9F;
						const Vector2 size = font->Measure(text) * scale;
						font->DrawShadow(
						  text,
						  MakeVector2((rect.min.x + rect.max.x - size.x) * 0.5F,
						              (rect.min.y + rect.max.y - size.y) * 0.5F),
						  scale, MakeVector4(1, 1, 1, 1),
						  MakeVector4(0, 0, 0, 0.4F));
					}
				};
				drawButton(scrapUseRect, "Recycle");
				drawButton(scrapCancelRect, "Cancel");
				return;
			}

			if (!SyncServerAction(wholeContainer ? 5 : 4, scrapItem,
			                      scrapPhase, scrapSince, scrapActionSerial))
				return;
			// One tenth of a second per scrap, from 1.1 to 10 seconds.
			const float duration =
			  1.0F + std::min(9.0F, static_cast<float>(scrapGain) * 0.1F);
			const float frac =
			  (GetManager().time - scrapSince) / duration;
			const AABB2 track(scrapRect.min.x + 30.0F,
			                  scrapRect.max.y - 66.0F,
			                  scrapRect.GetWidth() - 60.0F, 36.0F);
			SetColorNP(r, MakeVector4(0.25F, 0.25F, 0.25F, 0.9F));
			FillRounded(r, track, kTileRadius);
			constexpr int cells = 24;
			constexpr float gap = 2.0F;
			const float cellW =
			  (track.GetWidth() - gap * (cells + 1)) / cells;
			const int lit = std::min(
			  cells, std::max(0, static_cast<int>(frac * cells)));
			for (int i = 0; i < cells; ++i) {
				const AABB2 cell(track.min.x + gap + i * (cellW + gap),
				                 track.min.y + 4.0F, cellW,
				                 track.GetHeight() - 8.0F);
				SetColorNP(r, i < lit
				                    ? MakeVector4(0.4F, 0.85F, 0.45F, 0.95F)
				                    : MakeVector4(0.4F, 0.4F, 0.4F, 0.5F));
				r.DrawImage(nullptr, cell);
			}
			drawCentered("Right clic to cancel", scrapRect.max.y - 24.0F,
			             0.75F);
		}

		void LootWindow::DrawCraftPopup(IRenderer& r,
		                                client::IFont* font) {
			const float sw = GetManager().screenWidth;
			const float sh = GetManager().screenHeight;
			SetColorNP(r, MakeVector4(0, 0, 0, 0.6F));
			r.DrawImage(nullptr, AABB2(0, 0, sw, sh));
			craftRect = AABB2((sw - 400.0F) * 0.5F,
			                  (sh - 220.0F) * 0.5F, 400.0F, 220.0F);
			SetColorNP(r, MakeVector4(0.13F, 0.13F, 0.13F, 0.95F));
			FillRounded(r, craftRect, kTileRadius);
			SetColorNP(r, MakeVector4(0.7F, 0.7F, 0.7F, 0.55F));
			for (const AABB2& part :
			     FrameStrips(craftRect, kTileRadius, kTileBorder))
				r.DrawImage(nullptr, part);

			auto drawCentered = [&](const std::string& text, float y,
			                        float scale) {
				if (font == nullptr)
					return;
				const Vector2 size = font->Measure(text) * scale;
				font->DrawShadow(
				  text,
				  MakeVector2((craftRect.min.x + craftRect.max.x - size.x) *
				                0.5F,
				              y),
				  scale, MakeVector4(1, 1, 1, 1),
				  MakeVector4(0, 0, 0, 0.4F));
			};
			const std::string name = CraftName(craftSelection);
			const std::string title =
			  (craftPhase == 1 ? "Craft " : "Crafting ") + name +
			  (craftPhase == 1 ? " ?" : "");
			float titleScale = 0.95F;
			if (font != nullptr) {
				const float width = font->Measure(title).x;
				if (width > 0.0F)
					titleScale = std::min(titleScale, 380.0F / width);
			}
			drawCentered(title, craftRect.min.y + 22.0F, titleScale);
			drawCentered("Cost : " + std::to_string(craftCost) + " scraps",
			             craftRect.min.y + 52.0F, 0.85F);
			const float duration =
			  std::max(1.0F, static_cast<float>(craftCost) / 200.0F);
			char seconds[32];
			if (duration == std::floor(duration))
				std::snprintf(seconds, sizeof(seconds), "%.0f", duration);
			else
				std::snprintf(seconds, sizeof(seconds), "%.1f", duration);
			drawCentered("Time : " + std::string(seconds) + " seconds",
			             craftRect.min.y + 80.0F, 0.85F);

			if (craftPhase == 1) {
				craftUseRect = AABB2(craftRect.min.x + 30.0F,
				                     craftRect.max.y - 66.0F, 160.0F, 36.0F);
				craftCancelRect = AABB2(craftRect.max.x - 190.0F,
				                        craftRect.max.y - 66.0F,
				                        160.0F, 36.0F);
				auto drawButton = [&](const AABB2& rect,
				                      const std::string& text) {
					SetColorNP(r, MakeVector4(0.32F, 0.32F, 0.32F, 0.95F));
					FillRounded(r, rect, kTileRadius);
					SetColorNP(r, MakeVector4(0.7F, 0.7F, 0.7F, 0.55F));
					for (const AABB2& part :
					     FrameStrips(rect, kTileRadius, kTileBorder))
						r.DrawImage(nullptr, part);
					if (font != nullptr) {
						constexpr float scale = 0.9F;
						const Vector2 size = font->Measure(text) * scale;
						font->DrawShadow(
						  text,
						  MakeVector2((rect.min.x + rect.max.x - size.x) * 0.5F,
						              (rect.min.y + rect.max.y - size.y) * 0.5F),
						  scale, MakeVector4(1, 1, 1, 1),
						  MakeVector4(0, 0, 0, 0.4F));
					}
				};
				drawButton(craftUseRect, "YES");
				drawButton(craftCancelRect, "NO");
				return;
			}

			const int craftKind = craftSelection.sourceItem != 0 ? 2 : 1;
			if (!SyncServerAction(craftKind, craftSelection.item, craftPhase,
			                      craftSince, craftActionSerial))
				return;
			const float frac =
			  (GetManager().time - craftSince) / duration;
			const AABB2 track(craftRect.min.x + 30.0F,
			                  craftRect.max.y - 66.0F,
			                  craftRect.GetWidth() - 60.0F, 36.0F);
			SetColorNP(r, MakeVector4(0.25F, 0.25F, 0.25F, 0.9F));
			FillRounded(r, track, kTileRadius);
			constexpr int cells = 24;
			constexpr float gap = 2.0F;
			const float cellW =
			  (track.GetWidth() - gap * (cells + 1)) / cells;
			const int lit = std::min(
			  cells, std::max(0, static_cast<int>(frac * cells)));
			for (int i = 0; i < cells; ++i) {
				const AABB2 cell(track.min.x + gap + i * (cellW + gap),
				                 track.min.y + 4.0F, cellW,
				                 track.GetHeight() - 8.0F);
				SetColorNP(r, i < lit
				                    ? MakeVector4(0.4F, 0.85F, 0.45F, 0.95F)
				                    : MakeVector4(0.4F, 0.4F, 0.4F, 0.5F));
				r.DrawImage(nullptr, cell);
			}
			drawCentered("Right clic to cancel", craftRect.max.y - 24.0F,
			             0.75F);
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
				// The armory gun's own picture tries its pak's
				// Weapon first (both filename casings), then the
				// same carve without its magazine, then the stock
				// shape of the class it fights as - a gun uses its
				// own skin, the store page's way - and every fall is
				// logged once, so
				// the carves it fell short of can be made later.
				std::vector<std::string> own;
				if (LootIsArmory(item)) {
					const auto& w =
					  training::armory::kWeapons[LootArmoryIndex(item)];
					static const char* const kClassDirs[3] = {
					  "Rifle", "SMG", "Shotgun"};
					const char* dir =
					  w.kind >= 0 && w.kind < 3
					    ? kClassDirs[w.kind] : "Rifle";
					const std::string pak(w.dress != nullptr ? w.dress : "");
					own.push_back(pak + "Models/Weapons/" + dir +
					                "/Weapon.kv6");
					own.push_back(pak + "Models/Weapons/" + dir +
					                "/weapon.kv6");
					own.push_back(pak + "Models/Weapons/" + dir +
					                "/WeaponNoMagazine.kv6");
					own.push_back(std::string("Models/Weapons/") + dir +
					                "/Weapon.kv6");
				}
				if (model_path != nullptr || !own.empty()) {
					std::vector<std::string> chain = std::move(own);
					if (chain.empty())
						chain.push_back(model_path);
					for (const std::string& path : chain) {
						// The chain's own ladder: a rung the files do not
						// carry is stepped over, not the whole climb given
						// up - the manager's word for a missing file is a
						// throw, and the throw once unbuilt the picture at
						// the first miss.
						std::unique_ptr<IStream> stream;
						try {
							stream =
							  FileManager::OpenForReading(path.c_str());
						} catch (const std::exception&) {
							continue;
						}
						if (!stream)
							continue;
						auto model = VoxelModel::LoadKV6(*stream);
						stream.reset();
						if (!model)
							continue;
						if (chain.size() > 1 && path != chain.front())
							SPLog("Ztalkah: %s's loot picture falls "
							       "back to %s",
							       training::armory::kWeapons
							         [LootArmoryIndex(item)].name,
							       path.c_str());
						// The model's pose: the ammo turns its nose to
						// the tile's upper-right corner, the rest stand
						// as drawn.
						gui::SkinPreviewScene scene;
						gui::SkinPreviewPart part;
						part.model = model;
						part.matrix = LootItemModelPose(item);
						scene.parts.push_back(part);
						preview = std::make_unique<
							  gui::ui::VoxelModelPreview>(scene);
						break;
					}
					if (chain.size() > 1 && !preview)
						SPLog("Ztalkah: %s has no loot picture at all",
						       training::armory::kWeapons
						         [LootArmoryIndex(item)].name);
				} else {
					// Everything else uses the dev block: a cube lit by
					// the tint, white for bandages, green for the medkit,
					// yellow and red for the ammo, blue for the
					// backpacks.
					auto model = Handle<VoxelModel>::New(10, 10, 10);
					for (int y = 0; y < 10; ++y)
						for (int x = 0; x < 10; ++x)
							model->GetSolidBitsAt(x, y) = 0x3FFULL;
					// The constructor leaves the colours unread: every
					// voxel is written, for the tint only lights the ones
					// that are black.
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
				// shelf; logged once, for this runs every frame.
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
		
		void LootWindow::SayRecycle(int index, std::uint8_t item, int count) {
			ui->GetHelper().SayGlobal("/loot recycle " +
			                          std::to_string(index) + " " +
			                          std::to_string(item) + " " +
			                          std::to_string(count));
		}

		void LootWindow::SayScrapAll(int box) {
			ui->GetHelper().SayGlobal("/loot scrap " + std::to_string(box));
		}

		void LootWindow::SayCraft(std::uint8_t item) {
			ui->GetHelper().SayGlobal("/loot craft " +
			                          std::to_string(item));
		}

		void LootWindow::SayCancel() {
			ui->GetHelper().SayGlobal("/loot cancel");
		}

		bool LootWindow::SyncServerAction(int kind, std::uint8_t item, int& phase,
		                                  float& since,
		                                  std::uint32_t& observed) {
			Client* client = ui->client;
			if (client == nullptr) {
				phase = 0;
				return false;
			}
			const LootState& loot = client->GetLootState();
			if (observed != loot.actionSerial) {
				observed = loot.actionSerial;
				if (!loot.actionActive || loot.actionKind != kind ||
				    loot.actionItem != item) {
					phase = 0;
					return false;
				}
				phase = 2;
				since = GetManager().time;
				return true;
			}
			// Phase 3 is the short wait for the server's answer to YES. The
			// serial changes on both acceptance and rejection.
			if (phase == 3) {
				// An active action with the SAME serial predates this YES:
				// the server rejected the second command as busy. Do not wait
				// forever or attach this popup to an earlier command.
				if (loot.actionActive) {
					phase = 0;
					return false;
				}
				// Waiting for the server's answer is not progress. Keep the
				// bar empty rather than letting a slow reply fill it locally.
				since = GetManager().time;
				return true;
			}
			if (!loot.actionActive || loot.actionKind != kind ||
			    loot.actionItem != item) {
				phase = 0;
				return false;
			}
			return true;
		}

		std::string LootWindow::CraftName(const CraftRow& row) const {
			if (row.sourceItem != 0)
				return LootIsGun(row.sourceItem)
				         ? LootGunUpgradeName(row.sourceItem, row.item)
				         : LootEquipmentUpgradeName(row.sourceItem, row.item);
			const std::uint32_t amount = LootCraftAmount(row.item);
			const std::string name = LootItemName(row.item);
			return amount > 1
			         ? "x" + std::to_string(amount) + " " + name
			         : name;
		}

		void LootWindow::SayUpgrade(int index, std::uint8_t item,
		                            std::uint32_t count, bool silenced,
		                            std::uint8_t charm, std::uint8_t newItem) {
			ui->GetHelper().SayGlobal(
			  "/loot upgrade " + std::to_string(index) + " " +
			  std::to_string(item) + " " + std::to_string(count) + " " +
			  (silenced ? "1" : "0") + " " + std::to_string(charm) + " " +
			  std::to_string(newItem));
		}
		
		void LootWindow::SayUse(int index) {
			ui->GetHelper().SayGlobal("/loot use " +
			                          std::to_string(index));
		}
		
		void LootWindow::SayWear(int index) {
			ui->GetHelper().SayGlobal("/loot wear " +
			                          std::to_string(index));
		}

		void LootWindow::SayMount(int index) {
			ui->GetHelper().SayGlobal("/loot mount " +
			                          std::to_string(index));
		}

		void LootWindow::SayUnmount(int index) {
			ui->GetHelper().SayGlobal("/loot unmount " +
			                          std::to_string(index));
		}

		bool LootWindow::IsUnmountSelection() const {
			if (pendingPackIndex < 0 || ui->client == nullptr)
				return false;
			const LootState& loot = ui->client->GetLootState();
			if (pendingPackIndex >=
			    static_cast<int>(loot.pockets.size()))
				return false;
			const LootStack& selected = loot.pockets[pendingPackIndex];
			return LootIsArmory(selected.item) && selected.silenced;
		}

		bool LootWindow::CanUnmountSilencer() const {
			if (!IsUnmountSelection())
				return false;
			const LootState& loot = ui->client->GetLootState();
			int cases = 0;
			for (const LootStack& held : loot.pockets)
				if (LootIsEquipment(held.item))
					++cases;
			// loot_stack_max(kLootSilencer) is one on the server:
			// no existing stack can take it, so a free case is needed.
			return cases < static_cast<int>(LootItemSlots(loot.tier));
		}

		std::uint32_t LootWindow::ScrapValue(std::uint8_t item,
		                                     int count) const {
			if (item == kLootItemScraps)
				return count > 0 ? static_cast<std::uint32_t>(count) : 0;
			Client* c = ui->client;
			if (c == nullptr || item == 0 || count < 0)
				return 0;
			const LootState& loot = c->GetLootState();
			const std::uint32_t unit = loot.scrapItems[item].recycle;
			if (unit == 0)
				return 0;
			const std::uint64_t multiplier =
			  LootIsGun(item) || LootIsArmor(item) ||
			      LootIsBackpack(item) || item == kLootItemSpade
			    ? 1
			    : static_cast<std::uint64_t>(count);
			const std::uint64_t total =
			  static_cast<std::uint64_t>(unit) * multiplier;
			return static_cast<std::uint32_t>(std::min<std::uint64_t>(
			  total, std::numeric_limits<std::uint32_t>::max()));
		}

		bool LootWindow::CanCraft(std::uint8_t item, bool& room) const {
			room = false;
			Client* c = ui->client;
			if (c == nullptr || item == 0 || item >= kLootItemScraps)
				return false;
			const LootState& loot = c->GetLootState();
			const std::uint32_t cost = loot.scrapItems[item].craft;
			// Direct crafting is limited to ammo, healing, explosives and
			// silencers. Tiered equipment uses sourced upgrade rows instead.
			if (cost == 0 || !LootIsEquipment(item) || LootIsArmor(item))
				return false;
			const std::uint32_t cap = LootStackMax(item);
			const std::uint32_t amount = LootCraftAmount(item);
			std::uint64_t available = 0;
			int cases = 0;
			for (const LootStack& held : loot.pockets) {
				if (LootIsEquipment(held.item))
					++cases;
				if (cap > 1 && held.item == item && held.count < cap)
					available += cap - held.count;
			}
			if (cases < static_cast<int>(LootItemSlots(loot.tier)))
				available += cap;
			room = available >= amount;
			return room && loot.scraps >= cost;
		}

		bool LootWindow::CanUpgrade(const CraftRow& row, bool& room) const {
			room = false;
			Client* c = ui->client;
			if (c == nullptr || row.sourceItem == 0 || row.item == 0 ||
			    row.item >= kLootItemScraps)
				return false;
			const LootState& loot = c->GetLootState();
			const std::uint32_t cost = loot.scrapItems[row.item].craft;
			if (cost == 0)
				return false;
			if (row.sourceIndex >= 0) {
				if (row.sourceIndex >=
				    static_cast<int>(loot.pockets.size()))
					return false;
				const LootStack& source = loot.pockets[row.sourceIndex];
				if (!LootIsGun(source.item) || source.item != row.sourceItem ||
				    source.count != row.sourceCount ||
				    source.silenced != row.sourceSilenced ||
				    source.charm != row.sourceCharm ||
				    LootNextGunItem(source.item) != row.item)
					return false;
			} else {
				const LootStack* source = nullptr;
				LootStack bag;
				if (row.sourceIndex == kSourceBackpack) {
					if (loot.tier < 1 || loot.tier > kLootItemTierMax)
						return false;
					bag.item = static_cast<std::uint8_t>(
					  kLootItemBackpackBase + loot.tier - 1);
					source = &bag;
				} else if (row.sourceIndex == kSourceVest) {
					source = &loot.vest;
				} else if (row.sourceIndex == kSourceHelmet) {
					source = &loot.helmet;
				} else {
					return false;
				}
				if (source->item != row.sourceItem ||
				    source->count != row.sourceCount ||
				    source->silenced != row.sourceSilenced ||
				    source->charm != row.sourceCharm ||
				    LootNextEquipmentItem(source->item) != row.item)
					return false;
			}
			// Every upgrade replaces its source in place and needs no free case.
			room = true;
			return loot.scraps >= cost;
		}

		void LootWindow::SayUnwear(int box, bool helmet) {
			ui->GetHelper().SayGlobal("/loot unwear " +
			                          std::to_string(box) +
			                          (helmet ? " helmet" : " vest"));
		}

		void LootWindow::DrawTextTooltip(IRenderer& r, client::IFont* font,
		                                 const AABB2& tile,
		                                 const std::string& text) {
			if (font == nullptr || text.empty())
				return;
			const float scale = 0.8F;
			const float boxW = font->Measure(text).x * scale + 20.0F;
			const float boxH = 32.0F;
			const float sw = GetManager().screenWidth;
			const float sh = GetManager().screenHeight;
			float x = tile.min.x + (tile.GetWidth() - boxW) * 0.5F;
			x = std::max(0.0F, std::min(x, sw - boxW));
			float y = tile.min.y - boxH - 10.0F;
			if (y < 0.0F)
				y = tile.max.y + 10.0F;
			y = std::max(0.0F, std::min(y, sh - boxH));
			const AABB2 box(x, y, boxW, boxH);
			SetColorNP(r, MakeVector4(0.13F, 0.13F, 0.13F, 0.95F));
			FillRounded(r, box, kTileRadius);
			SetColorNP(r, MakeVector4(0.7F, 0.7F, 0.7F, 0.55F));
			for (const AABB2& part :
			     FrameStrips(box, kTileRadius, kTileBorder))
				r.DrawImage(nullptr, part);
			font->DrawShadow(text, MakeVector2(x + 10.0F, y + 6.0F),
			                 scale, MakeVector4(1, 1, 1, 1),
			                 MakeVector4(0, 0, 0, 0.4F));
		}

		void LootWindow::DrawRow(client::IFont* font, IRenderer& r,
		                         const AABB2& rect, std::uint8_t item,
		                         int count, bool picked, bool silenced) {
			const std::uint8_t tier = LootItemTier(item);
			// The tier paints the tile: grey for plain goods, green,
			// blue and purple the higher rungs, gold the fifth - a
			// picked row lifts its colour, the mouse's choice over
			// the tier's.
			Vector4 back = LootTierColor(tier);
			if (picked) {
				back.x = std::min(1.0F, back.x + 0.15F);
				back.y = std::min(1.0F, back.y + 0.15F);
				back.z = std::min(1.0F, back.z + 0.15F);
				back.w = std::min(1.0F, back.w + 0.1F);
			}
			SetColorNP(r, back);
			FillRounded(r, rect, kTileRadius);
			const std::vector<AABB2> frame =
			  FrameStrips(rect, kTileRadius, kTileBorder);
			SetColorNP(r,
			           picked ? MakeVector4(0.95F, 0.95F, 0.95F, 0.9F)
			                  : MakeVector4(0.7F, 0.7F, 0.7F, 0.45F));
			for (const AABB2& part : frame)
				r.DrawImage(nullptr, part);
			if (tier == 5) {
				// The gold glint: the band of light crosses the tile
				// and loops, the manager's clock setting its position.
				// Only the border lights up, the fill stays flat.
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
					const AABB2 sweep(x0, rect.min.y, x1 - x0,
					                  rect.GetHeight());
					SetColorNP(r, MakeVector4(1, 1, 1,
					                       band == 0 ? 0.32F
					                                 : 0.12F));
					for (const AABB2& part : frame) {
						const float xLow =
						  std::max(part.min.x, sweep.min.x);
						const float yLow =
						  std::max(part.min.y, sweep.min.y);
						const float xHigh =
						  std::min(part.max.x, sweep.max.x);
						const float yHigh =
						  std::min(part.max.y, sweep.max.y);
						if (xHigh <= xLow || yHigh <= yLow)
							continue;
						r.DrawImage(nullptr,
						               AABB2(xLow, yLow, xHigh - xLow,
						                     yHigh - yLow));
					}
				}
			}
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
			if (silenced)
				text += " (Silenced)";
			const float scale = 0.9F;
			const Vector2 textSize = font->Measure(text) * scale;
			float x = rect.min.x + 46.0F;
			// A stack's count sits between the picture and the name,
			// at the name's size.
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
			// The panel's slate, a shade under the window's grey, so
			// the two shelves read as two separate things.
			SetColorNP(r, MakeVector4(0.13F, 0.13F, 0.13F, 0.9F));
			r.DrawImage(nullptr, panel);
			SetColorNP(r, MakeVector4(0.6F, 0.6F, 0.6F, 0.4F));
			r.DrawOutlinedRect(panel.min.x, panel.min.y,
			                   panel.max.x, panel.max.y);

			rows.clear();
			// The shelves are laid out in two zones: the weapons
			// first, each on a whole line of its own with no space
			// between them, then the goods two per line, half tiles
			// with a gap between them; stacked goods share one tile
			// with their count.
			std::vector<SlottedStack> weapons, goods;
			for (const SlottedStack& thing : items) {
				if (LootIsWeaponShelf(thing.stack.item)) {
					weapons.push_back(thing);
					continue;
				}
				if (LootIsEquipment(thing.stack.item) ||
				    thing.stack.item == kLootItemScraps)
					goods.push_back(thing);
			}

			const float caseGap = 6.0F;
			const float zoneGap = 20.0F;
			const float stride = 42.0F + caseGap;
			const float innerTop = panel.min.y + 30.0F;
			// Keep the bottom strip for "Scrap all container content".
			const float innerH = panel.max.y - 52.0F - innerTop;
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
				if (y > panel.max.y - 52.0F - 42.0F)
					break;
				const AABB2 rect(panel.min.x + 10.0F, y,
				                 panel.GetWidth() - 20.0F, 42.0F);
				rows.push_back(Row{rect, slot.stack.item, slot.index});
				DrawRow(font, r, rect, slot.stack.item, slot.stack.count,
				         pending == slot.index, slot.stack.silenced);
				y += 42.0F;
			}
			if (!goods.empty()) {
				if (!weapons.empty())
					y += zoneGap;
				for (std::size_t k = 0; k < goods.size(); ++k) {
					const float gy = y + (k / 2) * stride;
					if (gy > panel.max.y - 52.0F - 42.0F)
						break;
					const AABB2 rect(
					  panel.min.x + 10.0F +
					    (k % 2) * (caseW + caseGap),
					  gy, caseW, 42.0F);
					rows.push_back(Row{rect, goods[k].stack.item, goods[k].index});
					DrawRow(font, r, rect, goods[k].stack.item,
					         goods[k].stack.count,
					         pending == goods[k].index,
					         goods[k].stack.silenced);
				}
			}
		}

		void LootWindow::DrawSlots(IRenderer& r, const AABB2& panel,
		                         const std::vector<LootStack>& items,
		                         std::uint8_t tier, std::uint32_t scraps,
		                         std::vector<Row>& rows, float& offset,
		                         int& pending) {
			// The panel's slate, as with the shelves.
			SetColorNP(r, MakeVector4(0.13F, 0.13F, 0.13F, 0.9F));
			r.DrawImage(nullptr, panel);
			SetColorNP(r, MakeVector4(0.6F, 0.6F, 0.6F, 0.4F));
			r.DrawOutlinedRect(panel.min.x, panel.min.y,
			                   panel.max.x, panel.max.y);

			rows.clear();
			// A gun kept in the pockets stands on a whole line of
			// its own, the worn one first with no space between
			// them; the cases the backpack carries stand two per
			// line, half tiles; stacked goods share one case.
			std::vector<SlottedStack> guns;
			std::vector<SlottedStack> cases(LootItemSlots(tier));
			int next_case = 0;
			for (std::size_t i = 0; i < items.size(); ++i) {
				const LootStack& thing = items[i];
				// The spade never reaches the pockets: it is the
				// hands' own upgrade, worn the moment it is
				// looted, so only guns and case goods stand
				// here.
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

			// The gun zone comes first, the cases under it with a
			// wider gap; the guns pack tight, the cases two per line
			// with a gap between them.
			const float caseGap = 6.0F;
			const float zoneGap = 20.0F;
			const float stride = 42.0F + caseGap;
			const float innerTop = panel.min.y + 30.0F;
			// The bottom strip carries the scrap purse, left aligned.
			const float innerH = panel.max.y - 38.0F - innerTop;
			const float caseW =
			  (panel.GetWidth() - 20.0F - caseGap) * 0.5F;
			const float casesH =
			  ((cases.size() + 1) / 2) * stride - caseGap;
			// The weapon slots are drawn up to the backpack tier,
			// the bare ones labelled as such: the window shows what
			// the body still has room to carry.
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
				if (y > panel.max.y - 38.0F - 42.0F)
					break;
				const AABB2 rect(panel.min.x + 10.0F, y,
				                 panel.GetWidth() - 20.0F, 42.0F);
				if (k >= guns.size()) {
					// The bare weapon slot, drawn and dim like the
					// empty cases, labelled as such.
					SetColorNP(r,
					             MakeVector4(0.18F, 0.18F, 0.18F, 0.5F));
					FillRounded(r, rect, kTileRadius);
					SetColorNP(r,
					             MakeVector4(0.45F, 0.45F, 0.45F, 0.35F));
					for (const AABB2& part :
					     FrameStrips(rect, kTileRadius, kTileBorder))
						r.DrawImage(nullptr, part);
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
				         pending == guns[k].index, gun.silenced);
				y += 42.0F;
			}
			if (!cases.empty()) {
				y += zoneGap;
				for (std::size_t k = 0; k < cases.size(); ++k) {
					const float cy = y + (k / 2) * stride;
					if (cy > panel.max.y - 38.0F - 42.0F)
						break;
					const AABB2 rect(
					  panel.min.x + 10.0F +
					    (k % 2) * (caseW + caseGap),
					  cy, caseW, 42.0F);
					if (cases[k].stack.item == 0) {
						// An empty case is drawn and dim, labelled as
						// such: the player reads what the backpack
						// still has room for.
						SetColorNP(r,
						             MakeVector4(0.18F, 0.18F, 0.18F, 0.5F));
						FillRounded(r, rect, kTileRadius);
						SetColorNP(r,
						             MakeVector4(0.45F, 0.45F, 0.45F, 0.35F));
						for (const AABB2& part :
						     FrameStrips(rect, kTileRadius,
						                 kTileBorder))
							r.DrawImage(nullptr, part);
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
					         pending == cases[k].index,
					         cases[k].stack.silenced);
				}
			}
			// Repaint the strip so a scrolled row cannot cover the purse.
			SetColorNP(r, MakeVector4(0.13F, 0.13F, 0.13F, 0.98F));
			r.DrawImage(nullptr,
			            AABB2(panel.min.x + 1.0F, panel.max.y - 30.0F,
			                  panel.GetWidth() - 2.0F, 29.0F));
			if (font != nullptr) {
				const std::string text =
				  "Scraps : " + std::to_string(scraps);
				font->DrawShadow(text,
				                 MakeVector2(panel.min.x + 10.0F,
				                             panel.max.y - 23.0F),
				                 0.9F, MakeVector4(1, 1, 1, 1),
				                 MakeVector4(0, 0, 0, 0.4F));
			}
		}

		void LootWindow::DrawCraftList(IRenderer& r, const AABB2& panel,
		                               const LootState& loot) {
			SetColorNP(r, MakeVector4(0.13F, 0.13F, 0.13F, 0.9F));
			r.DrawImage(nullptr, panel);
			SetColorNP(r, MakeVector4(0.6F, 0.6F, 0.6F, 0.4F));
			r.DrawOutlinedRect(panel.min.x, panel.min.y,
			                   panel.max.x, panel.max.y);
			craftRows.clear();

			std::vector<CraftRow> rows;
			auto addUpgrade = [&rows](int sourceIndex, const LootStack& source,
			                          std::uint8_t target) {
				CraftRow entry{};
				entry.item = target;
				entry.sourceIndex = sourceIndex;
				entry.sourceItem = source.item;
				entry.sourceCount = source.count;
				entry.sourceSilenced = source.silenced;
				entry.sourceCharm = source.charm;
				rows.push_back(entry);
			};
			// Plain crafting is restricted to consumable goods. Guns and tiered
			// equipment never appear as source-less crafts.
			for (int item = 1; item < kLootItemScraps; ++item) {
				const std::uint8_t id = static_cast<std::uint8_t>(item);
				if (loot.scrapItems[item].craft == 0 ||
				    !LootIsEquipment(id) || LootIsArmor(id))
					continue;
				CraftRow entry{};
				entry.item = id;
				rows.push_back(entry);
			}
			auto addEquipmentUpgrade = [&](int sourceIndex,
			                               const LootStack& held) {
				const std::uint8_t target = LootNextEquipmentItem(held.item);
				if (target == 0 || loot.scrapItems[target].craft == 0)
					return;
				addUpgrade(sourceIndex, held, target);
			};
			// The carried backpack always has a current tier. Vest and helmet
			// produce no row while absent, and none of the three appears at tier 5.
			if (loot.tier >= 1 && loot.tier <= kLootItemTierMax) {
				LootStack bag;
				bag.item = static_cast<std::uint8_t>(
				  kLootItemBackpackBase + loot.tier - 1);
				addEquipmentUpgrade(kSourceBackpack, bag);
			}
			addEquipmentUpgrade(kSourceVest, loot.vest);
			addEquipmentUpgrade(kSourceHelmet, loot.helmet);
			// Every carried gun offers only its next active tier. The source
			// snapshot travels with the click so a changed pocket cannot buy
			// the wrong gun.
			for (std::size_t k = 0; k < loot.pockets.size(); ++k) {
				const LootStack& held = loot.pockets[k];
				if (!LootIsGun(held.item))
					continue;
				const std::uint8_t target = LootNextGunItem(held.item);
				if (target == 0 || loot.scrapItems[target].craft == 0)
					continue;
				addUpgrade(static_cast<int>(k), held, target);
			}
			constexpr float rowH = 48.0F;
			constexpr float gap = 6.0F;
			constexpr float stride = rowH + gap;
			const float innerTop = panel.min.y + 30.0F;
			const float innerBottom = panel.max.y - 8.0F;
			const float innerH = innerBottom - innerTop;
			const float totalH =
			  rows.empty() ? 0.0F : rows.size() * stride - gap;
			craftOffset = std::min(
			  std::max(0.0F, craftOffset),
			  std::max(0.0F, totalH - innerH));
			auto* font = GetFont();
			float y = innerTop - craftOffset;
			for (CraftRow row : rows) {
				if (y + rowH < innerTop) {
					y += stride;
					continue;
				}
				if (y > innerBottom - rowH)
					break;
				row.rect = AABB2(panel.min.x + 10.0F, y,
				                 panel.GetWidth() - 20.0F, rowH);
				const AABB2& rect = row.rect;
				const bool upgrade = row.sourceItem != 0;
				bool room = false;
				const bool enabled = upgrade ? CanUpgrade(row, room)
				                             : CanCraft(row.item, room);
				craftRows.push_back(row);
				SetColorNP(r, enabled ? LootTierColor(LootItemTier(row.item))
				                      : MakeVector4(0.18F, 0.18F, 0.18F, 0.75F));
				FillRounded(r, rect, kTileRadius);
				SetColorNP(r, MakeVector4(0.7F, 0.7F, 0.7F,
				                          enabled ? 0.45F : 0.2F));
				for (const AABB2& part :
				     FrameStrips(rect, kTileRadius, kTileBorder))
					r.DrawImage(nullptr, part);
				Handle<IImage> img = ItemImage(r, row.item);
				if (img) {
					SetColorNP(r, MakeVector4(1, 1, 1,
					                          enabled ? 1.0F : 0.3F));
					r.DrawImage(img, AABB2(rect.min.x + 5.0F,
					                       rect.min.y + 6.0F, 36.0F, 36.0F));
				}
				const Vector4 color = enabled
				  ? MakeVector4(1, 1, 1, 1)
				  : MakeVector4(0.55F, 0.55F, 0.55F, 0.8F);
				constexpr float scrapIconSize = 24.0F;
				const float scrapIconX = rect.max.x - 5.0F - scrapIconSize;
				const float centreY = rect.min.y + rowH * 0.5F;
				Handle<IImage> scrapIcon = ItemImage(r, kLootItemScraps);
				if (scrapIcon) {
					SetColorNP(r, MakeVector4(1, 1, 1,
					                          enabled ? 1.0F : 0.3F));
					r.DrawImage(scrapIcon,
					            AABB2(scrapIconX, centreY - scrapIconSize * 0.5F,
					                  scrapIconSize, scrapIconSize));
				}
				if (font != nullptr) {
					const std::string name = CraftName(row);
					font->DrawShadow(name,
					                 MakeVector2(rect.min.x + 48.0F,
					                             rect.min.y + 4.0F),
					                 0.85F, color,
					                 MakeVector4(0, 0, 0, 0.4F));
					const std::string cost =
					  std::to_string(loot.scrapItems[row.item].craft);
					constexpr float costScale = 0.8F;
					const Vector2 costSize = font->Measure(cost) * costScale;
					font->DrawShadow(
					  cost,
					  MakeVector2(scrapIconX - 6.0F - costSize.x,
					              centreY - costSize.y * 0.5F),
					  costScale, color, MakeVector4(0, 0, 0, 0.4F));
				}
				y += stride;
			}
			if (rows.empty() && font != nullptr) {
				const std::string text = "No craftable items";
				const Vector2 size = font->Measure(text) * 0.9F;
				font->DrawShadow(text,
				                 MakeVector2(panel.min.x +
				                               (panel.GetWidth() - size.x) * 0.5F,
				                             innerTop + 12.0F),
				                 0.9F, MakeVector4(0.6F, 0.6F, 0.6F, 1),
				                 MakeVector4(0, 0, 0, 0.4F));
			}
		}

		void LootWindow::DrawArmorPanel(IRenderer& r,
		                                const LootState& loot) {
			// The panel's layout: the two armor slots, a weapon
			// slot's own size, the helmet above the vest six
			// pixels apart, and the body itself standing under
			// the armor it wears.
			auto* font = GetFont();
			const float innerX = armorPanel.min.x + 10.0F;
			const float innerW = armorPanel.GetWidth() - 20.0F;
			helmetSlot = AABB2(innerX, armorPanel.min.y + 30.0F,
			                   innerW, 42.0F);
			vestSlot = AABB2(innerX, helmetSlot.max.y + 6.0F,
			                 innerW, 42.0F);
			const float top = vestSlot.max.y + 12.0F;
			previewRect = AABB2(innerX, top, innerW,
			                     armorPanel.max.y - 8.0F - top);
			// The panel's slate, as with the shelves: the body's
			// cut-out is left out of it when the live scene stands
			// behind the page, so the body shows through it.
			const bool sceneBody = SceneBodyPreview();
			SetColorNP(r, MakeVector4(0.13F, 0.13F, 0.13F, 0.9F));
			AABB2 hole = previewRect;
			if (sceneBody) {
				hole.min.x = std::max(hole.min.x, armorPanel.min.x);
				hole.min.y = std::max(hole.min.y, armorPanel.min.y);
				hole.max.x = std::min(hole.max.x, armorPanel.max.x);
				hole.max.y = std::min(hole.max.y, armorPanel.max.y);
			}
			if (!sceneBody || hole.max.x <= hole.min.x ||
			    hole.max.y <= hole.min.y) {
				r.DrawImage(nullptr, armorPanel);
			} else {
				if (hole.min.x > armorPanel.min.x)
					r.DrawImage(nullptr, AABB2(
					MakeVector2(armorPanel.min.x,
					           armorPanel.min.y),
					MakeVector2(hole.min.x,
					           armorPanel.max.y)));
				if (hole.max.x < armorPanel.max.x)
					r.DrawImage(nullptr, AABB2(
					MakeVector2(hole.max.x,
					           armorPanel.min.y),
					MakeVector2(armorPanel.max.x,
					           armorPanel.max.y)));
				if (hole.min.y > armorPanel.min.y)
					r.DrawImage(nullptr, AABB2(
					MakeVector2(hole.min.x,
					           armorPanel.min.y),
					MakeVector2(hole.max.x, hole.min.y)));
				if (hole.max.y < armorPanel.max.y)
					r.DrawImage(nullptr, AABB2(
					MakeVector2(hole.min.x, hole.max.y),
					MakeVector2(hole.max.x,
					           armorPanel.max.y)));
			}
			SetColorNP(r, MakeVector4(0.6F, 0.6F, 0.6F, 0.4F));
			r.DrawOutlinedRect(armorPanel.min.x, armorPanel.min.y,
			                   armorPanel.max.x, armorPanel.max.y);
			DrawArmorSlot(r, font, helmetSlot, loot.helmet,
			              "No helmet");
			DrawArmorSlot(r, font, vestSlot, loot.vest,
			              "No combat vest");
			// The body's preview: dark behind it only when the
			// raster draws it; the live scene shows through the
			// cut-out as it stands.
			if (!sceneBody) {
				SetColorNP(r, MakeVector4(0.08F, 0.08F, 0.08F, 0.9F));
				r.DrawImage(nullptr, previewRect);
			}
			SetColorNP(r, MakeVector4(0.6F, 0.6F, 0.6F, 0.4F));
			r.DrawOutlinedRect(previewRect.min.x, previewRect.min.y,
			                   previewRect.max.x,
			                   previewRect.max.y);
			DrawBodyPreview(r);
		}

		void LootWindow::DrawArmorSlot(IRenderer& r,
		                               client::IFont* font,
		                               const AABB2& rect,
		                               const LootStack& armor,
		                               const char* bare) {
			if (armor.item == 0) {
				// A bare slot, drawn and dim like the empty weapon
				// slots, labelled with what the body goes without.
				SetColorNP(r,
				           MakeVector4(0.18F, 0.18F, 0.18F, 0.5F));
				FillRounded(r, rect, kTileRadius);
				SetColorNP(r,
				           MakeVector4(0.45F, 0.45F, 0.45F, 0.35F));
				for (const AABB2& part :
				     FrameStrips(rect, kTileRadius, kTileBorder))
					r.DrawImage(nullptr, part);
				if (font != nullptr) {
					const Vector2 size =
					  font->Measure(bare) * 0.8F;
					font->DrawShadow(
					  bare,
					  MakeVector2(
					    rect.min.x +
					      (rect.GetWidth() - size.x) * 0.5F,
					    rect.min.y + (42.0F - size.y) * 0.5F),
					  0.8F,
					  MakeVector4(0.55F, 0.55F, 0.55F, 0.8F),
					  MakeVector4(0, 0, 0, 0.4F));
				}
				return;
			}
			// A worn copy draws as any row does, its durability for
			// the count: the tile says what it is and what it still
			// stands.
			DrawRow(font, r, rect, armor.item, armor.count, false);
		}

bool LootWindow::SceneBodyPreview() {
			// The live scene stands in for the raster picture
			// when the player it would stand for is alive at
			// the camera and no headset claims the view.
			Client* c = ui->client;
			if (c == nullptr || c->GetWorld() == nullptr)
				return false;
			if (IsVRFrameActive())
				return false;
			auto holder = c->GetWorld()->GetLocalPlayer();
			if (!holder)
				return false;
			return (*holder).IsAlive();
		}

		void LootWindow::DrawBodyPreview(IRenderer& r) {
			Client* c = ui->client;
			if (c == nullptr || c->GetWorld() == nullptr)
				return;
			auto holder = c->GetWorld()->GetLocalPlayer();
			if (!holder)
				return;
			Player& p = *holder;
			const int id = p.GetId();
			const int team = p.GetTeamId();
			// The clock, read here so the arms' own idle sway
			// can breathe on the build's condition itself:
			// the pose re-poses a step at a time, and the
			// step is coarse enough to keep the builds rare.
			const float now = GetManager().time;
			const float armIdle =
			  std::sin(now * 0.9F) * 0.05F +
			  std::sin(now * 0.23F) * 0.03F;
			const int armStep = int(armIdle * 64.0F);
			// The live scene stands in for the raster: the
			// camera frames the body behind the panel, opening
			// near head on and circling it slowly while no drag
			// holds the turn, so only the write happens here
			// and the build sleeps.
			if (SceneBodyPreview()) {
				if (!previewTurn) {
					const float dt =
					  std::max(0.0F, now - previewClock);
					previewYaw += kLootSceneSpin * dt;
				}
				previewClock = now;
				ui->RefreshLootBodyScene(previewRect, previewYaw);
				return;
			}
			if (bodyPreview == nullptr || id != bodyPlayerId ||
			    team != bodyTeamId || armStep != bodyArmStep) {
				// The body's scene, rebuilt when the local player it
				// stands for changes: the parts of the standing pose,
				// the same matrices the third-person view lays them
				// with, the outfit's colour on each.
				bodyPlayerId = id;
				bodyTeamId = team;
				bodyArmStep = armStep;
				bodyPreview.reset();
				bodyImage = {};
				bodyFrame = -1;
				bodyWidth = 0;
				bodyHeight = 0;
				try {
					const PlayerOutfits& outfits =
					  c->GetPlayerOutfits();
					const std::string setName =
					  outfits.GetModelName(id, team);
					std::string modelPath = "Models/Player/";
					if (p.IsZombie()) {
						modelPath += "Zombie/";
					} else if (!cg_classicPlayerModels) {
						modelPath += p.GetWeapon().GetName();
						modelPath += "/";
					}
					// The outfit's colour, the third-person view's own
					// word: the colour the outfit's word dresses the
					// player in, the player's own otherwise.
					IntVector3 colour = p.GetColor();
					const int worn =
					  outfits.GetColourTeam(id, team);
					if (worn != team && (worn == 0 || worn == 1))
						colour =
						  c->GetWorld()->GetTeamColor(worn);
					const Vector3 tint = ConvertColorRGB(colour);
					// The standing pose, the third-person view's own
					// numbers: the legs apart, the torso a unit up,
					// the head on it, every body part drawn at a
					// tenth of its file's voxels and mirrored to
					// the game's own axes. The arms hang at the
					// body's sides instead: the hand models the
					// first-person body draws with, at their own
					// half scale and axes, the upper half from the
					// shoulder and the forearm under it.
					const Matrix4 scaler =
					  Matrix4::Scale(0.1F) *
					  Matrix4::Scale(-1.0F, -1.0F, 1.0F);
					const Matrix4 legLeft =
					  Matrix4::Translate(-0.25F, 0.0F, -0.1F) *
					  scaler;
					const Matrix4 legRight =
					  Matrix4::Translate(0.25F, 0.0F, -0.1F) *
					  scaler;
					const Matrix4 torso =
					  Matrix4::Translate(0.0F, 0.0F, -1.0F) * scaler;
					// The arms root at the shoulders, flush with the
					// torso's own sides, and angle out as they
					// fall: eight degrees from the shoulder,
					// twelve from the elbow, so the hands ride
					// clear of the body's lines while the join
					// stays attached. The idle sway breathes on
					// both angles at once.
					const Matrix4 armScale = Matrix4::Scale(0.05F);
					const float armOut = 0.14F + armIdle;
					const float armReach = 0.21F + armIdle;
					const Vector3 shoulderLeft =
					  Vector3(-0.55F, -0.05F, -0.9F);
					const Vector3 shoulderRight =
					  Vector3(0.4F, -0.05F, -0.9F);
					const Vector3 armForward =
					  Vector3(0.0F, 1.0F, 0.0F);
					const Vector3 elbowLeft = Vector3(
					  shoulderLeft.x - 0.6F * std::sin(armOut),
					  shoulderLeft.y,
					  shoulderLeft.z + 0.6F * std::cos(armOut));
					const Vector3 elbowRight = Vector3(
					  shoulderRight.x + 0.6F * std::sin(armOut),
					  shoulderRight.y,
					  shoulderRight.z + 0.6F * std::cos(armOut));
					const Matrix4 armUpperLeft =
					  Matrix4::Translate(shoulderLeft) *
					  Matrix4::Rotate(armForward, -armOut) *
					  armScale;
					const Matrix4 armLowerLeft =
					  Matrix4::Translate(elbowLeft) *
					  Matrix4::Rotate(armForward, -armReach) *
					  armScale;
					const Matrix4 armUpperRight =
					  Matrix4::Translate(shoulderRight) *
					  Matrix4::Rotate(armForward, armOut) *
					  armScale;
					const Matrix4 armLowerRight =
					  Matrix4::Translate(elbowRight) *
					  Matrix4::Rotate(armForward, armReach) *
					  armScale;
					struct PartSpec {
						const char* part;
						const Matrix4& matrix;
					};
					const PartSpec parts[] = {
						{"Leg", legLeft},
						{"LegRight", legRight},
						{"Torso", torso},
						{"UpperArm", armUpperLeft},
						{"Arm", armLowerLeft},
						{"UpperArmRight", armUpperRight},
						{"ArmRight", armLowerRight},
						{"Head", torso},
					};
					gui::SkinPreviewScene scene;
					for (const PartSpec& spec : parts) {
						const std::string usual =
						  modelPath + spec.part + ".kv6";
						const std::string path =
						  outfits.ResolvePart(setName, spec.part,
						                      usual);
						auto stream = FileManager::OpenForReading(
						  path.c_str());
						if (!stream)
							continue;
						auto model = VoxelModel::LoadKV6(*stream);
						stream.reset();
						if (!model)
							continue;
						gui::SkinPreviewPart piece;
						piece.model = model;
						piece.matrix = spec.matrix;
						piece.customColor = tint;
						scene.parts.push_back(piece);
					}
					bodyPreview = std::make_unique<
					  gui::ui::VoxelModelPreview>(scene);
					if (bodyPreview->IsEmpty())
						bodyPreview.reset();
				} catch (const std::exception& e) {
					// A picture that cannot be drawn must not block
					// the page; logged once, for this runs every
					// frame.
					static bool complained = false;
					if (!complained) {
						complained = true;
						SPLog("Ztalkah: the body's picture could not be "
						      "built: %s",
						      e.what());
					}
					bodyPreview.reset();
				}
			}
			if (bodyPreview == nullptr ||
			    previewRect.GetWidth() <= 0.0F ||
			    previewRect.GetHeight() <= 0.0F)
				return;
			// The yaw the drag leaves, eased back to the resting pose
			// once the button is up: the body stands at its
			// three-quarter view again on its own.
			if (!previewTurn) {
				const float dt = std::max(0.0F, now - previewClock);
				previewYaw += (kLootPreviewYaw - previewYaw) *
				                std::min(1.0F, dt * 10.0F);
			}
			previewClock = now;
			// The idle breath: a slow, small sway on the
			// yaw, two sines so it never loops on itself -
			// the body reads as standing alive, not frozen.
			// It rides the turn's own raster: a new frame
			// only when the sway moves it.
			const float idle =
			  std::sin(now * 0.7F) * 0.045F +
			  std::sin(now * 0.19F) * 0.03F;
			// The raster, redrawn only when the turn or the size
			// moves: the store page's own way.
			const float density =
			  std::min({std::max(1.0F, r.ScreenPixelRatio()), 2.0F,
			            512.0F / previewRect.GetWidth(),
			            512.0F / previewRect.GetHeight()});
			const int w = std::max(
			  1, int(previewRect.GetWidth() * density));
			const int h = std::max(
			  1, int(previewRect.GetHeight() * density));
			const int frame = int((previewYaw + idle) * 64.0F);
			try {
				const bool resized =
				  w != bodyWidth || h != bodyHeight;
				if (resized || frame != bodyFrame) {
					auto pixels =
					  bodyPreview->Rasterize(w, h, previewYaw + idle);
					auto bitmap =
					  Handle<Bitmap>::New(pixels.data(), w, h);
					if (!bodyImage || resized)
						bodyImage = r.CreateImage(*bitmap);
					else
						bodyImage->Update(*bitmap, 0, 0);
					bodyFrame = frame;
					bodyWidth = w;
					bodyHeight = h;
				}
				if (bodyImage) {
					SetColorNP(r, MakeVector4(1, 1, 1, 1));
					r.DrawImage(bodyImage, previewRect);
				}
			} catch (const std::exception& e) {
				static bool complained = false;
				if (!complained) {
					complained = true;
					SPLog("Ztalkah: the body's picture could not be "
					      "drawn: %s", e.what());
				}
				bodyImage = {};
				bodyFrame = -1;
			}
		}

		void LootWindow::DrawTooltip(IRenderer& r, client::IFont* font,
		                             const AABB2& tile,
		                             std::uint8_t item, int count,
		                             bool worn) {
			if (font == nullptr || item == 0)
				return;
			// The lines: a description of what the thing is, and
			// for a gun the three stat lines - the tier with the
			// ammo it feeds on, the damage with the zoom, the
			// magazine with the pouch behind it.
			std::vector<std::string> left, right;
			left.push_back(LootItemDescribe(item));
			right.emplace_back();
			const Client* c = ui->client;
			if (LootIsGun(item)) {
				const std::uint8_t tier = LootItemTier(item);
				const training::tiers::GunSpec* spec;
				float zoom;
				if (LootIsArmory(item)) {
					const int index = LootArmoryIndex(item);
					spec = &training::armory::Spec(index, tier);
					zoom = training::armory::Zoom(index);
				} else {
					const std::uint8_t kind = LootGunKind(item);
					spec = &training::tiers::kGuns[kind]
					          [training::tiers::loot_rung(tier)];
					zoom = kind == 0
					         ? 2.4F
					         : (kind == 1 ? 1.8F : 1.4F);
				}
				left.push_back("Tier " + std::to_string(tier));
				right.push_back(LootItemName(LootGunAmmo(item)));
				left.push_back("Dmg : " +
				               std::to_string(spec->damage[1]));
				right.push_back("zoom " + ZoomText(zoom));
				// The magazine: the worn gun's own counts while it
				// is worn - the weapon object's - and the copy's
				// rounds while it stands anywhere else; the total
				// is the pouch behind the hands, whatever gun is
				// held.
				int mag = count;
				int clip = spec->clip;
				int total = spec->stock;
				if (c != nullptr && c->GetWorld() != nullptr) {
					auto p = c->GetWorld()->GetLocalPlayer();
					if (p) {
						Weapon& w = p->GetWeapon();
						if (worn) {
							mag = w.GetAmmo();
							clip = w.GetClipSize();
						}
						total = w.GetStock();
					}
				}
				left.push_back("Mag : " +
				               std::to_string(std::max(0, mag)) +
				               "/" + std::to_string(clip));
				right.push_back("Total : " +
				                std::to_string(std::max(0, total)));
			}
			// The box: wide enough for its widest line, floating
			// beside the tile and inside the screen when it does
			// not fit.
			const float scale = 0.8F;
			const float lineH = 20.0F;
			float textWidth = 0.0F;
			for (std::size_t i = 0; i < left.size(); ++i) {
				float w = font->Measure(left[i]).x * scale;
				if (!right[i].empty())
					w += 24.0F +
					     font->Measure(right[i]).x * scale;
				textWidth = std::max(textWidth, w);
			}
			const float boxW = std::max(textWidth, 150.0F) + 20.0F;
			const float boxH =
			  static_cast<float>(left.size()) * lineH + 12.0F;
			const float sw = GetManager().screenWidth;
			const float sh = GetManager().screenHeight;
			float x = tile.max.x + 10.0F;
			if (x + boxW > sw)
				x = tile.min.x - 10.0F - boxW;
			float y = tile.min.y;
			if (y + boxH > sh)
				y = sh - boxH;
			if (y < 0.0F)
				y = 0.0F;
			const AABB2 box(x, y, boxW, boxH);
			SetColorNP(r, MakeVector4(0.13F, 0.13F, 0.13F, 0.95F));
			FillRounded(r, box, kTileRadius);
			SetColorNP(r, MakeVector4(0.7F, 0.7F, 0.7F, 0.55F));
			for (const AABB2& part :
			     FrameStrips(box, kTileRadius, kTileBorder))
				r.DrawImage(nullptr, part);
			for (std::size_t i = 0; i < left.size(); ++i) {
				const float lineY = y + 6.0F +
				                    static_cast<float>(i) * lineH;
				font->DrawShadow(
				  left[i], MakeVector2(x + 10.0F, lineY), scale,
				  MakeVector4(1, 1, 1, 1),
				  MakeVector4(0, 0, 0, 0.4F));
				if (right[i].empty())
					continue;
				const float rw = font->Measure(right[i]).x * scale;
				font->DrawShadow(
				  right[i],
				  MakeVector2(x + boxW - 10.0F - rw, lineY),
				  scale, MakeVector4(1, 1, 1, 1),
				  MakeVector4(0, 0, 0, 0.4F));
			}
		}

		void LootWindow::Render() {
			auto& r = GetManager().GetRenderer();
			// The live scene stands behind the page when it can:
			// the backdrop stays lighter for it, and the body's
			// cut-out shows the scene through.
			const bool sceneBody = SceneBodyPreview();
			const float sw = GetManager().screenWidth,
			          sh = GetManager().screenHeight;
			SetColorNP(r, MakeVector4(0, 0, 0,
			                           sceneBody ? 0.3F : 0.55F));
			r.DrawImage(nullptr, AABB2(0, 0, sw, sh));
			const float w = sw * 0.9F;
			const float h = sh * 0.9F;
			const AABB2 contents((sw - w) * 0.5F, (sh - h) * 0.5F, w, h);
			// Dark grey, not black: the page stands out over the
			// backdrop, and the panels a shade under it.
			// The page's own ground, dark grey so the panels stand
			// out on it: the body's cut-out is left out of it when
			// the live scene stands behind the page, so the body
			// shows through where the page laid its panel out
			// last. The first frame lays the panel out below,
			// so it fills whole that once.
			SetColorNP(r, MakeVector4(0.22F, 0.22F, 0.22F, 0.92F));
			AABB2 bodyHole = previewRect;
			if (sceneBody) {
				bodyHole.min.x =
				  std::max(bodyHole.min.x, contents.min.x);
				bodyHole.min.y =
				  std::max(bodyHole.min.y, contents.min.y);
				bodyHole.max.x =
				  std::min(bodyHole.max.x, contents.max.x);
				bodyHole.max.y =
				  std::min(bodyHole.max.y, contents.max.y);
			}
			if (!sceneBody || bodyHole.max.x <= bodyHole.min.x ||
			    bodyHole.max.y <= bodyHole.min.y) {
				r.DrawImage(nullptr, contents);
			} else {
				if (bodyHole.min.x > contents.min.x)
					r.DrawImage(nullptr, AABB2(
					MakeVector2(contents.min.x, contents.min.y),
					MakeVector2(bodyHole.min.x, contents.max.y)));
				if (bodyHole.max.x < contents.max.x)
					r.DrawImage(nullptr, AABB2(
					MakeVector2(bodyHole.max.x, contents.min.y),
					MakeVector2(contents.max.x, contents.max.y)));
				if (bodyHole.min.y > contents.min.y)
					r.DrawImage(nullptr, AABB2(
					MakeVector2(bodyHole.min.x, contents.min.y),
					MakeVector2(bodyHole.max.x, bodyHole.min.y)));
				if (bodyHole.max.y < contents.max.y)
					r.DrawImage(nullptr, AABB2(
					MakeVector2(bodyHole.min.x, bodyHole.max.y),
					MakeVector2(bodyHole.max.x, contents.max.y)));
			}
			SetColorNP(r, MakeVector4(0.85F, 0.85F, 0.85F, 0.5F));
			r.DrawOutlinedRect(contents.min.x, contents.min.y,
			                   contents.max.x, contents.max.y);

			// Three panels of one size: the box, the backpack and
			// the loadout, as the constructor lays the headers.
			const float gap = 24.0F;
			const float panelW = (w - 40.0F - gap * 2.0F) / 3.0F;
			const float panelY = contents.min.y + 64.0F;
			const float panelH = contents.max.y - 52.0F - panelY;
			boxPanel = AABB2(contents.min.x + 20.0F, panelY, panelW, panelH);
			packPanel = AABB2(contents.min.x + 20.0F + panelW + gap,
			                  panelY, panelW, panelH);
			armorPanel = AABB2(
			  contents.min.x + 20.0F + (panelW + gap) * 2.0F,
			  panelY, panelW, panelH);

			// Both panels read the loot state afresh every frame: the
			// wire's answer repaints the window unprompted.
			std::vector<SlottedStack> boxItems;
			std::vector<LootStack> packItems;
			std::string status = "Backpack";
			std::string boxHead = "Crafting";
			std::uint8_t tier = 1;
			int openBox = -1;
			const Client* c = ui->client;
			if (c != nullptr) {
				const LootState& loot = c->GetLootState();
				tier = loot.tier;
				openBox = c->GetLootContainerIndex();
				if (openBox >= 0) {
					std::string name = c->GetLootContainerName();
					if (name.empty())
						name = "container";
					status = "Container: " + name;
					boxHead = "Container";
					if (loot.contentsReceived &&
					    openBox < static_cast<int>(loot.held.size())) {
						const std::vector<LootStack>& held = loot.held[openBox];
						// The box's shelves: the weapons first, the
						// equipment under them, the wire order kept - and
						// every row carries its shelf slot, the number a
						// double click sends: two of a kind stand apart.
						for (std::size_t i = 0; i < held.size(); ++i)
							if (LootIsWeaponShelf(held[i].item))
								boxItems.push_back(SlottedStack{
								    static_cast<int>(i), held[i]});
						for (std::size_t i = 0; i < held.size(); ++i)
							if (LootIsEquipment(held[i].item) ||
							    held[i].item == kLootItemScraps)
								boxItems.push_back(SlottedStack{
								    static_cast<int>(i), held[i]});
					}
				}
				// The pockets stand whole on their panel: the guns -
				// the worn one first, the wire order - one per line,
				// the cases under them, and the rows carry the slots
				// the items sit in, the numbers the double clicks
				// send.
				packItems = loot.pockets;
			}
			status_label->text = status;
			box_header->text = boxHead;
			pack_header->text =
			  "Backpack (tier " + std::to_string(tier) + ")";

			const LootState bare;
			const LootState& loot = c != nullptr ? c->GetLootState() : bare;
			boxRows.clear();
			craftRows.clear();
			scrapAllRect = AABB2(0.0F, 0.0F, 0.0F, 0.0F);
			scrapAllEnabled = false;
			if (openBox >= 0) {
				DrawRows(r, boxPanel, boxItems, boxRows, boxOffset,
				         pendingBoxIndex);
				for (const SlottedStack& thing : boxItems)
					if (ScrapValue(thing.stack.item, thing.stack.count) > 0)
						scrapAllEnabled = true;
				scrapAllRect = AABB2(boxPanel.min.x + 10.0F,
				                     boxPanel.max.y - 38.0F,
				                     boxPanel.GetWidth() - 20.0F, 30.0F);
			} else {
				pendingBoxIndex = -1;
				DrawCraftList(r, boxPanel, loot);
			}
			DrawSlots(r, packPanel, packItems, tier, loot.scraps, packRows,
			           packOffset, pendingPackIndex);
			DrawArmorPanel(r, loot);
			take_button->caption = pendingBoxIndex >= 0 ? "Take" : "-";
			const bool unmount =
			  c != nullptr && openBox < 0 && IsUnmountSelection();
			std::uint32_t recycleGain = 0;
			if (pendingPackIndex >= 0 && openBox < 0 && !unmount &&
			    pendingPackIndex < static_cast<int>(loot.pockets.size())) {
				const LootStack& selected = loot.pockets[pendingPackIndex];
				recycleGain = ScrapValue(selected.item, selected.count);
			}
			send_button->enable =
			  unmount ? CanUnmountSilencer()
			          : (openBox >= 0 || pendingPackIndex < 0 ||
			             recycleGain > 0);
			send_button->caption =
			  pendingPackIndex >= 0
			    ? (unmount
			         ? "Unmount silencer"
			         : (openBox >= 0 ? "Send to container"
			                         : "Recycle into scraps"))
			    : "-";
			std::uint8_t useItem = 0;
			for (const Row& row : packRows)
				if (row.index == pendingPackIndex)
					useItem = row.item;
			use_button->enable = pendingPackIndex >= 0;
			use_button->caption =
			  LootIsGun(useItem) || useItem == kLootItemGrenade ||
			  useItem == kLootItemSmokeGrenade ||
			  useItem == kLootItemMine || useItem == kLootItemC4
			    ? "Equip"
			    : "Use";
			UIElement::Render();

			if (openBox >= 0) {
				const bool hovered =
				  scrapAllRect.Contains(GetManager().mouseCursorPosition);
				SetColorNP(r, scrapAllEnabled
				                    ? MakeVector4(hovered ? 0.42F : 0.32F,
				                                  hovered ? 0.42F : 0.32F,
				                                  hovered ? 0.42F : 0.32F, 0.95F)
				                    : MakeVector4(0.18F, 0.18F, 0.18F, 0.75F));
				FillRounded(r, scrapAllRect, kTileRadius);
				SetColorNP(r, MakeVector4(0.7F, 0.7F, 0.7F,
				                          scrapAllEnabled ? 0.55F : 0.2F));
				for (const AABB2& part :
				     FrameStrips(scrapAllRect, kTileRadius, kTileBorder))
					r.DrawImage(nullptr, part);
				auto* font = GetFont();
				if (font != nullptr) {
					const std::string text = "Scrap all container content";
					const float scale = 0.8F;
					const Vector2 size = font->Measure(text) * scale;
					font->DrawShadow(
					  text,
					  MakeVector2((scrapAllRect.min.x + scrapAllRect.max.x -
					                size.x) *
					                0.5F,
					              (scrapAllRect.min.y + scrapAllRect.max.y -
					                size.y) *
					                0.5F),
					  scale,
					  scrapAllEnabled ? MakeVector4(1, 1, 1, 1)
					                  : MakeVector4(0.55F, 0.55F, 0.55F, 0.8F),
					  MakeVector4(0, 0, 0, 0.4F));
				}
			} else if (healPhase == 0 && scrapPhase == 0 && craftPhase == 0 && !dragActive) {
				const Vector2 pos = GetManager().mouseCursorPosition;
				for (const CraftRow& row : craftRows) {
					if (!row.rect.Contains(pos))
						continue;
					bool room = false;
					const bool upgrade = row.sourceItem != 0;
					const bool enabled = upgrade ? CanUpgrade(row, room)
					                             : CanCraft(row.item, room);
					if (!enabled)
						DrawTextTooltip(r, GetFont(), row.rect,
						                upgrade
						                  ? (room ? "Not enough scraps"
						                           : "Item changed; please try again")
						                  : (room ? "Not enough scraps"
						                           : "No room in backpack"));
					break;
				}
			}
			// A disabled Unmount button explains itself while hovered.
			// This is drawn by the window rather than the button so the
			// message still appears when the disabled control ignores input.
			if (healPhase == 0 && scrapPhase == 0 && craftPhase == 0 && !dragActive && unmount &&
			    !send_button->enable) {
				const AABB2 buttonRect(contents.max.x - 312.0F,
				                        contents.max.y - 44.0F, 150.0F, 30.0F);
				if (buttonRect.Contains(GetManager().mouseCursorPosition)) {
					auto* font = GetFont();
					if (font != nullptr) {
						const std::string text =
						  "no room in the backpack for the silencer";
						const float scale = 0.8F;
						const float boxW = font->Measure(text).x * scale + 20.0F;
						const float boxH = 32.0F;
						float x = buttonRect.min.x +
						          (buttonRect.GetWidth() - boxW) * 0.5F;
						x = std::max(0.0F, std::min(x, sw - boxW));
						float y = buttonRect.min.y - boxH - 10.0F;
						if (y < 0.0F)
							y = buttonRect.max.y + 10.0F;
						y = std::max(0.0F, std::min(y, sh - boxH));
						const AABB2 box(x, y, boxW, boxH);
						SetColorNP(r, MakeVector4(0.13F, 0.13F, 0.13F, 0.95F));
						FillRounded(r, box, kTileRadius);
						SetColorNP(r, MakeVector4(0.7F, 0.7F, 0.7F, 0.55F));
						for (const AABB2& part :
						     FrameStrips(box, kTileRadius, kTileBorder))
							r.DrawImage(nullptr, part);
						font->DrawShadow(
						  text, MakeVector2(x + 10.0F, y + 6.0F), scale,
						  MakeVector4(1, 1, 1, 1),
						  MakeVector4(0, 0, 0, 0.4F));
					}
				}
			}
			// The mend's ask stands over the whole page, grey
			// and idle under it.
			if (healPhase != 0)
				DrawHealPopup(r, GetFont());
			if (scrapPhase != 0)
				DrawScrapPopup(r, GetFont());
			if (craftPhase != 0)
				DrawCraftPopup(r, GetFont());
			if (healPhase == 0 && scrapPhase == 0 && craftPhase == 0 && dragActive &&
			    dragItem != 0) {
				// The thing in the hand rides the cursor above
				// everything, and the panel it would land in is lit.
				const Vector2 pos = GetManager().mouseCursorPosition;
				const AABB2 ghost(pos.x - 21.0F, pos.y - 21.0F,
				                  42.0F, 42.0F);
				SetColorNP(
				  r, LootTierColor(LootItemTier(dragItem)));
				FillRounded(r, ghost, kTileRadius);
				SetColorNP(r, MakeVector4(1, 1, 1, 0.7F));
				for (const AABB2& part :
				     FrameStrips(ghost, kTileRadius, kTileBorder))
					r.DrawImage(nullptr, part);
				Handle<IImage> img = ItemImage(r, dragItem);
				if (img) {
					SetColorNP(r, MakeVector4(1, 1, 1, 1));
					r.DrawImage(
					  img, AABB2(pos.x - 18.0F, pos.y - 18.0F,
					              36.0F, 36.0F));
				}
				const AABB2* lit = nullptr;
				if (c != nullptr) {
					if (dragPanel == 0 && packPanel.Contains(pos)) {
						lit = &packPanel;
					} else if (dragPanel == 0 &&
					           LootIsHelmet(dragItem) &&
					           helmetSlot.Contains(pos)) {
						// The slot the dragged armor would land in.
						lit = &helmetSlot;
					} else if (dragPanel == 0 &&
					           LootIsVest(dragItem) &&
					           vestSlot.Contains(pos)) {
						lit = &vestSlot;
					} else if (dragPanel == 1 &&
					           boxPanel.Contains(pos) &&
					           c->GetLootContainerIndex() >= 0) {
						lit = &boxPanel;
					} else if ((dragPanel == 2 || dragPanel == 3) &&
					           boxPanel.Contains(pos) &&
					           c->GetLootContainerIndex() >= 0) {
						lit = &boxPanel;
					}
				}
				if (lit != nullptr) {
					SetColorNP(r, MakeVector4(1, 1, 1, 0.35F));
					for (const AABB2& part :
					     FrameStrips(*lit, 12.0F, 3.0F))
						r.DrawImage(nullptr, part);
				}
			}
			// The tooltip: a cursor standing still on a tile for a
			// moment asks what the tile holds, and it floats beside
			// the tile over everything else the window drew. The
			// worn gun - the first gun in the pockets - is the
			// weapon object's own word; every other tile speaks by
			// its copy.
			if (healPhase == 0 && scrapPhase == 0 && craftPhase == 0 && !dragActive &&
			    hoverPanel >= 0 && GetManager().time - hoverSince >= 0.6F &&
			    c != nullptr) {
				const std::vector<Row>& rows =
				  hoverPanel == 0 ? boxRows : packRows;
				for (const Row& row : rows) {
					if (row.index != hoverIndex || row.item == 0)
						continue;
					const LootState& loot = c->GetLootState();
					int count = 1;
					if (hoverPanel == 0) {
						const int box = c->GetLootContainerIndex();
						if (loot.contentsReceived &&
						    box >= 0 &&
						    box <
						      static_cast<int>(
						        loot.held.size()) &&
						    hoverIndex <
						      static_cast<int>(
						        loot.held[box].size()))
							count =
							  loot.held[box]
							    [hoverIndex]
							    .count;
					} else if (hoverIndex <
					           static_cast<int>(
					             loot.pockets.size())) {
						count =
						  loot.pockets[hoverIndex].count;
					}
					bool worn = false;
					if (hoverPanel == 1) {
						for (std::size_t k = 0;
						     k < loot.pockets.size();
						     ++k) {
							if (LootIsGun(
							      loot.pockets[k]
							        .item)) {
								worn =
								  static_cast<int>(
								    k) ==
								  hoverIndex;
								break;
							}
						}
					}
					DrawTooltip(r, GetFont(), row.rect,
					            row.item, count, worn);
					break;
				}
			}
		}

	} // namespace client
} // namespace spades
