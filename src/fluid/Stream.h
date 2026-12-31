#pragma once

#include <array>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include "Math.h"

// A poured stream without a particle solver. The liquid is a chain of nodes let go at
// the mouth at a steady beat; each falls freely on its own. The liquid let go between
// two nodes stays between them, so its width follows from its volume and the distance
// the two have drifted apart: a stream thins as it speeds up, as a real one does.
// Surface tension pinches a thin stream into drops (Weber's jet breakup time); what
// lands is reported to the caller and throws a splash.

namespace PourFX
{
	enum class Surface : std::uint8_t
	{
		kFloor,  // carries a puddle
		kWall,   // too steep for one
		kBody,   // an actor
		kLoose,  // something that can be moved: a bucket, a tankard; it keeps what it gets
		kWater   // open water
	};

	struct Contact
	{
		Vec3         point;
		Vec3         normal{ 0.0f, 0.0f, 1.0f };
		Surface      surface{ Surface::kFloor };
		std::uint8_t layer{ 0 };  // the game's collision layer of what was hit; passed on, never read here
	};

	// The first thing in the way between two points, if any.
	using Trace = std::function<std::optional<Contact>(const Vec3& a_from, const Vec3& a_to)>;

	// What the liquid is made of.
	struct Fluid
	{
		float density{ 1000.0f };   // kg per cubic metre
		float tension{ 0.072f };    // newtons per metre
		float viscosity{ 0.001f };  // pascal seconds
		float splash{ 1.0f };       // scales the spray thrown up on impact
		float depth{ 0.004f };      // metres a puddle stands high on a flat floor
	};

	struct Tuning
	{
		float unsteady{ 0.4f };  // 0 a laboratory jet, 1 a shaky hand
		float cohesion{ 1.0f };  // scales the time a stream holds before it breaks up
		float splash{ 1.0f };    // scales the spray of every liquid
		int   maxDrops{ 64 };
	};

	// The mouth the liquid leaves, this frame.
	struct Nozzle
	{
		Vec3  position;
		Vec3  direction{ 0.0f, 0.0f, -1.0f };
		Vec3  velocity;       // of the mouth itself
		float flow{ 0.0f };   // cubic metres per second; 0 closes it
		float speed{ 0.8f };  // metres per second along direction
	};

	struct Node
	{
		Vec3                   position;
		Vec3                   velocity;
		float                  age{ 0.0f };
		float                  volume{ 0.0f };  // of the liquid between this node and the next newer one
		float                  bore{ 0.0f };    // the stream's radius at the mouth when it was let go
		float                  damage{ 0.0f };  // how far the pinching has got, breaks at limit
		float                  limit{ 1.0f };
		float                  wobble{ 0.0f };  // -1 to 1, which way the pinching goes here
		std::optional<Contact> contact;         // where its path ends
		bool                   joined{ false }; // to the next newer node
		bool                   landed{ false }; // past its contact; falls on unseen so the last stretch keeps its width
	};

	struct Drop
	{
		Vec3                   position;
		Vec3                   velocity;
		float                  volume{ 0.0f };
		float                  age{ 0.0f };
		std::optional<Contact> contact;
		bool                   spray{ false };  // thrown up by an impact; does not splash again
	};

	struct Landing
	{
		Contact contact;
		float   volume{ 0.0f };
		float   speed{ 0.0f };
		bool    spray{ false };
	};

	class Stream
	{
	public:
		explicit Stream(std::uint32_t a_seed = 1) :
			_random(a_seed), _seed(a_seed) {}

		void Step(float a_delta, const Nozzle& a_nozzle, const Fluid& a_fluid, const Tuning& a_tuning, const Trace& a_trace);
		void Clear();

		[[nodiscard]] bool Idle() const { return _nodes.empty() && _drops.empty() && _pendant <= 0.0f; }
		[[nodiscard]] bool Attached() const { return _open; }  // the newest node hangs on the mouth

		[[nodiscard]] std::span<const Node>    Nodes() const { return _nodes; }  // oldest first
		[[nodiscard]] std::span<const Drop>    Drops() const { return _drops; }
		[[nodiscard]] std::span<const Landing> Landings() const { return _landings; }  // of the last step
		[[nodiscard]] const Nozzle&            Mouth() const { return _mouth; }
		[[nodiscard]] float                    Pendant() const { return _pendant; }  // volume of the drop gathering at the mouth
		[[nodiscard]] float                    Emitted() const { return _emitted; }  // cubic metres since Clear
		[[nodiscard]] float                    Lost() const { return _lost; }        // fell past everything
		[[nodiscard]] float                    Airborne() const;                     // cubic metres in nodes, drops and pendant

		// The radius of the stretch from node a_index to the next newer one (or to the
		// mouth, for the newest).
		[[nodiscard]] float RadiusOf(std::size_t a_index) const;
		// Where the liquid of a landed node's stretch meets its surface.
		[[nodiscard]] Vec3 FootOf(std::size_t a_index, float* a_share = nullptr) const;

	private:
		void Advance(float a_delta, const Fluid& a_fluid, const Tuning& a_tuning);
		void Emit(float a_delta, const Nozzle& a_nozzle, const Tuning& a_tuning, const Trace& a_trace);
		void Drip(float a_delta, const Nozzle& a_nozzle, const Trace& a_trace);
		void Release(const Nozzle& a_from, const Nozzle& a_to, float a_at, float a_travel, const Tuning& a_tuning, const Trace& a_trace);
		void Pinch(const Tuning& a_tuning);
		void Shatter(std::size_t a_index, const Tuning& a_tuning);
		void Land(const Fluid& a_fluid, const Tuning& a_tuning);
		void MoveDrops(float a_delta, const Fluid& a_fluid, const Tuning& a_tuning);
		void Touch(const Contact& a_contact, float a_volume, const Vec3& a_velocity, float a_radius, bool a_spray, const Fluid& a_fluid, const Tuning& a_tuning);
		void AddDrop(Drop a_drop, const Tuning& a_tuning);
		void Prune();

		[[nodiscard]] Vec3                   NewerEnd(std::size_t a_index) const;
		[[nodiscard]] std::optional<Contact> PathEnd(const Vec3& a_position, const Vec3& a_velocity, const Trace& a_trace) const;

		std::vector<Node>      _nodes;
		std::vector<Drop>      _drops;
		std::vector<Drop>      _thrown;  // spray made while _drops is being walked
		std::vector<Landing>   _landings;
		Nozzle                 _mouth;
		std::optional<Contact> _contact;        // the last traced path's end
		Vec3                   _tracedFrom;
		Vec3                   _tracedAlong;
		float                  _traceAge{ 1e9f };
		float                  _clock{ 0.0f };  // since the newest node was let go
		float                  _time{ 0.0f };
		float                  _pendant{ 0.0f };
		float                  _sprayDue{ 0.0f };
		float                  _emitted{ 0.0f };
		float                  _lost{ 0.0f };
		Random                 _random;
		std::uint32_t          _seed;
		bool                   _open{ false };
		bool                   _started{ false };
	};
}
