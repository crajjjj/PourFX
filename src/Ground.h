#pragma once

#include "fluid/Stream.h"

namespace PourFX::Ground
{
	enum class Sees
	{
		kEverything,  // what a stream runs into
		kFixed        // only what does not move: where a puddle lies
	};

	struct How
	{
		Sees sees{ Sees::kEverything };
		bool hitActors{ true };
		bool measureLand{ true };  // put a contact with the landscape at the height it is drawn at
		bool tell{ false };        // log each kind of outdoor ground met, once: measured, or why not
	};

	// In a contact's layer, in place of the collision layer: the landscape, at the height it
	// is drawn at. [puddle.lifts] calls it "land".
	inline constexpr std::uint8_t kLand = 63;

	// The first thing between two world positions (game units), or the surface of open
	// water. What a_ignore lists is passed through: a stream starts inside the thing it pours
	// from. The contact's point and normal are in world axes; the point is in game units.
	std::optional<Contact> Cast(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_from, const RE::NiPoint3& a_to, std::span<const RE::TESObjectREFR* const> a_ignore,
		const How& a_how);

	// The height the landscape is drawn at there; none indoors or where no land is loaded.
	std::optional<float> LandHeight(float a_x, float a_y);

	// What the casts have found of the landscape since the game started.
	struct Measured
	{
		std::uint32_t points{ 0 };   // contacts put on the landscape as drawn
		std::uint32_t refused{ 0 };  // where the drawn height lay too far from the collision to be its
		double        sum{ 0.0 };    // of how far the drawn height lay from the collision, game units
		float         most{ 0.0f };  // the farthest, drawn minus collision
	};
	Measured Landscape();

	std::uint64_t Casts();  // rays cast since the game started

	// What a puddle lies on as [puddle.lifts] names it: a collision layer ("terrain",
	// "anim_static") or "land". Empty for none.
	std::string LayerName(std::uint8_t a_layer);
	std::optional<std::uint8_t> LayerCalled(std::string_view a_name);  // any case
}
