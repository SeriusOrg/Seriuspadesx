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

// USAS-12: stock shotgun view pose and reload timeline, without per-shot
// cocking or a scope PNG. The KV6 front is authored toward -Y; modelFix
// turns it toward view +Y.

namespace spades {
	class USAS12ShotgunSkin : BasicViewWeapon {
		private AudioDevice@ audioDevice;

		private Model@ gunModel;
		private Model@ magazineEmptyModel;
		private Model@ magazineFullModel;
		private Model@ leverModel;
		private Model@ ejectDoorModel;
		private bool showEjectDoor;

		private AudioChunk@[] fireSounds(3);
		private AudioChunk@ reloadSound;

		// Optional EjectDoor.kv6, authored in the body model space with
		// its origin on the top hinge. The measured port hinge is
		// (3, -14.5, -2). Positive Y rotation opens toward the left.
		private ConfigItem cg_usasEjectDoorSeatX("cg_usasEjectDoorSeatX", "3.0");
		private ConfigItem cg_usasEjectDoorSeatY("cg_usasEjectDoorSeatY", "-14.5");
		private ConfigItem cg_usasEjectDoorSeatZ("cg_usasEjectDoorSeatZ", "-2.0");
		private ConfigItem cg_usasEjectDoorHingeX("cg_usasEjectDoorHingeX", "0.0");
		private ConfigItem cg_usasEjectDoorHingeY("cg_usasEjectDoorHingeY", "0.0");
		private ConfigItem cg_usasEjectDoorHingeZ("cg_usasEjectDoorHingeZ", "0.0");
		private ConfigItem cg_usasEjectDoorAngle("cg_usasEjectDoorAngle", "100.0");
		private ConfigItem cg_usasEjectDoorOpenTime("cg_usasEjectDoorOpenTime", "0.012");
		private ConfigItem cg_usasEjectDoorCloseTime("cg_usasEjectDoorCloseTime", "0.028");
		private ConfigItem cg_usasEjectDoorScale("cg_usasEjectDoorScale", "1.0");

		// Model-space attachments, using the SV99 axes and units.
		private ConfigItem cg_usasLeverPosX("cg_usasLeverPosX", "4.0");
		private ConfigItem cg_usasLeverPosY("cg_usasLeverPosY", "-4.0");
		private ConfigItem cg_usasLeverPosZ("cg_usasLeverPosZ", "-8.79");
		private ConfigItem cg_usasLeverAmplitude("cg_usasLeverAmplitude", "1.0");

		// Absolute magazine positions in the same model space. The
		// defaults include the SV99's former extra (0, 1, 1) offset.
		private ConfigItem cg_usasMagPosX("cg_usasMagPosX", "0.0");
		private ConfigItem cg_usasMagPosY("cg_usasMagPosY", "1.0");
		private ConfigItem cg_usasMagPosZ("cg_usasMagPosZ", "1.0");
		private ConfigItem cg_usasMagReloadPosX("cg_usasMagReloadPosX", "0.0");
		private ConfigItem cg_usasMagReloadPosY("cg_usasMagReloadPosY", "-14.0");
		private ConfigItem cg_usasMagReloadPosZ("cg_usasMagReloadPosZ", "31.0");

		private Vector3 frontSightAttachment = Vector3(0.025F, 8.5F, -4.4F);

		private float globalScale = 0.033F;
		private float magazineScale = 0.395F;
		private float leverScale = 0.2F;
		private float ejectDoorTime = 1000.0F;

		private ViewWeaponSpring reloadPitchSpring = ViewWeaponSpring(150, 12);
		private ViewWeaponSpring reloadRollSpring = ViewWeaponSpring(150, 16);
		private ViewWeaponSpring reloadOffsetSpring = ViewWeaponSpring(150, 12);
		private ViewWeaponSpring recoilVerticalSpring = ViewWeaponSpring(200, 24);
		private ViewWeaponSpring recoilBackSpring = ViewWeaponSpring(100, 16);
		private ViewWeaponSpring recoilRotationSpring = ViewWeaponSpring(50, 8);

		private ViewWeaponEvent magazineTouched = ViewWeaponEvent();
		private ViewWeaponEvent magazineRemoved = ViewWeaponEvent();
		private ViewWeaponEvent magazineInserted = ViewWeaponEvent();
		private ViewWeaponEvent leverPulled = ViewWeaponEvent();

		Matrix4 AdjustToReload(Matrix4 mat) {
			if (reloadProgress < 0.6) {
				reloadPitchSpring.desired = 0.6;
				reloadRollSpring.desired = 0.6;
				charmVerticalSwingSpring.desired = -0.01F;
			} else if (reloadProgress < 0.9) {
				reloadPitchSpring.desired = 0;
				reloadRollSpring.desired = -0.6;
				charmVerticalSwingSpring.desired = 0;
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
				reloadPitchSpring.velocity = -4;
				charmVerticalSwingSpring.velocity += 0.1F;
			}

			if (magazineInserted.WasActivated()) {
				magazineInserted.Acknowledge();
				reloadPitchSpring.velocity = 8;
				charmVerticalSwingSpring.velocity += 0.1F;
			}

			if (leverPulled.WasActivated()) {
				leverPulled.Acknowledge();
				reloadPitchSpring.velocity = 5;
				reloadOffsetSpring.velocity = 1;
				charmVerticalSwingSpring.velocity += 0.2F;
			}

			float sp = 1.0F - AimDownSightStateSmooth;

			mat *= CreateRotateMatrix(Vector3(0, 1, 0), 0.6F * reloadRollSpring.position * sp);
			mat *= CreateRotateMatrix(Vector3(-1, 0, 0), 0.25F * reloadPitchSpring.position * sp);
			mat *= CreateTranslateMatrix(Vector3(0.0F, -1.0F, 0.0F) * reloadOffsetSpring.position * sp);
			mat *= CreateTranslateMatrix(Vector3(0.0F, 0.0F, -globalScale) * reloadPitchSpring.position * sp);

			float poseOut = (reloadProgress - 0.9F) / 0.1F;
			if (poseOut < 0.0F)
				poseOut = 0.0F;
			float poseWeight = SmoothStep(Min(1.0, reloadProgress / 0.15))
				* (1.0F - SmoothStep(Min(1.0, poseOut)));
			mat *= CreateEulerAnglesMatrix(Vector3(
				0, rad(25), rad(-5)) * poseWeight * sp);

			return mat;
		}

		Vector3 GetMagazineAttachment() {
			return Vector3(cg_usasMagPosX.FloatValue,
				cg_usasMagPosY.FloatValue, cg_usasMagPosZ.FloatValue);
		}

		Vector3 GetMagazineDetachedOffset() {
			return Vector3(cg_usasMagReloadPosX.FloatValue,
				cg_usasMagReloadPosY.FloatValue, cg_usasMagReloadPosZ.FloatValue);
		}

		Vector3 GetMagazineOffset() {
			Vector3 magazineAttachment = GetMagazineAttachment();
			Vector3 magazineDetachedOffset = GetMagazineDetachedOffset();
			Vector3 magazinePulledOffset = magazineAttachment
				+ Vector3(0, 3.0F, 3.0F);

			// SV99 timeline: attached, pulled, off-screen, then returned.
			if (reloadProgress < 0.15) {
				return magazineAttachment;
			} else if (reloadProgress < 0.25) {
				magazineRemoved.Activate();
				float per = Min(1.0, (reloadProgress-0.15) / (0.25-0.15));
				return Mix(magazineAttachment, magazinePulledOffset, SmoothStep(per));
			} else if (reloadProgress < 0.35) {
				float per = Min(1.0, (reloadProgress-0.25) / (0.35-0.25));
				return Mix(magazinePulledOffset, magazineDetachedOffset, SmoothStep(per));
			} else if (reloadProgress < 0.6F) {
				return magazineDetachedOffset;
			} else if (reloadProgress < 0.7F) {
				float per = Min(1.0, (reloadProgress-0.6F) / 0.1F);
				return Mix(magazineDetachedOffset, magazineAttachment, SmoothStep(per));
			} else {
				magazineInserted.Activate();
				return magazineAttachment;
			}
		}

		float GetMagazineRotationWeight() {
			if (reloadProgress < 0.15) {
				return 0.0F;
			} else if (reloadProgress < 0.25) {
				float per = Min(1.0, (reloadProgress-0.15) / (0.25-0.15));
				return SmoothStep(per);
			} else if (reloadProgress < 0.6F) {
				return 1.0F;
			} else if (reloadProgress < 0.7F) {
				float per = Min(1.0, (reloadProgress-0.6F) / 0.1F);
				return 1.0F - SmoothStep(per);
			} else {
				return 0.0F;
			}
		}

		float GetLeverPullWeight() {
			// Reload only: there is deliberately no per-shot lever cycle.
			if (reloadProgress < 0.82) {
				return 0.0F;
			} else if (reloadProgress < 0.87) {
				float per = Min(1.0, (reloadProgress-0.82) / (0.87-0.82));
				return SmoothStep(per);
			} else if (reloadProgress < 1.0) {
				float per = Min(1.0, (reloadProgress-0.87) / (1.0-0.87));
				return 1.0F - SmoothStep(per);
			} else {
				return 0.0F;
			}
		}

		Vector3 GetLeverOffset() {
			return Vector3(cg_usasLeverPosX.FloatValue,
				cg_usasLeverPosY.FloatValue, cg_usasLeverPosZ.FloatValue);
		}

		Vector3 GetLeverMotion() {
			return Vector3(1.0F, -8.0F, 0.0F)
				* (GetLeverPullWeight() * cg_usasLeverAmplitude.FloatValue);
		}

		Vector3 GetLeftHandOffset() {
			Vector3 leftHandOffset = Vector3(1.0F, 4.0F, 1.0F);
			Vector3 magazineOffset = GetMagazineOffset() + Vector3(0.0F, 0.0F, 4.0F);
			Vector3 leverOffset = GetLeverOffset();
			Vector3 leverPullingOffset = leverOffset + Vector3(1.0F, -8.0F, 0.0F)
				* cg_usasLeverAmplitude.FloatValue;

			if (reloadProgress < 0.1) {
				float per = Min(1.0, reloadProgress / 0.1);
				return Mix(leftHandOffset, magazineOffset, SmoothStep(per));
			} else if (reloadProgress < 0.7) {
				magazineTouched.Activate();
				return magazineOffset;
			} else if (reloadProgress < 0.8) {
				float per = Min(1.0, (reloadProgress-0.7) / (0.8-0.7));
				return Mix(magazineOffset, leverOffset, SmoothStep(per));
			} else if (reloadProgress < 0.82) {
				return leverOffset;
			} else if (reloadProgress < 0.87) {
				leverPulled.Activate();
				float per = Min(1.0, (reloadProgress-0.82) / (0.87-0.82));
				return Mix(leverOffset, leverPullingOffset, SmoothStep(per));
			} else if (reloadProgress < 1.0) {
				float per = Min(1.0, (reloadProgress-0.87) / (1.0-0.87));
				return Mix(leverPullingOffset, leftHandOffset, SmoothStep(per));
			} else {
				return leftHandOffset;
			}
		}

		Vector3 GetRightHandOffset() {
			Vector3 rightHandOffset = Vector3(0.0F, -8.0F, 2.0F);
			rightHandOffset -= Vector3(0.0F, 3.0F, 0.5F) * baseSprintSpring.position;
			return rightHandOffset;
		}

		USAS12ShotgunSkin(Renderer@ r, AudioDevice@ dev) {
			super(r);
			@audioDevice = dev;

			@gunModel = renderer.RegisterModel(WeaponDressPath(2, "Models/Weapons/Shotgun/WeaponNoMagazine.kv6"));
			@magazineEmptyModel = renderer.RegisterModel(WeaponDressPath(2, "Models/Weapons/Shotgun/MagazineEmpty.kv6"));
			@magazineFullModel = renderer.RegisterModel(WeaponDressPath(2, "Models/Weapons/Shotgun/MagazineFull.kv6"));
			@leverModel = renderer.RegisterModel(WeaponDressPath(2, "Models/Weapons/Shotgun/Lever.kv6"));
			showEjectDoor = WeaponDressTier(2) >= 10
				and WeaponDressShips(2, "Models/Weapons/Shotgun/EjectDoor.kv6");
			if (showEjectDoor)
				@ejectDoorModel = renderer.RegisterModel(WeaponDressPath(2,
					"Models/Weapons/Shotgun/EjectDoor.kv6"));

			@fireSounds[0] = dev.RegisterSound(WeaponDressPath(2, "Sounds/Weapons/Shotgun/FireLocal.opus"));
			@fireSounds[1] = dev.RegisterSound(WeaponDressPath(2, "Sounds/Weapons/Shotgun/Fire2.opus"));
			@fireSounds[2] = dev.RegisterSound(WeaponDressPath(2, "Sounds/Weapons/Shotgun/Fire3.opus"));
			@reloadSound = dev.RegisterSound(WeaponDressPath(2, "Sounds/Weapons/Shotgun/ReloadLocal.opus"));

			baseRaiseSpring.position = 1;
			charmRaiseSpring.position = 1;
		}

		void Update(float dt) {
			BasicViewWeapon::Update(dt);

			reloadPitchSpring.Update(dt);
			reloadRollSpring.Update(dt);
			reloadOffsetSpring.Update(dt);

			recoilVerticalSpring.damping = Mix(16, 24, AimDownSightStateSmooth);
			recoilBackSpring.damping = Mix(12, 20, AimDownSightStateSmooth);
			recoilRotationSpring.damping = Mix(8, 16, AimDownSightStateSmooth);
			recoilVerticalSpring.Update(dt);
			recoilBackSpring.Update(dt);
			recoilRotationSpring.Update(dt);

			ejectDoorTime += dt;
		}

		void WeaponFired() {
			BasicViewWeapon::WeaponFired();
			ejectDoorTime = 0.0F;

			if (!IsMuted) {
				Vector3 origin = Vector3(0.4F, -0.3F, 0.5F);
				AudioParam param;
				param.volume = 8.0F;
				audioDevice.PlayLocal(fireSounds[GetRandom(fireSounds.length)], origin, param);
			}

			recoilVerticalSpring.velocity += 2.5;
			recoilBackSpring.position += 0.1;
			recoilBackSpring.velocity += 1.0;
			recoilRotationSpring.velocity += (GetRandom() * 2 - 1);

			charmHorizontalSwingSpring.velocity += (GetRandom() * 2 - 1) * 0.1F;
			charmVerticalSwingSpring.velocity += 0.3F;
		}

		void ReloadingWeapon() {
			magazineTouched.Reset();
			magazineRemoved.Reset();
			magazineInserted.Reset();
			leverPulled.Reset();

			if (!IsMuted) {
				Vector3 origin = Vector3(0.4F, -0.3F, 0.5F);
				AudioParam param;
				param.volume = 0.5F;
				audioDevice.PlayLocal(reloadSound, origin, param);
			}

			charmHorizontalSwingSpring.velocity += 0.1F;
			charmVerticalSwingSpring.velocity += 0.1F;
		}

		Matrix4 GetViewWeaponMatrix() {
			Matrix4 mat;

			float weapSide = Clamp(cg_viewWeaponSide.FloatValue, -1.0F, 1.0F);
			bool leftHanded = weapSide < 0.0F;
			float sp = 1.0F - AimDownSightStateSmooth;

			// Stock shotgun sprint and raise poses.
			mat = CreateEulerAnglesMatrix(Vector3(0.3F, -0.1F, -0.55F) * baseSprintSpring.position * sp) * mat;
			mat = CreateTranslateMatrix(Vector3(0.23F, -0.05F, 0.15F) * baseSprintSpring.position * sp) * mat;
			mat = CreateRotateMatrix(Vector3(0, 0, -1), 1.3F * baseRaiseSpring.position * sp) * mat;
			mat = CreateRotateMatrix(Vector3(0, 1, 0), 0.2F * baseRaiseSpring.position * sp) * mat;
			mat = CreateTranslateMatrix(Vector3(0.1F, -0.3F, 0.1F) * baseRaiseSpring.position * sp) * mat;

			Vector3 recoilRot(0.0F, 0.0F, 0.0F);
			recoilRot.x = -1.0F * recoilVerticalSpring.position;
			recoilRot.y = 0.3F * recoilRotationSpring.position;
			recoilRot.z = 0.3F * recoilRotationSpring.position;
			Vector3 recoilOffset(0.0F, 0.0F, 0.0F);
			recoilOffset.y -= Mix(0.4F, 0.8F, sp) * recoilBackSpring.position;
			recoilOffset.z -= 0.1F * recoilVerticalSpring.position * sp;
			mat = CreateEulerAnglesMatrix(recoilRot * sp) * mat;
			mat = mat * CreateTranslateMatrix(recoilOffset);

			Vector3 trans(0.0F, 0.0F, 0.0F);
			Vector3 offset = Vector3(frontSightAttachment.x, 0.0F, 0.025F);
			Vector3 sightPos = (frontSightAttachment - offset) * globalScale;
			trans += Vector3(-0.13F * sp, 0.5F, GetZPos(-sightPos.z));

			trans.x += cg_viewWeaponX.FloatValue * sp;
			trans.y += cg_viewWeaponY.FloatValue * sp;
			trans.z += cg_viewWeaponZ.FloatValue * sp;
			trans.x *= abs(weapSide);
			trans += swing * sp;

			mat = CreateTranslateMatrix(trans) * mat;
			mat = mat * GetSwingTiltMatrix(2.0F * sp);

			if (cg_trueAimDownSight.BoolValue and AimDownSightStateSmooth > 0.0F)
				mat = AdjustToAlignSight(mat, sightPos, AimDownSightStateSmooth);

			mat = AdjustToReload(mat);

			if (leftHanded)
				mat = CreateScaleMatrix(Vector3(-1.0F, 1.0F, 1.0F)) * mat;

			return mat;
		}

		Matrix4 GetGunTune() {
			return CreateScaleMatrix(0.5F)
				* CreateTranslateMatrix(-0.5F, 0.0F, 0.0F)
				* CreateScaleMatrix(0.45F);
		}

		Matrix4 GetModelFix() {
			return CreateRotateMatrix(Vector3(0.0F, 0.0F, 1.0F), PiF);
		}

		Matrix4 GetBodyMatrix() {
			return GetViewWeaponMatrix() * CreateScaleMatrix(globalScale)
				* GetGunTune() * GetModelFix();
		}

		Vector3 GetEjectDoorSeat() {
			return Vector3(cg_usasEjectDoorSeatX.FloatValue,
				cg_usasEjectDoorSeatY.FloatValue, cg_usasEjectDoorSeatZ.FloatValue);
		}

		Vector3 GetEjectDoorHinge() {
			return Vector3(cg_usasEjectDoorHingeX.FloatValue,
				cg_usasEjectDoorHingeY.FloatValue, cg_usasEjectDoorHingeZ.FloatValue);
		}

		float GetEjectDoorAngle() {
			float openTime = cg_usasEjectDoorOpenTime.FloatValue;
			float closeTime = cg_usasEjectDoorCloseTime.FloatValue;
			float maxAngle = cg_usasEjectDoorAngle.FloatValue * PiF / 180.0F;
			if (ejectDoorTime < 0.0F or openTime + closeTime <= 0.0F)
				return 0.0F;
			if (ejectDoorTime < openTime) {
				float per = openTime > 0.0F ? ejectDoorTime / openTime : 1.0F;
				return maxAngle * per;
			}
			float per = closeTime > 0.0F
				? (ejectDoorTime - openTime) / closeTime : 1.0F;
			if (per < 0.0F)
				per = 0.0F;
			if (per > 1.0F)
				per = 1.0F;
			return maxAngle * (1.0F - per);
		}

		Matrix4 GetEjectDoorMatrix() {
			Vector3 hinge = GetEjectDoorHinge();
			return CreateTranslateMatrix(GetEjectDoorSeat())
				* CreateTranslateMatrix(hinge)
				* CreateRotateMatrix(Vector3(0.0F, 1.0F, 0.0F), GetEjectDoorAngle())
				* CreateTranslateMatrix(hinge * -1.0F);
		}

		// Measured at the centre of the KV6 muzzle slices, before modelFix.
		// Using the body matrix keeps flash and tracers on the rendered barrel.
		Vector3 MuzzlePosition { get { return GetBodyMatrix() * Vector3(0.5F, -100.0F, 0.5F); } }
		// Centre of the measured ejection port, before modelFix.
		Vector3 CaseEjectPosition { get { return GetBodyMatrix() * Vector3(3.0F, -14.5F, 1.0F); } }

		void Draw2D() {
			// No scope PNG and no reflex overlay for this weapon.
		}

		void AddToScene() {
			// The model and hands remain visible at full ADS, independently
			// of cg_pngScope.
			Matrix4 mat = GetViewWeaponMatrix()
				* CreateScaleMatrix(globalScale);

			Matrix4 gunTune = GetGunTune();

			Matrix4 gunDelta = gunTune
				* CreateTranslateMatrix(0.5F, 0.0F, 0.0F)
				* CreateScaleMatrix(2.0F);

			Vector3 leftHand, rightHand;
			leftHand = mat * GetLeftHandOffset();
			rightHand = mat * GetRightHandOffset();

			ModelRenderParam param;
			param.depthHack = true;
			Matrix4 weapMatrix = eyeMatrix * mat;

			Matrix4 modelFix = GetModelFix();

			param.matrix = weapMatrix * gunTune * modelFix;
			renderer.AddModel(gunModel, param);

			if (showEjectDoor) {
				param.matrix = weapMatrix * gunTune * GetEjectDoorMatrix() * modelFix
					* CreateScaleMatrix(cg_usasEjectDoorScale.FloatValue);
				renderer.AddModel(ejectDoorModel, param);
			}

			Matrix4 magRot = CreateEulerAnglesMatrix(Vector3(
				rad(-25), 0, 0) * GetMagazineRotationWeight());
			param.matrix = weapMatrix * gunDelta
				* CreateTranslateMatrix(GetMagazineOffset())
				* magRot
				* modelFix
				* CreateScaleMatrix(magazineScale);

			// The departing magazine keeps its current empty/full appearance;
			// the returning magazine is full from the off-screen phase onward.
			bool showFullMagazine = Ammo > 0
				or (reloading and reloadProgress >= 0.35F);
			if (showFullMagazine)
				renderer.AddModel(magazineFullModel, param);
			else
				renderer.AddModel(magazineEmptyModel, param);

			param.matrix = weapMatrix * gunDelta
				* CreateTranslateMatrix(GetLeverOffset() + GetLeverMotion())
				* modelFix
				* CreateScaleMatrix(leverScale);
			renderer.AddModel(leverModel, param);

			if (cg_weaponCharms.BoolValue) {
				Vector3 charmRot(0.0F, 0.0F, 0.0F);
				charmRot.x -= 50.0F * charmVerticalSwingSpring.position;
				charmRot.y += 30.0F * charmHorizontalSwingSpring.position;
				charmRot.z += 20.0F * charmHorizontalSwingSpring.position;
				charmRot += Vector3(-0.5F, -0.2F, -0.2F) * charmSprintSpring.position;
				charmRot += Vector3(0.7F, 0.5F, 0.1F) * charmRaiseSpring.position;

				Vector3 front = eyeMatrix.GetAxis(1);
				charmRot.x -= asin(front.z) * 0.85F;
				charmRot.y = abs(charmRot.y);
				param.customColor = HSV(time * 0.05F, 0.5F, 1.0F);

				param.matrix = weapMatrix * gunDelta
					* CreateTranslateMatrix(Vector3(1.95F, 0.175F, -1.8F)
					+ Vector3(1.5F, -6.5F, -3.0F))
					* CreateScaleMatrix(0.1F);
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

	IWeaponSkin@ CreateUSAS12ViewShotgunSkin(Renderer@ r, AudioDevice@ dev) {
		return USAS12ShotgunSkin(r, dev);
	}
}
