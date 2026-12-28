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
 along with OpenSpades.  If not, see <http://www.gnu.org/licenses/>.
 
 */
 
 namespace spades {
	class AUGTorqueRifleSkin: 
	IToolSkin, IViewToolSkin, IWeaponSkin,
	BasicViewWeapon {
		
		private AudioDevice@ audioDevice;
		private Model@ gunModel;
		private Model@ magazineModel;

		// Live scale and offsets; defaults match the validated AUG setup.
		private ConfigItem cg_augScale("cg_augScale", "0.009");
		private ConfigItem cg_augMagX("cg_augMagX", "0.0");
		private ConfigItem cg_augMagY("cg_augMagY", "14.0");
		private ConfigItem cg_augMagZ("cg_augMagZ", "1.35");
		private ConfigItem cg_augPosX("cg_augPosX", "0.0");
		private ConfigItem cg_augPosY("cg_augPosY", "-0.34");
		private ConfigItem cg_augPosZ("cg_augPosZ", "0.045");
		private ConfigItem cg_augRightHandX("cg_augRightHandX", "-10.0");
		private ConfigItem cg_augRightHandY("cg_augRightHandY", "-25.0");
		private ConfigItem cg_augRightHandZ("cg_augRightHandZ", "35.0");
		private ConfigItem cg_augRightHandReloadX("cg_augRightHandReloadX", "-15.0");
		private ConfigItem cg_augRightHandReloadY("cg_augRightHandReloadY", "-15.0");
		private ConfigItem cg_augRightHandReloadZ("cg_augRightHandReloadZ", "-15.0");
		// Random target roll and smooth blend for the current reload.
		private bool reloadTiltActive = false;
		private float reloadTiltAngle = 65.0F;
		private float reloadTiltBlend = 0.0F;
		private float reloadPositionBlend = 0.0F;
		
		private AudioChunk@ fireSound;
		private AudioChunk@ reloadSound;

		// attachment points, in model voxels, scaled by cg_augScale
		private Vector3 muzzleAttachment = Vector3(-1.0F, 111.5F, -5.83F);
		private Vector3 caseEjectAttachment = Vector3(2.5F, -35.0F, -5.0F);
		private Vector3 charmAttachment = Vector3(2.9F, 7.5F, -1.5F);
		private Vector3 reloadLeftHandRest = Vector3(1.0F, 8.0F, 20.0F);
		private Vector3 reloadMagazineGrabOffset = Vector3(0.0F, -18.5F, 5.0F);
		private float reloadMagazineExitDistance = 120.0F;
		private float reloadMagazineLockOffset = 6.0F;
		
		AUGTorqueRifleSkin(Renderer@ r, AudioDevice@ dev){
			super(r);
			@audioDevice = dev;
			@gunModel = renderer.RegisterModel(WeaponDressPath(0, "Models/Weapons/Rifle/WeaponNoMagazine.kv6"));
			@magazineModel = renderer.RegisterModel(WeaponDressPath(0, "Models/Weapons/Rifle/Magazine.kv6"));
				
			@fireSound = dev.RegisterSound(WeaponDressPath(0, "Sounds/Weapons/Rifle/FireLocal.opus"));
			@reloadSound = dev.RegisterSound(WeaponDressPath(0, "Sounds/Weapons/Rifle/ReloadLocal.opus"));

			@scopeImage = renderer.RegisterImage(WeaponDressPath(0, "Gfx/Weapons/AUG/Scope.png")); // drawn when cg_pngScope is on
			charmRaiseSpring.position = 1;
		}
		
		void Update(float dt) {
			BasicViewWeapon::Update(dt);

			if (IsReloading && !reloadTiltActive) {
				reloadTiltAngle = 45.0F + GetRandom() * 40.0F;
				reloadTiltBlend = 0.0F;
				reloadPositionBlend = 0.0F;
			}
			reloadTiltActive = IsReloading;

			if (IsReloading) {
				reloadTiltBlend = Clamp(reloadTiltBlend + dt * 8.0F, 0.0F, 1.0F);
				// Ease the forward move over about 0.33 s instead of snapping.
				reloadPositionBlend = Clamp(reloadPositionBlend + dt * 3.0F, 0.0F, 1.0F);
			} else {
				reloadTiltBlend = Clamp(reloadTiltBlend - dt * 8.0F, 0.0F, 1.0F);
				reloadPositionBlend = Clamp(reloadPositionBlend - dt * 3.0F, 0.0F, 1.0F);
			}

			charmSprintSpring.desired = SprintState;
			charmRaiseSpring.desired = 1.0F - RaiseState;
		}
		
		void WeaponFired(){
			BasicViewWeapon::WeaponFired();
			
			if(!IsMuted){
				Vector3 origin = Vector3(0.4f, -0.3f, 0.5f);
				AudioParam param;
				param.volume = 8.f;
				audioDevice.PlayLocal(fireSound, origin, param);
			}

			charmHorizontalSwingSpring.velocity += (GetRandom() * 2 - 1) * 0.1F;
			charmVerticalSwingSpring.velocity += 0.3F;
		}
		
		void ReloadingWeapon() {
			if(!IsMuted){
				Vector3 origin = Vector3(0.4f, -0.3f, 0.5f);
				AudioParam param;
				param.volume = 0.2f;
				audioDevice.PlayLocal(reloadSound, origin, param);
			}

			charmHorizontalSwingSpring.velocity += 0.1F;
			charmVerticalSwingSpring.velocity += 0.1F;
		}

		Vector3 GetWeaponPositionOffset() {
			return Vector3(cg_augPosX.FloatValue, cg_augPosY.FloatValue, cg_augPosZ.FloatValue);
		}

		float GetReloadPositionWeight() {
			// A separate, slower blend softens the forward move and its return.
			return SmoothStep(reloadPositionBlend);
		}

		Vector3 GetReloadPositionOffset() {
			return Vector3(0.0F, -cg_augPosY.FloatValue * GetReloadPositionWeight() * 0.75F, 0.0F);
		}

		Matrix4 GetAUGViewWeaponMatrix() {
			return GetViewWeaponMatrix() * CreateTranslateMatrix(GetWeaponPositionOffset() + GetReloadPositionOffset());
		}

		// IWeaponSkin3 (override BasicViewWeapon::{get_MuzzlePosition, get_CaseEjectPosition})
		Vector3 MuzzlePosition { get { return GetAUGViewWeaponMatrix() * (muzzleAttachment * cg_augScale.FloatValue); } }
		Vector3 CaseEjectPosition { get { return GetAUGViewWeaponMatrix() * (caseEjectAttachment * cg_augScale.FloatValue); } }
		
		float GetZPos() {
			// the scope's axis (z = -20 voxels, drawn at 0.010) is on the eye line when aiming
			return 0.2f;
		}
		
		void Draw2D() {
			if (AimDownSightStateSmooth <= 0.99F) {
				BasicViewWeapon::Draw2D();
				return;
			}

			// The AUG always uses its own dressed PNG scope at full aim.
			float sw = renderer.ScreenWidth;
			float sh = renderer.ScreenHeight;
			Vector2 imgSize = Vector2(scopeImage.Width, scopeImage.Height);
			imgSize *= Max(1.0F, sw / 800.0F);
			imgSize *= Min(1.0F, sh / 600.0F);

			if (cg_scopeDynamic.BoolValue)
				imgSize *= Max(Mix(1.25F, 1.0F, readyState), 1.0F);

			Vector2 imgPos = Vector2(sw, sh) * 0.5F - (imgSize * 0.5F);
			float alpha = Clamp(cg_scopeAlpha.IntValue, 0, 255) / 255.0F;
			renderer.ColorNP = Vector4(1.0F, 1.0F, 1.0F, alpha);
			renderer.DrawImage(scopeImage, AABB2(imgPos.x, imgPos.y, imgSize.x, imgSize.y));
		}

		void AddToScene() {
			if (AimDownSightStateSmooth > 0.99F) {
				LeftHandPosition = Vector3(0.0F, 0.0F, 0.0F);
				RightHandPosition = Vector3(0.0F, 0.0F, 0.0F);
				return;
			}
			
			Matrix4 mat = CreateScaleMatrix(cg_augScale.FloatValue);
			mat = GetAUGViewWeaponMatrix() * mat;
			Matrix4 handMat = CreateScaleMatrix(cg_augScale.FloatValue);
			Matrix4 rightHandMat = CreateScaleMatrix(cg_augScale.FloatValue);
			// Keep the idle hand frame and follow only the reload delta.
			handMat = GetViewWeaponMatrix() * CreateTranslateMatrix(GetReloadPositionOffset()) * handMat;
			// Follow the full reload translation with the right hand.
			rightHandMat = GetViewWeaponMatrix() * CreateTranslateMatrix(GetReloadPositionOffset()) * rightHandMat;
			
			bool reloading = IsReloading;
			float tiltWeight = SmoothStep(reloadTiltBlend);
			Matrix4 reloadTiltMatrix = CreateRotateMatrix(
				Vector3(0.0F, 1.0F, 0.0F), rad(reloadTiltAngle) * tiltWeight);
			mat *= reloadTiltMatrix;
			handMat *= reloadTiltMatrix;
			rightHandMat *= reloadTiltMatrix;
			Vector3 leftHand = handMat * reloadLeftHandRest;
			Vector3 rightHandReloadOffset = Vector3(
				cg_augRightHandReloadX.FloatValue,
				cg_augRightHandReloadY.FloatValue,
				cg_augRightHandReloadZ.FloatValue) * GetReloadPositionWeight();
			Vector3 rightHandGrip = Vector3(
				cg_augRightHandX.FloatValue, cg_augRightHandY.FloatValue,
				cg_augRightHandZ.FloatValue) + rightHandReloadOffset;
			Vector3 rightHand = rightHandMat * rightHandGrip;
			
			ModelRenderParam param;
			param.matrix = eyeMatrix * mat;
			param.depthHack = true;
			renderer.AddModel(gunModel, param);

			// draw charms
			if (cg_weaponCharms.BoolValue) {
				Vector3 charmRot(0.0F, 0.0F, 0.0F);

				// add sway spring
				charmRot.x -= 50.0F * charmVerticalSwingSpring.position;	// pitch
				charmRot.y += 30.0F * charmHorizontalSwingSpring.position;	// yaw
				charmRot.z += 20.0F * charmHorizontalSwingSpring.position;	// roll

				// add sprint/raise spring
				charmRot += Vector3(-0.5F, -0.2F, -0.2F) * charmSprintSpring.position;
				charmRot += Vector3(0.7F, 0.5F, 0.1F) * charmRaiseSpring.position;

				// tilt backward/forward based on camera pitch
				Vector3 front = eyeMatrix.GetAxis(1);
				charmRot.x -= asin(front.z) * 0.85F;

				// avoid clipping into the weapon
				charmRot.y = abs(charmRot.y);

				ModelRenderParam charmParam;
				charmParam.depthHack = true;

				// rainbow color
				charmParam.customColor = HSV(time * 0.05F, 0.5F, 1.0F);

				// draw base, scaled to the stock charm size (0.1 at 0.033)
				charmParam.matrix = eyeMatrix * mat
					* CreateTranslateMatrix(charmAttachment)
					* CreateScaleMatrix(0.0033F / cg_augScale.FloatValue);
				renderer.AddModel(charmBaseModel, charmParam);

				charmParam.matrix = charmParam.matrix
					* CreateTranslateMatrix(-0.75F, -1.0F, 1.25F)
					* CreateEulerAnglesMatrix(charmRot)
					* CreateEulerAnglesMatrix(Vector3(rad(90.0F), 0, rad(-90.0F)));
				renderer.AddModel(charmModel, charmParam);
			}
			
			// Bullpup magazine/reload action: the left hand works the rear magazine.
			Vector3 magazineOffset = Vector3(
				cg_augMagX.FloatValue, cg_augMagY.FloatValue,
				cg_augMagZ.FloatValue);
			Matrix4 magazineMatrix = mat * CreateTranslateMatrix(magazineOffset);
			float p = Clamp(ReloadProgress, 0.0F, 1.0F);
			float magazineDrop = 0.0F;

			if (reloading) {
				if (p < 0.12F) {
					// Reach back from the foregrip to the bullpup magazine.
					float per = SmoothStep(p / 0.12F);
					leftHand = Mix(leftHand, magazineMatrix * reloadMagazineGrabOffset, per);
				} else if (p < 0.32F) {
					// Pull the magazine down and out of view.
					float per = (p - 0.12F) / 0.20F;
					magazineDrop = reloadMagazineExitDistance * per * per;
				} else if (p < 0.40F) {
					// Brief pause while the magazine is offscreen.
					magazineDrop = reloadMagazineExitDistance;
				} else if (p < 0.60F) {
					// Bring a fresh magazine back from below.
					float per = SmoothStep((p - 0.40F) / 0.20F);
					magazineDrop = Mix(reloadMagazineExitDistance, reloadMagazineLockOffset, per);
				} else if (p < 0.70F) {
					// Seat and lock the magazine.
					float per = SmoothStep((p - 0.60F) / 0.10F);
					magazineDrop = Mix(reloadMagazineLockOffset, 0.0F, per);
				} else if (p < 0.88F) {
					// Return the left hand to its firing position.
					float per = SmoothStep((p - 0.70F) / 0.18F);
					leftHand = Mix(magazineMatrix * reloadMagazineGrabOffset, leftHand, per);
				}

				if (p >= 0.12F && p < 0.70F) {
					magazineMatrix *= CreateTranslateMatrix(0.0F, 0.0F, magazineDrop);
					leftHand = magazineMatrix * reloadMagazineGrabOffset;
				}
			}

			param.matrix = eyeMatrix * magazineMatrix;
			renderer.AddModel(magazineModel, param);
			
			LeftHandPosition = leftHand;
			RightHandPosition = rightHand;
		}
		
	}
	
	IWeaponSkin@ CreateAUGTorqueViewRifleSkin(Renderer@ r, AudioDevice@ dev) {
		return AUGTorqueRifleSkin(r, dev);
	}
}
