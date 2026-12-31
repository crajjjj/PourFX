#include "Puddle.h"

namespace PourFX
{
	namespace
	{
		constexpr float kLeast = 0.012f;      // metres, the smallest puddle shown
		constexpr float kStep = 0.05f;        // metres of height a puddle's edge will not cross
		constexpr float kProbeAbove = 0.12f;
		constexpr float kProbeBelow = 0.25f;
		constexpr float kSpread = 0.25f;      // seconds a puddle takes to catch up with its volume
		constexpr float kNear = 0.12f;        // metres outside a puddle that still run into it
		constexpr float kDripFall = 4.0f;     // metres liquid runs down from a wall or a body to a floor

		float WantedRadius(float a_volume, const Fluid& a_fluid, const PuddleTuning& a_tuning)
		{
			return std::min(std::sqrt(a_volume / (kPi * std::max(a_fluid.depth, 5e-4f))), a_tuning.largest);
		}
	}

	Vec3 Puddle::Spoke(float a_turn) const
	{
		const Vec3 side = Perpendicular(normal);
		const Vec3 other = Cross(normal, side);
		return side * std::cos(a_turn * 2.0f * kPi) + other * std::sin(a_turn * 2.0f * kPi);
	}

	float Puddle::ReachTowards(const Vec3& a_along) const
	{
		const Vec3  side = Perpendicular(normal);
		const Vec3  other = Cross(normal, side);
		const float turn = std::atan2(Dot(a_along, other), Dot(a_along, side)) / (2.0f * kPi);  // -0.5 to 0.5
		const auto  spokes = static_cast<float>(kSpokes);
		return reach[static_cast<std::size_t>(std::lround(turn * spokes + spokes)) % kSpokes];
	}

	Vec3 Puddle::At(std::size_t a_rim, float a_share) const
	{
		const std::size_t spoke = (a_rim / 2) % kSpokes;
		const std::size_t next = a_rim % 2 ? (spoke + 1) % kSpokes : spoke;
		const float       limit = std::min(reach[spoke], reach[next]);
		const float       distance = std::min(radius * shape[a_rim % kRim], limit) * a_share;
		const float       share = probed > 0.0f ? std::min(distance / probed, 1.0f) : 0.0f;
		const float       in = 0.5f * (inner[spoke] + inner[next]);
		const float       out = 0.5f * (outer[spoke] + outer[next]);
		const float       height = share < 0.5f ? in * share * 2.0f : Lerp(in, out, share * 2.0f - 1.0f);
		return centre + Spoke(static_cast<float>(a_rim) / static_cast<float>(kRim)) * distance + normal * height;
	}

	void Puddle::Probe(const Trace& a_ground)
	{
		probed = std::max(radius * 1.35f, 0.06f);
		const auto ground = [&](const Vec3& a_along, float a_distance) -> std::optional<float> {
			const Vec3 point = centre + a_along * a_distance;
			const auto hit = a_ground ? a_ground(point + normal * kProbeAbove, point - normal * kProbeBelow) : std::nullopt;
			if (!hit) {
				return std::nullopt;
			}
			return Dot(hit->point - centre, normal);
		};
		for (std::size_t i = 0; i < kSpokes; ++i) {
			const Vec3 along = Spoke(static_cast<float>(i) / static_cast<float>(kSpokes));
			inner[i] = outer[i] = 0.0f;
			float before = 0.0f;
			float good = 0.0f;
			for (const float share : { 0.5f, 1.0f }) {
				const auto height = ground(along, probed * share);
				if (!height || std::abs(*height - before) > kStep) {
					// Between the last good point and this one the ground ends or rises: halve in on it.
					float bad = probed * share;
					for (int step = 0; step < 3; ++step) {
						const float middle = 0.5f * (good + bad);
						const auto  there = ground(along, middle);
						(there && std::abs(*there - before) <= kStep ? good : bad) = middle;
					}
					reach[i] = std::min(reach[i], good);
					(share < 1.0f ? inner[i] : outer[i]) = before;
					outer[i] = before;
					break;
				}
				(share < 1.0f ? inner[i] : outer[i]) = before = *height;
				good = probed * share;
			}
		}
	}

	float Puddles::Volume() const
	{
		float volume = 0.0f;
		for (const auto& puddle : _puddles) {
			volume += puddle.volume;
		}
		return volume;
	}

	void Puddles::Feed(const Landing& a_landing, const Fluid& a_fluid, const PuddleTuning& a_tuning, const Trace& a_ground)
	{
		Contact contact = a_landing.contact;
		if (contact.surface == Surface::kWater || contact.surface == Surface::kLoose || a_landing.volume <= 0.0f) {
			return;
		}
		if (contact.surface != Surface::kFloor) {
			// Down a wall or off a body: it ends up on the floor below.
			const Vec3 from = contact.point + contact.normal * 0.03f;
			const auto floor = a_ground && !a_landing.spray ? a_ground(from, from - Vec3{ 0.0f, 0.0f, kDripFall }) : std::nullopt;
			if (!floor || floor->surface != Surface::kFloor) {
				return;
			}
			contact = *floor;
		}
		Puddle* nearest = nullptr;
		float   best = 1e9f;
		for (auto& puddle : _puddles) {
			const Vec3  gap = contact.point - puddle.centre;
			const float height = Dot(gap, puddle.normal);
			const float distance = Length(gap - puddle.normal * height) - puddle.radius;
			if (std::abs(height) < 0.1f && distance < best) {
				best = distance;
				nearest = &puddle;
			}
		}
		if (nearest && (best < kNear || (a_landing.spray && best < 2.0f * kNear))) {
			nearest->volume += a_landing.volume;
			nearest->idle = 0.0f;
			return;
		}
		if (a_landing.spray) {
			return;  // a speck of spray on dry ground leaves no puddle
		}
		if (_puddles.size() >= _most) {
			// The one left alone the longest makes room.
			const auto oldest = std::ranges::max_element(_puddles, {}, &Puddle::idle);
			_puddles.erase(oldest);
		}
		Puddle puddle;
		puddle.centre = contact.point;
		puddle.normal = contact.normal;
		puddle.layer = contact.layer;
		puddle.volume = a_landing.volume;
		puddle.radius = std::min(kLeast, WantedRadius(a_landing.volume, a_fluid, a_tuning) + 0.004f);
		puddle.reach.fill(1e9f);
		// A few slow waves around the edge, so no two puddles are the same and none is a disc.
		const float a = _random.Range(0.0f, 1.0f), b = _random.Range(0.0f, 1.0f), c = _random.Range(0.0f, 1.0f);
		for (std::size_t i = 0; i < Puddle::kRim; ++i) {
			const float turn = static_cast<float>(i) / static_cast<float>(Puddle::kRim);
			puddle.shape[i] = 1.0f + 0.10f * std::sin(2.0f * kPi * (2.0f * turn + a)) + 0.07f * std::sin(2.0f * kPi * (3.0f * turn + b)) +
			                  0.04f * std::sin(2.0f * kPi * (5.0f * turn + c));
		}
		puddle.Probe(a_ground);
		_puddles.push_back(puddle);
	}

	void Puddles::Step(float a_delta, std::span<const Landing> a_landings, const Fluid& a_fluid, const PuddleTuning& a_tuning, const Trace& a_ground)
	{
		if (!a_tuning.enabled) {
			_puddles.clear();
			return;
		}
		for (auto& puddle : _puddles) {
			puddle.idle += a_delta;
		}
		for (const auto& landing : a_landings) {
			Feed(landing, a_fluid, a_tuning, a_ground);
		}
		const float most = kPi * a_tuning.largest * a_tuning.largest * a_fluid.depth;
		for (auto& puddle : _puddles) {
			puddle.volume = std::min(puddle.volume, most);  // the rest soaks away
			if (puddle.idle > a_tuning.life) {
				puddle.volume *= std::exp(-3.0f * a_delta / std::max(a_tuning.drying, 0.1f));
			}
			const float wanted = WantedRadius(puddle.volume, a_fluid, a_tuning);
			puddle.radius += (wanted - puddle.radius) * (1.0f - std::exp(-a_delta / kSpread));
			if (puddle.radius * 1.2f > puddle.probed) {
				puddle.Probe(a_ground);
			}
		}
		// A puddle grown over the middle of another takes it in: two drawn one over the other
		// look like a small one lying on top of the big one. Not past a step or a wall it
		// cannot spread over: the one behind it is a puddle of its own.
		for (std::size_t i = 0; i < _puddles.size(); ++i) {
			for (std::size_t j = i + 1; j < _puddles.size();) {
				auto&       first = _puddles[i];
				auto&       second = _puddles[j];
				const bool  firstWins = first.radius >= second.radius;
				auto&       greater = firstWins ? first : second;
				const auto& lesser = firstWins ? second : first;
				const Vec3  gap = lesser.centre - greater.centre;
				const float height = Dot(gap, greater.normal);
				const Vec3  flat = gap - greater.normal * height;
				if (std::abs(height) >= 0.1f || Length(flat) >= std::min(greater.radius, greater.ReachTowards(flat))) {
					++j;
					continue;
				}
				greater.volume += lesser.volume;
				greater.idle = std::min(greater.idle, lesser.idle);
				if (!firstWins) {
					first = second;
				}
				_puddles.erase(_puddles.begin() + static_cast<std::ptrdiff_t>(j));
			}
		}
		std::erase_if(_puddles, [&](const Puddle& a_puddle) {
			return a_puddle.idle > a_tuning.life + a_tuning.drying || (a_puddle.idle > a_tuning.life && a_puddle.radius < 0.004f);
		});
	}
}
