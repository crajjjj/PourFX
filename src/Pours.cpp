#include "Pours.h"

#include "Ground.h"

namespace PourFX
{
	namespace
	{
		constexpr float kUnits = 70.0f;         // game units in a metre
		constexpr float kTubeRepeat = 3.0f;     // tools/make_meshes.py TUBE_REPEAT
		constexpr float kOpening = 0.12f;       // seconds the mouth takes to open...
		constexpr float kClosing = 0.2f;        // ...and to close
		constexpr float kLeastFlow = 0.5f;      // millilitres per second a draining vessel stops at
		constexpr float kPatience = 1.0f;       // seconds the source may be gone before the pour ends
		constexpr float kLookAgain = 0.5f;      // seconds between lookups of the node by name
		constexpr float kJump = 200.0f;         // game units in one frame that are a teleport, not a motion
		constexpr float kFastest = 10.0f;       // metres per second a mouth can lend its liquid
		constexpr int   kClonesPerFrame = 3;
		constexpr std::size_t kMostSpares = 24;
		constexpr std::size_t kMostSources = 8;  // a pool looks through, for the ground under them
		constexpr std::size_t kMostFeeding = 8;  // pours a pool makes room for: [puddle] per_stream puddles each
		constexpr float       kTextEvery = 0.25f;  // seconds between two writings of the status text
		constexpr float       kDrapeWithin = 32.0f;  // game units the landscape may lie from where a puddle's probes put a point
		constexpr float       kNoHeight = -1e30f;

		RE::NiPoint3 ToWorld(const RE::NiPoint3& a_origin, const Vec3& a_point)
		{
			return { a_origin.x + a_point.x * kUnits, a_origin.y + a_point.y * kUnits, a_origin.z + a_point.z * kUnits };
		}

		Vec3 ToLocal(const RE::NiPoint3& a_origin, const RE::NiPoint3& a_point)
		{
			return { (a_point.x - a_origin.x) / kUnits, (a_point.y - a_origin.y) / kUnits, (a_point.z - a_origin.z) / kUnits };
		}

		float SpeedFor(const Order& a_order)
		{
			// Unless told: a trickle dribbles out, a big flow shoots out.
			return a_order.speed > 0.0f ? a_order.speed : std::clamp(0.45f + 0.35f * std::sqrt(a_order.flow / 120.0f), 0.45f, 2.0f);
		}
	}

	Pours& Pours::Get()
	{
		static auto* pours = new Pours;  // never destroyed: at exit the engine is gone before its nodes could be
		return *pours;
	}

	// ------------------------------------------------------------------ any thread

	std::int32_t Pours::Start(Order a_order)
	{
		const auto settings = Settings::Get();
		if (!settings->enabled || !a_order.source || !(a_order.flow > 0.0f)) {
			return 0;
		}
		if (!settings->Find(a_order.liquid)) {
			logger::warn("no liquid called \"{}\" in PourFX.toml or SKSE\\Plugins\\PourFX", a_order.liquid);
			return 0;
		}
		a_order.flow = std::min(a_order.flow, 2000.0f);
		std::scoped_lock guard(_lock);
		const auto handle = ++_lastHandle;
		_live[handle] = 0.0f;
		_requests.push_back({ Request::Kind::kStart, handle, std::move(a_order) });
		return handle;
	}

	void Pours::Queue(Request a_request)
	{
		std::scoped_lock guard(_lock);
		_requests.push_back(std::move(a_request));
	}

	void Pours::Stop(std::int32_t a_handle) { Queue({ Request::Kind::kStop, a_handle, {} }); }

	void Pours::StopFrom(RE::ObjectRefHandle a_source)
	{
		Request request{ Request::Kind::kStopFrom, 0, {} };
		request.order.source = a_source;
		Queue(std::move(request));
	}

	void Pours::StopAll(bool a_clear) { Queue({ a_clear ? Request::Kind::kClear : Request::Kind::kStopAll, 0, {} }); }

	void Pours::SetFlow(std::int32_t a_handle, float a_flow)
	{
		Request request{ Request::Kind::kFlow, a_handle, {} };
		request.order.flow = a_flow;
		Queue(std::move(request));
	}

	void Pours::SetPuddles(std::int32_t a_handle, bool a_on)
	{
		Request request{ Request::Kind::kPuddles, a_handle, {} };
		request.on = a_on;
		Queue(std::move(request));
	}

	bool Pours::IsPouring(std::int32_t a_handle) const
	{
		std::scoped_lock guard(_lock);
		return _live.contains(a_handle);
	}

	float Pours::Poured(std::int32_t a_handle) const
	{
		std::scoped_lock guard(_lock);
		const auto live = _live.find(a_handle);
		return live != _live.end() ? live->second : 0.0f;
	}

	std::string Pours::Status() const
	{
		std::scoped_lock guard(_lock);
		return _status.empty() ? "Nothing is pouring." : _status;
	}

	// ------------------------------------------------------------------ main thread

	void Pours::Reset()
	{
		const auto detach = [](Drawn& a_drawn) {
			if (a_drawn.root && a_drawn.root->parent) {
				a_drawn.root->parent->DetachChild2(a_drawn.root.get());
			}
		};
		for (auto& pour : _pours) {
			detach(*pour);
		}
		for (auto& pool : _pools) {
			detach(*pool);
		}
		_pours.clear();
		_pools.clear();
		_spares.clear();
		_models.clear();
		std::scoped_lock guard(_lock);
		_requests.clear();
		_live.clear();
		_status.clear();
	}

	void Pours::Update(float a_delta)
	{
		const auto began = std::chrono::steady_clock::now();
		const auto settings = Settings::Get();
		if (settings != _settings) {
			_settings = settings;
			++_generation;
			const auto relook = [&](Drawn& a_drawn) {
				if (const auto* liquid = settings->Find(a_drawn.liquid.name)) {
					a_drawn.liquid = *liquid;
				}
			};
			for (auto& pour : _pours) {
				relook(*pour);
			}
			for (auto& pool : _pools) {
				relook(*pool);
			}
		}
		std::vector<Request> requests;
		{
			std::scoped_lock guard(_lock);
			requests.swap(_requests);
		}
		for (auto& request : requests) {
			Apply(request, *settings);
		}
		if (_pours.empty() && _pools.empty()) {
			return;
		}
		_cloneBudget = kClonesPerFrame;
		std::erase_if(_pours, [&](const std::unique_ptr<Pour>& a_pour) {
			if (settings->enabled && Advance(*a_pour, a_delta, *settings)) {
				return false;
			}
			Dispose(*a_pour);
			std::scoped_lock guard(_lock);
			_live.erase(a_pour->handle);
			return true;
		});
		// After the pours, which have handed over what landed this frame.
		std::erase_if(_pools, [&](const std::shared_ptr<Pool>& a_pool) {
			const auto feeding = static_cast<std::size_t>(a_pool.use_count() - 1);
			if (settings->enabled && Settle(*a_pool, feeding, a_delta, *settings)) {
				return false;
			}
			Dispose(*a_pool);
			return true;
		});
		// The text is for a person: four times a second, and at once when a pour comes or goes.
		_sinceText += a_delta;
		const bool text = _sinceText >= kTextEvery || _pours.size() + _pools.size() != _toldOf;
		if (text) {
			_sinceText = 0.0f;
			_toldOf = _pours.size() + _pools.size();
		}
		Publish(text);

		const float spent = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - began).count();
		const auto  casts = Ground::Casts();
		_cost += (spent - _cost) * 0.05f;
		_rays += (static_cast<float>(casts - _casts) - _rays) * 0.05f;
		_casts = casts;
		_worst = std::max(_worst, spent);
		_window += a_delta;
		if (_window >= 10.0f) {
			_window = 0.0f;
			_worstBefore = std::exchange(_worst, 0.0f);
		}
	}

	void Pours::Apply(Request& a_request, const Settings& a_settings)
	{
		const auto close = [](Pour& a_pour) {
			if (a_pour.flowing && a_pour.ending < 0.0f) {
				a_pour.ending = 0.0f;
			}
		};
		switch (a_request.kind) {
		case Request::Kind::kStart:
			{
				// One more than allowed: the pour that has run the longest closes.
				const auto running = std::ranges::count_if(_pours, [](const auto& a_pour) { return a_pour->flowing && a_pour->ending < 0.0f; });
				if (running >= a_settings.maxPours) {
					const auto oldest = std::ranges::find_if(_pours, [](const auto& a_pour) { return a_pour->flowing && a_pour->ending < 0.0f; });
					close(**oldest);
				}
				// Streams still falling from closed mouths are the first to go.
				if (_pours.size() >= static_cast<std::size_t>(a_settings.maxPours) * 3) {
					const auto left = std::ranges::find_if(_pours, [](const auto& a_pour) { return !a_pour->flowing; });
					if (left != _pours.end()) {
						Dispose(**left);
						_pours.erase(left);
					}
				}
				Begin(a_request.handle, a_request.order, a_settings);
				break;
			}
		case Request::Kind::kFlow:
			for (auto& pour : _pours) {
				if (pour->handle == a_request.handle) {
					if (a_request.order.flow > 0.0f) {
						pour->order.flow = std::min(a_request.order.flow, 2000.0f);
					} else {
						close(*pour);
					}
				}
			}
			break;
		case Request::Kind::kPuddles:
			for (auto& pour : _pours) {
				if (pour->handle == a_request.handle) {
					pour->pooling = a_request.on;
				}
			}
			break;
		case Request::Kind::kClear:
			{
				std::scoped_lock guard(_lock);
				for (auto& pour : _pours) {
					Dispose(*pour);
					_live.erase(pour->handle);  // and no other: a start asked for since is still to come
				}
				_status.clear();
			}
			_pours.clear();
			for (auto& pool : _pools) {
				Dispose(*pool);
			}
			_pools.clear();
			break;
		default:
			for (auto& pour : _pours) {
				if (a_request.kind == Request::Kind::kStopAll || (a_request.kind == Request::Kind::kStop && pour->handle == a_request.handle) ||
					(a_request.kind == Request::Kind::kStopFrom && pour->order.source == a_request.order.source)) {
					close(*pour);
				}
			}
			break;
		}
	}

	void Pours::Begin(std::int32_t a_handle, Order& a_order, const Settings& a_settings)
	{
		const auto* liquid = a_settings.Find(a_order.liquid);
		if (!liquid) {
			std::scoped_lock guard(_lock);
			_live.erase(a_handle);
			return;
		}
		auto pour = std::make_unique<Pour>(a_handle);
		pour->liquid = *liquid;
		pour->left = a_order.volume;
		pour->order = std::move(a_order);
		if (a_settings.debugLog) {
			logger::info("pour {}: {} from \"{}\", {:.0f} ml/s, {:.1f} s, {:.0f} ml", a_handle, liquid->name, pour->order.node, pour->order.flow, pour->order.seconds, pour->order.volume);
		}
		_pours.push_back(std::move(pour));
	}

	// Where the mouth is this frame. False while there is none.
	bool Pours::Place(Pour& a_pour, float a_delta, Nozzle& a_nozzle)
	{
		const auto source = a_pour.order.source.get();
		auto*      cell = source ? source->GetParentCell() : nullptr;
		if (!cell) {
			return false;
		}
		RE::NiPoint3 position = a_pour.order.offset;
		RE::NiPoint3 direction = a_pour.order.direction;
		if (a_pour.order.space != Space::kWorld) {
			const auto* camera = RE::PlayerCamera::GetSingleton();
			auto*       model = source->Get3D(source->IsPlayerRef() && camera && camera->IsInFirstPerson());
			if (!model) {
				return false;
			}
			a_pour.lookedUp -= a_delta;
			if (a_pour.model.get() != model || a_pour.lookedUp <= 0.0f) {
				const bool changed = a_pour.model.get() != model;
				a_pour.model.reset(model);
				a_pour.lookedUp = kLookAgain;
				a_pour.node.reset(a_pour.order.node.empty() ? model : model->GetObjectByName(a_pour.order.node));
				if (!a_pour.node && changed) {
					logger::warn("pour {}: {:08X} has no node called \"{}\"", a_pour.handle, source->GetFormID(), a_pour.order.node);
				}
			}
			if (!a_pour.node) {
				return false;
			}
			const auto& axes = a_pour.order.space == Space::kNode ? a_pour.node->world.rotate : model->world.rotate;
			position = a_pour.node->world.translate + axes * a_pour.order.offset;
			direction = axes * a_pour.order.direction;
		}
		if (!a_pour.placed) {
			a_pour.origin = a_pour.mouth = position;
			a_pour.placed = true;
		}
		// This runs before the game moves its skeletons, so the node is where it was drawn
		// last frame. It is expected to go on as it went, and the stream stays on the mouth.
		RE::NiPoint3 step = position - a_pour.mouth;
		if (step.Length() > kJump) {
			step = {};
			a_pour.motion = {};
		}
		a_pour.mouth = position;
		if (a_delta > 0.0f) {
			Vec3        motion = Vec3{ step.x, step.y, step.z } * (1.0f / (kUnits * a_delta));
			const float speed = Length(motion);
			motion = speed > kFastest ? motion * (kFastest / speed) : motion;
			a_pour.motion = Lerp(a_pour.motion, motion, 1.0f - std::exp(-a_delta / 0.04f));
		}
		a_pour.cell = cell->GetFormID();
		a_nozzle.position = ToLocal(a_pour.origin, position + step);
		a_nozzle.velocity = a_pour.motion;
		a_nozzle.direction = Normalize({ direction.x, direction.y, direction.z }, { 0.0f, 0.0f, -1.0f });
		return true;
	}

	// How much comes out this frame, and how fast.
	void Pours::Schedule(Pour& a_pour, float a_delta, Nozzle& a_nozzle)
	{
		const auto& order = a_pour.order;
		float       flow = order.flow;
		if (order.volume > 0.0f) {
			// Torricelli: a vessel runs with the root of what is left in it, so it starts
			// strong, weakens evenly and ends dripping.
			flow *= std::sqrt(std::clamp(a_pour.left / order.volume, 0.0f, 1.0f));
		}
		a_pour.time += a_delta;
		if (a_pour.ending < 0.0f && ((order.seconds > 0.0f && a_pour.time >= order.seconds) || (order.volume > 0.0f && flow < std::min(kLeastFlow, 0.05f * order.flow)))) {
			a_pour.ending = 0.0f;
		}
		flow *= std::min(a_pour.time / kOpening, 1.0f);
		if (a_pour.ending >= 0.0f) {
			a_pour.ending += a_delta;
			flow *= std::max(1.0f - a_pour.ending / kClosing, 0.0f);
			a_pour.flowing = a_pour.ending < kClosing;
		}
		a_pour.left -= flow * a_delta;
		a_nozzle.flow = a_pour.flowing ? flow * kMillilitre : 0.0f;
		// With the pressure gone it no longer shoots out: the arc falls back to the mouth.
		a_nozzle.speed = SpeedFor(order) * std::max(std::sqrt(flow / order.flow), 0.35f);
	}

	bool Pours::Advance(Pour& a_pour, float a_delta, const Settings& a_settings)
	{
		Nozzle nozzle = a_pour.stream.Mouth();
		nozzle.flow = 0.0f;
		if (a_pour.flowing) {
			if (Place(a_pour, a_delta, nozzle)) {
				a_pour.absent = 0.0f;
				Schedule(a_pour, a_delta, nozzle);
			} else {
				a_pour.absent += a_delta;
				a_pour.flowing = a_pour.absent < kPatience;
			}
			if (!a_pour.flowing) {
				std::scoped_lock guard(_lock);
				_live.erase(a_pour.handle);
			}
		}
		if (!a_pour.placed) {
			return a_pour.flowing;
		}
		auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(a_pour.cell);
		if (!cell || !cell->IsAttached()) {
			return false;  // everyone has left; nothing of it is worth keeping
		}
		const auto                     source = a_pour.order.source.get();
		const RE::TESObjectREFR* const own[] = { source.get() };
		a_pour.stream.Step(a_delta, nozzle, a_pour.liquid.fluid, a_settings.stream, [&](const Vec3& a_from, const Vec3& a_to) {
			auto contact = Ground::Cast(cell, ToWorld(a_pour.origin, a_from), ToWorld(a_pour.origin, a_to), own,
				{ Ground::Sees::kEverything, a_settings.hitActors, a_settings.measureLand, a_settings.debugLog });
			if (contact) {
				contact->point = ToLocal(a_pour.origin, { contact->point.x, contact->point.y, contact->point.z });
			}
			return contact;
		});
		if (const auto landings = a_pour.stream.Landings(); !landings.empty() && a_pour.pooling && a_settings.puddle.enabled) {
			auto&      pool = PoolOf(a_pour, a_settings);
			const Vec3 shift = ToLocal(pool.origin, a_pour.origin);  // from the pour's frame to the pool's
			for (auto landing : landings) {
				landing.contact.point += shift;
				pool.landings.push_back(landing);
			}
		}
		if (!a_pour.flowing && a_pour.stream.Idle()) {
			return false;
		}
		Draw(a_pour, a_delta, a_settings);
		return true;
	}

	// The pool of the pour's liquid in its cell; made when there is none.
	Pours::Pool& Pours::PoolOf(Pour& a_pour, const Settings& a_settings)
	{
		if (a_pour.pool && a_pour.pool->cell == a_pour.cell && std::ranges::contains(_pools, a_pour.pool)) {
			return *a_pour.pool;
		}
		const auto found = std::ranges::find_if(_pools, [&](const auto& a_pool) { return a_pool->cell == a_pour.cell && a_pool->liquid.name == a_pour.liquid.name; });
		if (found != _pools.end()) {
			a_pour.pool = *found;
			if (a_settings.debugLog) {
				logger::info("pour {}: feeds the {} puddles of {} there", a_pour.handle, a_pour.pool->puddles.All().size(), a_pour.liquid.name);
			}
		} else {
			// One more than allowed: the oldest that nothing feeds any more goes.
			if (_pools.size() >= static_cast<std::size_t>(a_settings.maxPours)) {
				const auto idle = std::ranges::find_if(_pools, [](const auto& a_pool) { return a_pool.use_count() == 1; });
				if (idle != _pools.end()) {
					Dispose(**idle);
					_pools.erase(idle);
				}
			}
			auto pool = std::make_shared<Pool>(++_lastPool * 104729u);
			pool->liquid = a_pour.liquid;
			pool->origin = a_pour.origin;
			pool->cell = a_pour.cell;
			_pools.push_back(pool);
			a_pour.pool = std::move(pool);
			if (a_settings.debugLog) {
				logger::info("pour {}: lays the first puddles of {} in cell {:08X}", a_pour.handle, a_pour.liquid.name, a_pour.cell);
			}
		}
		auto& sources = a_pour.pool->sources;
		if (!std::ranges::contains(sources, a_pour.order.source)) {
			if (sources.size() >= kMostSources) {
				sources.erase(sources.begin());
			}
			sources.push_back(a_pour.order.source);
		}
		return *a_pour.pool;
	}

	// Steps the puddles with what landed in them this frame. False once there is nothing left.
	bool Pours::Settle(Pool& a_pool, std::size_t a_feeding, float a_delta, const Settings& a_settings)
	{
		auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(a_pool.cell);
		if (!cell || !cell->IsAttached()) {
			return false;  // everyone has left; nothing of it is worth keeping
		}
		// A barrel stands in its puddle: the ground is looked for through it.
		std::array<RE::NiPointer<RE::TESObjectREFR>, kMostSources> held;
		std::array<const RE::TESObjectREFR*, kMostSources>         through{};
		std::size_t                                                count = 0;
		for (const auto& handle : a_pool.sources) {
			if (auto ref = handle.get(); ref && count < kMostSources) {
				through[count] = ref.get();
				held[count++] = std::move(ref);
			}
		}
		a_pool.puddles.Limit(static_cast<std::size_t>(std::max(a_settings.perStream, 1)) * std::clamp<std::size_t>(a_feeding, 1, kMostFeeding));
		a_pool.puddles.Step(a_delta, a_pool.landings, a_pool.liquid.fluid, a_settings.puddle, [&](const Vec3& a_from, const Vec3& a_to) {
			auto contact = Ground::Cast(cell, ToWorld(a_pool.origin, a_from), ToWorld(a_pool.origin, a_to), std::span(through.data(), count),
				{ Ground::Sees::kFixed, a_settings.hitActors, a_settings.measureLand, a_settings.debugLog });
			if (contact) {
				contact->point = ToLocal(a_pool.origin, { contact->point.x, contact->point.y, contact->point.z });
			}
			return contact;
		});
		a_pool.landings.clear();
		if (a_pool.puddles.All().empty() && a_feeding == 0) {
			return false;
		}
		Draw(a_pool, a_settings);
		return true;
	}

	void Pours::Publish(bool a_text)
	{
		if (!a_text) {
			std::scoped_lock guard(_lock);
			for (const auto& pour : _pours) {
				if (const auto live = _live.find(pour->handle); live != _live.end()) {
					live->second = pour->stream.Emitted() / kMillilitre;
				}
			}
			return;
		}
		std::string status;
		for (const auto& pour : _pours) {
			status += std::format("{}{}: {} from {}, {:.0f} ml/s, {:.0f} ml so far, {} nodes, {} drops", status.empty() ? "" : "; ", pour->handle, pour->liquid.name,
				pour->order.node.empty() ? "the root" : pour->order.node, pour->stream.Mouth().flow / kMillilitre, pour->stream.Emitted() / kMillilitre, pour->stream.Nodes().size(),
				pour->stream.Drops().size());
			if (pour->absent > 0.0f) {
				status += " (no mouth: is the node name right?)";
			}
		}
		// What the puddles lie on, by the names [puddle.lifts] takes.
		for (const auto& pool : _pools) {
			if (pool->puddles.All().empty()) {
				continue;
			}
			std::array<int, 64> on{};
			for (const auto& puddle : pool->puddles.All()) {
				++on[puddle.layer % on.size()];
			}
			std::string where;
			for (std::size_t layer = 0; layer < on.size(); ++layer) {
				if (on[layer] > 0) {
					where += std::format("{}{} on {}", where.empty() ? "" : ", ", on[layer], Ground::LayerName(static_cast<std::uint8_t>(layer)));
				}
			}
			status += std::format("{}{} puddles of {}{}", status.empty() ? "" : "; ", pool->puddles.All().size(), pool->liquid.name, where.empty() ? "" : " (" + where + ")");
		}
		// How far the drawn landscape was from its collision, wherever a pour has met it.
		if (const auto land = Ground::Landscape(); land.points > 0 || land.refused > 0) {
			status += std::format("{}landscape: measured at {} points, {:.1f} units off its collision on average, {:+.1f} at most", status.empty() ? "Nothing is pouring; " : "; ", land.points,
				land.points > 0 ? land.sum / land.points : 0.0, land.most);
			if (land.refused > 0) {
				status += std::format(", {} too far off to count", land.refused);
			}
		}
		if (!_pours.empty() || !_pools.empty()) {
			status += std::format("; cost: {:.2f} ms a frame, {:.2f} at most in 20 s, {:.0f} rays a frame", _cost, std::max(_worst, _worstBefore), _rays);
		}
		std::ranges::replace(status, '%', ' ');  // the console prints it as a format string
		std::scoped_lock guard(_lock);
		_status = std::move(status);
		for (const auto& pour : _pours) {
			if (const auto live = _live.find(pour->handle); live != _live.end()) {
				live->second = pour->stream.Emitted() / kMillilitre;
			}
		}
	}

	// ------------------------------------------------------------------ drawing

	// The node hangs under the cell's own, with its transform undone, so bones are posed in
	// world units.
	bool Pours::Mount(Drawn& a_drawn)
	{
		const auto* player = RE::PlayerCharacter::GetSingleton();
		const auto* model = player ? player->Get3D(false) : nullptr;
		auto*       parent = model ? model->parent : nullptr;
		if (!parent) {
			return false;
		}
		if (!a_drawn.root) {
			a_drawn.root.reset(RE::NiNode::Create(0));
			if (!a_drawn.root) {
				return false;
			}
			a_drawn.root->name = "PourFX";
			a_drawn.root->GetFlags().set(RE::NiAVObject::Flag::kAlwaysDraw);
		}
		if (a_drawn.root->parent != parent) {
			if (a_drawn.root->parent) {
				a_drawn.root->parent->DetachChild2(a_drawn.root.get());
			}
			parent->AttachChild(a_drawn.root.get(), true);
		}
		a_drawn.root->local = parent->world.Invert();
		return true;
	}

	void Pours::Dispose(Drawn& a_drawn)
	{
		if (!a_drawn.root) {
			return;
		}
		for (auto& mesh : a_drawn.meshes) {
			a_drawn.root->DetachChild2(mesh.root.get());
			if (_spares.size() < kMostSpares) {
				mesh.used = false;
				_spares.push_back(std::move(mesh));
			}
		}
		a_drawn.meshes.clear();
		if (a_drawn.root->parent) {
			a_drawn.root->parent->DetachChild2(a_drawn.root.get());
		}
		a_drawn.root.reset();
	}

	bool Pours::Clone(Mesh& a_mesh, const char* a_bone, std::size_t a_bones)
	{
		auto [model, fresh] = _models.try_emplace(a_mesh.path);
		if (fresh) {
			RE::BSModelDB::DBTraits::ArgsType args{};
			const auto                        error = RE::BSModelDB::Demand(a_mesh.path.c_str(), model->second, args);
			if (error != RE::BSResource::ErrorCode::kNone || !model->second) {
				logger::error("could not load meshes\\{} (error {}); that part stays invisible", a_mesh.path, std::to_underlying(error));
				model->second.reset();
			}
		}
		if (!model->second) {
			return false;
		}
		auto* clone = model->second->Clone();
		a_mesh.root.reset(clone ? clone->AsNode() : nullptr);
		if (!a_mesh.root) {
			return false;
		}
		static const RE::BSFixedString shapeName("PourShape");
		auto*                          shape = a_mesh.root->GetObjectByName(shapeName);
		a_mesh.shape = shape ? shape->AsGeometry() : nullptr;
		for (std::size_t i = 0; i < a_bones; ++i) {
			a_mesh.bones.push_back(a_mesh.root->GetObjectByName(std::format("{}{:02}", a_bone, i)));
		}
		if (!a_mesh.shape || std::ranges::contains(a_mesh.bones, nullptr)) {
			logger::error("meshes\\{} is not from this version of PourFX", a_mesh.path);
			model->second.reset();
			return false;
		}
		a_mesh.root->GetFlags().set(RE::NiAVObject::Flag::kAlwaysDraw);
		a_mesh.shape->GetFlags().set(RE::NiAVObject::Flag::kAlwaysDraw);
		return true;
	}

	Pours::Mesh* Pours::Acquire(Drawn& a_drawn, const char* a_kind, const char* a_bone, std::size_t a_bones)
	{
		const auto path = std::format("PourFX\\{}_{}.nif", a_drawn.liquid.mesh, a_kind);
		auto       found = std::ranges::find_if(a_drawn.meshes, [&](const Mesh& a_mesh) { return !a_mesh.used && a_mesh.path == path; });
		if (found == a_drawn.meshes.end()) {
			Mesh       mesh;
			const auto spare = std::ranges::find(_spares, path, &Mesh::path);
			if (spare != _spares.end()) {
				mesh = std::move(*spare);
				_spares.erase(spare);
			} else {
				mesh.path = path;
				if (_cloneBudget <= 0 || (--_cloneBudget, !Clone(mesh, a_bone, a_bones))) {
					return nullptr;
				}
			}
			mesh.root->local = RE::NiTransform{};
			a_drawn.root->AttachChild(mesh.root.get(), true);
			a_drawn.meshes.push_back(std::move(mesh));
			found = std::prev(a_drawn.meshes.end());
			found->shaded = 0;
		}
		if (found->shaded != _generation) {
			Shade(*found, a_drawn.liquid);
			found->shaded = _generation;
		}
		found->used = true;
		return &*found;
	}

	// Clones share one material. Every mesh gets its own, so that streams scroll apart.
	void Pours::Shade(Mesh& a_mesh, const Liquid& a_liquid)
	{
		auto* shader = netimmerse_cast<RE::BSLightingShaderProperty*>(a_mesh.shape->GetGeometryRuntimeData().shaderProperty.get());
		if (!shader || shader->GetMaterialType() != RE::BSShaderMaterial::Type::kLighting) {
			return;
		}
		if (!a_mesh.ownMaterial) {
			auto* shared = static_cast<RE::BSLightingShaderMaterialBase*>(shader->GetBaseMaterial());
			auto* copy = shared ? static_cast<RE::BSLightingShaderMaterialBase*>(shared->Create()) : nullptr;
			if (!copy) {
				return;
			}
			copy->CopyMembers(shared);
			shader->SetMaterial(copy, true);  // takes a copy of its own
			shader->SetupGeometry(a_mesh.shape);
			shader->FinishSetupGeometry(a_mesh.shape);
			copy->~BSLightingShaderMaterialBase();
			RE::free(copy);
			a_mesh.ownMaterial = true;
		}
		shader->SetMaterialAlpha(a_liquid.opacity);
		auto* material = static_cast<RE::BSLightingShaderMaterialBase*>(shader->GetBaseMaterial());
		material->specularColorScale = a_liquid.shine;
		material->specularPower = a_liquid.gloss;
		if (material->GetFeature() == RE::BSShaderMaterial::Feature::kEnvironmentMap) {
			static_cast<RE::BSLightingShaderMaterialEnvmap*>(material)->envMapScale = a_liquid.reflection;
		}
	}

	void Pours::Pose(const Drawn& a_drawn, Mesh& a_mesh, std::span<const Bone> a_bones)
	{
		for (std::size_t i = 0; i < a_bones.size() && i < a_mesh.bones.size(); ++i) {
			const auto& [x, y, z] = a_bones[i].frame;
			auto& local = a_mesh.bones[i]->local;
			local.translate = ToWorld(a_drawn.origin, a_bones[i].position);
			local.scale = std::max(a_bones[i].scale * kUnits, 1e-4f);
			auto& m = local.rotate.entry;
			m[0][0] = x.x, m[1][0] = x.y, m[2][0] = x.z;
			m[0][1] = y.x, m[1][1] = y.y, m[2][1] = y.z;
			m[0][2] = z.x, m[1][2] = z.y, m[2][2] = z.z;
		}
		a_mesh.root->SetAppCulled(false);
	}

	void Pours::Draw(Pour& a_pour, float a_delta, const Settings& a_settings)
	{
		if (!Mount(a_pour)) {
			return;
		}
		const auto* camera = RE::PlayerCamera::GetSingleton();
		const auto* eye = camera ? camera->cameraRoot.get() : nullptr;
		const bool  away = eye && eye->world.translate.GetDistance(a_pour.mouth) > a_settings.maxDistance;
		a_pour.root->SetAppCulled(away);
		if (away) {
			return;
		}
		for (auto& mesh : a_pour.meshes) {
			mesh.used = false;
		}
		const Look look{ a_settings.width * a_pour.liquid.width };
		PoseTubes(a_pour.stream, look, _tubes);
		if (!_tubes.empty()) {
			// The surface pattern runs down with the liquid.
			a_pour.scroll = std::fmod(a_pour.scroll + a_delta / _tubes.front().span * kTubeRepeat, 1.0f);
		}
		for (const auto& tube : _tubes) {
			auto* mesh = Acquire(a_pour, "stream", "Tube", kTubeBones);
			if (!mesh) {
				break;
			}
			Pose(a_pour, *mesh, tube.bones);
			if (mesh->ownMaterial) {
				auto* material = mesh->shape->GetGeometryRuntimeData().shaderProperty->GetBaseMaterial();
				for (auto& offset : material->texCoordOffset) {
					offset.y = -a_pour.scroll;
				}
			}
		}
		PoseDrops(a_pour.stream, look, _drops);
		for (std::size_t i = 0; i < _drops.size(); i += kDropsPerMesh * 2) {
			auto* mesh = Acquire(a_pour, "drops", "Drop", kDropsPerMesh * 2);
			if (!mesh) {
				break;
			}
			Pose(a_pour, *mesh, std::span(_drops).subspan(i, kDropsPerMesh * 2));
		}
		Hide(a_pour);
		RE::NiUpdateData update{};
		a_pour.root->Update(update);
	}

	void Pours::Draw(Pool& a_pool, const Settings& a_settings)
	{
		if (!Mount(a_pool)) {
			return;
		}
		const auto* camera = RE::PlayerCamera::GetSingleton();
		const auto* eye = camera ? camera->cameraRoot.get() : nullptr;
		const bool  away = eye && std::ranges::none_of(a_pool.puddles.All(), [&](const Puddle& a_puddle) {
			return eye->world.translate.GetDistance(ToWorld(a_pool.origin, a_puddle.centre)) <= a_settings.maxDistance;
		});
		a_pool.root->SetAppCulled(away);
		if (away) {
			return;
		}
		for (auto& mesh : a_pool.meshes) {
			mesh.used = false;
		}
		std::array<Bone, kPuddleBones> bones;
		std::vector<Draped>            draped;  // this frame's, in place of the last one's
		for (const auto& puddle : a_pool.puddles.All()) {
			auto* mesh = Acquire(a_pool, "puddle", "Pool", kPuddleBones);
			if (!mesh) {
				break;
			}
			const float lift = a_settings.LiftOn(puddle.layer);
			PosePuddle(puddle, lift / kUnits, bones);
			if (puddle.layer == Ground::kLand) {
				Drape(a_pool, puddle, lift, 0.01f * a_settings.remeasure, bones, draped);
			}
			Pose(a_pool, *mesh, bones);
		}
		a_pool.draped = std::move(draped);
		Hide(a_pool);
		RE::NiUpdateData update{};
		a_pool.root->Update(update);
	}

	// On the landscape every point of a puddle lies at the height the ground is drawn at
	// under it. The puddle's own probes know the ground at two distances along twelve
	// spokes; between those, rough ground goes its own way and the puddle cut into it.
	// The heights are kept until the puddle's radius has changed by a_remeasure of itself.
	void Pours::Drape(const Pool& a_pool, const Puddle& a_puddle, float a_lift, float a_remeasure, std::array<Bone, kPuddleBones>& a_bones, std::vector<Draped>& a_kept)
	{
		const auto old = std::ranges::find_if(a_pool.draped, [&](const Draped& a_draped) {
			return a_draped.centre.x == a_puddle.centre.x && a_draped.centre.y == a_puddle.centre.y && a_draped.centre.z == a_puddle.centre.z;
		});
		Draped draped;
		if (old != a_pool.draped.end() && std::abs(old->radius - a_puddle.radius) <= a_remeasure * a_puddle.radius) {
			draped = *old;
		} else {
			draped.centre = a_puddle.centre;
			draped.radius = a_puddle.radius;
			for (std::size_t i = 0; i < kPuddleBones; ++i) {
				const auto at = ToWorld(a_pool.origin, a_bones[i].position);
				const auto height = Ground::LandHeight(at.x, at.y);
				draped.heights[i] = height && std::abs(*height - at.z) <= kDrapeWithin ? *height : kNoHeight;
			}
		}
		for (std::size_t i = 0; i < kPuddleBones; ++i) {
			if (draped.heights[i] != kNoHeight) {
				// the edge lies lower than the middle, as PosePuddle has it
				a_bones[i].position.z = (draped.heights[i] + (i <= Puddle::kSpokes ? a_lift : 0.5f * a_lift) - a_pool.origin.z) / kUnits;
			}
		}
		a_kept.push_back(draped);
	}

	void Pours::Hide(Drawn& a_drawn)
	{
		for (auto& mesh : a_drawn.meshes) {
			if (!mesh.used) {
				mesh.root->SetAppCulled(true);
			}
		}
	}
}
