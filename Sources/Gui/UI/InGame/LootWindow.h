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
#include <memory>
#include <string>
#include <vector>

#include <Core/Math.h>
#include <Core/RefCountedObject.h>
#include <Client/LootState.h>
#include <Gui/UI/Framework/UIElement.h>
#include <Gui/UI/Widgets/Button.h>
#include <Gui/UI/Widgets/Label.h>

namespace spades {
	namespace gui {
		namespace ui {
			class VoxelModelPreview;
		}
	}

	namespace client {
		class ClientUI;
		class IFont;
		class IImage;
		class IRenderer;

		// One item and the slot it sits in: box rows carry the
		// shelf slot, pocket rows the pocket slot - the numbers a
		// double click sends, two of a kind apart.
		struct SlottedStack {
			int index = -1;
			LootStack stack;
		};

		// The raster preview's resting pose: the body seen from
		// its front left, a three-quarter view, the face turned
		// toward the panel's left edge.
		constexpr float kLootPreviewYaw = 0.8F;

		// The live scene's resting pose: the body met near head
		// on, a touch off the full front so the depth reads - the
		// scene's camera reads the yaw half a turn away from the
		// raster's own.
		constexpr float kLootSceneYaw = 3.14159265F - 0.35F;

		// The live scene's orbit while the window is open: radians
		// a second, a full turn in about twenty-five seconds.
		constexpr float kLootSceneSpin = 0.25F;

		/**
		 * The Ztalkah loot window: the pie menu's top tile opens it on
		 * the container the eye was on. The left panel shows what that
		 * box holds, the middle one what this player's pockets hold,
		 * and the right one the loadout: the armor the body wears on
		 * two slots, the body itself under them. The live scene's
		 * camera opens on the body near head on and circles it
		 * slowly while it shows; a drag takes the turn, and the
		 * release leaves the circle running from where it set it
		 * down.
		 * A picked item and Take ask the server with /loot, and so
		 * does a tile grabbed with the left button and carried to
		 * the other panel; the packets that come back (the mode's
		 * own sub packets) repaint the panels while the window is
		 * open. It holds no loot state
		 * of its own: the wire is the only writer, the window only
		 * shows what the wire last said. The wheel scrolls the box
		 * and the backpack panels separately, the one the cursor is
		 * over; an empty shelf is not drawn at all.
		 */
		class LootWindow : public gui::ui::UIElement {
			ClientUI* ui;
			gui::ui::UIElement* owner;

			Handle<gui::ui::Label> status_label;
			Handle<gui::ui::Label> box_header;
			Handle<gui::ui::Label> pack_header;
			Handle<gui::ui::Label> armor_header;
			Handle<gui::ui::Button> take_button;
			Handle<gui::ui::Button> send_button;
			Handle<gui::ui::Button> back_button;
			Handle<gui::ui::Button> use_button;

			// The items the mouse picked: the box's by its shelf
			// slot, the pockets' by their pocket slot - two of a
			// kind are two copies, and the commands the rows send
			// name the slot. -1 means none.
			int pendingBoxIndex = -1;
			int pendingPackIndex = -1;
			// The last click's row and moment: a second click on
			// it soon after is the double click, meaning take,
			// put back, use or wear. The row's position, not its
			// item, identifies the row: two of a kind are two rows.
			int lastClickIndex = -1;
			int lastClickPanel = -1;
			float lastClickTime = -10.0F;

			// The mend's own ask: phase one stands the two buttons over
			// a greyed page, phase three waits for the server's answer,
			// and phase two draws its serial-numbered timer. Only the
			// server spends the case when its own clock completes.
			int healPhase = 0;
			int healIndex = -1;
			std::uint8_t healItem = 0;
			float healSince = 0.0F;
			std::uint32_t healActionSerial = 0;
			AABB2 healRect, healUseRect, healCancelRect;

			// Recycling asks first, then follows a server timer whose duration
			// grows with the scraps obtained. One: confirmation; three: waiting
			// for the start answer; two: progress. Zero: no popup.
			int scrapPhase = 0;
			int scrapIndex = -1;
			int scrapContainer = -1; // nonnegative: whole-box recycle, kind 5
			std::uint8_t scrapItem = 0;
			int scrapCount = 0;
			std::uint32_t scrapGain = 0;
			float scrapSince = 0.0F;
			std::uint32_t scrapActionSerial = 0;
			AABB2 scrapRect, scrapUseRect, scrapCancelRect;

			// The drag: a tile grabbed with the left button. The armed
			// fields remember the tile the button went down on; the
			// press turns into a drag when the cursor moves clear of
			// that tile, and reads as the plain click it always was
			// when the button comes back up without travelling. The
			// drop lands the thing on the other panel with the same
			// command the buttons send.
			bool dragArmed = false;
			bool dragActive = false;
			int dragPanel = -1;
			int dragIndex = -1;
			std::uint8_t dragItem = 0;
			Vector2 dragOrigin = MakeVector2(0.0F, 0.0F);

			// The tooltip's tile: the row the cursor stands on and
			// since when it has stood still on it - the tooltip
			// waits for a pause, and a moved cursor restarts the
			// wait. -1 panel, none.
			int hoverPanel = -1;
			int hoverIndex = -1;
			float hoverSince = 0.0F;
			Vector2 hoverSpot = MakeVector2(0.0F, 0.0F);

			/** One row, rebuilt every frame: where it is and what
			 *  it holds. A click reads what the last frame wrote.
			 *  The index is the slot the row stands for: the shelf
			 *  slot on the box panel, the pocket slot on the
			 *  backpack's - the number a double click sends, two of
			 *  a kind apart. */
			struct Row {
				AABB2 rect;
				std::uint8_t item;
				int index;
			};
			// Negative source slots name carried equipment rather than a pocket.
			static constexpr int kSourceBackpack = -2;
			static constexpr int kSourceVest = -3;
			static constexpr int kSourceHelmet = -4;
			// A craft tile either creates a consumable (sourceItem 0), or
			// upgrades the exact gun/equipment copy named by its source fields.
			// The source snapshot lets the server reject a stale click.
			struct CraftRow {
				AABB2 rect;
				std::uint8_t item = 0;
				int sourceIndex = -1;
				std::uint8_t sourceItem = 0;
				std::uint32_t sourceCount = 0;
				bool sourceSilenced = false;
				std::uint8_t sourceCharm = 0;
			};
			std::vector<Row> boxRows, packRows;
			std::vector<CraftRow> craftRows;
			// Crafting asks first, then fills a bar. The selected row keeps
			// the exact source snapshot until the server command is sent.
			int craftPhase = 0;
			CraftRow craftSelection{};
			std::uint32_t craftCost = 0;
			float craftSince = 0.0F;
			std::uint32_t craftActionSerial = 0;
			AABB2 craftRect, craftUseRect, craftCancelRect;
			AABB2 boxPanel, packPanel;
			AABB2 scrapAllRect;
			float boxOffset = 0.0F, packOffset = 0.0F, craftOffset = 0.0F;
			bool scrapAllEnabled = false;

			// The third panel, right of the backpack and its own
			// size: the armor the body wears on two slots, the body
			// itself under them in a turning preview. The rects are
			// laid out every frame, as the panels are, so the
			// mouse reads what the last frame drew.
			AABB2 armorPanel;
			AABB2 helmetSlot, vestSlot;
			AABB2 previewRect = AABB2(0.0F, 0.0F, 0.0F, 0.0F);

			// The preview's turn: the yaw the drag leaves it at,
			// the press it follows and where it began. The live
			// scene opens at its own resting pose and orbits while
			// the button is up, a release leaving the orbit running
			// from where the drag set it down; the raster eases
			// back to its resting pose on release.
			float previewYaw = kLootSceneYaw;
			bool previewTurn = false;
			Vector2 previewOrigin = MakeVector2(0.0F, 0.0F);
			float previewClock = 0.0F;
			// The yaw the press found, the turn's own floor: the
			// drag rides on it, so the orbit's place is not lost
			// to the press.
			float previewYawAt = kLootSceneYaw;

			// The body's assembled scene and its drawn image, kept
			// while the same local player stands for them; the
			// frame and the size remember the raster, so only a
			// turn or a resize redraws it. The ids remember whose
			// body the scene was built from: -1 none yet.
			std::unique_ptr<gui::ui::VoxelModelPreview> bodyPreview;
			Handle<IImage> bodyImage;
			int bodyFrame = -1;
			int bodyWidth = 0, bodyHeight = 0;
			int bodyPlayerId = -1, bodyTeamId = -1;
			// The arm pose's last idle step: -1 none yet.
			int bodyArmStep = -1;

			// Every item's drawn image, built once and kept.
			Handle<IImage> itemImage[kLootItemIdMax + 1];
			bool itemImageTried[kLootItemIdMax + 1] = {};

			Handle<IImage> ItemImage(IRenderer&, std::uint8_t item);
			void DrawRows(IRenderer&, const AABB2& panel,
			              const std::vector<SlottedStack>& items,
			              std::vector<Row>& rows, float& offset,
			              int& pending);
			// Draws one row: the tier paints its background, the
			// picture and the name sit on it, a stack's count between
			// them; the gold tier gets a looping glint.
			void DrawRow(client::IFont* font, IRenderer& r,
			              const AABB2& rect, std::uint8_t item,
			              int count, bool picked,
			              bool silenced = false);
			// The backpack panel: its slots are always drawn, filled
			// or not - the guns first, one per line, then the cases
			// two per line, an empty one labelled as such.
			void DrawSlots(IRenderer&, const AABB2& panel,
			              const std::vector<LootStack>& items,
			              std::uint8_t tier, std::uint32_t scraps,
			              std::vector<Row>& rows, float& offset, int& pending);
			// With no container open, the left panel becomes the crafting
			// list. Its rows have their own scroll and name the item and cost.
			void DrawCraftList(IRenderer&, const AABB2& panel,
			                   const LootState& loot);
			// Mirror the server's capacity and purse checks for display only.
			bool CanCraft(std::uint8_t item, bool& room) const;
			bool CanUpgrade(const CraftRow& row, bool& room) const;
			std::string CraftName(const CraftRow& row) const;
			std::uint32_t ScrapValue(std::uint8_t item, int count) const;
			void DrawTextTooltip(IRenderer&, client::IFont*,
			                     const AABB2& tile, const std::string& text);
			// The third panel: the worn helmet and vest on two
			// slots, labelled when the body wears none, and the
			// body's own preview under them.
			void DrawArmorPanel(IRenderer&, const LootState& loot);
			// One armor slot: a worn copy draws as any row does,
			// its durability for the count; a bare one is drawn
			// and dim, labelled with what the body goes without.
			void DrawArmorSlot(IRenderer&, client::IFont*,
			                   const AABB2& rect,
			                   const LootStack& armor,
			                   const char* bare);
			// The body's preview: the scene is rebuilt when the
			// local player it stands for changes, the raster only
			// when the turn or the size moves.
			void DrawBodyPreview(IRenderer& r);

			// True when the live scene stands in for the raster
			// picture: a living local player and no headset. The
			// panel is then a cut-out, and the camera fills it
			// with the body itself.
			bool SceneBodyPreview();
			// The click a press that never travelled stands for:
			// a pick, and the second on the same row soon after is
			// the double click, meaning take, put back, use or
			// wear.
			void HandleClick(int panel, int index,
			                 std::uint8_t item);
			// The commands the buttons and double clicks send: take,
			// put back, recycle, use and wear - all but the take by
			// the slot the item sits in, two of a kind apart.
			void SayTake(int index);
			void SayPut(int box, int index);
			void SayUse(int index);
			void SayWear(int index);
			void SayMount(int index);
			void SayUnmount(int index);
			void SayRecycle(int index, std::uint8_t item, int count);
			void SayScrapAll(int box);
			void SayCraft(std::uint8_t item);
			void SayCancel();
			// Tracks one popup against the server's serial-numbered action.
			// Phase 3 waits for the start answer; phase 2 draws the timer.
			bool SyncServerAction(int kind, std::uint8_t item, int& phase,
			                      float& since, std::uint32_t& observed);
			void SayUpgrade(int index, std::uint8_t item, std::uint32_t count,
			                bool silenced, std::uint8_t charm,
			                std::uint8_t newItem);
			// Whether the picked pocket row is an armory gun with a
			// silencer, and whether its silencer can return to the
			// backpack. A silencer currently takes one whole case, so
			// the latter is a free-case check mirrored by the server.
			bool IsUnmountSelection() const;
			bool CanUnmountSilencer() const;
			// The command a drag from an armor slot sends: the worn
			// copy lands on the box's shelves.
			void SayUnwear(int box, bool helmet);
			// The act a double click and the Use button both stand
			// for, on a pocket row: a gun is worn, a bomb turns the
			// tool to its kind, a mend opens its ask and anything
			// else is spent with the use word.
			void ActOnPackRow(int index, std::uint8_t item);
			// The mend's popup over the greyed page: the two
			// buttons of phase one, the filling bar of phase two,
			// drawn over everything else the window drew.
			void DrawHealPopup(IRenderer&, client::IFont*);
			void DrawScrapPopup(IRenderer&, client::IFont*);
			void DrawCraftPopup(IRenderer&, client::IFont*);
			// The tooltip's own bookkeeping: which row the cursor
			// stands on and how long it has stood still on it.
			void UpdateHover(Vector2 clientPosition);
			// The tooltip: one line about what the tile is, and
			// for a gun its tier, ammo, damage, zoom, magazine and
			// the pouch behind it - a description alone for
			// anything else.
			void DrawTooltip(IRenderer&, client::IFont*,
			                 const AABB2& tile, std::uint8_t item,
			                 int count, bool worn);

		public:
			LootWindow(gui::ui::UIElement* owner, ClientUI* ui);
			void Run();
			void Close();
			void HotKey(const std::string& key) override;
			void MouseWheel(float delta) override;
			void MouseDown(gui::ui::MouseButton button,
			               Vector2 clientPosition) override;
			void MouseMove(Vector2 clientPosition) override;
			void MouseUp(gui::ui::MouseButton button,
			              Vector2 clientPosition) override;
			void MouseCaptureLost() override;
			void Render() override;
		};
	} // namespace client
} // namespace spades
