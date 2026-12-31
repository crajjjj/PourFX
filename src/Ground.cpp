#include "Ground.h"

#include <set>

// The raycast follows OStrands' CastDown (FluidManager.cpp) by LeonVanWinkle (Saint),
// GPL-3.0: same query, taken in any direction and with the surface told apart.

namespace PourFX::Ground
{
	namespace
	{
		constexpr float kSteepest = 0.7f;  // the normal's z a floor has at least, about 45 degrees
		constexpr float kStepOver = 1.0f;  // game units past something ignored
		constexpr int   kMostIgnored = 8;
		constexpr float kFarthest = 48.0f;  // game units the drawn landscape lies from its collision at most
		constexpr float kAside = 8.0f;      // game units to each side its slope is taken over

		Measured      g_measured;
		std::uint64_t g_casts = 0;

		bool IsLoose(RE::COL_LAYER a_layer)
		{
			switch (a_layer) {
			case RE::COL_LAYER::kClutter:
			case RE::COL_LAYER::kWeapon:
			case RE::COL_LAYER::kProps:
			case RE::COL_LAYER::kProjectile:
			case RE::COL_LAYER::kDebrisSmall:
			case RE::COL_LAYER::kDebrisLarge:
				return true;
			default:
				return false;
			}
		}

		// Collision that is not there for the eye. The capsule an actor walks in is wider
		// than the body; only the body counts.
		bool IsUnseen(RE::COL_LAYER a_layer)
		{
			switch (a_layer) {
			case RE::COL_LAYER::kCharController:
			case RE::COL_LAYER::kBipedNoCC:
			case RE::COL_LAYER::kTrigger:
			case RE::COL_LAYER::kInvisibleWall:
			case RE::COL_LAYER::kStairHelper:
				return true;
			default:
				return false;
			}
		}

		// The landscape's collision has no reference behind it: a rock or a road is a placed
		// object and has one.
		bool IsLandscape(RE::COL_LAYER a_layer, const RE::TESObjectREFR* a_ref)
		{
			return !a_ref && (a_layer == RE::COL_LAYER::kGround || a_layer == RE::COL_LAYER::kTerrain);
		}

		void Measure(Contact& a_contact)
		{
			const auto drawn = LandHeight(a_contact.point.x, a_contact.point.y);
			if (!drawn) {
				return;
			}
			const float off = *drawn - a_contact.point.z;
			if (std::abs(off) > kFarthest) {
				++g_measured.refused;  // a cave mouth, a hole in the landscape: not the ground that was hit
				return;
			}
			++g_measured.points;
			g_measured.sum += std::abs(off);
			if (std::abs(off) > std::abs(g_measured.most)) {
				g_measured.most = off;
			}
			a_contact.point.z = *drawn;
			a_contact.layer = kLand;
			const auto east = LandHeight(a_contact.point.x + kAside, a_contact.point.y);
			const auto west = LandHeight(a_contact.point.x - kAside, a_contact.point.y);
			const auto north = LandHeight(a_contact.point.x, a_contact.point.y + kAside);
			const auto south = LandHeight(a_contact.point.x, a_contact.point.y - kAside);
			if (east && west && north && south) {
				RE::NiPoint3 normal{ (*west - *east) / (2.0f * kAside), (*south - *north) / (2.0f * kAside), 1.0f };
				normal.Unitize();
				if (normal.z >= kSteepest) {
					a_contact.normal = { normal.x, normal.y, normal.z };
				}
			}
		}

		// Once for each kind of outdoor ground: what it is, and whether it was measured.
		void Tell(RE::COL_LAYER a_layer, const RE::hkpCollidable& a_collidable, const RE::TESObjectREFR* a_ref)
		{
			static std::set<std::uint64_t> told;
			const auto* shape = a_collidable.GetShape();
			const auto  type = shape ? static_cast<std::uint32_t>(shape->type) : 0u;
			const auto* base = a_ref ? a_ref->GetBaseObject() : nullptr;
			const auto  key = (static_cast<std::uint64_t>(base ? base->GetFormID() : 0) << 16) | (static_cast<std::uint64_t>(type) << 8) | static_cast<std::uint64_t>(a_layer);
			if (told.size() >= 64 || !told.insert(key).second) {
				return;
			}
			if (IsLandscape(a_layer, a_ref)) {
				logger::info("ground: layer {}, shape type {}, no reference: the landscape, measured", LayerName(static_cast<std::uint8_t>(a_layer)), type);
			} else if (a_ref) {
				logger::info("ground: layer {}, shape type {}, of {:08X} (base {:08X}): a placed object, not measured", LayerName(static_cast<std::uint8_t>(a_layer)), type,
					a_ref->GetFormID(), base ? base->GetFormID() : 0);
			} else {
				logger::info("ground: layer {}, shape type {}, no reference: not measured", LayerName(static_cast<std::uint8_t>(a_layer)), type);
			}
		}

		std::optional<float> WaterHeight(RE::TESObjectCELL* a_cell)
		{
			if (a_cell->cellFlags.none(RE::TESObjectCELL::Flag::kHasWater)) {
				return std::nullopt;
			}
			const float height = a_cell->IsInteriorCell() ? a_cell->GetRuntimeData().waterHeight : a_cell->GetExteriorWaterHeight();
			return std::abs(height) < 1e6f ? std::optional(height) : std::nullopt;  // the "none" values are huge
		}
	}

	std::optional<Contact> Cast(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_from, const RE::NiPoint3& a_to, std::span<const RE::TESObjectREFR* const> a_ignore,
		const How& a_how)
	{
		auto* world = a_cell ? a_cell->GetbhkWorld() : nullptr;
		if (!world) {
			return std::nullopt;
		}
		++g_casts;
		std::optional<Contact> contact;
		bool                   landscape = false;
		const float            scale = RE::bhkWorld::GetWorldScale();
		RE::NiPoint3           along = a_to - a_from;
		const float            length = along.Unitize();
		{
			RE::BSReadLockGuard guard(world->worldLock);
			float               start = 0.0f;
			for (int ignored = 0; ignored <= kMostIgnored && start < length; ++ignored) {
				const RE::NiPoint3 from = a_from + along * start;
				RE::bhkPickData    pick{};
				pick.rayInput.from = RE::hkVector4(from * scale);
				pick.rayInput.to = RE::hkVector4(a_to * scale);
				pick.rayInput.filterInfo.SetCollisionLayer(RE::COL_LAYER::kCameraPick);
				pick.rayInput.enableShapeCollectionFilter = true;
				if (!world->PickObject(pick) || !pick.rayOutput.HasHit() || !pick.rayOutput.rootCollidable) {
					break;
				}
				const float fraction = pick.rayOutput.hitFraction;
				if (!(fraction >= 0.0f && fraction <= 1.0f)) {
					break;
				}
				const float at = start + (length - start) * fraction;
				const auto& collidable = *pick.rayOutput.rootCollidable;
				const auto  layer = collidable.GetCollisionLayer();
				const auto* ref = RE::TESHavokUtilities::FindCollidableRef(collidable);
				const bool  actor = ref && ref->IsActor();
				const bool  loose = IsLoose(layer);
				const bool  skip = IsUnseen(layer) || (ref && std::ranges::contains(a_ignore, ref)) || (actor && !a_how.hitActors) ||
				                   (a_how.sees == Sees::kFixed && (actor || loose));
				if (skip) {
					start = at + kStepOver;
					continue;
				}
				const auto&  quad = pick.rayOutput.normal.quad.m128_f32;
				RE::NiPoint3 normal{ quad[0], quad[1], quad[2] };
				if (!(normal.Unitize() > 0.5f)) {
					normal = { 0.0f, 0.0f, 1.0f };
				}
				if (normal.Dot(along) > 0.0f) {
					normal = -normal;
				}
				const RE::NiPoint3 point = a_from + along * at;
				contact = Contact{ { point.x, point.y, point.z }, { normal.x, normal.y, normal.z },
					actor ? Surface::kBody : loose ? Surface::kLoose : normal.z >= kSteepest ? Surface::kFloor : Surface::kWall, static_cast<std::uint8_t>(layer) };
				if (contact->surface == Surface::kFloor && a_cell->IsExteriorCell()) {
					landscape = IsLandscape(layer, ref);
					if (a_how.tell) {
						Tell(layer, collidable, ref);
					}
				}
				break;
			}
		}
		if (landscape && a_how.measureLand) {
			Measure(*contact);  // with the world's lock let go: the height is the game's to tell
		}
		if (const auto water = WaterHeight(a_cell); water && a_from.z > *water && a_to.z <= *water && (!contact || contact->point.z < *water)) {
			const RE::NiPoint3 point = a_from + (a_to - a_from) * ((a_from.z - *water) / (a_from.z - a_to.z));
			contact = Contact{ { point.x, point.y, point.z }, { 0.0f, 0.0f, 1.0f }, Surface::kWater, static_cast<std::uint8_t>(RE::COL_LAYER::kWater) };
		}
		return contact;
	}

	// The height the landscape is drawn at. Its squares of 128 units are drawn as two
	// triangles each, split one way and the other in a checkerboard (the index list
	// TESObjectLAND builds, read from the 1.7.104 exe), and the game's own height query
	// follows that split. The collision lies a few units off it on a hillside, which is
	// where a puddle laid on the collision sinks into the ground.
	//
	// That query trusts the cell it finds. For a cell flagged persistent or empty it looks
	// up no land and then reads through the null it got (0x1401a54c8 in 1.7.104), and for
	// a cell without a land record it makes an empty one. So it is asked only where the
	// land is known to be there and loaded.
	std::optional<float> LandHeight(float a_x, float a_y)
	{
		using Flags = RE::TESForm::RecordFlags;
		auto*              tes = RE::TES::GetSingleton();
		const RE::NiPoint3 at{ a_x, a_y, 0.0f };
		auto*              cell = tes ? tes->GetCell(at) : nullptr;  // attached, or none
		if (!cell || cell->IsInteriorCell() || (cell->GetFormFlags() & (Flags::kPersistent | Flags::kEmpty)) != 0) {
			return std::nullopt;
		}
		const auto* land = cell->GetRuntimeData().cellLand;
		if (!land || !land->loadedData) {
			return std::nullopt;
		}
		float height = 0.0f;
		return tes->GetLandHeight(at, height) && std::isfinite(height) ? std::optional(height) : std::nullopt;
	}

	Measured Landscape()
	{
		return g_measured;
	}

	std::uint64_t Casts()
	{
		return g_casts;
	}

	// CommonLib's names, AnimStatic written anim_static.
	std::string LayerName(std::uint8_t a_layer)
	{
		if (a_layer == kLand) {
			return "land";
		}
		if (a_layer >= std::to_underlying(RE::COL_LAYER::kInvalid)) {
			return {};
		}
		std::string name;
		for (const char c : RE::CollisionLayerToString(static_cast<RE::COL_LAYER>(a_layer))) {
			if (std::isupper(static_cast<unsigned char>(c)) && !name.empty()) {
				name += '_';
			}
			name += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return name;
	}

	std::optional<std::uint8_t> LayerCalled(std::string_view a_name)
	{
		std::string name(a_name);
		std::ranges::transform(name, name.begin(), [](unsigned char a_c) { return static_cast<char>(std::tolower(a_c)); });
		for (std::uint8_t layer = 0; layer < std::to_underlying(RE::COL_LAYER::kInvalid); ++layer) {
			if (LayerName(layer) == name) {
				return layer;
			}
		}
		return name == "land" ? std::optional(kLand) : std::nullopt;
	}
}
