/*
 Copyright (c) 2013 yvt

 This file is part of OpenSpades.

 OpenSpades is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.

 OpenSpades is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 See the GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with OpenSpades.  If not, see <http://www.gnu.org/licenses/>.

 */

#include "ScriptManager.h"

#include "WeaponDress.h"

#include <Core/FileManager.h>
#include <Core/IStream.h>

#include <string>

namespace spades {

	// The dresses worn right now, one a gun: set by the client just
	// before it builds a player's skins, so the skin scripts loading
	// their files in that one breath read the player's own dress and
	// nothing of anyone else's.
	static std::string g_dress[5];

	// The tier of each dress: the charm a gun shows rides on it.
	static int g_dress_tier[5];

	// The sound radius of the gun whose skin plays a shot, set
	// right before the skin plays it: a per-shot word the skin
	// scripts read while they stand in that one call.
	static float g_sound_radius[5];

	// The kind the grenade tool wears right now, set by the
	// client every time it drives a view skin: the skin scripts
	// read it (GrenadeToolKind) in the same breath they draw,
	// for the C4's own view rides on it.
	static int g_grenade_tool_kind = 0;

	// The charges left in the pack, told with the kind: the
	// skin scripts read them (GrenadeC4Count) in the same
	// breath they draw, an empty pack leaving the hand to
	// the remote alone.
	static int g_grenade_c4_count = 0;

	void SetWeaponDress(int gun, const std::string& prefix) {
		if (gun < 0 || gun > 4)
			return;
		g_dress[gun] = prefix;
	}

	void SetWeaponDressTier(int gun, int tier) {
		if (gun < 0 || gun > 4)
			return;
		g_dress_tier[gun] = tier;
	}

	void SetWeaponSoundRadius(int gun, float radius) {
		if (gun < 0 || gun > 4)
			return;
		g_sound_radius[gun] = radius;
	}

	void SetGrenadeToolKind(int kind) {
		g_grenade_tool_kind = kind;
	}

	void SetGrenadeC4Count(int count) {
		g_grenade_c4_count = count;
	}

	// What the skin scripts ask for: the radius the shot they are
	// playing carries, zero leaving them their stock spread.
	static float SoundRadius(int gun) {
		if (gun < 0 || gun > 4)
			return 0.0F;
		return g_sound_radius[gun];
	}

	// What the skin scripts ask for: the kind the grenade tool
	// wears, the C4's own view turning on it.
	static int GrenadeToolKind() {
		return g_grenade_tool_kind;
	}

	// What the skin scripts ask for: the charges still in
	// the pack, the view's own palm empty of them at zero.
	static int GrenadeC4Count() {
		return g_grenade_c4_count;
	}

	void LoadWeaponDressScripts() { ScriptManager::GetInstance()->EnableDresses(); }

	bool PakFileExists(const std::string& path) {
		try {
			auto stream = FileManager::OpenForReading(path.c_str());
			return stream != nullptr;
		} catch (const std::exception&) {
			return false;
		}
	}

	// What the skin scripts ask for: whether the items' own
	// pak carries the loot mode's detailed frag tin, told
	// once for the whole run - the hand wears the tin only
	// where the pak has landed, the stock steel elsewhere.
	static int GrenadeItemModel() {
		static const bool present =
		  PakFileExists("Models/Items/Grenade.kv6");
		return present ? 1 : 0;
	}

	// What the skin scripts ask for: the path of the file they load,
	// wearing the dress when its pak ships that file, the stock one
	// when it does not, so a dress that misses a piece leaves the
	// weapon whole rather than broken.
	static std::string DressPath(int gun, const std::string& path) {
		if (gun < 0 || gun > 4)
			return path;
		const std::string& dress = g_dress[gun];
		if (!dress.empty()) {
			const std::string dressed = dress + path;
			if (PakFileExists(dressed))
				return dressed;
		}
		return path;
	}

	// Whether the dress a gun wears ships the file at `path`: true
	// with no dress worn, so the stock piece shows, and with one only
	// when its pak carries the file, so a dress that ships none of
	// its own sights leaves them out rather than carrying the stock
	// ones on a body they were never carved for.
	bool WeaponDressShips(int gun, const std::string& path) {
		if (gun < 0 || gun > 4)
			return true;
		const std::string& dress = g_dress[gun];
		if (dress.empty())
			return true;
		return PakFileExists(dress + path);
	}

	// The tier a gun's dress fights at, for the skin factories that
	// pick a view class by it: zero when no dress is worn.
	static int DressTier(int gun) {
		if (gun < 0 || gun > 4)
			return 0;
		return g_dress_tier[gun];
	}

	// The charm the gun's dress tier wears: the tier's own when a
	// dress is worn, `stock` when it is not. Tier one rides with the
	// bullet, two with the skull, three and four with the creep.
	std::string WeaponCharmPath(int gun, const std::string& stock) {
		if (gun < 0 || gun > 4)
			return stock;
		switch (g_dress_tier[gun]) {
			case 1:
				return "WeaponMods/Charms/Bullet.kv6";
			case 2:
				return "WeaponMods/Charms/Skull.kv6";
			case 3:
				return "WeaponMods/Charms/Creep.kv6";
			case 4:
				return "WeaponMods/Charms/Creep.kv6";
			default:
				return stock;
		}
	}

	class WeaponDressScriptObjectRegistrar : public ScriptObjectRegistrar {
	public:
		WeaponDressScriptObjectRegistrar()
			: ScriptObjectRegistrar("WeaponDress") {}

		virtual void Register(ScriptManager* manager, Phase phase) {
			asIScriptEngine* eng = manager->GetEngine();
			int r;
			eng->SetDefaultNamespace("spades");
			switch (phase) {
				case PhaseObjectMember:
					r = eng->RegisterGlobalFunction(
					  "string WeaponDressPath(int, const string& in)",
					  asFUNCTION(DressPath), asCALL_CDECL);
					manager->CheckError(r);
					r = eng->RegisterGlobalFunction(
						  "int WeaponDressTier(int)", asFUNCTION(DressTier),
						  asCALL_CDECL);
					manager->CheckError(r);
					r = eng->RegisterGlobalFunction(
						  "bool WeaponDressShips(int, const string& in)",
						  asFUNCTION(WeaponDressShips), asCALL_CDECL);
					manager->CheckError(r);
					r = eng->RegisterGlobalFunction(
						  "string WeaponCharmPath(int, const string& in)",
						  asFUNCTION(WeaponCharmPath), asCALL_CDECL);
					manager->CheckError(r);
					r = eng->RegisterGlobalFunction(
					  "float WeaponSoundRadius(int)",
					  asFUNCTION(SoundRadius), asCALL_CDECL);
					manager->CheckError(r);
				r = eng->RegisterGlobalFunction(
					  "int GrenadeToolKind()",
					  asFUNCTION(GrenadeToolKind), asCALL_CDECL);
					manager->CheckError(r);
r = eng->RegisterGlobalFunction(
					  "int GrenadeC4Count()",
					  asFUNCTION(GrenadeC4Count), asCALL_CDECL);
					manager->CheckError(r);
r = eng->RegisterGlobalFunction(
					  "int GrenadeItemModel()",
					  asFUNCTION(GrenadeItemModel), asCALL_CDECL);
					manager->CheckError(r);
					break;
				default:
					break;
			}
			eng->SetDefaultNamespace("");
		}
	};

	static WeaponDressScriptObjectRegistrar registrar;
} // namespace spades
