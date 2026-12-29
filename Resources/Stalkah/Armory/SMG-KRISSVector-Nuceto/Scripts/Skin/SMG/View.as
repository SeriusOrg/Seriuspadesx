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

 namespace spades {
	class KRISSVectorSMGSkin : BasicViewWeapon {
		private AudioDevice@ audioDevice;
		private Model@ gunModel1;
		private Model@ gunModel2;
		private Model@ magazineModel;

		// Live first-person transform. Scale is the final gun-model scale.
		private ConfigItem cg_krissScale("cg_krissScale", "0.0033");
		private ConfigItem cg_krissPosX("cg_krissPosX", "0.0");
		private ConfigItem cg_krissPosY("cg_krissPosY", "0.0");
		private ConfigItem cg_krissPosZ("cg_krissPosZ", "0.0");
		private ConfigItem cg_krissIronPosX("cg_krissIronPosX", "0.0");
		private ConfigItem cg_krissIronPosY("cg_krissIronPosY", "0.0");
		private ConfigItem cg_krissIronPosZ("cg_krissIronPosZ", "0.0");
		// Live magazine seat relative to the gun body, in model voxels.
		// Default seat: X=0, Y=50, Z=50.
		private ConfigItem cg_krissMagX("cg_krissMagX", "0.0");
		private ConfigItem cg_krissMagY("cg_krissMagY", "50.0");
		private ConfigItem cg_krissMagZ("cg_krissMagZ", "50.0");
		private Vector3 muzzleAttachment = Vector3(0.0F, 125.75758F, -60.30303F);
		// MP5K-style reload springs and events.
		private ViewWeaponSpring reloadPitchSpring = ViewWeaponSpring(150, 12, 0);
		private ViewWeaponSpring reloadRollSpring = ViewWeaponSpring(150, 16, 0);
		private ViewWeaponSpring ZPitchSpring = ViewWeaponSpring(150, 16, 0);
		private ViewWeaponSpring reloadOffsetSpring = ViewWeaponSpring(150, 12, 0);
		private ViewWeaponEvent magazineTouched = ViewWeaponEvent();
		private ViewWeaponEvent magazineRemoved = ViewWeaponEvent();
		private ViewWeaponEvent magazineInserted = ViewWeaponEvent();
		private ViewWeaponEvent chargingHandlePulled = ViewWeaponEvent();
		private ViewWeaponEvent Slap = ViewWeaponEvent();

		private AudioChunk@[] fireSounds(4);
		private AudioChunk@ fireFarSound;
		private AudioChunk@ fireStereoSound;
		private AudioChunk@ reloadSound;
		
		// A bunch of states.
		private double lastSprintState = 0;
		private double lastRaiseState = 0;

		KRISSVectorSMGSkin(Renderer@ r, AudioDevice@ dev){
			super(r);
			@audioDevice = dev;
			@gunModel1 = renderer.RegisterModel(WeaponDressPath(1, "Models/Weapons/SMG/1.kv6"));
			@gunModel2 = renderer.RegisterModel(WeaponDressPath(1, "Models/Weapons/SMG/2.kv6"));
			@magazineModel = renderer.RegisterModel(WeaponDressPath(1, "Models/Weapons/SMG/Magazine.kv6"));

			@fireSounds[0] = dev.RegisterSound(WeaponDressPath(1, "Sounds/Weapons/SMG/V2Local1.opus"));
			@fireSounds[1] = dev.RegisterSound(WeaponDressPath(1, "Sounds/Weapons/SMG/V2Local2.opus"));
			@fireSounds[2] = dev.RegisterSound(WeaponDressPath(1, "Sounds/Weapons/SMG/V2Local3.opus"));
			@fireSounds[3] = dev.RegisterSound(WeaponDressPath(1, "Sounds/Weapons/SMG/V2Local4.opus"));
			@fireFarSound = dev.RegisterSound(WeaponDressPath(1, "Sounds/Weapons/SMG/FireFar.opus"));
			@fireStereoSound = dev.RegisterSound(WeaponDressPath(1, "Sounds/Weapons/SMG/FireStereo.opus"));
			@reloadSound = dev.RegisterSound(WeaponDressPath(1, "Sounds/Weapons/SMG/ReloadLocal.opus"));
				
			@scopeImage = renderer.RegisterImage(WeaponDressPath(1, "Gfx/SMG.png"));

			// initial raise spring
			charmRaiseSpring.position = 1;
		}

		void Update(float dt) {
			BasicViewWeapon::Update(dt);

			reloadPitchSpring.Update(dt);
			reloadRollSpring.Update(dt);
			ZPitchSpring.Update(dt);
			reloadOffsetSpring.Update(dt);

			bool isSprinting = sprintState >= 1 or sprintState > lastSprintState;
			bool isRaised = raiseState >= 1 or raiseState > lastRaiseState;

			charmSprintSpring.desired = isSprinting ? 1 : 0;
			charmRaiseSpring.desired = isRaised ? 0 : 1;

			lastSprintState = sprintState;
			lastRaiseState = raiseState;
		}

		void WeaponFired(){
			BasicViewWeapon::WeaponFired();

			if(!IsMuted){
				Vector3 origin = Vector3(0.4f, -0.3f, 0.5f);
				AudioParam param;
				param.volume = 8.f;
				audioDevice.PlayLocal(fireSounds[GetRandom(fireSounds.length)], origin, param);
			}
			
			charmHorizontalSwingSpring.velocity += (GetRandom() * 2 - 1) * 0.1F;
			charmVerticalSwingSpring.velocity += 0.3F;
		}

		void ReloadingWeapon() {
			magazineTouched.Reset();
			magazineRemoved.Reset();
			magazineInserted.Reset();
			chargingHandlePulled.Reset();
			Slap.Reset();

			if(!IsMuted){
				Vector3 origin = Vector3(0.4f, -0.3f, 0.5f);
				AudioParam param;
				param.volume = 0.2f;
				audioDevice.PlayLocal(reloadSound, origin, param);
			}

			charmHorizontalSwingSpring.velocity += 0.1F;
			charmVerticalSwingSpring.velocity += 0.1F;
		}

		Matrix4 AdjustToReload(Matrix4 mat) {
			if (reloadProgress < 0.25) {
				reloadPitchSpring.desired = 0;
				reloadRollSpring.desired = 0;
				charmVerticalSwingSpring.desired = 0;
			} else if (reloadProgress < 0.70) {
				reloadPitchSpring.desired = 0.5;
				reloadRollSpring.desired = 0.4;
				charmVerticalSwingSpring.desired = -0.01F;
			} else {
				reloadPitchSpring.desired = 0;
				reloadRollSpring.desired = 0;
				charmVerticalSwingSpring.desired = 0;
			}

			if (magazineTouched.WasActivated()) {
				magazineTouched.Acknowledge();
				reloadPitchSpring.velocity = 4;
			}

			if (magazineRemoved.WasActivated()) {
				magazineRemoved.Acknowledge();
				reloadPitchSpring.velocity = -2;
				charmVerticalSwingSpring.velocity += 0.1F;
			}

			if (magazineInserted.WasActivated()) {
				magazineInserted.Acknowledge();
				reloadPitchSpring.velocity = 4;
				charmVerticalSwingSpring.velocity += 0.1F;
			}

			if (chargingHandlePulled.WasActivated()) {
				chargingHandlePulled.Acknowledge();
				reloadPitchSpring.velocity = 1;
				ZPitchSpring.velocity = 1.5;
				reloadOffsetSpring.velocity = 0.5;
				charmVerticalSwingSpring.velocity += 0.2F;
			}

			if(reloadProgress > 0.82){
				Slap.Activate();
			}

			if (Slap.WasActivated()) {
				Slap.Acknowledge();
				reloadPitchSpring.velocity = -2;
				ZPitchSpring.velocity = -1.5;
				charmHorizontalSwingSpring.velocity += 0.1F;
				charmVerticalSwingSpring.velocity += 0.2F;
			}

			mat *= CreateEulerAnglesMatrix(Vector3(0.0, 0.6, 0.0) * reloadRollSpring.position);
			mat *= CreateEulerAnglesMatrix(Vector3(-1.0, 0.0, 0.0) * reloadPitchSpring.position);
			mat *= CreateEulerAnglesMatrix(Vector3(0.0, 0.0, -1.0) * ZPitchSpring.position);
			mat *= CreateTranslateMatrix(Vector3(0.0, -1, 0) * reloadOffsetSpring.position);
			return mat;
		}

		Matrix4 GetKrissViewWeaponMatrix() {
			Matrix4 mat = AdjustToReload(GetViewWeaponMatrix());
			Vector3 offset = Vector3(
				cg_krissPosX.FloatValue, cg_krissPosY.FloatValue, cg_krissPosZ.FloatValue);
			offset += Vector3(
				cg_krissIronPosX.FloatValue, cg_krissIronPosY.FloatValue,
				cg_krissIronPosZ.FloatValue) * AimDownSightStateSmooth;
			mat = mat * CreateTranslateMatrix(offset);
			return mat;
		}

		Matrix4 GetKrissGunMatrix() {
			return GetKrissViewWeaponMatrix()
				* CreateTranslateMatrix(0.f, -0.165f, 0.099f)
				* CreateScaleMatrix(cg_krissScale.FloatValue);
		}

		Vector3 GetMagazineBaseOffset() {
			return Vector3(cg_krissMagX.FloatValue, cg_krissMagY.FloatValue, cg_krissMagZ.FloatValue);
		}

		Vector3 GetMagazineOffset() {
			Vector3 magazineAttachment = GetMagazineBaseOffset();
			Vector3 removedOffset = Vector3(0.0F, -120.0F, 140.0F);
			if (reloadProgress < 0.30) {
				return magazineAttachment;
			} else if (reloadProgress < 0.35) {
				magazineRemoved.Activate();
				return Mix(magazineAttachment, magazineAttachment + removedOffset,
					SmoothStep(Min(1.0, (reloadProgress - 0.30) / 0.10)));
			} else if (reloadProgress < 0.50) {
				return magazineAttachment + removedOffset;
			} else if (reloadProgress < 0.60) {
				return Mix(magazineAttachment + removedOffset, magazineAttachment,
					SmoothStep(Min(1.0, (reloadProgress - 0.50) / 0.10)));
			} else {
				magazineInserted.Activate();
				return magazineAttachment;
			}
		}

		Vector3 GetMagazineHandOffset() {
			Vector3 baseOffset = GetMagazineBaseOffset();
			return GetMagazineOffset() / 2 + baseOffset / 2 + Vector3(0.0F, 0.0F, 4.0F);
		}

		Vector3 GetLeftHandOffset() {
			Vector3 leftHandDefaultOffset = Vector3(10.0F, 110.0F, -10.0F);
			Vector3 chargingHandle = Vector3(10.0F, 110.0F, -70.0F);
			Vector3 chargingHandleBack = Vector3(10.0F, 140.0F, -90.0F);
			Vector3 magazinePos = Vector3(50.0F, -50.0F, 10.0F);
			Vector3 slapUp = chargingHandle;
			Vector3 slapDown = chargingHandleBack;

			if (reloadProgress < 0.10) {
				return Mix(leftHandDefaultOffset, chargingHandle,
					SmoothStep(Min(1.0, reloadProgress / 0.10)));
			} else if (reloadProgress < 0.20) {
				chargingHandlePulled.Activate();
				return Mix(chargingHandle, chargingHandleBack,
					SmoothStep(Min(1.0, (reloadProgress - 0.10) / 0.10)));
			} else if (reloadProgress < 0.30) {
				return Mix(chargingHandleBack, magazinePos,
					SmoothStep(Min(1.0, (reloadProgress - 0.20) / 0.05)));
			} else if (reloadProgress < 0.35) {
				return Mix(magazinePos, GetMagazineHandOffset(),
					SmoothStep(Min(1.0, (reloadProgress - 0.30) / 0.10)));
			} else if (reloadProgress < 0.70) {
				magazineTouched.Activate();
				return GetMagazineHandOffset();
			} else if (reloadProgress < 0.80) {
				return Mix(GetMagazineHandOffset(), slapUp,
					SmoothStep(Min(1.0, (reloadProgress - 0.70) / 0.10)));
			} else if (reloadProgress < 0.85) {
				return Mix(slapUp, slapDown,
					SmoothStep(Min(1.0, (reloadProgress - 0.80) / 0.05)));
			} else if (reloadProgress < 0.95) {
				return Mix(slapDown, leftHandDefaultOffset,
					SmoothStep(Min(1.0, (reloadProgress - 0.85) / 0.10)));
			} else {
				return leftHandDefaultOffset;
			}
		}

		Vector3 GetRightHandOffset() {
			// Half the 18-voxel body width; -X moves the hand right.
			// Fixed during reload so the hand never covers the magazine.
			return Vector3(-9.0F, -30.0F, -10.0F);
		}

		float GetZPos() {
			return 0.2f - AimDownSightStateSmooth * 0.038f;
		}

		void Draw2D() {
			// Draw the red dot only for model-visible iron sights.
			if (not cg_pngScope.BoolValue and AimDownSightStateSmooth > 0.99F) {
				float sw = renderer.ScreenWidth;
				float sh = renderer.ScreenHeight;

				float size = 2.0F * (sh / 480.0F);
				float x = (sw * 0.5F) - (size * 0.5F);
				float y = (sh * 0.5F) - (size * 0.5F);

				renderer.ColorNP = Vector4(1.0F, 0.0F, 0.0F, 1.0F);
				renderer.DrawFilledRect(x, y, x + size, y + size);
				return;
			}
			
			BasicViewWeapon::Draw2D();
		}

		// IWeaponSkin3 (override BasicViewWeapon::{get_MuzzlePosition, get_CaseEjectPosition})
		Vector3 MuzzlePosition { get { return GetKrissGunMatrix() * muzzleAttachment; } }

		void AddToScene() {
			if (cg_pngScope.BoolValue and AimDownSightStateSmooth > 0.99F) {
				LeftHandPosition = Vector3(0.0F, 0.0F, 0.0F);
				RightHandPosition = Vector3(0.0F, 0.0F, 0.0F);
				return;
			}
			
			Matrix4 gunMatrix = GetKrissGunMatrix();
			Matrix4 weapMatrix = eyeMatrix * gunMatrix;

			Vector3 leftHand = gunMatrix * GetLeftHandOffset();
			Vector3 rightHand = gunMatrix * GetRightHandOffset();

			ModelRenderParam param;
			param.matrix = weapMatrix;
			param.depthHack = true;
			renderer.AddModel(gunModel2, param);

			// draw sights
			Matrix4 sightMat = weapMatrix;
			sightMat = weapMatrix;
			sightMat *= CreateTranslateMatrix(2.f, 7.f, -43.f);
			sightMat *= CreateScaleMatrix(1.f);
			param.matrix = sightMat;
			renderer.AddModel(gunModel1, param);

			// MP5K-style magazine removal and insertion, anchored to the gun body.
			Matrix4 magazineMatrix = gunMatrix * CreateTranslateMatrix(GetMagazineOffset());

			param.matrix = eyeMatrix * magazineMatrix;
			renderer.AddModel(magazineModel, param);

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

				// rainbow color
				param.customColor = HSV(time * 0.05F, 0.5F, 1.0F);

				// draw base
				param.matrix = weapMatrix
					* CreateTranslateMatrix(10.0F, 65.0F, -60.0F)
					* CreateScaleMatrix(0.75F);
				renderer.AddModel(charmBaseModel, param);

				param.matrix = param.matrix
					* CreateTranslateMatrix(-0.75F, -1.0F, 1.25F)
					* CreateEulerAnglesMatrix(charmRot)
					* CreateEulerAnglesMatrix(Vector3(rad(90.0F), 0, rad(-90.0F)));
				renderer.AddModel(charmModel, param);
			}

			LeftHandPosition = leftHand;
			RightHandPosition = rightHand;
		}

	}

	IWeaponSkin@ CreateKRISSVectorViewSMGSkin(Renderer@ r, AudioDevice@ dev) {
		return KRISSVectorSMGSkin(r, dev);
	}
}
