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

// The loot mode's own whole view skin for the grenade tool: the
// frag, the tin, the mine, the C4 and its remote, every held
// body and its arrival clock. Skin.as includes this file ahead
// of Grenade/View.as, whose factory picks this class.

namespace spades {
	class StalkahViewGrenadeSkin : BasicViewTool, IGrenadeSkin {
		private float cookTime;
		private float readyState;

		float CookTime { set { cookTime = value; } }
		float ReadyState { set { readyState = value; } }

		private Model@ model;
		private Model@ c4Model;
		private Model@ remoteModel;
		private Model@ smokeModel;
		private Model@ mineModel;
		private Model@ fragModel;
		// The mine's arrival clock: the moment the raise
		// settled on a ready pose, -1 while it plays.
		private float mineReadyAt;

		StalkahViewGrenadeSkin(Renderer@ r, AudioDevice@ dev) {
			super(r, dev);

			// The clock starts unready.
			mineReadyAt = -1.0F;

			@model = renderer.RegisterModel(WeaponDressPath(4, "Models/Weapons/Grenade/Grenade.kv6"));
		}

		void AddToScene() {
			// The loot mode's C4 kind: the charge in one hand,
			// the remote in the other, the hands where the bare
			// hands sit. The kind is the client's own word, set
			// every frame the skin is driven.
			int kind = GrenadeToolKind();
			if (kind == 3) {
				AddToSceneC4();
				return;
			}

			// The loot mode's tin and mine wear their own
			// bodies in the hand as well: their models load
			// the first time their kind is worn, a game
			// without the loot's pak never reaching them.
			// The frag and the smoke sit their own width
			// right of the palm, the stock steel keeping its own place.
			Model@ heldModel = model;
			Vector3 holdCenter = Vector3(0.0F, 0.0F, 0.0F);
			// Each loot body sits at its own size: a share of
			// the tool's own 0.033 scale a voxel reads.
			float heldScale = 1.0F;
		// The body's own tip: level for the bodies that sit
		// flat, the mine's own pitch for its far edge.
		Matrix4 heldTilt = CreateRotateMatrix(
		  Vector3(1.0F, 0.0F, 0.0F), 0.0F);
			if (kind == 1) {
				if (smokeModel is null) {
					@smokeModel = renderer.RegisterModel(
					  "Models/Items/SmokeGrenade.kv6");
				}
				@heldModel = smokeModel;
				holdCenter = Vector3(-7.5F, 2.0F, 1.5F);
				heldScale = 0.45F;
			} else if (kind == 2) {
				if (mineModel is null) {
					@mineModel = renderer.RegisterModel(
					  "Models/Items/Mine.kv6");
				}
				@heldModel = mineModel;
			// The plate rides a quarter smaller in the palm,
			// a quarter of its own width left of the centre
			// it kept, its own thickness lower in the hand,
			// and tips its far edge twice as far up - the
			// plate reads as carried, not as laid on the air.
			holdCenter = Vector3(5.5F, 0.0F, -17.0F);
			heldScale = 0.75F;
			heldTilt = CreateRotateMatrix(
			  Vector3(1.0F, 0.0F, 0.0F), -0.30F);
			} else if (kind == 0 && GrenadeItemModel() != 0) {
				// The loot's own detailed tin, where the items'
				// pak carries it: its own body, a size a third
				// bigger, walked three quarters of its width left
				// of its old right-of-the-palm place.
				if (fragModel is null) {
					@fragModel = renderer.RegisterModel(
					  "Models/Items/Grenade.kv6");
				}
				@heldModel = fragModel;
				holdCenter = Vector3(-5.5F, 12.0F, 1.0F);
				heldScale = 0.26F;
			}

			Matrix4 mat = CreateScaleMatrix(0.033F);

			float weapSide = GetWeaponSide();
			bool leftHanded = weapSide < 0.0F;

			// sprint animation
			float sprint = baseSprintSpring.position;
			mat = CreateRotateMatrix(Vector3(1.0F, 0.0F, 0.0F), sprint * -0.3F) * mat;
			mat = CreateRotateMatrix(Vector3(0.0F, 1.0F, 0.0F), sprint * -0.1F) * mat;
			mat = CreateRotateMatrix(Vector3(0.0F, 0.0F, 1.0F), sprint * -0.2F) * mat;
			mat = CreateTranslateMatrix(Vector3(0.1F, -0.2F, 0.05F) * sprint) * mat;

			// raise animation
			float putdown = baseRaiseSpring.position;
			mat = CreateRotateMatrix(Vector3(1.0F, 0.0F, 0.0F), putdown * -0.5F) * mat;
			mat = CreateRotateMatrix(Vector3(0.0F, 1.0F, 0.0F), putdown * -0.2F) * mat;
			mat = CreateTranslateMatrix(Vector3(0.3F, -0.5F, 0.1F) * putdown) * mat;

			// The mine's own arrival: the clock starts when the
			// raise settles and resets whenever the tool leaves
			// the ready pose - the plate shows itself half a
			// second after the hand is up.
			if (kind == 2) {
				if (readyState <= 0.9999F)
					mineReadyAt = -1.0F;
				else if (mineReadyAt < 0.0F)
					mineReadyAt = time;
			}

			if (readyState > 0.9999F) {
				float bring = Min((readyState - 1.0F) * 2.0F, 1.0F);
				bring = 1.0F - bring;
				bring = 1.0F - bring * bring;

				float pin = 0.0F;
				float side = 0.0F;
				if (cookTime > 0.0001F) {
					pin = Min(cookTime * 8.0F, 2.0F);
					if (pin > 1.0F) {
						side += pin - 1.0F;
						bring -= (pin - 1.0F) * 2.0F;
					}
				}

				// weapon offset, manual adjustment and sway
				Vector3 trans = GetViewOffset(Vector3(-0.3F, 0.7F, 0.2F));
				mat = CreateTranslateMatrix(trans) * mat;

				Matrix4 leftHandMat = mat;
				Matrix4 grenadeMat = mat;
				if (bring < 1.0F) {
					float per = 1.0F - bring;
					leftHandMat = CreateTranslateMatrix(side * 0.5F, per * 0.1F, per * 0.1F) * mat;
					grenadeMat = CreateTranslateMatrix(side * -0.5F, per * -0.2F, 0.0F) * mat;
				}

				// twist when strafing
				grenadeMat = grenadeMat * GetSwingTiltMatrix();
			
				// apply handedness
				if (leftHanded) {
					Matrix4 invertScale = CreateScaleMatrix(Vector3(-1.0F, 1.0F, 1.0F));
					leftHandMat = invertScale * leftHandMat;
					grenadeMat = invertScale * grenadeMat;
				}

				// hands offset
				leftHand = leftHandMat * Vector3(10.0F, 0.0F, 8.0F);
				rightHand = grenadeMat * Vector3(-2.0F, -1.0F, 1.0F);

				// move left hand to grenade pin then move it to the throwing position
				Vector3 pinOffset = leftHandMat * Vector3(2.5F, -0.2F, 0.0F);
				Vector3 throwPos = leftHandMat * Vector3(-0.3F, 0.0F, 4.0F);

				if (pin < 1.0F)
					leftHand = Mix(leftHand, pinOffset, pin);
				else
					leftHand = Mix(pinOffset, throwPos, pin - 1.0F);

				// The mine holds back its half second: the empty
				// hand rises first, the plate lands in the palm
				// when the clock has told its half second.
				if (kind != 2 || time - mineReadyAt >= 0.5F) {
					ModelRenderParam param;
					param.depthHack = true;
					param.matrix = eyeMatrix * grenadeMat *
					  CreateScaleMatrix(heldScale) *
					  CreateTranslateMatrix(holdCenter) * heldTilt;
					renderer.AddModel(heldModel, param);
				}
			} else { // throwing
				float per = Min(readyState * 3.0F, 1.0F);

				// left hand shouldn't be visible
				leftHand = Mix(leftHand, Vector3(0.5F * weapSide, 0.5F, 0.6F), per);

				float p2 = per - 0.6F;
				p2 = 0.9F - p2 * p2 * 2.5F;
				rightHand = Vector3(-0.2F * weapSide, p2, -0.9F + per * 1.8F);
			}
		}

		// The C4's own view: the charge in the right palm, the
		// remote in the left, the hands where the bare hands sit
		// (the fists' skin gives the word), the left arm swung out
		// from the shoulder, the whole rig breathing. The charge
		// rides the throw's own swing and is gone from the hand
		// until the tool is ready again; the remote stays put.
		void AddToSceneC4() {
			// The models load the first time the kind is worn:
			// a game without the loot's pak never builds them.
			if (c4Model is null) {
				@c4Model = renderer.RegisterModel(
				  "Models/Items/C4.kv6");
				@remoteModel = renderer.RegisterModel(
				  "Models/Items/C4Remote.kv6");
			}

			float weapSide = GetWeaponSide();
			bool leftHanded = weapSide < 0.0F;

			// The bare hands' own places, sprint and putdown and
			// all - the fists' skin gives the word here.
			float sprint = baseSprintSpring.position;
			float putdown = baseRaiseSpring.position;
			float per = sprint + putdown - sprint * putdown;

			Vector3 base = GetViewOffset(Vector3(0.1F, 0.6F, 0.32F));
			base.y -= per * 0.35F;
			base.z += per * 0.4F;
			base.x *= 1.0F - per * 0.5F;

			// The idle breath: a slow rise and fall with a slower
			// sway beside it, small enough to read as life and
			// not as motion. time is the base tool's own clock.
			float breath = sin(time * 1.6F);
			base.z += breath * 0.012F;
			base.y += breath * 0.004F;
			base.x += sin(time * 0.7F) * 0.008F;

			Vector3 right = base + Vector3(-0.28F, 0.0F, -0.02F);
			Vector3 left = base + Vector3(0.18F, 0.0F, 0.03F);

			// The left arm's angle: the C++ draws both arms from
			// shoulders fixed at (0.4, 0, 0.25) and bends them
			// wherever the hands report. Swinging the left hand
			// twenty degrees around that shoulder angles the arm
			// out and lifts the hand clear of the body's lines.
			Vector3 shoulder = Vector3(0.4F, 0.0F, 0.25F);
			Vector3 armVec = left - shoulder;
			float armSwing = rad(-20.0F);   // outward, x = left
			left = shoulder + Vector3(
			  armVec.x * cos(armSwing) - armVec.y * sin(armSwing),
			  armVec.x * sin(armSwing) + armVec.y * cos(armSwing),
			  armVec.z);

		// The remote's own place in that hand: its centre
		// in the fist's own grip, not riding the air above
		// it - the fist grips the middle of the case, not
		// its end - and the forearm kept clear of the
		// case: off to the right by half the width it
		// shows, out from the screen by the depth it
		// shows, the yaw's own projection of its 4x8 case
		// in model units at the tool's own 0.033 scale.
			Vector3 remote = left + Vector3(
			  -1.0F * 0.033F - 4.1F * 0.033F,
			  0.5F * 0.033F, -8.0F * 0.033F);
			Matrix4 remoteYaw = CreateRotateMatrix(
			  Vector3(0.0F, 0.0F, 1.0F), rad(220.0F));

			ModelRenderParam param;
			param.depthHack = true;

			Matrix4 tilt = GetSwingTiltMatrix();

			if (readyState > 0.9999F) {
				// The charge waits in the right palm, the remote
				// in the left, both tipped with the view's sway.
				// The charge draws at its own factor of the
				// tool's own scale, lifted half its height.
				Matrix4 chargeMat = CreateTranslateMatrix(right) *
				  CreateScaleMatrix(0.033F * 0.6F) *
				  CreateTranslateMatrix(Vector3(2.0F, 2.0F, -6.0F)) * tilt;
				Matrix4 remoteMat = CreateTranslateMatrix(remote) *
				  remoteYaw * CreateScaleMatrix(0.033F) *
				  CreateTranslateMatrix(Vector3(-2.5F, 0.0F, 4.0F)) * tilt;

				if (leftHanded) {
					Matrix4 invertScale =
					  CreateScaleMatrix(Vector3(-1.0F, 1.0F, 1.0F));
					chargeMat = invertScale * chargeMat;
					remoteMat = invertScale * remoteMat;
				}

				// The pack empty, the right palm stays bare:
				// only the remote answers for the charges in
				// the field.
				if (GrenadeC4Count() > 0) {
					param.matrix = eyeMatrix * chargeMat;
					renderer.AddModel(c4Model, param);
				}
				param.matrix = eyeMatrix * remoteMat;
				renderer.AddModel(remoteModel, param);
			} else {
				// The throw: the charge rides the grenade's own
				// swing, gone from the hand; the remote stays.
				float tper = Min(readyState * 3.0F, 1.0F);
				float p2 = tper - 0.6F;
				p2 = 0.9F - p2 * p2 * 2.5F;
				right = Vector3(-0.2F * weapSide, p2,
				  -0.9F + tper * 1.8F);

				Matrix4 remoteMat = CreateTranslateMatrix(remote) *
				  remoteYaw * CreateScaleMatrix(0.033F) *
				  CreateTranslateMatrix(Vector3(-2.5F, 0.0F, 4.0F)) * tilt;

				if (leftHanded) {
					Matrix4 invertScale =
					  CreateScaleMatrix(Vector3(-1.0F, 1.0F, 1.0F));
					remoteMat = invertScale * remoteMat;
				}

				param.matrix = eyeMatrix * remoteMat;
				renderer.AddModel(remoteModel, param);
			}

			leftHand = left;
			rightHand = right;
		}
	}

}
