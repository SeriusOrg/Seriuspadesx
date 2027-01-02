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

// USAS-12 third person: three random fire sounds, no cocking.
// This KV6 already points along third-person -Y, so it needs no flip.

namespace spades {
	class USAS12ThirdPersonShotgunSkin : IToolSkin, IThirdPersonToolSkin, IWeaponSkin, IWeaponSkin2, IWeaponSkin3 {
		private float sprintState;
		private float raiseState;
		private Vector3 teamColor;
		private bool muted;
		private Matrix4 originMatrix;
		private float aimDownSightState;
		private float readyState;
		private bool reloading;
		private float reloadProgress;
		private int ammo, clipSize;

		private Vector3 soundOrigin;

		float SprintState { set { sprintState = value; } }
		float RaiseState { set { raiseState = value; } }
		bool IsMuted { set { muted = value; } }
		Vector3 TeamColor { set { teamColor = value; } }
		Matrix4 OriginMatrix { set { originMatrix = value; } }
		float AimDownSightState { set { aimDownSightState = value; } }

		bool IsReloading { set { reloading = value; } }
		float ReloadProgress { set { reloadProgress = value; } }
		int Ammo { set { ammo = value; } }
		int ClipSize { set { clipSize = value; } }
		float ReadyState { set { readyState = value; } }

		void SetSoundEnvironment(float room, float size, float distance) {}
		Vector3 SoundOrigin { set { soundOrigin = value; } }

		private Renderer@ renderer;
		private AudioDevice@ audioDevice;
		private Model@ model;
		private Model@ ejectDoorModel;
		private bool showEjectDoor;
		private AudioChunk@[] fireSounds(3);
		private AudioChunk@ reloadSound;
		private float ejectDoorTime = 1000.0F;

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

		USAS12ThirdPersonShotgunSkin(Renderer@ r, AudioDevice@ dev) {
			@renderer = r;
			@audioDevice = dev;
			@model = renderer.RegisterModel(WeaponDressPath(2, "Models/Weapons/Shotgun/Weapon.kv6"));
			showEjectDoor = WeaponDressTier(2) >= 10
				and WeaponDressShips(2, "Models/Weapons/Shotgun/EjectDoor.kv6");
			if (showEjectDoor)
				@ejectDoorModel = renderer.RegisterModel(WeaponDressPath(2,
					"Models/Weapons/Shotgun/EjectDoor.kv6"));
			@fireSounds[0] = dev.RegisterSound(WeaponDressPath(2, "Sounds/Weapons/Shotgun/Fire.opus"));
			@fireSounds[1] = dev.RegisterSound(WeaponDressPath(2, "Sounds/Weapons/Shotgun/Fire2.opus"));
			@fireSounds[2] = dev.RegisterSound(WeaponDressPath(2, "Sounds/Weapons/Shotgun/Fire3.opus"));
			@reloadSound = dev.RegisterSound(WeaponDressPath(2, "Sounds/Weapons/Shotgun/Reload.opus"));
		}

		void Update(float dt) {
			ejectDoorTime += dt;
		}

		void WeaponFired() {
			ejectDoorTime = 0.0F;
			if (!muted) {
				Vector3 origin = soundOrigin;
				AudioParam param;
				param.volume = 20.0F;
				audioDevice.Play(fireSounds[GetRandom(fireSounds.length)], origin, param);
			}
		}

		void ReloadingWeapon() {
			if (!muted) {
				Vector3 origin = soundOrigin;
				AudioParam param;
				param.volume = 0.2F;
				audioDevice.Play(reloadSound, origin, param);
			}
		}

		void ReloadedWeapon() {}

		Matrix4 GetThirdPersonMatrix() {
			// The muzzle is 100 voxels in front of the pivot. This scale puts
			// it 0.85 m ahead, matching the stock third-person anchor.
			Matrix4 mat = CreateScaleMatrix(0.0085F);
			mat = CreateTranslateMatrix(Vector3(0.4F, -0.9F, 0.0F)) * mat;
			return mat;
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

		Vector3 MuzzlePosition { get {
			return originMatrix * GetThirdPersonMatrix() * Vector3(0.5F, -100.0F, 0.5F);
		} }
		Vector3 CaseEjectPosition { get {
			return originMatrix * GetThirdPersonMatrix() * Vector3(3.0F, -14.5F, 1.0F);
		} }

		void AddToScene() {
			Matrix4 mat = GetThirdPersonMatrix();

			ModelRenderParam param;
			param.matrix = originMatrix * mat;
			param.customColor = teamColor;
			renderer.AddModel(model, param);

			if (showEjectDoor) {
				param.matrix = originMatrix * mat * GetEjectDoorMatrix()
					* CreateScaleMatrix(cg_usasEjectDoorScale.FloatValue);
				renderer.AddModel(ejectDoorModel, param);
			}
		}
	}

	IWeaponSkin@ CreateUSAS12ThirdPersonShotgunSkin(Renderer@ r, AudioDevice@ dev) {
		return USAS12ThirdPersonShotgunSkin(r, dev);
	}
}
