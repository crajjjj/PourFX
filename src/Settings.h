#pragma once

#include <variant>

#include "fluid/Puddle.h"

namespace PourFX
{
	struct Settings;

	// One switch or number of [general], [stream] or [puddle]. The reader of the toml files,
	// the menu and the writer of PourFX_User.toml all go by Settings::Fields().
	struct Field
	{
		const char* table;  // "puddle"
		const char* key;    // "remeasure"
		std::variant<bool* (*)(Settings&), int* (*)(Settings&), float* (*)(Settings&)> at;
		float       least{ 0.0f };  // what a file may say, and the ends of the menu's slider
		float       most{ 0.0f };
		const char* label{ "" };  // the rest is the menu's
		const char* format{ nullptr };
		const char* tip{ nullptr };
		bool        wide{ false };  // the range is too wide for an even slider
	};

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
		bool         measureLand{ true };  // the landscape counts at its drawn height, not its collision's
		float        remeasure{ 5.0f };    // percent a puddle on the landscape grows or shrinks by before the land under it is measured again
		int          perStream{ 6 };       // puddles a pour may keep; pours that share a pool share theirs
		Tuning       stream;
		PuddleTuning puddle;

		std::array<std::optional<float>, 64> lifts;  // [puddle.lifts], by the collision layer under the puddle, or Ground::kLand
		std::vector<Liquid>                  liquids;

		[[nodiscard]] const Liquid* Find(std::string_view a_name) const;  // any case
		[[nodiscard]] float         LiftOn(std::uint8_t a_layer) const;   // its own lift, or lift

		static void                            Load();
		static std::shared_ptr<const Settings> Get();  // never null; safe from any thread

		// For the menu, from any thread. Set and SetLift count at once and Save writes what
		// they changed into PourFX_User.toml, leaving the rest of that file as it is.
		using Value = std::variant<bool, int, float>;
		static std::span<const Field>          Fields();
		static std::shared_ptr<const Settings> Shipped();  // what the files say without PourFX_User.toml
		[[nodiscard]] Value                    Of(const Field& a_field) const;
		static void                            Set(const Field& a_field, Value a_value);
		static void                            SetLift(std::uint8_t a_layer, float a_lift);
		static bool                            Save();
	};
}
