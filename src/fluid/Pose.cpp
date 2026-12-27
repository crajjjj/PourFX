#include "Pose.h"

namespace PourFX
{
	namespace
	{
		constexpr float kNothing = 1e-6f;  // metres: a bone scaled to this shows nothing

		struct Point
		{
			Vec3  position;
			float radius{ 0.0f };
			float age{ 0.0f };
		};

		float Pinched(const Node& a_node)
		{
			const float grown = std::clamp(a_node.damage / std::max(a_node.limit, 0.01f), 0.0f, 1.0f);
			return 1.0f + a_node.wobble * (0.05f + 0.55f * grown * grown);
		}
	}

	void PoseTubes(const Stream& a_stream, const Look& a_look, std::vector<Tube>& a_tubes)
	{
		a_tubes.clear();
		const auto         nodes = a_stream.Nodes();
		std::vector<Point> points;
		// Newest run first: if there are too many, the oldest scraps go undrawn.
		for (std::size_t end = nodes.size(); end > 0 && a_tubes.size() < kMostTubes;) {
			std::size_t begin = end - 1;
			while (begin > 0 && nodes[begin - 1].joined) {
				--begin;
			}
			const std::size_t last = end - 1;
			const bool        atMouth = a_stream.Attached() && end == nodes.size();
			end = begin;
			if (!atMouth && last == begin) {
				continue;
			}
			// From the mouth down, so age rises along the tube.
			points.clear();
			if (atMouth) {
				points.push_back({ a_stream.Mouth().position, nodes[last].bore, 0.0f });
			}
			bool grounded = false;
			for (std::size_t i = last + 1; i-- > begin;) {
				const auto& node = nodes[i];
				// The width at a node is between those of the stretches on its two sides.
				const bool  older = i > begin;
				const bool  newer = i < last || atMouth;
				const float above = newer ? a_stream.RadiusOf(i) : a_stream.RadiusOf(i - 1);
				const float below = older ? a_stream.RadiusOf(i - 1) : above;
				Point       point{ node.position, 0.5f * (above + below) * Pinched(node), node.age };
				if (node.landed && newer) {
					float share = 0.0f;
					point.position = a_stream.FootOf(i, &share);
					const float newerAge = i < last ? nodes[i + 1].age : 0.0f;
					point.age = Lerp(node.age, newerAge, share);
					point.radius = above * 1.25f;  // it spreads as it meets the ground
					points.push_back(point);
					grounded = true;
					break;
				}
				points.push_back(point);
			}
			if (points.size() < 2) {
				continue;
			}
			Tube        tube;
			const float from = points.front().age;
			const float to = points.back().age;
			tube.span = std::max(to - from, 1e-3f);
			std::size_t k = 0;
			for (std::size_t b = 0; b < kTubeBones; ++b) {
				// Evenly spaced in time, not length: the bones crowd where the stream is
				// slow and thick, and the surface texture runs at one constant rate.
				const float age = Lerp(from, to, static_cast<float>(b) / static_cast<float>(kTubeBones - 1));
				while (k + 2 < points.size() && points[k + 1].age < age) {
					++k;
				}
				const auto& a = points[k];
				const auto& c = points[k + 1];
				const float t = std::clamp((age - a.age) / std::max(c.age - a.age, 1e-6f), 0.0f, 1.0f);
				tube.bones[b].position = Lerp(a.position, c.position, t);
				tube.bones[b].scale = std::max(Lerp(a.radius, c.radius, t) * a_look.width, kNothing);
			}
			// Free ends are round.
			if (!atMouth) {
				tube.bones[0].scale *= 0.3f;
				tube.bones[1].scale *= 0.75f;
			}
			if (!grounded) {
				tube.bones[kTubeBones - 1].scale *= 0.3f;
				tube.bones[kTubeBones - 2].scale *= 0.75f;
			}
			Vec3 hint{ 1.0f, 0.0f, 0.0f };
			Vec3 along{ 0.0f, 0.0f, -1.0f };
			for (std::size_t b = 0; b < kTubeBones; ++b) {
				const auto& before = tube.bones[b > 0 ? b - 1 : 0].position;
				const auto& after = tube.bones[std::min(b + 1, kTubeBones - 1)].position;
				along = Normalize(after - before, along);
				tube.bones[b].frame = FrameAlong(along, hint);
				hint = tube.bones[b].frame.x;
			}
			a_tubes.push_back(tube);
		}
	}

	void PoseDrops(const Stream& a_stream, const Look& a_look, std::vector<Bone>& a_bones)
	{
		a_bones.clear();
		const auto add = [&](const Vec3& a_position, const Vec3& a_velocity, float a_volume, bool a_spray) {
			const float speed = Length(a_velocity);
			const Vec3  along = Normalize(a_velocity, { 0.0f, 0.0f, -1.0f });
			// A fast drop is drawn a little long, as the eye sees it.
			const float stretch = 1.0f + std::min(speed * (a_spray ? 0.10f : 0.07f), 0.5f);
			Bone        bone;
			bone.scale = std::max(SphereRadius(a_volume) * a_look.width / std::cbrt(stretch), kNothing);
			bone.frame = FrameAlong(along, { 1.0f, 0.0f, 0.0f });
			const float half = bone.scale * (stretch - 1.0f);
			bone.position = a_position - along * half;
			a_bones.push_back(bone);
			bone.position = a_position + along * half;
			a_bones.push_back(bone);
		};
		for (const auto& drop : a_stream.Drops()) {
			add(drop.position, drop.velocity, drop.volume, drop.spray);
		}
		if (a_stream.Pendant() > 0.0f) {
			// It hangs from the mouth by its top.
			const Vec3 below{ 0.0f, 0.0f, -SphereRadius(a_stream.Pendant()) * 0.8f };
			add(a_stream.Mouth().position + below, {}, a_stream.Pendant(), false);
		}
		if (a_bones.empty()) {
			return;
		}
		Bone hidden;
		hidden.position = a_bones.front().position;
		hidden.scale = kNothing;
		while (a_bones.size() % (kDropsPerMesh * 2)) {
			a_bones.push_back(hidden);
		}
	}

	void PosePuddle(const Puddle& a_puddle, float a_lift, std::array<Bone, kPuddleBones>& a_bones)
	{
		// The mesh is flat with z up; its bones only place points, so all share one scale.
		Frame frame;
		frame.z = a_puddle.normal;
		frame.x = Perpendicular(frame.z);
		frame.y = Cross(frame.z, frame.x);
		const Vec3 lift = a_puddle.normal * a_lift;
		for (auto& bone : a_bones) {
			bone.frame = frame;
			bone.scale = 1.0f;
		}
		a_bones[0].position = a_puddle.centre + lift;
		for (std::size_t i = 0; i < Puddle::kSpokes; ++i) {
			a_bones[1 + i].position = a_puddle.At(i * 2, 0.55f) + lift;
		}
		for (std::size_t i = 0; i < Puddle::kRim; ++i) {
			a_bones[1 + Puddle::kSpokes + i].position = a_puddle.At(i, 1.0f) + lift * 0.5f;
		}
	}
}
