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
	class AUGTorqueSMGSkin: 
	IToolSkin, IViewToolSkin, IWeaponSkin,
	BasicViewWeapon {
		
		private AudioDevice@ audioDevice;
		private Model@ gunModel;
		private Model@ magazineModel;

		// Live X offsets; the validated Y/Z seats are frozen below.
		private ConfigItem cg_augMagX("cg_augMagX", "0.0");
		private ConfigItem cg_augPosX("cg_augPosX", "0.0");
		private ConfigItem cg_augPosZ("cg_augPosZ", "0.0");
		private float augFiringPosY = -0.63F;
		private float augMagazineY = 30.0F;
		private float augMagazineZ = 5.0F;
		// Random target roll and smooth blend for the current reload.
		private bool reloadTiltActive = false;
		private float reloadTiltAngle = 65.0F;
		private float reloadTiltBlend = 0.0F;
		
		private AudioChunk@ fireSound;
		private AudioChunk@ reloadSound;

		// attachment points, in model voxels (the model is drawn at scale 0.010)
		private float modelScale = 0.010F;
		private Vector3 muzzleAttachment = Vector3(-1.0F, 111.5F, -5.83F);
		private Vector3 caseEjectAttachment = Vector3(2.5F, -35.0F, -5.0F);
		private Vector3 charmAttachment = Vector3(2.9F, 7.5F, -1.5F);
		private Vector3 reloadLeftHandRest = Vector3(1.0F, 8.0F, 20.0F);
		private Vector3 reloadRightHandGrip = Vector3(-13.0F, -20.0F, 30.0F);
		private Vector3 reloadMagazineGrabOffset = Vector3(0.0F, -2.0F, 5.0F);
		private float reloadMagazineExitDistance = 120.0F;
		private float reloadMagazineLockOffset = 6.0F;
		
		AUGTorqueSMGSkin(Renderer@ r, AudioDevice@ dev){
			super(r);
			@audioDevice = dev;
			@gunModel = renderer.RegisterModel(WeaponDressPath(1, "Models/Weapons/SMG/WeaponNoMagazine.kv6"));
			@magazineModel = renderer.RegisterModel(WeaponDressPath(1, "Models/Weapons/SMG/Magazine.kv6"));
				
			@fireSound = dev.RegisterSound(WeaponDressPath(1, "Sounds/Weapons/SMG/FireLocal.opus"));
			@reloadSound = dev.RegisterSound(WeaponDressPath(1, "Sounds/Weapons/SMG/ReloadLocal.opus"));

			@scopeImage = renderer.RegisterImage(WeaponDressPath(1, "Gfx/Weapons/AUG/Scope.png")); // drawn when cg_pngScope is on
			charmRaiseSpring.position = 1;
		}
		
		void Update(float dt) {
			BasicViewWeapon::Update(dt);

			if (IsReloading && !reloadTiltActive) {
				reloadTiltAngle = 45.0F + GetRandom() * 40.0F;
				reloadTiltBlend = 0.0F;
			}
			reloadTiltActive = IsReloading;

			if (IsReloading) {
				reloadTiltBlend = Clamp(reloadTiltBlend + dt * 8.0F, 0.0F, 1.0F);
			} else {
				reloadTiltBlend = Clamp(reloadTiltBlend - dt * 8.0F, 0.0F, 1.0F);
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
			return Vector3(cg_augPosX.FloatValue, augFiringPosY, cg_augPosZ.FloatValue);
		}

		float GetReloadPositionWeight() {
			// Share one blend so the weapon and hands return without bouncing.
			return SmoothStep(reloadTiltBlend);
		}

		Vector3 GetReloadPositionOffset() {
			return Vector3(0.0F, -augFiringPosY * GetReloadPositionWeight(), 0.0F);
		}

		Matrix4 GetAUGViewWeaponMatrix() {
			return GetViewWeaponMatrix() * CreateTranslateMatrix(GetWeaponPositionOffset() + GetReloadPositionOffset());
		}

		// IWeaponSkin3 (override BasicViewWeapon::{get_MuzzlePosition, get_CaseEjectPosition})
		Vector3 MuzzlePosition { get { return GetAUGViewWeaponMatrix() * (muzzleAttachment * modelScale); } }
		Vector3 CaseEjectPosition { get { return GetAUGViewWeaponMatrix() * (caseEjectAttachment * modelScale); } }
		
		float GetZPos() {
			// the scope's axis (z = -20 voxels, drawn at 0.010) is on the eye line when aiming
			return 0.2f;
		}
		
		void AddToScene() {
			if (cg_pngScope.BoolValue and AimDownSightStateSmooth > 0.99F) {
				LeftHandPosition = Vector3(0.0F, 0.0F, 0.0F);
				RightHandPosition = Vector3(0.0F, 0.0F, 0.0F);
				return;
			}
			
			Matrix4 mat = CreateScaleMatrix(modelScale);
			mat = GetAUGViewWeaponMatrix() * mat;
			Matrix4 handMat = CreateScaleMatrix(modelScale);
			// Attached hands follow the complete weapon during reload.
			handMat = GetAUGViewWeaponMatrix() * handMat;
			Matrix4 defaultHandMat = CreateScaleMatrix(modelScale);
			// Idle hands keep their original default positions.
			defaultHandMat = GetViewWeaponMatrix() * defaultHandMat;
			
			bool reloading = IsReloading;
			float tiltWeight = SmoothStep(reloadTiltBlend);
			float handAttachWeight = GetReloadPositionWeight();
			Matrix4 reloadTiltMatrix = CreateRotateMatrix(
				Vector3(0.0F, 1.0F, 0.0F), rad(reloadTiltAngle) * tiltWeight);
			mat *= reloadTiltMatrix;
			handMat *= reloadTiltMatrix;
			Vector3 defaultLeftHand = defaultHandMat * reloadLeftHandRest;
			Vector3 defaultRightHand = defaultHandMat * reloadRightHandGrip;
			Vector3 leftHand = handMat * reloadLeftHandRest;
			Vector3 rightHand = handMat * reloadRightHandGrip;
			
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
					* CreateScaleMatrix(0.0033F / modelScale);
				renderer.AddModel(charmBaseModel, charmParam);

				charmParam.matrix = charmParam.matrix
					* CreateTranslateMatrix(-0.75F, -1.0F, 1.25F)
					* CreateEulerAnglesMatrix(charmRot)
					* CreateEulerAnglesMatrix(Vector3(rad(90.0F), 0, rad(-90.0F)));
				renderer.AddModel(charmModel, charmParam);
			}
			
			// Bullpup magazine/reload action: the left hand works the rear magazine.
			Vector3 magazineOffset = Vector3(
				cg_augMagX.FloatValue, augMagazineY, augMagazineZ);
			Matrix4 magazineMatrix = mat * CreateTranslateMatrix(magazineOffset);
			Matrix4 handMagazineMatrix = handMat * CreateTranslateMatrix(magazineOffset);
			float p = Clamp(ReloadProgress, 0.0F, 1.0F);
			float magazineDrop = 0.0F;

			if (reloading) {
				if (p < 0.12F) {
					// Reach back from the foregrip to the bullpup magazine.
					float per = SmoothStep(p / 0.12F);
					leftHand = Mix(leftHand, handMagazineMatrix * reloadMagazineGrabOffset, per);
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
					leftHand = Mix(handMagazineMatrix * reloadMagazineGrabOffset, leftHand, per);
				}

				if (p >= 0.12F && p < 0.70F) {
					magazineMatrix *= CreateTranslateMatrix(0.0F, 0.0F, magazineDrop);
					handMagazineMatrix *= CreateTranslateMatrix(0.0F, 0.0F, magazineDrop);
					leftHand = handMagazineMatrix * reloadMagazineGrabOffset;
				}
			}

			param.matrix = eyeMatrix * magazineMatrix;
			renderer.AddModel(magazineModel, param);
			
			LeftHandPosition = Mix(defaultLeftHand, leftHand, handAttachWeight);
			RightHandPosition = Mix(defaultRightHand, rightHand, handAttachWeight);
		}
		
	}
	
	IWeaponSkin@ CreateAUGTorqueViewSMGSkin(Renderer@ r, AudioDevice@ dev) {
		return AUGTorqueSMGSkin(r, dev);
	}
}
