#include "Ground.h"

// The raycast follows OStrands' CastDown (FluidManager.cpp) by LeonVanWinkle (Saint),
// GPL-3.0: same query, taken in any direction and with the surface told apart.

namespace PourFX::Ground
{
	namespace
	{
		constexpr float kSteepest = 0.7f;  // the normal's z a floor has at least, about 45 degrees
		constexpr float kStepOver = 1.0f;  // game units past something ignored
		constexpr int   kMostIgnored = 8;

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

		std::optional<float> WaterHeight(RE::TESObjectCELL* a_cell)
		{
			if (a_cell->cellFlags.none(RE::TESObjectCELL::Flag::kHasWater)) {
				return std::nullopt;
			}
			const float height = a_cell->IsInteriorCell() ? a_cell->GetRuntimeData().waterHeight : a_cell->GetExteriorWaterHeight();
			return std::abs(height) < 1e6f ? std::optional(height) : std::nullopt;  // the "none" values are huge
		}
	}

	std::optional<Contact> Cast(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_from, const RE::NiPoint3& a_to, const RE::TESObjectREFR* a_ignore, Sees a_sees, bool a_hitActors)
	{
		auto* world = a_cell ? a_cell->GetbhkWorld() : nullptr;
		if (!world) {
			return std::nullopt;
		}
		std::optional<Contact> contact;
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
				if (!world->PickObject(pick) || !pick.rayOutput.HasHit()) {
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
				const bool  skip = IsUnseen(layer) || (ref && ref == a_ignore) || (actor && !a_hitActors) || (a_sees == Sees::kFixed && (actor || loose));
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
					actor ? Surface::kBody : loose ? Surface::kLoose : normal.z >= kSteepest ? Surface::kFloor : Surface::kWall };
				break;
			}
		}
		if (const auto water = WaterHeight(a_cell); water && a_from.z > *water && a_to.z <= *water && (!contact || contact->point.z < *water)) {
			const RE::NiPoint3 point = a_from + (a_to - a_from) * ((a_from.z - *water) / (a_from.z - a_to.z));
			contact = Contact{ { point.x, point.y, point.z }, { 0.0f, 0.0f, 1.0f }, Surface::kWater };
		}
		return contact;
	}
}
