#pragma once

#include "fluid/Stream.h"

namespace PourFX::Ground
{
	enum class Sees
	{
		kEverything,  // what a stream runs into
		kFixed        // only what does not move: where a puddle lies
	};

	// The first thing between two world positions (game units), or the surface of open
	// water. a_ignore is passed through: a stream starts inside the thing it pours from.
	// The contact's point and normal are in world axes; the point is in game units.
	std::optional<Contact> Cast(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_from, const RE::NiPoint3& a_to, const RE::TESObjectREFR* a_ignore, Sees a_sees, bool a_hitActors);
}
