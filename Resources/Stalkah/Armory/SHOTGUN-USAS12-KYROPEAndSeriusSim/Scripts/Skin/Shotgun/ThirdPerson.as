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

// USAS-12 third person: SV99 basis, three random fire sounds, no cocking.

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
		private AudioChunk@[] fireSounds(3);
		private AudioChunk@ reloadSound;

		USAS12ThirdPersonShotgunSkin(Renderer@ r, AudioDevice@ dev) {
			@renderer = r;
			@audioDevice = dev;
			@model = renderer.RegisterModel(WeaponDressPath(2, "Models/Weapons/Shotgun/Weapon.kv6"));
			@fireSounds[0] = dev.RegisterSound(WeaponDressPath(2, "Sounds/Weapons/Shotgun/Fire.opus"));
			@fireSounds[1] = dev.RegisterSound(WeaponDressPath(2, "Sounds/Weapons/Shotgun/Fire2.opus"));
			@fireSounds[2] = dev.RegisterSound(WeaponDressPath(2, "Sounds/Weapons/Shotgun/Fire3.opus"));
			@reloadSound = dev.RegisterSound(WeaponDressPath(2, "Sounds/Weapons/Shotgun/Reload.opus"));
		}

		void Update(float dt) {}

		void WeaponFired() {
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

		Vector3 MuzzlePosition { get { return originMatrix * (Vector3(0.4F, -0.9F, 0.0F) - Vector3(0.0F, 0.85F, 0.125F)); } }
		Vector3 CaseEjectPosition { get { return originMatrix * (Vector3(0.4F, -0.9F, 0.0F) - Vector3(0.0F, -0.25F, 0.125F)); } }

		void AddToScene() {
			// Initial SV99 third-person transform; calibrate after the FP pose.
			Matrix4 mat = CreateScaleMatrix((0.05F + 0.001F) * 0.7F);
			mat = mat * CreateScaleMatrix(-1, -1, 1);
			mat = CreateTranslateMatrix(Vector3(0.4F, -0.9F, 0.0F)) * mat;

			ModelRenderParam param;
			param.matrix = originMatrix * mat;
			param.customColor = teamColor;
			renderer.AddModel(model, param);
		}
	}

	IWeaponSkin@ CreateUSAS12ThirdPersonShotgunSkin(Renderer@ r, AudioDevice@ dev) {
		return USAS12ThirdPersonShotgunSkin(r, dev);
	}
}
