#pragma once

#include <array>
#include <vector>

#include "Puddle.h"
#include "Stream.h"

// Turns the simulation into bone poses for the three meshes of tools/make_meshes.py.
// Shared by the plugin and the offline preview, so what the preview draws is what the
// game is told. The counts are baked into the meshes: change both sides together.

namespace PourFX
{
	inline constexpr std::size_t kTubeBones = 32;                    // Tube00..31, mouth first
	inline constexpr std::size_t kDropsPerMesh = 32;                 // Drop00..63, two bones each
	inline constexpr std::size_t kPuddleBones = 1 + Puddle::kSpokes + Puddle::kRim;  // Pool00..36: centre, ring, edge
	inline constexpr std::size_t kMostTubes = 3;

	struct Bone
	{
		Vec3  position;  // metres
		Frame frame;
		float scale{ 0.0f };  // metres
	};

	struct Tube
	{
		std::array<Bone, kTubeBones> bones;
		float                        span{ 0.0f };  // seconds of flow along it, mouth end to far end
	};

	struct Look
	{
		float width{ 1.0f };  // scales what is drawn, not what flows
	};

	void PoseTubes(const Stream& a_stream, const Look& a_look, std::vector<Tube>& a_tubes);
	// Two bones a drop; a_bones is filled to whole meshes, unused drops shrunk to nothing.
	void PoseDrops(const Stream& a_stream, const Look& a_look, std::vector<Bone>& a_bones);
	void PosePuddle(const Puddle& a_puddle, float a_lift, std::array<Bone, kPuddleBones>& a_bones);
}
