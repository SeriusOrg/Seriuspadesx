/*
 The armory's own skin pickers, one a weapon class, called by the
 stock factories when the dress tier the loot hands out says the
 armory's run, ten and up: ten plus the weapon's row in the table.
 The class the pak's own scripts declared carries the whole skin -
 the models and the sounds of the pak the weapon's dress names,
 loaded through WeaponDressPath, which falls back on the stock
 file for every piece the pak does not ship. A tier with no pak
 skin of its own keeps the stock class's, and so does a worn gun
 the table does not know: the pickers are the armory's alone.
 */

namespace spades {

	// The rifles: tiers 10-15 and 20, including the AUG Woodland row.
	IWeaponSkin@ ArmoryRifleSkin(int tier, Renderer@ r, AudioDevice@ dev) {
		switch (tier) {
		case 10: return BallistaRifleSkin(r, dev);
		case 11: return Kar98kRifleSkin(r, dev);
		case 12: return M14RifleSkin(r, dev);
		case 13: return RPG7RPGModSkin(r, dev);
		case 14: return RiflolverRifleSkin(r, dev);
		case 15: return SV99RifleSkin(r, dev);
		case 20: return AUGWoodlandRifleSkin(r, dev);
		}
		return ViewRifleSkin(r, dev);
	}

	// The rifles' third persons: the Ballista's pak ships none,
	// so its row keeps the stock class's.
	IWeaponSkin@ ArmoryThirdRifleSkin(int tier, Renderer@ r,
	                                 AudioDevice@ dev) {
		switch (tier) {
		case 11: return Kar98kThirdPersonRifleSkin(r, dev);
		case 12: return M14ThirdPersonRifleSkin(r, dev);
		case 13: return RPG7ThirdPersonRPGSkin(r, dev);
		case 14: return RiflolverThirdPersonRifleSkin(r, dev);
		case 15: return SV99ThirdPersonRifleSkin(r, dev);
		case 20: return AUGWoodlandThirdPersonRifleSkin(r, dev);
		}
		return ThirdPersonRifleSkin(r, dev);
	}

	// The SMGs: tiers 16 and 19, then 21-27 after the AUG's
	// move to the rifle class. MP5/USP standard append at 26/27.
	IWeaponSkin@ ArmorySMGSkin(int tier, Renderer@ r, AudioDevice@ dev) {
		switch (tier) {
		case 16: return USPStealthSMGSkin(r, dev);
		case 19: return AK47SMGSkin(r, dev);
		case 21: return BrenGunSMGSkin(r, dev);
		case 22: return KRISSVectorSMGSkin(r, dev);
		case 23: return M134MinigunMinigunModSkin(r, dev);
		case 24: return M4MagpulSMGSkin(r, dev);
		case 25: return MP5StealthSMGSkin(r, dev);
		case 26: return MP5SMGSkin(r, dev);
		case 27: return USPSMGSkin(r, dev);
		}
		return ViewSMGSkin(r, dev);
	}

	// The SMGs' third persons.
	IWeaponSkin@ ArmoryThirdSMGSkin(int tier, Renderer@ r,
	                                AudioDevice@ dev) {
		switch (tier) {
		case 16: return USPStealthThirdPersonSMGSkin(r, dev);
		case 19: return AK47ThirdPersonSMGSkin(r, dev);
		case 21: return BrenGunThirdPersonSMGSkin(r, dev);
		case 22: return KRISSVectorThirdPersonSMGSkin(r, dev);
		case 23: return M134MinigunThirdPersonMinigunSkin(r, dev);
		case 24: return M4MagpulThirdPersonSMGSkin(r, dev);
		case 25: return MP5StealthThirdPersonSMGSkin(r, dev);
		case 26: return MP5ThirdPersonSMGSkin(r, dev);
		case 27: return USPThirdPersonSMGSkin(r, dev);
		}
		return ThirdPersonSMGSkin(r, dev);
	}

	// The shotguns: tiers 17-18 and 28. The Remington's pak ships no
	// third person, so its row keeps the stock class's.
	IWeaponSkin@ ArmoryShotgunSkin(int tier, Renderer@ r,
	                               AudioDevice@ dev) {
		switch (tier) {
		case 17: return Remington870ShotgunSkin(r, dev);
		case 18: return SPAS12ShotgunSkin(r, dev);
		case 28: return USAS12ShotgunSkin(r, dev);
		}
		return ViewShotgunSkin(r, dev);
	}

	IWeaponSkin@ ArmoryThirdShotgunSkin(int tier, Renderer@ r,
	                                   AudioDevice@ dev) {
		switch (tier) {
		case 18: return SPAS12ThirdPersonShotgunSkin(r, dev);
		case 28: return USAS12ThirdPersonShotgunSkin(r, dev);
		}
		return ThirdPersonShotgunSkin(r, dev);
	}
}
