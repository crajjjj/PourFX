#pragma once

#include <array>
#include <span>
#include <vector>

#include "Stream.h"

// The liquid that has landed: flat pools that spread with their volume, follow uneven
// ground, stop at edges and walls, and dry up once nothing feeds them.

namespace PourFX
{
	struct PuddleTuning
	{
		bool  enabled{ true };
		float largest{ 0.6f };  // metres, the radius a puddle stops growing at
		float life{ 45.0f };    // seconds a puddle stays after the last drop
		float drying{ 15.0f };  // seconds it then takes to shrink away
	};

	class Puddle
	{
	public:
		static constexpr std::size_t kSpokes = 12;       // directions the ground is probed in
		static constexpr std::size_t kRim = kSpokes * 2;  // points around the edge

		Vec3                       centre;
		Vec3                       normal{ 0.0f, 0.0f, 1.0f };
		float                      volume{ 0.0f };
		float                      radius{ 0.0f };  // as shown, catching up with the volume
		float                      idle{ 0.0f };    // seconds since it was fed
		float                      probed{ 0.0f };  // the radius the ground is known to
		std::uint8_t               layer{ 0 };      // of what it lies on, as the contact that made it told
		std::array<float, kRim>    shape{};         // edge variation, about 1
		std::array<float, kSpokes> reach{};         // how far each spoke can go before an edge or a wall
		std::array<float, kSpokes> inner{};         // ground height against the centre at half the probed radius
		std::array<float, kSpokes> outer{};         // and at the probed radius

		[[nodiscard]] Vec3  Spoke(float a_turn) const;            // unit, a_turn in whole turns
		[[nodiscard]] float ReachTowards(const Vec3& a_along) const;  // of the spoke nearest that way
		// A point of the surface: a_rim counts around the edge, a_share 0 centre to 1 edge.
		[[nodiscard]] Vec3 At(std::size_t a_rim, float a_share) const;
		void               Probe(const Trace& a_ground);
	};

	class Puddles
	{
	public:
		explicit Puddles(std::uint32_t a_seed = 1) :
			_random(a_seed) {}

		static constexpr std::size_t kMost = 6;  // unless Limit says otherwise

		// The most puddles at once; a new one past it takes the place of the one left alone longest.
		void Limit(std::size_t a_most) { _most = std::max<std::size_t>(a_most, 1); }

		// a_ground sees only what does not move: a puddle lies on the floor, under the clutter.
		void Step(float a_delta, std::span<const Landing> a_landings, const Fluid& a_fluid, const PuddleTuning& a_tuning, const Trace& a_ground);
		void Clear() { _puddles.clear(); }

		[[nodiscard]] std::span<const Puddle> All() const { return _puddles; }
		[[nodiscard]] float                   Volume() const;

	private:
		void Feed(const Landing& a_landing, const Fluid& a_fluid, const PuddleTuning& a_tuning, const Trace& a_ground);

		std::vector<Puddle> _puddles;
		Random              _random;
		std::size_t         _most{ kMost };
	};
}
