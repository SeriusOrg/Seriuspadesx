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

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

#include <Core/TdTiming.h>

#include "CTFGameMode.h"
#include "Client.h"
#include "ClientPlayer.h"
#include <ScriptBindings/WeaponDress.h>
#include <Training/Armory.h>
#include "GameConstants.h"
#include <Core/FileManager.h>
#include <Core/VoxelModel.h>
#include <Core/VoxelModelLoader.h>
#include "GameMap.h"
#include "GunCasing.h"
#include "IAudioChunk.h"
#include "IAudioDevice.h"
#include "IImage.h"
#include "IModel.h"
#include "IRenderer.h"
#include "Player.h"
#include "Weapon.h"
#include "World.h"
#include "NetClient.h"
#include "Teamplay.h"
#include <Core/Bitmap.h>
#include <Core/Settings.h>
#include <ScriptBindings/IBlockSkin.h>
#include <ScriptBindings/IGrenadeSkin.h>
#include <ScriptBindings/ISpadeSkin.h>
#include <ScriptBindings/IThirdPersonToolSkin.h>
#include <ScriptBindings/IToolSkin.h>
#include <ScriptBindings/IViewToolSkin.h>
#include <ScriptBindings/IWeaponSkin.h>
#include <ScriptBindings/ScriptFunction.h>

#undef interface

SPADES_SETTING(cg_ragdoll);
DEFINE_SPADES_SETTING(cg_animations, "1");
// A lit lamp flickers a little, as a torch does. 0 holds it steady.
DEFINE_SPADES_SETTING(cg_flashlightFlicker, "1");
SPADES_SETTING(cg_shake);
SPADES_SETTING(r_hdr);
DEFINE_SPADES_SETTING(cg_environmentalAudio, "1");
DEFINE_SPADES_SETTING(cg_classicPlayerModels, "0");
// Draw the model sets a server names (the Player Models extension); off, everyone
// is drawn with the usual model.
DEFINE_SPADES_SETTING(cg_customPlayerModels, "1");
DEFINE_SPADES_SETTING(cg_classicViewWeapon, "0");
// VR: 0 draws just the tool, 1 adds forearms, 2 whole arms from the shoulder.
DEFINE_SPADES_SETTING(vr_showArms, "1");
// A laser from the gun, spade or block in your hand, along the ray it acts on,
// with a dot where it meets the map. Only you see yours.
DEFINE_SPADES_SETTING(vr_laser, "1");
// Where a gun's laser leaves it, in the gun's frame from the grip (blocks):
// ahead along the barrel, and up (z is down) to its top.
static constexpr float kVRLaserAhead = 0.72F, kVRLaserUp = -0.14F;
// Your own torso and legs when you look down.
DEFINE_SPADES_SETTING(vr_showBody, "1");
// The grenades and blocks carried on the hips, drawn where a hand takes them
DEFINE_SPADES_SETTING(vr_holsterItems, "1");
SPADES_SETTING(vr_holsters);
SPADES_SETTING(vr_scope);
// For tests: the rifle's scope held up to the eye, straight ahead of the head,
// with no hands (a PC test headset has none), so its view is drawn every frame.
DEFINE_SPADES_SETTING(vr_debugScope, "0");
DEFINE_SPADES_SETTING(cg_viewWeaponX, "0");
DEFINE_SPADES_SETTING(cg_viewWeaponY, "0");
DEFINE_SPADES_SETTING(cg_viewWeaponZ, "0");
DEFINE_SPADES_SETTING(cg_viewWeaponSide, "1");
DEFINE_SPADES_SETTING(cg_hideBody, "0");
DEFINE_SPADES_SETTING(cg_hideArms, "0");
DEFINE_SPADES_SETTING(cg_debugToolSkinAnchors, "0");
DEFINE_SPADES_SETTING(cg_trueAimDownSight, "1");
// On by default since 0.4.0: a shot with no flash looked broken
DEFINE_SPADES_SETTING(cg_muzzleFire, "1");


namespace {
// Calibrated in the eye's right/forward/up convention, in metres.
spades::Vector3 GetArmoryMuzzleOffset(int armory) {
	switch (armory) {
		case 1: return spades::MakeVector3(0.F, 0.1F, 0.F);       // Kar98k
		case 2: return spades::MakeVector3(0.F, 0.5F, 0.F);       // M14
		case 4: return spades::MakeVector3(-0.01F, 0.F, 0.F);     // Riflolver
		case 5: return spades::MakeVector3(0.F, 0.5F, -0.075F);   // SV99
		case 7: return spades::MakeVector3(0.006F, 0.4F, 0.015F); // Remington 870
		case 8: return spades::MakeVector3(0.F, 0.3F, 0.F);       // SPAS-12
		case 9: return spades::MakeVector3(0.F, 0.2F, 0.F);       // AK47
		case 11: return spades::MakeVector3(0.F, 0.25F, -0.01F);  // Bren Gun
		case 12: return spades::MakeVector3(0.F, 0.3F, 0.F);      // KRISS Vector
		case 13: return spades::MakeVector3(0.F, 1.F, 0.F);       // M134 Minigun
		case 14: return spades::MakeVector3(0.F, 0.2F, 0.F);      // M4 Magpul
		case 15: return spades::MakeVector3(0.F, 0.1F, 0.F);      // MP5K
		default: return spades::MakeVector3(0.F, 0.F, 0.F);
	}
}

spades::Vector3 ApplyArmoryMuzzleOffset(int armory, const spades::Matrix4 &eyeMatrix,
                                       const spades::Vector3 &position) {
	const spades::Vector3 offset = GetArmoryMuzzleOffset(armory);
	// GetEyeMatrix uses left/forward/down; the calibrated offset uses right/forward/up.
	return position - eyeMatrix.GetAxis(0) * offset.x +
	       eyeMatrix.GetAxis(1) * offset.y -
	       eyeMatrix.GetAxis(2) * offset.z;
}
} // namespace

SPADES_SETTING(cg_ejectBrassLifetime);
SPADES_SETTING(cg_orientationSmoothing);
SPADES_SETTING(cg_pngScope);

namespace spades {
	namespace client {

		namespace {
			/** `torso` turned about its hips, and moved along itself, so that its
			 * top is at `neck`. The torso models hang down their +z from the neck;
			 * `length` is how far down the hips are. It leans `maxLean` radians at
			 * most: a back bent further reads as a body lying down (testers), and a
			 * head that low is a crouch, which the caller poses instead. */
			Matrix4 LeanTorsoToNeck(const Matrix4& torso, Vector3 neck, float length,
			                        float maxLean = 3.2F, bool keepLength = false) {
				const Vector3 top = torso.GetOrigin();
				const Vector3 hips = top + torso.GetAxis(2) * length;

				// A head this far off the eye is lag or a floor measured wrong, and a
				// torso lying flat looks worse than a head a little off its shoulders.
				Vector3 d = neck - top;
				float horiz = std::sqrt(d.x * d.x + d.y * d.y);
				if (horiz > 0.5F) {
					d.x *= 0.5F / horiz;
					d.y *= 0.5F / horiz;
				}
				d.z = Clamp(d.z, -0.3F, 0.6F); // z is down: up 0.3, down 0.6
				neck = top + d;

				Vector3 from = (top - hips).Normalize();
				Vector3 to = neck - hips;
				float len = to.GetLength();
				if (len < 0.1F)
					return torso;
				to = to / len;

				// The smallest turn taking `from` onto `to` (Rodrigues).
				Vector3 k = Vector3::Cross(from, to);
				float s = k.GetLength(), c = Vector3::Dot(from, to);
				if (std::atan2(s, c) > maxLean) {
					// The same axis, the angle cut down to the most it may lean.
					const float len = s;
					s = std::sin(maxLean);
					c = std::cos(maxLean);
					k = len > 1.0E-6F ? k * (s / len) : k;
				}
				auto turn = [&](const Vector3& v) {
					if (s < 1.0E-5F)
						return v;
					Vector3 u = k / s;
					return v * c + Vector3::Cross(u, v) * s + u * (Vector3::Dot(u, v) * (1.0F - c));
				};
				// With `keepLength`, its top where the turned torso puts it, under the
				// neck as near as the lean allows; otherwise at the neck.
				const Vector3 axis2 = turn(torso.GetAxis(2));
				return Matrix4::FromAxis(turn(torso.GetAxis(0)), turn(torso.GetAxis(1)), axis2,
				                         keepLength ? hips - axis2 * length : neck);
			}

			/**
			 * How far the glare sits ahead of the headlamp model's front face, in the
			 * model's voxels, so the voxels don't swallow it.
			 */
			const float kHeadlampLensClearance = 0.5F;

			/** How far above the lower body's origin the torso is posed, in blocks. */
			float TorsoHeight(bool crouch) { return crouch ? 0.5F : 1.0F; }

			/** How far below the torso's top the head is posed, in blocks. */
			float HeadDrop(bool crouch) { return crouch ? 0.05F : 0.0F; }

			/** Places the headlamp model on the third-person head, in the head's frame. */
			Matrix4 HeadlampModelMatrix() {
				return Matrix4::Scale(0.1F) * Matrix4::Scale(-1, -1, 1)
					* Matrix4::Translate(0.0F, 0.0F, -1.0F)
					* Matrix4::Scale(0.55F);
			}
		} // namespace

		class SandboxedRenderer : public IRenderer {
			Handle<IRenderer> base;
			AABB3 clipBox;
			bool allowDepthHack;
			bool allowPlayerXRay = false;
			Vector3 xrayColor = MakeVector3(1, 1, 1);
			std::map<IModel*, std::string> modelFiles;
			std::vector<std::pair<std::string, Matrix4>>* capture = nullptr;
			// The body mirror's reflection (SetMirror), or null
			const Matrix4* mirror = nullptr;
			// The outfit's set, "Models/Player/Custom/<set>/", whose held items
			// replace the usual ones (empty: none); and what each path gave.
			std::string heldFolder;
			std::map<std::string, Handle<IModel>> heldModels;

			/** The model to draw for `model`: the outfit's own of the same item if it
			 * has one (its Spade/Spade.kv6 for Models/Weapons/Spade/Spade.kv6),
			 * else `model`. The skins load the usual files; this is where an
			 * outfit's held items take their place, whatever the skin. */
			IModel& HeldItem(IModel& model) {
				static const std::string kWeapons = "Models/Weapons/";
				if (heldFolder.empty())
					return model;
				auto file = modelFiles.find(&model);
				if (file == modelFiles.end() || file->second.compare(0, kWeapons.size(), kWeapons) != 0)
					return model;
				// The set's Tool/ folder, every held item by its file name (Tool/
				// Spade.kv6, Tool/Pickaxe.kv6), as zerospades-userskins lays them out;
				// or a folder as the game's own (Spade/Spade.kv6).
				const std::string sub = file->second.substr(kWeapons.size());
				const std::size_t slash = sub.rfind('/');
				const std::string key = heldFolder + sub;
				auto it = heldModels.find(key);
				if (it == heldModels.end()) {
					Handle<IModel> own;
					const std::string inTool =
					  heldFolder + "Tool/" + (slash == std::string::npos ? sub : sub.substr(slash + 1));
					for (const std::string& path : {inTool, key}) {
						if (FileManager::FileExists(path.c_str())) {
							own = base->RegisterModel(path.c_str());
							break;
						}
					}
					it = heldModels.emplace(key, own).first;
				}
				return it->second ? *it->second : model;
			}

			void OnProhibitedAction() {}

			bool CheckVisibility(const AABB3& box) {
				if (!clipBox.Contains(box) ||
					!std::isfinite(box.min.x) ||
					!std::isfinite(box.min.y) ||
					!std::isfinite(box.min.z) ||
					!std::isfinite(box.max.x) ||
					!std::isfinite(box.max.y) ||
					!std::isfinite(box.max.z)) {
					OnProhibitedAction();
					return false;
				}
				return true;
			}

		protected:
			~SandboxedRenderer() {}

		public:
			SandboxedRenderer(Handle<IRenderer> base) : base(std::move(base)) {}

			void SetClipBox(const AABB3& b) { clipBox = b; }
			void SetAllowDepthHack(bool h) { allowDepthHack = h; }
			/** The outfit set whose held items are drawn from here on ("" none). */
			void SetHeldItemFolder(std::string folder) { heldFolder = std::move(folder); }

			/**
			 * Makes every model submitted from here on draw again, in `color`, where it
			 * is hidden behind the world.
			 *
			 * Set on the sandbox rather than on individual models because the weapon in
			 * a player's hands is submitted by their AngelScript skin, which this class
			 * is the only thing standing between and the renderer. Flagging it here is
			 * what reveals the player and what they are holding as one shape.
			 *
			 * It is also the permission: a skin that flags a model itself gets nothing,
			 * since only this client decides who is revealed.
			 */
			void SetPlayerXRay(bool enable, const Vector3& color) {
				allowPlayerXRay = enable;
				xrayColor = color;
			}

			void Init() { OnProhibitedAction(); }
			void Shutdown() { OnProhibitedAction(); }

			Handle<IImage> RegisterImage(const char* filename) {
				return base->RegisterImage(filename);
			}
			Handle<IModel> RegisterModel(const char* filename) {
				Handle<IModel> m = base->RegisterModel(filename);
				if (m)
					modelFiles[m.GetPointerOrNull()] = filename;
				return m;
			}

			/** Notes each model drawn, by its file, and where, into `into` (null:
			 * stop). How the sights of a skin that does not give them are found. */
			void SetModelCapture(std::vector<std::pair<std::string, Matrix4>>* into) {
				capture = into;
			}

			/** Every model drawn from here on is drawn reflected by `m` instead,
			 * over the world, casting no shadow; lights and sprites are left out
			 * (null: stop). The body mirror (Client::vrMirror). */
			void SetMirror(const Matrix4* m) { mirror = m; }

			Handle<IImage> CreateImage(Bitmap& bmp) { return base->CreateImage(bmp); }
			Handle<IImage> CreateImageWithoutMipmaps(Bitmap& bmp) {
				return base->CreateImageWithoutMipmaps(bmp);
			}
			Handle<IModel> CreateModel(VoxelModel& m) { return base->CreateModel(m); }

			void SetGameMap(stmp::optional<GameMap&>) { OnProhibitedAction(); }

			void SetFogDistance(float) { OnProhibitedAction(); }
			void SetFogColor(Vector3) { OnProhibitedAction(); }

			void StartScene(const SceneDefinition&) { OnProhibitedAction(); }

			void AddLight(const client::DynamicLightParam& light) {
				if (mirror)
					return;
				AABB3 aabb{light.origin, light.origin};
				if (light.type == DynamicLightTypeLinear)
					aabb += light.point2;

				if (CheckVisibility(aabb.Inflate(light.radius)))
					base->AddLight(light);
			}

			void RenderModel(IModel& model, const ModelRenderParam& _p) {
				if (capture && !mirror) {
					auto it = modelFiles.find(&model);
					if (it != modelFiles.end())
						capture->emplace_back(it->second, _p.matrix);
				}
				ModelRenderParam p = _p;

				if (p.depthHack && !allowDepthHack) {
					OnProhibitedAction();
					p.depthHack = false;
				}

				if (allowPlayerXRay) {
					p.xray = true;
					p.xrayColor = xrayColor;
				} else if (p.xray) {
					OnProhibitedAction();
					p.xray = false;
				}

				// Overbright surfaces bypass the fog
				p.customColor.x = Clamp(p.customColor.x, 0.0F, 1.0F);
				p.customColor.y = Clamp(p.customColor.y, 0.0F, 1.0F);
				p.customColor.z = Clamp(p.customColor.z, 0.0F, 1.0F);

				// NaN values bypass the fog
				if (p.customColor.IsNaN()) {
					OnProhibitedAction();
					return;
				}

				IModel& drawn = HeldItem(model);
				auto bounds = (p.matrix * OBB3(drawn.GetBoundingBox())).GetBoundingAABB();
				if (!CheckVisibility(bounds))
					return;
				if (mirror) {
					p.matrix = *mirror * p.matrix;
					p.depthHack = true; // over the world, as a mirror's picture is
					p.castShadow = false;
					p.xray = false;
				}
				base->RenderModel(drawn, p);
			}

			void DrawModelOverlay(IModel& model, const ModelOverlayParam& param) {
				// Drawing onto the screen is only allowed for the same skins that
				// may call `DrawImage`.
				if (allowDepthHack)
					base->DrawModelOverlay(model, param);
				else
					OnProhibitedAction();
			}

			void AddDebugLine(Vector3 a, Vector3 b, Vector4 color) { OnProhibitedAction(); }

			void AddSprite(IImage& image, Vector3 center, float radius, float rotation) {
				if (mirror)
					return;
				Vector3 rad(radius * 1.5F, radius * 1.5F, radius * 1.5F);
				if (CheckVisibility(AABB3(center - rad, center + rad)))
					base->AddSprite(image, center, radius, rotation);
			}
			void AddLongSprite(IImage& image, Vector3 p1, Vector3 p2, float radius) {
				if (mirror)
					return;
				Vector3 rad(radius * 1.5F, radius * 1.5F, radius * 1.5F);
				AABB3 bounds1(p1 - rad, p1 + rad);
				AABB3 bounds2(p2 - rad, p2 + rad);
				bounds1 += bounds2;
				if (CheckVisibility(bounds1))
					base->AddLongSprite(image, p1, p2, radius);
			}
			void AddGlare(IImage& image, const GlareParam& param) {
				if (mirror)
					return;
				if (CheckVisibility(AABB3(param.origin, param.origin)))
					base->AddGlare(image, param);
			}
			void AddImagePlane(IImage& image, Vector3 origin, Vector3 axisU, Vector3 axisV) {
				if (mirror)
					return;
				AABB3 bounds(origin, origin);
				bounds += origin + axisU;
				bounds += origin + axisV;
				bounds += origin + axisU + axisV;
				if (CheckVisibility(bounds))
					base->AddImagePlane(image, origin, axisU, axisV);
			}

			void EndScene() { OnProhibitedAction(); }
			Handle<Bitmap> EndSceneToBitmap() {
				OnProhibitedAction();
				return {};
			}

			void MultiplyScreenColor(Vector3) { OnProhibitedAction(); }

			/** Sets color for image drawing. Deprecated because
			 * some methods treats this as an alpha premultiplied, while
			 * others treats this as an alpha non-premultiplied.
			 * @deprecated */
			void SetColor(Vector4 col) { base->SetColor(col); }

			/** Sets color for image drawing. Always alpha premultiplied. */
			void SetColorAlphaPremultiplied(Vector4 col) { base->SetColorAlphaPremultiplied(col); }

			void DrawFilledTriangle(const Vector2& v0, const Vector2& v1, const Vector2& v2) {
				if (allowDepthHack)
					base->DrawFilledTriangle(v0, v1, v2);
				else
					OnProhibitedAction();
			}

			void DrawShadedTriangle(const Vector2& v0, const Vector2& v1, const Vector2& v2,
			                        const Vector4& c0, const Vector4& c1, const Vector4& c2) {
				if (allowDepthHack)
					base->DrawShadedTriangle(v0, v1, v2, c0, c1, c2);
				else
					OnProhibitedAction();
			}

			void DrawFilledRectFade(float x0, float y0, float x1, float y1, Vector4 colorTop, Vector4 colorBottom, bool horizontal) {
				if (allowDepthHack)
					base->DrawFilledRectFade(x0, y0, x1, y1, colorTop, colorBottom, horizontal);
				else
					OnProhibitedAction();
			}

			void DrawImage(stmp::optional<IImage&> img, const Vector2& outTopLeft) {
				if (allowDepthHack)
					base->DrawImage(img, outTopLeft);
				else
					OnProhibitedAction();
			}
			void DrawImage(stmp::optional<IImage&> img, const AABB2& outRect) {
				if (allowDepthHack)
					base->DrawImage(img, outRect);
				else
					OnProhibitedAction();
			}
			void DrawImage(stmp::optional<IImage&> img,
				const Vector2& outTopLeft, const AABB2& inRect) {
				if (allowDepthHack)
					base->DrawImage(img, outTopLeft, inRect);
				else
					OnProhibitedAction();
			}
			void DrawImage(stmp::optional<IImage&> img,
				const AABB2& outRect, const AABB2& inRect) {
				if (allowDepthHack)
					base->DrawImage(img, outRect, inRect);
				else
					OnProhibitedAction();
			}
			void DrawImage(stmp::optional<IImage&> img, const Vector2& outTopLeft,
						   const Vector2& outTopRight, const Vector2& outBottomLeft,
						   const AABB2& inRect) {
				if (allowDepthHack)
					base->DrawImage(img, outTopLeft, outTopRight, outBottomLeft, inRect);
				else
					OnProhibitedAction();
			}

			void DrawFlatGameMap(const AABB2& outRect, const AABB2& inRect) {
				OnProhibitedAction();
			}
			void DrawFlatGameMap(const Vector2& outTopLeft, const Vector2& outTopRight,
			                     const Vector2& outBottomLeft, const AABB2& inRect) {
				OnProhibitedAction();
			}

			void FrameDone() { OnProhibitedAction(); }
			void Flip() { OnProhibitedAction(); }

			Handle<Bitmap> ReadBitmap() {
				OnProhibitedAction();
				return {};
			}

			float ScreenWidth() { return base->ScreenWidth(); }
			float ScreenHeight() { return base->ScreenHeight(); }
			float ScreenPixelRatio() { return base->ScreenPixelRatio(); }
			float UIScale() { return base->UIScale(); }

			// A query, safe to pass through; without it scripts drawing through this
			// would see a GPU renderer whatever the real one is. (No `override`, like
			// the rest of this class: marking only some members makes clang warn
			// about all the others.)
			bool IsRendererSW() const { return base->IsRendererSW(); }
		};

		namespace {
			// Never 0, which leaves a sound untagged, and never shared, so a sound
			// still playing for a player who left is not stopped by whoever takes
			// their id next.
			int NextReloadSoundTag() {
				static int next = 0;
				if (++next <= 0)
					next = 1;
				return next;
			}
		} // namespace

		ClientPlayer::ClientPlayer(Player& p, Client& c)
			: client(c), player(p), reloadSoundTag(NextReloadSoundTag()),
			  hasValidOriginMatrix(false) {
			SPADES_MARK_FUNCTION();

			sprintState = 0.0F;
			aimDownState = 0.0F;
			toolRaiseState = 0.0F;
			currentTool = p.GetTool();
			time = 0.0F;
			wasAimingDownSight = false;
			viewWeaponOffset = MakeVector3(0, 0, 0);
			lastFront = MakeVector3(0, 0, 0);
			classicViewWeaponOrigin = MakeVector3(0, 0, 0);

			ScriptContextHandle ctx;
			IAudioDevice& audio = client.GetAudioDevice();
			skinScriptGeneration = ScriptManager::GetInstance()->GetGeneration();

			// The dresses the skins below load their files through:
			// the local player's own when it is the local player
			// being built, and none for anyone else, whose weapons
			// everyone else sees. The swing of a bought dress starts
			// standing (see dressSwitch). The tiers ride along so
			// the charms load by them.
			const bool local = player.IsLocalPlayer();
			for (int gun = 0; gun < 5; ++gun) {
				const std::string d =
					local ? client.WeaponDressFor(gun) : "";
				SetWeaponDress(gun, d);
				SetWeaponDressTier(gun,
					local ? client.WeaponDressTierFor(gun) : 0);
				builtDress[gun] = d;
				if (local && !d.empty())
					SPLog("Built the local player dressed: %s",
					      d.c_str());
			}
			dressSwitch = 0;
			builtWeaponType = p.GetWeaponType();

			sandboxedRenderer = Handle<SandboxedRenderer>::New(client.GetRenderer());
			IRenderer& renderer = *sandboxedRenderer;

			static ScriptFunction spadeFactory(
			  "ISpadeSkin@ CreateThirdPersonSpadeSkin(Renderer@, AudioDevice@)");
			spadeSkin = initScriptFactory(spadeFactory, renderer, audio);

			// The bare hands draw no held thing; the view skin is where
			// the punches live, and the third person one holds the state
			// the body's own arms swing to.
			static ScriptFunction fistsFactory(
			  "ISpadeSkin@ CreateThirdPersonFistsSkin(Renderer@, AudioDevice@)");
			fistsSkin = initScriptFactory(fistsFactory, renderer, audio);

			static ScriptFunction spadeViewFactory(
			  "ISpadeSkin@ CreateViewSpadeSkin(Renderer@, AudioDevice@)");
			spadeViewSkin = initScriptFactory(spadeViewFactory, renderer, audio);

			static ScriptFunction fistsViewFactory(
			  "ISpadeSkin@ CreateViewFistsSkin(Renderer@, AudioDevice@)");
			fistsViewSkin = initScriptFactory(fistsViewFactory, renderer, audio);

			static ScriptFunction blockFactory(
			  "IBlockSkin@ CreateThirdPersonBlockSkin(Renderer@, AudioDevice@)");
			blockSkin = initScriptFactory(blockFactory, renderer, audio);

			static ScriptFunction blockViewFactory(
			  "IBlockSkin@ CreateViewBlockSkin(Renderer@, AudioDevice@)");
			blockViewSkin = initScriptFactory(blockViewFactory, renderer, audio);

			static ScriptFunction grenadeFactory(
			  "IGrenadeSkin@ CreateThirdPersonGrenadeSkin(Renderer@, AudioDevice@)");
			grenadeSkin = initScriptFactory(grenadeFactory, renderer, audio);

			static ScriptFunction grenadeViewFactory(
			  "IGrenadeSkin@ CreateViewGrenadeSkin(Renderer@, AudioDevice@)");
			grenadeViewSkin = initScriptFactory(grenadeViewFactory, renderer, audio);

			static ScriptFunction rifleFactory(
			  "IWeaponSkin@ CreateThirdPersonRifleSkin(Renderer@, AudioDevice@)");
			static ScriptFunction smgFactory(
			  "IWeaponSkin@ CreateThirdPersonSMGSkin(Renderer@, AudioDevice@)");
			static ScriptFunction shotgunFactory(
			  "IWeaponSkin@ CreateThirdPersonShotgunSkin(Renderer@, AudioDevice@)");
			static ScriptFunction rifleViewFactory(
			  "IWeaponSkin@ CreateViewRifleSkin(Renderer@, AudioDevice@)");
			static ScriptFunction smgViewFactory(
			  "IWeaponSkin@ CreateViewSMGSkin(Renderer@, AudioDevice@)");
			static ScriptFunction shotgunViewFactory(
			  "IWeaponSkin@ CreateViewShotgunSkin(Renderer@, AudioDevice@)");
			switch (p.GetWeaponType()) {
				case RIFLE_WEAPON:
					weaponSkin = initScriptFactory(rifleFactory, renderer, audio);
					weaponViewSkin = initScriptFactory(rifleViewFactory, renderer, audio);
					break;
				case SMG_WEAPON:
					weaponSkin = initScriptFactory(smgFactory, renderer, audio);
					weaponViewSkin = initScriptFactory(smgViewFactory, renderer, audio);
					break;
				case SHOTGUN_WEAPON:
					weaponSkin = initScriptFactory(shotgunFactory, renderer, audio);
					weaponViewSkin = initScriptFactory(shotgunViewFactory, renderer, audio);
					break;
				default: SPAssert(false);
			}
		}
		ClientPlayer::~ClientPlayer() {
			spadeSkin->Release();
			blockSkin->Release();
			weaponSkin->Release();
			grenadeSkin->Release();
			fistsSkin->Release();

			spadeViewSkin->Release();
			blockViewSkin->Release();
			weaponViewSkin->Release();
			grenadeViewSkin->Release();
			fistsViewSkin->Release();
		}

		asIScriptObject* ClientPlayer::initScriptFactory(ScriptFunction& creator,
			IRenderer& renderer, IAudioDevice& audio) {
			ScriptContextHandle ctx = creator.Prepare();
			ctx->SetArgObject(0, reinterpret_cast<void*>(&renderer));
			ctx->SetArgObject(1, reinterpret_cast<void*>(&audio));
			ctx.ExecuteChecked();
			asIScriptObject* res = reinterpret_cast<asIScriptObject*>(ctx->GetReturnObject());
			res->AddRef();
			return res;
		}

		bool ClientPlayer::IsChangingTool() {
			return (currentTool != player.GetTool()) || (toolRaiseState < 0.999F);
		}

		void ClientPlayer::Update(float dt) {
			time += dt;

			{
				const FlashlightBeam& beam =
				  client.activeNet->GetFlashlightBeams().Resolve(player.GetId());
				flashlightFlicker.Update(dt,
				                         player.IsFlashlightOn() ? beam.GetFlickerDarkness() : 0.0F);
			}

			bool isLocalPlayer = player.IsLocalPlayer();
			bool isThirdPerson = ShouldRenderInThirdPersonView();

			PlayerInput actualInput = player.GetInput();
			WeaponInput actualWeapInput = player.GetWeaponInput();

			int zoomAnimation = cg_animations;
			float speed = (zoomAnimation >= 2) ? 2.0F : 1.0F;

			bool aimingDownSight = player.IsToolWeapon() && actualWeapInput.secondary;
			if (aimingDownSight) {
				// play zoom in sound
				if (!wasAimingDownSight && !isThirdPerson) {
					IAudioDevice& audioDevice = client.GetAudioDevice();
					AudioParam param;
					param.volume = 0.1F;
					Handle<IAudioChunk> c =
						audioDevice.RegisterSound("Sounds/Weapons/AimDownSightLocal.opus");
					audioDevice.PlayLocal(c.GetPointerOrNull(),
						MakeVector3(0.4F, -0.3F, 0.5F), param);
				}

				if (zoomAnimation && isLocalPlayer && !isThirdPerson) {
					aimDownState += dt * 8.0F * speed;
					if (aimDownState > 1.0F)
						aimDownState = 1.0F;
				} else {
					aimDownState = 1.0F;
				}
			} else {
				if (zoomAnimation && isLocalPlayer && !isThirdPerson) {
					aimDownState -= dt * 3.0F * speed;
					if (aimDownState < 0.0F)
						aimDownState = 0.0F;
				} else {
					aimDownState = 0.0F;
				}
			}
			wasAimingDownSight = aimingDownSight;

			if (actualInput.sprint) {
				sprintState += dt * 4.0F;
				if (sprintState > 1.0F)
					sprintState = 1.0F;
			} else {
				sprintState -= dt * 3.0F;
				if (sprintState < 0.0F)
					sprintState = 0.0F;
			}

			// A dress bought for the gun in hand rides the same
			// swing a tool change does: the old weapon goes down,
			// and at the swing's foot the skins are built again in
			// the new dress, which then rises. (HasCurrentSkins
			// holds the rebuild back for the gun in hand.)
			if (isLocalPlayer && dressSwitch == 0) {
				const int heldGun = HeldGun();
				if ((heldGun >= 0 &&
				     client.WeaponDressFor(heldGun) != builtDress[heldGun]) ||
				    player.GetWeaponType() != builtWeaponType) {
				    	SPLog("The gun in hand changed: "
				    	      "the swing opens");
				    	dressSwitch = 1;
				}
			}

			if (currentTool == player.GetTool() && dressSwitch != 1) {
				if (isLocalPlayer) {
					toolRaiseState += dt * 4.0F;
					if (toolRaiseState > 1.0F)
						toolRaiseState = 1.0F;
				} else {
					toolRaiseState = 1.0F;
				}
			} else {
				if (isLocalPlayer) {
					toolRaiseState -= dt * 4.0F;
					if (toolRaiseState < 0.0F) {
						toolRaiseState = 0.0F;
						if (dressSwitch == 1) {
							// The old weapon is down: the rebuilt
							// player rises in its place, dressed.
							SPLog("The swing is down: the skins "
							      "rebuild dressed");
							dressSwitch = 2;
						}
						if (currentTool != player.GetTool()) {
							currentTool = player.GetTool();
							client.activeNet->SendTool();
						}

						// play tool change sound
						IAudioDevice& audioDevice = client.GetAudioDevice();
						Handle<IAudioChunk> c;
						switch (currentTool) {
							case Player::ToolSpade:
							case Player::ToolFists:
								c = audioDevice.RegisterSound("Sounds/Weapons/Spade/RaiseLocal.opus");
								break;
							case Player::ToolBlock:
								c = audioDevice.RegisterSound("Sounds/Weapons/Block/RaiseLocal.opus");
								break;
							case Player::ToolWeapon:
								switch (player.GetWeaponType()) {
									case RIFLE_WEAPON:
										c = audioDevice.RegisterSound(
										  "Sounds/Weapons/Rifle/RaiseLocal.opus");
										break;
									case SMG_WEAPON:
										c = audioDevice.RegisterSound(
										  "Sounds/Weapons/SMG/RaiseLocal.opus");
										break;
									case SHOTGUN_WEAPON:
										c = audioDevice.RegisterSound(
										  "Sounds/Weapons/Shotgun/RaiseLocal.opus");
										break;
								}
								break;
							case Player::ToolGrenade:
								c = audioDevice.RegisterSound(
								  "Sounds/Weapons/Grenade/RaiseLocal.opus");
								break;
						}
						audioDevice.PlayLocal(c.GetPointerOrNull(),
							MakeVector3(0.4F, -0.3F, 0.5F), AudioParam());
					}
				} else {
					toolRaiseState = 0.0F;
					currentTool = player.GetTool();
				}
			}

			if (!isThirdPerson) {
				Vector3 front = player.GetFront();
				Vector3 right = player.GetRight();
				Vector3 up = player.GetUp();

				if (cg_classicViewWeapon) {
					// Offset the view weapon according to the camera movement
					Vector3 diff = front - lastFront;
					viewWeaponOffset.x += Vector3::Dot(diff, right);
					viewWeaponOffset.z += Vector3::Dot(diff, up);
					lastFront = front;

					if (dt > 0.0F)
						viewWeaponOffset *= powf(1.0E-6F, dt);
				} else {
					float scale = dt;

					// Offset the view weapon according to the player movement
					Vector3 v = player.GetVelocity();
					viewWeaponOffset.x += Vector3::Dot(v, right) * scale;
					viewWeaponOffset.y -= Vector3::Dot(v, front) * scale;
					viewWeaponOffset.z += Vector3::Dot(v, up) * scale;

					// Offset the view weapon according to the camera movement
					Vector3 diff = front - lastFront;
					viewWeaponOffset.x += Vector3::Dot(diff, right) * 0.05F;
					viewWeaponOffset.z += Vector3::Dot(diff, up) * 0.05F;
					lastFront = front;

					if (dt > 0.0F)
						viewWeaponOffset *= powf(0.02F, dt);

					// Limit the movement
					auto softLimitFunc = [&](float& v, float minLimit, float maxLimit) {
						float transition = (maxLimit - minLimit) * 0.5F;
						if (v < minLimit)
							v = Mix(v, minLimit, std::min(1.0F, (minLimit - v) / transition));
						if (v > maxLimit)
							v = Mix(v, maxLimit, std::min(1.0F, (v - maxLimit) / transition));
					};

					const float limitX = 0.006F;
					const float limitY = 0.006F;
					softLimitFunc(viewWeaponOffset.x, -limitX, limitY);
					softLimitFunc(viewWeaponOffset.y, -limitX, limitY);
					softLimitFunc(viewWeaponOffset.z, -limitX, limitY);

					// When the player is aiming down the sight, the weapon's movement
					// must be restricted so that other parts of the weapon don't
					// cover the ironsight.
					if (currentTool == Player::ToolWeapon && actualWeapInput.secondary) {
						if (dt > 0.0F)
							viewWeaponOffset *= powf(0.01F, dt);

						const float limitX = 0.003F;
						const float limitY = 0.003F;
						softLimitFunc(viewWeaponOffset.x, -limitX, limitX);
						softLimitFunc(viewWeaponOffset.z, 0, limitY);
					}
				}
			}

			// FIXME: should do for non-active skins?
			asIScriptObject* curSkin = GetCurrentSkin(!isThirdPerson);
			{
				ScriptIToolSkin interface(curSkin);
				interface.Update(dt);
			}
			// The third-person skin a headset's hand holds animates too, muted
			// (the first-person one above makes the sounds), see FiredWeapon
			if (!isThirdPerson && IsVRHandsView()) {
				asIScriptObject* handSkin = GetCurrentSkin(false);
				if (handSkin && handSkin != curSkin) {
					ScriptIToolSkin hand(handSkin);
					hand.SetMuted(true);
					hand.Update(dt);
					hand.SetMuted(client.IsMuted());
				}
			}
		}

		std::string ClientPlayer::OutfitFolder() {
			if (!cg_customPlayerModels)
				return "";
			const PlayerOutfits& outfits = client.GetPlayerOutfits();
			const std::string& name = outfits.GetModelName(player.GetId(), player.GetTeamId());
			return name.empty() ? "" : "Models/Player/Custom/" + name + "/";
		}

		IntVector3 ClientPlayer::OutfitColor() {
			// Set Outfit may dress a player in another team's colour (to look
			// like one of them); their own otherwise.
			const int team = player.GetTeamId();
			const int worn = client.GetPlayerOutfits().GetColourTeam(player.GetId(), team);
			if (worn != team && (worn == 0 || worn == 1) && client.GetWorld())
				return client.GetWorld()->GetTeamColor(worn);
			return player.GetColor();
		}

		std::string ClientPlayer::ModelPart(const std::string& modelPath, const std::string& part) {
			// The usual file, unless the server has this player in an outfit whose
			// model set has its own (PlayerOutfit.h).
			std::string usual = modelPath + part + ".kv6";
			if (!cg_customPlayerModels)
				return usual;
			const PlayerOutfits& outfits = client.GetPlayerOutfits();
			return outfits.ResolvePart(outfits.GetModelName(player.GetId(), player.GetTeamId()), part,
			                          usual);
		}

		Matrix4 ClientPlayer::GetEyeMatrix() {
			Vector3 eye = player.GetEye();

			if ((int)cg_shake >= 2 && !player.GetWade()) {
				float sp = SmoothStep(sprintState);
				float vel2D = player.GetVelocity().GetSquaredLength2D();
				sp *= std::min(1.0F, (vel2D * 5.0F) / 0.1F);

				float p = cosf(player.GetWalkAnimationProgress() * kTwoPi - 0.8F);
				p = p * p;
				p *= p;
				p *= p;
				p *= p;
				eye.z -= p * 0.06F * sp;
			}

			return Matrix4::FromAxis(-player.GetRight(), player.GetFront(), -player.GetUp(), eye);
		}

		void ClientPlayer::SetSkinParameterForTool(Player::ToolType type, asIScriptObject* skin) {
			Player& p = player;
			Weapon& w = p.GetWeapon();

			WeaponInput actualWeapInput = p.GetWeaponInput();

			const float primaryDelay = p.GetToolPrimaryDelay(type);
			const float secondaryDelay = p.GetToolSecondaryDelay(type);

			switch (type) {
				case Player::ToolSpade: {
					ScriptISpadeSkin interface(skin);

					const float nextSpadeTime = p.GetTimeToNextSpade();
					if (nextSpadeTime > 0.0F) {
						interface.SetActionType(SpadeActionTypeBash);
						interface.SetActionProgress(1.0F - (nextSpadeTime / primaryDelay));
					} else if (actualWeapInput.secondary) {
						interface.SetActionType(p.IsFirstDig()
							? SpadeActionTypeDigStart : SpadeActionTypeDig);
						interface.SetActionProgress(1.0F - (p.GetTimeToNextDig() / secondaryDelay));
					} else {
						interface.SetActionType(SpadeActionTypeIdle);
						interface.SetActionProgress(0.0F);
					}
				} break;
				case Player::ToolFists: {
					ScriptISpadeSkin interface(skin);

					// The punches ride the spade's own clock, and the skin
					// tells the hands apart - a right, then a left. The
					// fists never dig: no second word exists for them.
					const float nextSpadeTime = p.GetTimeToNextSpade();
					if (nextSpadeTime > 0.0F) {
						interface.SetActionType(SpadeActionTypeBash);
						interface.SetActionProgress(1.0F - (nextSpadeTime / primaryDelay));
					} else {
						interface.SetActionType(SpadeActionTypeIdle);
						interface.SetActionProgress(0.0F);
					}
					} break;
				case Player::ToolBlock: {
					ScriptIBlockSkin interface(skin);
					interface.SetReadyState(1.0F - (p.GetTimeToNextBlock() / primaryDelay));
					interface.SetBlockColor(ConvertColorRGB(p.GetBlockColor()));
				} break;
				case Player::ToolGrenade: {
					ScriptIGrenadeSkin interface(skin);
					// The C4's own view - the charge one hand
					// throws, the remote the other presses -
					// turns on the kind the tool wears.
					SetGrenadeToolKind(p.GetGrenadeKind());
					SetGrenadeC4Count(p.GetNumC4s());
					interface.SetReadyState(1.0F - (p.GetTimeToNextGrenade() / primaryDelay));
					interface.SetCookTime(p.IsCookingGrenade() ? p.GetGrenadeCookTime() : 0.0F);
				} break;
				case Player::ToolWeapon: {
					ScriptIWeaponSkin interface(skin);
					interface.SetReadyState(1.0F - (w.GetTimeToNextFire() / primaryDelay));
					interface.SetAimDownSightState(cg_trueAimDownSight ? aimDownState : aimDownState * 0.5F);
					interface.SetAmmo(w.GetAmmo());
					interface.SetClipSize(w.GetClipSize());
					interface.SetReloading(w.IsReloading());
					interface.SetReloadProgress(w.GetReloadProgress());
					ScriptIWeaponSkin5 debugSilencer(skin);
					if (debugSilencer.ImplementsInterface()) {
						const bool enabled =
						  p.IsLocalPlayer() && !IsVRHandsView() && aimDownState <= 0.99F &&
						  w.IsSilenced() && w.GetArmory() >= 0 &&
						  w.GetArmory() < training::armory::kWeaponCount;
						debugSilencer.SetDebugSilencer(enabled, GetArmoryMuzzleOffset(w.GetArmory()));
					}
				} break;
				default: SPInvalidEnum("currentTool", type);
			}
		}

		asIScriptObject* ClientPlayer::GetCurrentSkin(bool viewSkin) {
			switch (currentTool) {
				case Player::ToolSpade: return viewSkin ? spadeViewSkin : spadeSkin; break;
				case Player::ToolBlock: return viewSkin ? blockViewSkin : blockSkin; break;
				case Player::ToolWeapon: return viewSkin ? weaponViewSkin : weaponSkin; break;
				case Player::ToolGrenade: return viewSkin ? grenadeViewSkin : grenadeSkin; break;
				case Player::ToolFists: return viewSkin ? fistsViewSkin : fistsSkin; break;
				default: SPInvalidEnum("currentTool", currentTool);
			}
		}

		void ClientPlayer::SetCommonSkinParameter(asIScriptObject* skin) {
			asIScriptObject* curSkin = GetCurrentSkin(!ShouldRenderInThirdPersonView());

			float sprint = SmoothStep(sprintState);
			float putdown = 1.0F - toolRaiseState;
			putdown *= putdown;
			putdown = std::min(1.0F, putdown * 1.5F);
			float raiseState = (skin == curSkin) ? (1.0F - putdown) : 0.0F;

			{
				ScriptIToolSkin interface(skin);
				interface.SetTeamColor(ConvertColorRGB(
				  player.IsLocalPlayer() ? player.GetColor() : OutfitColor()));
				interface.SetRaiseState(player.IsLocalPlayer() ? raiseState : 1.0F);
				interface.SetSprintState(sprint);
				interface.SetMuted(client.IsMuted());
			}
		}

		Vector3 ClientPlayer::GetFlashlightDirection() {
			// The orientation the player's model is rendered with, and nothing more, so
			// that every client points the beam alike.
			return player.GetFront(cg_orientationSmoothing);
		}

		std::array<Vector3, 3> ClientPlayer::GetFlashlightAxes() {
			// Roll the cone around its own direction: the player's up vector snaps with
			// network updates and is undefined when looking straight up or down.
			static const Vector3 worldUp = MakeVector3(0, 0, -1);

			std::array<Vector3, 3> axes;
			axes[2] = GetFlashlightDirection();
			axes[0] = Vector3::Cross(axes[2], worldUp);
			if (axes[0].GetSquaredLength() < 1.0E-6F) // pointing straight up or down
				axes[0] = Vector3::Cross(axes[2], MakeVector3(0, 1, 0));
			axes[0] = axes[0].Normalize();
			axes[1] = Vector3::Cross(axes[0], axes[2]);
			return axes;
		}

		std::string ClientPlayer::GetModelPath(bool zombie, const std::string& weaponName) {
			std::string modelPath = "Models/Player/";
			if (zombie)
				modelPath += "Zombie/";
			else if (!cg_classicPlayerModels)
				modelPath += weaponName + "/";
			return modelPath;
		}

		std::string ClientPlayer::GetModelPath() {
			return GetModelPath(player.IsZombie(), player.GetWeapon().GetName());
		}

		bool ClientPlayer::IsLampBuried(const Vector3& lightOrigin) {
			World* world = client.GetWorld();
			if (!world)
				return false;

			GameMap* map = world->GetMap().GetPointerOrNull();
			if (!map)
				return false;

			IntVector3 block = lightOrigin.Floor();
			return map->IsSolidWrapped(block.x, block.y, block.z);
		}

		Vector3 ClientPlayer::GetHeadlampLens(const Matrix4& head) {
			// The model's front is +Y, which the head's frame turns to face forward
			AABB3 const bounds = GetHeadlampBounds();
			Vector3 const lens = MakeVector3((bounds.min.x + bounds.max.x) * 0.5F,
				bounds.max.y + kHeadlampLensClearance,
				(bounds.min.z + bounds.max.z) * 0.5F);
			return (head * HeadlampModelMatrix() * lens).GetXYZ();
		}

		AABB3 ClientPlayer::GetHeadlampBounds() {
			Handle<IModel> model = client.GetRenderer().RegisterModel("Models/Player/Headlamp.kv6");
			return model->GetBoundingBox();
		}

		bool ClientPlayer::IsFlashlightLit() {
			if (!player.IsFlashlightOn() || flashlightFlicker.IsDark())
				return false;
			return client.activeNet->GetFlashlightBeams().Resolve(player.GetId()).Emits();
		}

		void ClientPlayer::AddFlashlightToScene(const Vector3& lightOrigin, bool viewed) {
			Player& p = player;
			IRenderer& renderer = client.GetRenderer();

			if (!IsFlashlightLit())
				return;

			const FlashlightBeam& beam = client.activeNet->GetFlashlightBeams().Resolve(p.GetId());
			const float fadeIn = GetFlashlightFadeIn();

			FlashlightBudget::Beam offer;
			offer.glowColor = beam.GetColor() * fadeIn;
			offer.viewed = viewed;

			DynamicLightParam& light = offer.light;
			light.type = DynamicLightTypeSpotlight;
			light.origin = lightOrigin;
			light.radius = beam.GetReach();
			light.color = beam.GetColor() * (fadeIn * (r_hdr ? 3.0F : 1.5F));
			light.spotAngle = beam.GetConeAngle();
			light.spotAxis = GetFlashlightAxes();
			Handle<IImage> img = renderer.RegisterImage("Gfx/Spotlight.jpg");
			light.image = img.GetPointerOrNull();

			// Lit as a spotlight or as a glow where it lands, once every lamp is known
			client.flashlightBudget.Offer(offer);
		}

		float ClientPlayer::GetFlashlightFadeIn() {
			Player& p = player;
			const float t = p.GetWorld().GetTime();
			float sinceOn = t - p.GetFlashlightOnTime();
			float fade = 1.0F - expf(-sinceOn * 5.0F);
			if (!(int)cg_flashlightFlicker)
				return fade;

			// A slight flicker, as a torch's: a few percent of unsteadiness from
			// sines that never line up, and now and then a short dip, as from a
			// loose contact. Each player's has its own phase, so a crowd's lamps
			// do not pulse together. The beam and its glare both use this.
			const float phase = static_cast<float>(p.GetId()) * 1.618F;
			float wobble = 0.5F * sinf(t * 11.3F + phase) + 0.3F * sinf(t * 23.7F + phase * 2.1F) +
			               0.2F * sinf(t * 41.9F + phase * 3.7F);
			float flicker = 1.0F - 0.035F * (wobble * 0.5F + 0.5F);
			// The dips: a tenth of a second at a time, in about one in fifty.
			const float slot = floorf(t * 10.0F);
			const float h = sinf(slot * 12.9898F + phase * 78.233F) * 43758.5453F;
			const float noise = h - floorf(h);
			if (noise > 0.98F)
				flicker *= 0.82F;
			return fade * flicker;
		}

		void ClientPlayer::UpdateFlashlightGlare(const Vector3& lampPosition) {
			Player& p = player;

			// The glare drops out with the beam.
			if (!IsFlashlightLit())
				return;

			const FlashlightBeam& beam = client.activeNet->GetFlashlightBeams().Resolve(p.GetId());

			World* world = client.GetWorld();
			if (!world)
				return;

			GameMap* map = world->GetMap().GetPointerOrNull();
			if (!map)
				return;

			FlashlightGlare::Lamp lamp;
			lamp.position = lampPosition;
			lamp.direction = GetFlashlightDirection();
			lamp.coneAngle = beam.GetConeAngle();
			lamp.reach = beam.GetReach();
			lamp.color = beam.GetColor();
			lamp.brightness = GetFlashlightFadeIn();
			flashlightGlare.Update(lamp, client.GetLastSceneDef().viewOrigin, *map, time);
		}

		void ClientPlayer::AddFlashlightGlareToScene(float ambient, float share) {
			flashlightGlare.AddToScene(client.GetRenderer(), ambient, share);
		}

		void ClientPlayer::AddToSceneFirstPersonView() {
			Player& p = player;
			Weapon& w = p.GetWeapon();
			IRenderer& renderer = client.GetRenderer();
			Matrix4 eyeMatrix = GetEyeMatrix();
			Vector3 vel = p.GetVelocity();

			std::string modelPath = GetModelPath();

			const Vector3 origin = eyeMatrix.GetOrigin();

			// set clipping box to prevent drawing models that are too large
			AABB3 clip = AABB3(
				origin - Vector3(20.0F, 20.0F, 20.0F),
				origin + Vector3(20.0F, 20.0F, 20.0F)
			);
			sandboxedRenderer->SetClipBox(clip);
			sandboxedRenderer->SetAllowDepthHack(true); // allow depthhack
			// Your own view is the usual one, whatever you wear (the spec).
			sandboxedRenderer->SetHeldItemFolder("");

			// Nothing hides a player from their own eyes, and the flag persists on the
			// sandbox between frames, so it has to be cleared and not merely not set.
			sandboxedRenderer->SetPlayerXRay(false, MakeVector3(1, 1, 1));

			// This path also runs for a remote player the camera is following.
			AddFlashlightToScene(eyeMatrix.GetOrigin(), true);

			Vector3 leftHand, rightHand;
			leftHand = MakeVector3(0, 0, 0);
			rightHand = MakeVector3(0, 0, 0);

			Handle<IModel> model;
			ModelRenderParam param;
			param.depthHack = true;
			param.customColor = ConvertColorRGB(p.GetColor());

			// disable depth hack when `cg_debugToolSkinAnchors` is set
			// so that the drawn debug lines intersect with the weapon model
			if (cg_debugToolSkinAnchors && currentTool == Player::ToolWeapon) {
				param.depthHack = false;
				sandboxedRenderer->SetAllowDepthHack(false);
			}

			asIScriptObject* curSkin = GetCurrentSkin(true);
			SetSkinParameterForTool(currentTool, curSkin);
			SetCommonSkinParameter(curSkin);

			float weapSide = Clamp((float)cg_viewWeaponSide, -1.0F, 1.0F);
			bool leftHanded = weapSide < 0.0F;
			// A skin handling left-handedness itself (IViewToolSkin2) is told the
			// side and left alone; any other is mirrored whole when left-handed.
			ScriptIViewToolSkin2 handedSkin(curSkin);
			const bool skinHandlesSide = handedSkin.ImplementsInterface();
			if (skinHandlesSide)
				handedSkin.SetLeftHanded(leftHanded);
			const bool mirrored = leftHanded && !skinHandlesSide;

			// view weapon
			Vector3 viewWeaponSway = viewWeaponOffset;
			viewWeaponSway.x *= mirrored ? -1.0F : 1.0F;

			// Moving this to the scripting environment means
			// breaking compatibility with existing scripts.
			if (cg_classicViewWeapon) {
				Matrix4 mat = Matrix4::Scale(0.033F);
				Vector3 trans = MakeVector3(0, 0, 0);

				float bob = std::max(fabsf(vel.x), fabsf(vel.y)) / 1000;
				int timer = (int)(time * 1000);
				bob *= (timer % 1024 < 512)
					? (timer % 512) - 255.5F
					: 255.5F - (timer % 512);
				trans.y += bob;

				if (!p.IsOnGroundOrWade())
					trans.z -= vel.z * 0.2F;

				float raiseState = p.IsLocalPlayer() ? toolRaiseState : 1.0F;
				if (sprintState > 0.0F || raiseState < 1.0F) {
					float per = std::max(sprintState, 1.0F - raiseState) * 5;
					trans.x -= per;
					trans.z += per;
				}

				WeaponInput actualWeapInput = p.GetWeaponInput();

				const float primaryDelay = p.GetToolPrimaryDelay(currentTool);
				const float secondaryDelay = p.GetToolSecondaryDelay(currentTool);

				switch (currentTool) {
					case Player::ToolSpade: {
						model = renderer.RegisterModel("Models/Weapons/Spade/Spade.kv6");

						const float nextSpadeTime = p.GetTimeToNextSpade();
						const float nextDigTime = p.GetTimeToNextDig();

						if (nextSpadeTime > 0.0F) {
							float f = nextSpadeTime / primaryDelay;
							mat = Matrix4::Rotate(MakeVector3(1, 0, 0), f * 1.25F) * mat;
							mat = Matrix4::Translate(0.0F, f * 0.5F, f * 0.25F) * mat;
						} else if (actualWeapInput.secondary && nextDigTime > 0.0F) {
							float f = nextDigTime / secondaryDelay;
							float f2;
							if (f >= 0.6F) {
								f2 = 0.0F;
								f = 1.0F - f;
							} else if (f >= 0.3F) {
								f2 = 0.6F - f;
								f = 0.4F;
							} else if (f >= 0.1F) {
								f2 = 0.3F;
								f = 0.4F;
							} else {
								f2 = f * 3;
								f *= 4;
							}

							mat = Matrix4::Translate(MakeVector3(f2 * 0.5F, f * 0.25F, -f2 * 1.25F)) * mat;
							mat = Matrix4::Rotate(MakeVector3(1, 0, 0), f / 0.32F) * mat;
							mat = Matrix4::Rotate(MakeVector3(0, 1, 0), -f) * mat;
						}
					} break;
					case Player::ToolBlock: {
						model = renderer.RegisterModel("Models/Weapons/Block/Block.kv6");
						param.customColor = ConvertColorRGB(p.GetBlockColor());

						const float nextBlockTime = p.GetTimeToNextBlock();

						if (nextBlockTime > 0.0F) {
							float f = nextBlockTime * 5;
							trans.x -= f;
							trans.z += f;
						}
					} break;
					case Player::ToolGrenade: {
						model = renderer.RegisterModel("Models/Weapons/Grenade/Grenade.kv6");

						const float nextGrenadeTime = p.GetTimeToNextGrenade();
						const float cookGrenadeTime = p.GetGrenadeCookTime();

						if (p.IsCookingGrenade() && cookGrenadeTime > 0.0F) {
							trans.x -= cookGrenadeTime;
							trans.z -= cookGrenadeTime;
						}
						if (nextGrenadeTime > 0.0F) {
							float f = nextGrenadeTime * 5;
							trans.x -= f;
							trans.z += f;
						}
					} break;
					case Player::ToolWeapon: {
						// don't draw model when aiming
						if (aimDownState > 0.99F)
							return;

						switch (w.GetWeaponType()) {
							case RIFLE_WEAPON:
								model = renderer.RegisterModel("Models/Weapons/Rifle/Weapon.kv6");
								break;
							case SMG_WEAPON:
								model = renderer.RegisterModel("Models/Weapons/SMG/Weapon.kv6");
								break;
							case SHOTGUN_WEAPON:
								model = renderer.RegisterModel("Models/Weapons/Shotgun/Weapon.kv6");
								break;
						}

						const float nextFireTime = w.GetTimeToNextFire();
						const float reloadProgress = 1.0F - w.GetReloadProgress();

						if (reloadProgress > 0.0F && !w.IsReloadSlow()) {
							float f = reloadProgress * 10;
							trans.x -= f;
							trans.z += f;
						}

						if (nextFireTime > 0.0F) {
							float f = nextFireTime / 32;
							float f2 = f * 10;
							trans.x -= f2;
							trans.z += f2;
							mat = Matrix4::Rotate(MakeVector3(-1, 0, 0), DEG2RAD(f * 280)) * mat;
						}
					} break;
				}

				// The bare hands hold nothing: no model stands in
				// the classic view, and the arms below stay home too
				// (the classic view never drew them anyway).
				if (currentTool == Player::ToolFists)
					return;

				trans += Vector3(-0.33F, 0.66F, 0.4F);
				trans += 0.015F; // adjust to match voxlap
				trans.x *= fabsf(weapSide);

				// add weapon sway
				trans += viewWeaponSway;

				mat = Matrix4::Translate(trans) * mat;

				// mirror weapon geometry when left-handed
				if (leftHanded)
					mat = Matrix4::Scale(-1.0F, 1.0F, 1.0F) * mat;

				classicViewWeaponOrigin = mat.GetOrigin();
				param.matrix = eyeMatrix * mat;
				renderer.RenderModel(*model, param);

				return;
			}

			// bobbing
			{
				float sp = 1.0F - aimDownState;
				sp *= 0.3F;

				float vel2D = vel.GetSquaredLength2D();
				sp *= std::min(1.0F, (vel2D * 5.0F) / 0.1F);

				float walkAng = p.GetWalkAnimationProgress() * kTwoPi;
				float vl = cosf(walkAng);
				vl *= vl;

				viewWeaponSway.x += sinf(walkAng) * 0.013F * sp;
				viewWeaponSway.z += vl * 0.018F * sp;
			}

			// slow pulse
			{
				float sp = 1.0F - aimDownState;
				float vl = sinf(time * 1.0F);

				viewWeaponSway.x += vl * 0.001F * sp;
				viewWeaponSway.y += vl * 0.0007F * sp;
				viewWeaponSway.z += vl * 0.003F * sp;
			}

			// common process
			{
				ScriptIViewToolSkin interface(curSkin);
				interface.SetEyeMatrix(eyeMatrix);
				interface.SetSwing(viewWeaponSway);
			}
			{
				ScriptIToolSkin interface(curSkin);
				interface.AddToScene();
			}
			{
				ScriptIViewToolSkin interface(curSkin);
				leftHand = interface.GetLeftHandPosition();
				rightHand = interface.GetRightHandPosition();
			}

			Vector3 o = p.GetFront();

			float yaw = atan2f(o.y, o.x) + kHalfPi;

			// lower axis
			Matrix4 const lower = Matrix4::Translate(p.GetOrigin())
				* Matrix4::Rotate(MakeVector3(0, 0, 1), yaw);

			Matrix4 const scaler = Matrix4::Scale(0.1F)
				* Matrix4::Scale(-1, -1, 1);

			PlayerInput const inp = p.GetInput();

			float const legsPosX = 0.25F;
			float const legsPosY = inp.crouch ? 1.25F : 1.0F;
			float const legsPosZ = inp.crouch ? 0.05F : 0.1F;
			float const torsoPosZ = TorsoHeight(inp.crouch);

			Vector2 legsRot;
			legsRot.x = Vector3::Dot(vel, p.GetFront2D());
			legsRot.y = Vector3::Dot(vel, p.GetRight());
			legsRot *= sinf(p.GetWalkAnimationProgress() * kTwoPi) * 3.0F;

			Matrix4 const legLeft = lower
				* Matrix4::Translate(-legsPosX, legsPosY, -legsPosZ)
				* Matrix4::Rotate(MakeVector3(1, 0, 0), -legsRot.x)
				* Matrix4::Rotate(MakeVector3(0, 1, 0), -legsRot.y);

			Matrix4 const legRight = lower
				* Matrix4::Translate(legsPosX, legsPosY, -legsPosZ)
				* Matrix4::Rotate(MakeVector3(1, 0, 0), legsRot.x)
				* Matrix4::Rotate(MakeVector3(0, 1, 0), legsRot.y);

			Matrix4 const torso = lower
				* Matrix4::Translate(0.0F, 1.0F, -torsoPosZ);

			// Legs and Torso
			if (!cg_hideBody) {
				model = inp.crouch
					? renderer.RegisterModel(ModelPart(modelPath, "LegCrouch").c_str())
					: renderer.RegisterModel(ModelPart(modelPath, "Leg").c_str());
				param.matrix = legLeft * scaler;
				renderer.RenderModel(*model, param);

				model = inp.crouch
					? renderer.RegisterModel(ModelPart(modelPath, "LegRightCrouch").c_str())
					: renderer.RegisterModel(ModelPart(modelPath, "LegRight").c_str());
				param.matrix = legRight * scaler;
				renderer.RenderModel(*model, param);

				model = inp.crouch
					? renderer.RegisterModel(ModelPart(modelPath, "TorsoCrouch").c_str())
					: renderer.RegisterModel(ModelPart(modelPath, "Torso").c_str());
				param.matrix = torso * scaler;
				renderer.RenderModel(*model, param);
			}

			// Arms
			if (!cg_hideArms) {
				Vector3 hands[] = {leftHand, rightHand};
				Vector3 shoulders[] = {{0.4F, 0.0F, 0.25F}, {-0.4F, 0.0F, 0.25F}};
				Vector3 benddirs[] = {{0.5F, 0.2F, 0.0F}, {-0.5F, 0.2F, 0.0F}};

				if (mirrored) {
					std::swap(hands[0], hands[1]);
					hands[0].x = -hands[0].x;
					hands[1].x = -hands[1].x;
					shoulders[0].x = -shoulders[0].x;
					shoulders[1].x = -shoulders[1].x;
					benddirs[0].x = -benddirs[0].x;
					benddirs[1].x = -benddirs[1].x;
				}

				const float leftHandSqr = hands[0].GetSquaredLength();
				const float rightHandSqr = hands[1].GetSquaredLength();
				if (leftHandSqr > 0.01F || rightHandSqr > 0.01F) {
					Handle<IModel> armModel = renderer.RegisterModel(ModelPart(modelPath, "Arm").c_str());
					Handle<IModel> upperModel = renderer.RegisterModel(ModelPart(modelPath, "UpperArm").c_str());
					Handle<IModel> armRightModel = renderer.RegisterModel(ModelPart(modelPath, "ArmRight").c_str());
					Handle<IModel> upperRightModel = renderer.RegisterModel(ModelPart(modelPath, "UpperArmRight").c_str());

					// manual adjustment
					Vector3 trans = MakeVector3(0, 0, 0);
					float sp = 1.0F - aimDownState;
					trans.x += (float)cg_viewWeaponX * sp;
					trans.y += (float)cg_viewWeaponY * sp;
					trans.z += (float)cg_viewWeaponZ * sp;
					trans.x *= fabsf(weapSide);

					// add weapon sway
					trans += viewWeaponSway * sp;

					const float armlen = 0.5F;
					const float armlenSqr = armlen * armlen;
					const Matrix4 armsScale = Matrix4::Scale(0.05F);

					auto getArmMatrix = [&](const Vector3& v1, const Vector3& v2) {
						Vector3 axes[3];
						axes[2] = (v1 - v2).Normalize();
						axes[1] = Vector3::Cross(axes[2], MakeVector3(0, 0, 1)).Normalize();
						axes[0] = Vector3::Cross(axes[1], axes[2]).Normalize();
						Matrix4 mat = Matrix4::FromAxis(axes[0], axes[1], axes[2], v2);
						if (mirrored)
							mat = Matrix4::Scale(-1, 1, 1) * mat;
						return eyeMatrix * mat * armsScale;
					};

					auto renderArm = [&](int i) {
						const Vector3 shoulder = shoulders[i] + trans;
						const Vector3& hand = hands[i];
						const Vector3& benddir = benddirs[i];

						const Vector3 shoulderToHand = hand - shoulder;
						Vector3 bend = Vector3::Cross(benddir, shoulderToHand).Normalize();
						bend.z = fabsf(bend.z);

						const float distSqr = shoulderToHand.GetSquaredLength();
						const float bendlen = sqrtf(std::max(armlenSqr - distSqr * 0.25F, 0.0F));
						const Vector3 elbow = ((hand + shoulder) * 0.5F) + (bend * bendlen);

						const bool isLeftArm = mirrored ? (i != 0) : (i == 0);

						// draw arm
						param.matrix = getArmMatrix(hand, elbow);
						renderer.RenderModel(isLeftArm ? *armModel : *armRightModel, param);

						// draw upper arm
						param.matrix = getArmMatrix(elbow, shoulder);
						renderer.RenderModel(isLeftArm ? *upperModel : *upperRightModel, param);
					};

					if (leftHandSqr > 0.01F)
						renderArm(0);
					if (rightHandSqr > 0.01F)
						renderArm(1);
				}
			}

			// --- local view ends
		}

		void ClientPlayer::AddToSceneThirdPersonView() {
			Player& p = player;
			Weapon& w = p.GetWeapon();
			IRenderer& renderer = client.GetRenderer();
			World* world = client.GetWorld();

			std::string modelPath = GetModelPath();

			Vector3 o = p.GetFront(cg_orientationSmoothing); // interpolated

			// A VR player: their tracked head and hands replace the animated head,
			// arms and tool below, and the body turns with the head rather than
			// with the facing, which jumps to the gun hand while they shoot.
			const VRNetPose* vrPose = p.IsLocalPlayer() ? nullptr : client.GetRemoteVRPose(p.GetId());
			if (vrPose && p.IsAlive()) {
				Vector3 headFwd = vrPose->headRotation.Rotate(MakeVector3(1, 0, 0));
				if (headFwd.GetLength2D() > 0.1F)
					o = MakeVector3(headFwd.x, headFwd.y, 0.0F).Normalize();
			}

			Vector3 front2D = MakeVector3(o.x, o.y, 0).Normalize();
			Vector3 up = MakeVector3(0, 0, -1);
			Vector3 right = -Vector3::Cross(up, front2D).Normalize();

			Handle<IModel> model;
			ModelRenderParam param;
			param.customColor = ConvertColorRGB(OutfitColor());

			if (!p.IsAlive()) {
				if (!cg_ragdoll) {
					model = renderer.RegisterModel(ModelPart(modelPath, "Dead").c_str());
					param.matrix = Matrix4::FromAxis(-right, front2D, -up, p.GetEye());
					param.matrix = param.matrix * Matrix4::Translate(0.0F, 0.0F, -0.1F);
					param.matrix = param.matrix * Matrix4::Scale(0.1F);
					renderer.RenderModel(*model, param);
				}

				return;
			}

			const Vector3 origin = p.GetOrigin();

			// set clipping box to prevent drawing models that are too large
			AABB3 clip = AABB3(
				origin - Vector3(2.0F, 2.0F, 4.0F),
				origin + Vector3(2.0F, 2.0F, 2.0F)
			);
			sandboxedRenderer->SetClipBox(clip);
			sandboxedRenderer->SetAllowDepthHack(false); // disable depthhack
			sandboxedRenderer->SetHeldItemFolder(OutfitFolder());

			// Reveal this player through walls when the client is showing them. The body
			// parts below go straight to the renderer and carry the flag on `param`,
			// while the tool the skin submits goes through the sandbox, so both have to
			// be told for the player and what they are holding to come out as one shape.
			Vector3 xrayColor;
			bool reveal = client.ShouldRevealPlayer(player, xrayColor);
			param.xray = reveal;
			param.xrayColor = xrayColor;
			sandboxedRenderer->SetPlayerXRay(reveal, xrayColor);

			// ready for tool rendering
			asIScriptObject* curSkin = nullptr;
			{
				tdtiming::Scope skinTimed(tdtiming::kPlayerSkin);
				curSkin = GetCurrentSkin(false);
				SetSkinParameterForTool(currentTool, curSkin);
				SetCommonSkinParameter(curSkin);
			}

			float yaw = atan2f(o.y, o.x) + kHalfPi;
			float pitch = -atan2f(o.z, o.GetLength2D());

			// lower axis
			Matrix4 const lower = Matrix4::Translate(origin)
				* Matrix4::Rotate(MakeVector3(0, 0, 1), yaw);

			Matrix4 const scaler = Matrix4::Scale(0.1F)
				* Matrix4::Scale(-1, -1, 1);

			PlayerInput inp = p.GetInput();

			// A VR player who ducks in their room, with their head well under a
			// standing body's neck, is drawn crouching: bending the torso down to
			// such a head laid it flat (testers). The game's own crouch stays what
			// the server knows.
			if (vrPose && !inp.crouch) {
				Vector3 headDown = vrPose->headRotation.Rotate(MakeVector3(0, 0, 1));
				const float neckZ = (p.GetEye() + vrPose->headOffset + headDown * 0.2F).z;
				const float standingNeckZ = origin.z - TorsoHeight(false);
				if (neckZ - standingNeckZ > 0.35F) // z is down
					inp.crouch = true;
			}

			float const legsPosX = 0.25F;
			float const legsPosY = inp.crouch ? 0.25F : 0.0F;
			float const legsPosZ = inp.crouch ? 0.05F : 0.1F;
			float const headPosZ = HeadDrop(inp.crouch);
			float const torsoPosZ = TorsoHeight(inp.crouch);
			float const armsPosZ = inp.crouch ? 0.0F : 0.1F;

			float armPitch = pitch;

			// slow pulse
			{
				float sp = 1.0F - aimDownState;
				float vl = sinf(time * 1.0F);

				pitch -= vl * 0.005F * sp;
				armPitch += vl * 0.0075F * sp;
			}

			if (inp.sprint)
				armPitch -= 0.9F * sprintState;

			WeaponInput actualWeapInput = p.GetWeaponInput();

			const float primaryDelay = p.GetToolPrimaryDelay(currentTool);
			const float secondaryDelay = p.GetToolSecondaryDelay(currentTool);

			// The spade's swing and Ztalkah's punches share the arm: the
			// pitch drops through the cooldown and comes back. The dig
			// word is the spade's alone - the fists never speak it.
			if (currentTool == Player::ToolSpade || currentTool == Player::ToolFists) {
				const float nextSpadeTime = p.GetTimeToNextSpade();
				const float nextDigTime = p.GetTimeToNextDig();
				if (nextSpadeTime > 0.0F)
					armPitch -= (nextSpadeTime / primaryDelay);
				else if (currentTool == Player::ToolSpade && actualWeapInput.secondary && nextDigTime > 0.0F)
					armPitch -= 1.0F - (nextDigTime / secondaryDelay);
			} else if (currentTool == Player::ToolBlock) {
				const float nextBlockTime = p.GetTimeToNextBlock();
				if (nextBlockTime > 0.0F)
					armPitch -= (nextBlockTime / primaryDelay);
			} else if (currentTool == Player::ToolWeapon) {
				const float nextFireTime = w.GetTimeToNextFire();
				if (nextFireTime > 0.0F)
					armPitch += nextFireTime;
			} else if (currentTool == Player::ToolGrenade) {
				const float fuse = p.GetGrenadeCookTime();
				if (p.IsCookingGrenade() && fuse > 0.0F)
					armPitch += fuse * DEG2RAD(30);
			}

			if (armPitch < 0.0F)
				armPitch = std::max(armPitch, -kHalfPi) * 0.9F;

			Vector3 v = p.GetVelocity();
			Vector2 legsRot;
			legsRot.x = Vector3::Dot(v, p.GetFront2D());
			legsRot.y = Vector3::Dot(v, p.GetRight());
			legsRot *= sinf(p.GetWalkAnimationProgress() * kTwoPi) * 3.0F;

			Matrix4 const legLeft = lower
				* Matrix4::Translate(-legsPosX, legsPosY, -legsPosZ)
				* Matrix4::Rotate(MakeVector3(1, 0, 0), -legsRot.x)
				* Matrix4::Rotate(MakeVector3(0, 1, 0), -legsRot.y);

			Matrix4 const legRight = lower
				* Matrix4::Translate(legsPosX, legsPosY, -legsPosZ)
				* Matrix4::Rotate(MakeVector3(1, 0, 0), legsRot.x)
				* Matrix4::Rotate(MakeVector3(0, 1, 0), legsRot.y);

			Matrix4 torso = lower
				* Matrix4::Translate(0.0F, 0.0F, -torsoPosZ);

			// A VR player's torso leans from the hips to under their tracked head,
			// so that leaning, ducking and a head held above the game's eye keep the
			// head on the shoulders. The legs stay where the body stands.
			if (vrPose) {
				Vector3 headDown = vrPose->headRotation.Rotate(MakeVector3(0, 0, 1));
				// Where AddVRBody hangs the head model from.
				Vector3 neck = p.GetEye() + vrPose->headOffset + headDown * 0.2F;
				torso = LeanTorsoToNeck(torso, neck, inp.crouch ? 0.5F : 0.7F, DEG2RAD(25.0F), true);
			}

			Matrix4 const head = torso
				* Matrix4::Translate(0.0F, 0.0F, -headPosZ)
