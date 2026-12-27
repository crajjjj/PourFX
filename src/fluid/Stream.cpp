#include "Stream.h"

namespace PourFX
{
	namespace
	{
		constexpr Vec3  kGravity{ 0.0f, 0.0f, -9.81f };
		constexpr float kBeat = 0.02f;                     // seconds between nodes
		constexpr float kSlowBeat = 0.05f;                 // at most, for a thin trickle
		constexpr float kLeastStretch = 0.04f * kMillilitre;  // volume worth a node of its own
		constexpr float kJetFrom = 3.0f * kMillilitre;     // flow that makes a stream...
		constexpr float kJetUntil = 2.0f * kMillilitre;    // ...and that ends it: below, it drips
		constexpr float kDripVolume = 0.09f * kMillilitre;
		constexpr float kRetrace = 0.06f;                  // seconds a traced path is good for
		constexpr float kRetraceMove = 0.03f;              // metres the mouth may move meanwhile
		constexpr float kLongestFall = 2.0f;               // seconds; nothing found by then, it is gone
		constexpr float kThinnest = 0.00035f;              // metres; a thinner thread has snapped
		constexpr float kWidest = 2.2f;                    // times the bore, where a rising stream slows down
		constexpr float kSplashFrom = 57.7f;               // the K number above which an impact splashes
		constexpr float kSprayLife = 1.2f;

		Vec3 Fall(const Vec3& a_position, const Vec3& a_velocity, float a_time)
		{
			return a_position + a_velocity * a_time + kGravity * (0.5f * a_time * a_time);
		}

		float Above(const Contact& a_contact, const Vec3& a_point)
		{
			return Dot(a_contact.normal, a_point - a_contact.point);
		}

		bool SamePlane(const Contact& a, const Contact& b)
		{
			return a.surface == b.surface && Dot(a.normal, b.normal) > 0.97f && std::abs(Above(a, b.point)) < 0.03f;
		}

		// Weber's breakup time of a jet a_width thick: surface tension pinches it off,
		// inertia and viscosity hold it back.
		float BreakupTime(float a_width, const Fluid& a_fluid)
		{
			return 12.0f * (std::sqrt(a_fluid.density * a_width * a_width * a_width / a_fluid.tension) +
							   3.0f * a_fluid.viscosity * a_width / a_fluid.tension);
		}
	}

	void Stream::Clear()
	{
		_nodes.clear();
		_drops.clear();
		_landings.clear();
		_contact.reset();
		_traceAge = 1e9f;
		_clock = _pendant = _sprayDue = _emitted = _lost = 0.0f;
		_open = _started = false;
	}

	float Stream::Airborne() const
	{
		float volume = _pendant;
		for (const auto& node : _nodes) {
			volume += node.volume;
		}
		for (const auto& drop : _drops) {
			volume += drop.volume;
		}
		return volume;
	}

	void Stream::Step(float a_delta, const Nozzle& a_nozzle, const Fluid& a_fluid, const Tuning& a_tuning, const Trace& a_trace)
	{
		_landings.clear();
		if (!_started) {
			_mouth = a_nozzle;
			_started = true;
		}
		if (a_delta > 0.0f) {
			_time += a_delta;
			_traceAge += a_delta;
			Advance(a_delta, a_fluid, a_tuning);
			MoveDrops(a_delta, a_fluid, a_tuning);
			Emit(a_delta, a_nozzle, a_tuning, a_trace);
		}
		_mouth = a_nozzle;
		Pinch(a_tuning);
		Land(a_fluid, a_tuning);
		Prune();
	}

	Vec3 Stream::NewerEnd(std::size_t a_index) const
	{
		return a_index + 1 < _nodes.size() ? _nodes[a_index + 1].position : _mouth.position;
	}

	float Stream::RadiusOf(std::size_t a_index) const
	{
		const auto& node = _nodes[a_index];
		const float length = Length(NewerEnd(a_index) - node.position);
		if (length < 1e-4f || node.volume <= 0.0f) {
			return node.bore;
		}
		return std::min(std::sqrt(node.volume / (kPi * length)), node.bore * kWidest);
	}

	Vec3 Stream::FootOf(std::size_t a_index, float* a_share) const
	{
		const auto& node = _nodes[a_index];
		const Vec3  newer = NewerEnd(a_index);
		float       share = 0.0f;  // from the node towards the newer end
		if (node.contact) {
			const float below = Above(*node.contact, node.position);
			const float above = Above(*node.contact, newer);
			if (below < 0.0f && above > 0.0f) {
				share = below / (below - above);
			}
		}
		if (a_share) {
			*a_share = share;
		}
		return Lerp(node.position, newer, share);
	}

	void Stream::Advance(float a_delta, const Fluid& a_fluid, const Tuning& a_tuning)
	{
		for (auto& node : _nodes) {
			node.position = Fall(node.position, node.velocity, a_delta);
			node.velocity += kGravity * a_delta;
			node.age += a_delta;
		}
		for (std::size_t i = 0; i < _nodes.size(); ++i) {
			auto& node = _nodes[i];
			if (node.joined) {
				node.damage += a_delta / std::max(BreakupTime(2.0f * RadiusOf(i), a_fluid) * a_tuning.cohesion, 1e-3f);
			}
		}
	}

	std::optional<Contact> Stream::PathEnd(const Vec3& a_position, const Vec3& a_velocity, const Trace& a_trace) const
	{
		if (!a_trace) {
			return std::nullopt;
		}
		// The path is a parabola: short chords while it bends, longer ones as it falls.
		Vec3  from = a_position;
		float time = 0.0f;
		for (float chord = 0.05f; time < kLongestFall; chord *= 1.25f) {
			time += chord;
			const Vec3 to = Fall(a_position, a_velocity, time);
			if (const auto hit = a_trace(from, to)) {
				return hit;
			}
			from = to;
		}
		return std::nullopt;
	}

	void Stream::Release(const Nozzle& a_from, const Nozzle& a_to, float a_at, float a_travel, const Tuning& a_tuning, const Trace& a_trace)
	{
		const float time = _time - a_travel;
		const float shake = a_tuning.unsteady * 0.05f;
		Vec3        along = Lerp(a_from.direction, a_to.direction, a_at);
		along += Vec3{ Noise(time * 5.0f, _seed), Noise(time * 5.0f, _seed + 1), Noise(time * 5.0f, _seed + 2) } * shake;
		along = Normalize(along, a_to.direction);

		Node node;
		const float speed = Lerp(a_from.speed, a_to.speed, a_at) * (1.0f + a_tuning.unsteady * 0.08f * Noise(time * 7.0f, _seed + 3));
		const Vec3  start = Lerp(a_from.position, a_to.position, a_at);
		node.velocity = along * speed + Lerp(a_from.velocity, a_to.velocity, a_at);
		if (_traceAge > kRetrace || Length(start - _tracedFrom) > kRetraceMove || Dot(along, _tracedAlong) < 0.985f) {
			_contact = PathEnd(start, node.velocity, a_trace);
			_tracedFrom = start;
			_tracedAlong = along;
			_traceAge = 0.0f;
		}
		node.contact = _contact;
		node.position = Fall(start, node.velocity, a_travel);
		node.velocity += kGravity * a_travel;
		node.age = a_travel;
		node.bore = std::sqrt(std::max(a_to.flow, kJetUntil) / (kPi * std::max(speed, 0.05f)));
		node.limit = _random.Range(0.75f, 1.25f);
		node.wobble = _random.Range(-1.0f, 1.0f);
		_nodes.push_back(node);
	}

	void Stream::Emit(float a_delta, const Nozzle& a_nozzle, const Tuning& a_tuning, const Trace& a_trace)
	{
		const float flow = std::max(a_nozzle.flow, 0.0f);
		const bool  jet = flow >= (_open ? kJetUntil : kJetFrom);
		if (!jet) {
			if (_open) {
				// The tail lets go of the mouth: the newest node's liquid ends in one last node.
				Release(_mouth, a_nozzle, 1.0f, 0.0f, a_tuning, a_trace);
				_nodes[_nodes.size() - 2].joined = true;
				_open = false;
				_clock = 0.0f;
			}
			Drip(a_delta, a_nozzle, a_trace);
			return;
		}
		_emitted += flow * a_delta;
		float at = 0.0f;
		if (!_open) {
			Release(_mouth, a_nozzle, 0.0f, a_delta, a_tuning, a_trace);
			_nodes.back().volume = _pendant;  // the drop that hung there goes with it
			_pendant = 0.0f;
			_open = true;
			_clock = 0.0f;
		}
		const float beat = std::clamp(kLeastStretch / flow, kBeat, kSlowBeat);
		while (_clock + (a_delta - at) >= beat) {
			const float step = beat - _clock;
			at += step;
			_nodes.back().volume += flow * step;
			Release(_mouth, a_nozzle, std::clamp(at / a_delta, 0.0f, 1.0f), a_delta - at, a_tuning, a_trace);
			_nodes[_nodes.size() - 2].joined = true;
			_clock = 0.0f;
		}
		_clock += a_delta - at;
		_nodes.back().volume += flow * (a_delta - at);
	}

	// Too little for a stream: a drop gathers at the mouth and falls when it is heavy enough.
	void Stream::Drip(float a_delta, const Nozzle& a_nozzle, const Trace& a_trace)
	{
		const float flow = std::max(a_nozzle.flow, 0.0f);
		_emitted += flow * a_delta;
		_pendant += flow * a_delta;
		if (_pendant < kDripVolume && (flow > 0.0f || _pendant <= 0.0f)) {
			return;
		}
		Drop drop;
		drop.position = a_nozzle.position;
		drop.velocity = a_nozzle.velocity;
		drop.volume = _pendant;
		drop.contact = PathEnd(drop.position, drop.velocity, a_trace);
		_pendant = 0.0f;
		_drops.push_back(drop);
	}

	void Stream::AddDrop(Drop a_drop, const Tuning& a_tuning)
	{
		if (a_drop.volume <= 0.0f) {
			return;
		}
		if (_drops.size() < static_cast<std::size_t>(std::max(a_tuning.maxDrops, 1))) {
			_drops.push_back(a_drop);
			return;
		}
		// No room for another: the nearest takes its liquid, so none goes missing.
		Drop* nearest = &_drops.front();
		float best = 1e18f;
		for (auto& drop : _drops) {
			const Vec3  gap = drop.position - a_drop.position;
			const float distance = Dot(gap, gap);
			if (distance < best) {
				best = distance;
				nearest = &drop;
			}
		}
		nearest->volume += a_drop.volume;
		nearest->spray = nearest->spray && a_drop.spray;
	}

	// The stretch after node a_index contracts into drops.
	void Stream::Shatter(std::size_t a_index, const Tuning& a_tuning)
	{
		auto&       node = _nodes[a_index];
		const auto& newer = _nodes[a_index + 1];
		const float radius = std::max(RadiusOf(a_index), 1e-4f);
		// Surface tension cuts a jet every 4.5 widths.
		const int            count = std::clamp(static_cast<int>(std::lround(node.volume / (kPi * radius * radius * radius * 9.0f))), 1, 3);
		std::array<float, 3> share{};
		float                total = 0.0f;
		for (int i = 0; i < count; ++i) {
			total += share[i] = _random.Range(0.6f, 1.4f);
		}
		for (int i = 0; i < count; ++i) {
			const float along = (static_cast<float>(i) + _random.Range(0.3f, 0.7f)) / static_cast<float>(count);
			Drop        drop;
			drop.position = Lerp(node.position, newer.position, along);
			drop.velocity = Lerp(node.velocity, newer.velocity, along) +
			                Vec3{ _random.Range(-0.06f, 0.06f), _random.Range(-0.06f, 0.06f), _random.Range(-0.06f, 0.06f) };
			drop.volume = node.volume * share[i] / total;
			drop.age = node.age;
			drop.contact = node.contact ? node.contact : newer.contact;
			AddDrop(drop, a_tuning);
		}
		node.volume = 0.0f;
		node.joined = false;
	}

	void Stream::Pinch(const Tuning& a_tuning)
	{
		for (std::size_t i = 0; i + 1 < _nodes.size(); ++i) {
			const auto& node = _nodes[i];
			if (node.joined && !node.landed && (node.damage >= node.limit || RadiusOf(i) < kThinnest)) {
				Shatter(i, a_tuning);
			}
		}
		// A scrap of one or two stretches adrift pulls itself together into drops.
		for (std::size_t begin = 0; begin < _nodes.size();) {
			std::size_t end = begin;
			while (end + 1 < _nodes.size() && _nodes[end].joined) {
				++end;
			}
			const bool atMouth = _open && end + 1 == _nodes.size();
			if (!atMouth && end > begin && end - begin <= 2 && !_nodes[begin].landed && _nodes[begin].damage > 0.05f) {
				for (std::size_t i = begin; i < end; ++i) {
					Shatter(i, a_tuning);
				}
			}
			begin = end + 1;
		}
	}

	void Stream::Land(const Fluid& a_fluid, const Tuning& a_tuning)
	{
		for (auto& node : _nodes) {
			if (!node.landed && node.contact && Above(*node.contact, node.position) <= 0.0f) {
				node.landed = true;
				// The traced point lies on a chord of the path; this one is on the path itself.
				const float into = -Dot(node.contact->normal, node.velocity);
				const float below = -Above(*node.contact, node.position);
				node.contact->point = node.position - node.velocity * (into > 1e-3f ? below / into : 0.0f);
			}
		}
		for (std::size_t i = 0; i + 1 < _nodes.size(); ++i) {
			auto& node = _nodes[i];
			auto& newer = _nodes[i + 1];
			if (!node.joined || !node.landed) {
				continue;
			}
			if (newer.landed) {
				Touch(*node.contact, node.volume, node.velocity, RadiusOf(i), false, a_fluid, a_tuning);
				node.volume = 0.0f;
				node.joined = false;
			} else if (!newer.contact || !SamePlane(*node.contact, *newer.contact)) {
				// The stream has just been swept off an edge: this stretch tears in two.
				Drop drop;
				drop.position = newer.position;
				drop.velocity = newer.velocity;
				drop.volume = node.volume * 0.5f;
				drop.age = newer.age;
				drop.contact = newer.contact;
				Touch(*node.contact, node.volume * 0.5f, node.velocity, RadiusOf(i), false, a_fluid, a_tuning);
				node.volume = 0.0f;
				node.joined = false;
				AddDrop(drop, a_tuning);
			}
		}
	}

	void Stream::Touch(const Contact& a_contact, float a_volume, const Vec3& a_velocity, float a_radius, bool a_spray, const Fluid& a_fluid, const Tuning& a_tuning)
	{
		const float speed = Length(a_velocity);
		float       volume = a_volume;
		if (!a_spray) {
			const float width = 2.0f * std::max(a_radius, 1e-4f);
			const float weber = a_fluid.density * speed * speed * width / a_fluid.tension;
			const float reynolds = a_fluid.density * speed * width / std::max(a_fluid.viscosity, 1e-6f);
			const float k = std::sqrt(weber) * std::sqrt(std::sqrt(reynolds));
			_sprayDue += volume * std::min(0.05f * std::clamp((k - kSplashFrom) / 300.0f, 0.0f, 1.0f) * a_fluid.splash * a_tuning.splash, 0.3f);
			const float into = -Dot(a_velocity, a_contact.normal);
			const Vec3  skid = (a_velocity + a_contact.normal * into) * 0.3f;
			const Vec3  side = Perpendicular(a_contact.normal);
			const Vec3  other = Cross(a_contact.normal, side);
			while (_drops.size() + _thrown.size() < static_cast<std::size_t>(std::max(a_tuning.maxDrops, 1))) {
				const float size = SphereVolume(_random.Range(0.0009f, 0.0024f));
				if (_sprayDue < size || volume < size) {
					break;
				}
				_sprayDue -= size;
				volume -= size;
				const float turn = _random.Range(0.0f, 2.0f * kPi);
				const float lean = _random.Range(0.35f, 1.15f);
				const float launch = std::min(std::max(into, 0.0f) * _random.Range(0.2f, 0.5f), 2.2f);
				Drop        drop;
				drop.velocity = skid + (a_contact.normal * std::cos(lean) + (side * std::cos(turn) + other * std::sin(turn)) * std::sin(lean)) * launch;
				drop.position = a_contact.point + a_contact.normal * 0.002f + (side * std::cos(turn) + other * std::sin(turn)) * a_radius;
				drop.volume = size;
				drop.contact = a_contact;
				drop.spray = true;
				_thrown.push_back(drop);
			}
			_sprayDue = std::min(_sprayDue, 2.0f * kMillilitre);
		}
		_landings.push_back({ a_contact, volume, speed, a_spray });
	}

	void Stream::MoveDrops(float a_delta, const Fluid& a_fluid, const Tuning& a_tuning)
	{
		for (auto& drop : _drops) {
			const float radius = std::max(SphereRadius(drop.volume), 2e-4f);
			const float speed = Length(drop.velocity);
			// Air drag on a sphere; negligible for a stream, plain to see on spray.
			const float drag = 0.375f * 1.2f / a_fluid.density * 0.5f / radius * speed;
			const Vec3  before = drop.position;
			drop.position = Fall(drop.position, drop.velocity, a_delta);
			drop.velocity = (drop.velocity + kGravity * a_delta) * (1.0f / (1.0f + drag * a_delta));
			drop.age += a_delta;
			if (drop.contact && Above(*drop.contact, drop.position) <= 0.0f) {
				Contact     contact = *drop.contact;
				const float above = std::max(Above(contact, before), 0.0f);
				const float below = -Above(contact, drop.position);
				contact.point = Lerp(before, drop.position, above / std::max(above + below, 1e-6f));
				Touch(contact, drop.volume, drop.velocity, radius, drop.spray, a_fluid, a_tuning);
				drop.volume = 0.0f;
			} else if (drop.age > (drop.spray ? kSprayLife : kLongestFall)) {
				_lost += drop.volume;
				drop.volume = 0.0f;
			}
		}
		std::erase_if(_drops, [](const Drop& a_drop) { return a_drop.volume <= 0.0f; });
	}

	void Stream::Prune()
	{
		_drops.insert(_drops.end(), _thrown.begin(), _thrown.end());
		_thrown.clear();
		std::size_t write = 0;
		bool        older = false;  // whether the node before this one is joined to it
		for (std::size_t read = 0; read < _nodes.size(); ++read) {
			auto&      node = _nodes[read];
			const bool atMouth = _open && read + 1 == _nodes.size();
			if (!node.landed && node.age > kLongestFall && !atMouth) {
				_lost += node.volume;
				node.volume = 0.0f;
				node.joined = false;
			}
			const bool keep = older || node.joined || atMouth;
			older = node.joined;
			if (keep) {
				if (write != read) {
					_nodes[write] = node;
				}
				++write;
			} else {
				_lost += node.volume;
			}
		}
		_nodes.resize(write);
	}
}
