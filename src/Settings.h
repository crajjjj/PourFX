#pragma once

#include "fluid/Puddle.h"

namespace PourFX
{
	// One [liquid.<name>] table.
	struct Liquid
	{
		std::string name;
		std::string mesh;  // whose meshes it wears: <mesh>_stream.nif, _drops.nif, _puddle.nif
		Fluid       fluid;
		float       width{ 1.0f };  // on top of [stream] width
		float       opacity{ 0.8f };
		float       shine{ 1.5f };
		float       gloss{ 200.0f };
		float       reflection{ 0.5f };
	};

	// Data\SKSE\Plugins\PourFX.toml, other mods' liquids from SKSE\Plugins\PourFX\*.toml,
	// and PourFX_User.toml on top.
	struct Settings
	{
		bool         enabled{ true };
		bool         debugLog{ false };
		bool         hitActors{ true };
		int          maxPours{ 8 };
		float        maxDistance{ 5000.0f };  // game units from the camera
		float        width{ 1.5f };
		float        lift{ 0.4f };  // game units a puddle floats above the ground
		Tuning       stream;
		PuddleTuning puddle;

		std::vector<Liquid> liquids;

		[[nodiscard]] const Liquid* Find(std::string_view a_name) const;  // any case

		static void                            Load();
		static std::shared_ptr<const Settings> Get();  // never null; safe from any thread
	};
}
