#pragma once

#include "Settings.h"
#include "fluid/Pose.h"

namespace PourFX
{
	// Whose axes a pour's direction and offset are in. The numbers are the Papyrus API's.
	enum class Space : std::int32_t
	{
		kSource = 0,  // x right, y forward, z up, turning with the source
		kNode = 1,    // the node's own axes
		kWorld = 2    // the world's; the offset is then the place itself, not relative to anything
	};

	struct Order
	{
		RE::ObjectRefHandle source;
		std::string         node;     // empty: the source's root
		std::string         liquid;
		float               flow{ 0.0f };     // millilitres per second
		float               seconds{ 0.0f };  // 0: until stopped (or empty)
		float               volume{ 0.0f };   // millilitres; above 0 it drains like a vessel, strong at first
		float               speed{ 0.0f };    // metres per second at the mouth; 0: from the flow
		Space               space{ Space::kSource };
		RE::NiPoint3        direction{ 0.0f, 0.6f, -0.8f };
		RE::NiPoint3        offset;  // game units
	};

	// Every pour in the game. Start, the stops and the queries are safe from any thread:
	// they queue a request or read a snapshot. The rest runs on the main thread.
	class Pours
	{
	public:
		static Pours& Get();

		std::int32_t Start(Order a_order);  // the pour's handle, 0 when refused
		void         Stop(std::int32_t a_handle);
		void         StopFrom(RE::ObjectRefHandle a_source);
		void         StopAll(bool a_clear);  // a_clear: the liquid and the puddles vanish as well
		void         SetFlow(std::int32_t a_handle, float a_flow);
		void         SetPuddles(std::int32_t a_handle, bool a_on);

		[[nodiscard]] bool        IsPouring(std::int32_t a_handle) const;
		[[nodiscard]] float       Poured(std::int32_t a_handle) const;  // millilitres so far; 0 once it has ended
		[[nodiscard]] std::string Status() const;

		void Update(float a_delta);
		void Reset();

	private:
		struct Mesh
		{
			RE::NiPointer<RE::NiNode>    root;
			std::vector<RE::NiAVObject*> bones;  // kept alive by root
			RE::BSGeometry*              shape{ nullptr };
			std::string                  path;
			std::uint32_t                shaded{ 0 };  // the settings generation it is shaded for
			bool                         ownMaterial{ false };
			bool                         used{ false };
		};

		// What has meshes of its own in the scene: a pour's stream and drops, a pool's puddles.
		struct Drawn
		{
			Liquid                    liquid;
			RE::NiPoint3              origin;  // the world position of the simulation's zero
			RE::NiPointer<RE::NiNode> root;
			std::vector<Mesh>         meshes;
		};

		// The puddles of one liquid in one cell. Every pour of it there feeds them, so a stream
		// that lands in another's puddle makes it bigger instead of laying one of its own on it.
		// The landscape's height under each point of a puddle, kept until it grows or shrinks.
		struct Draped
		{
			Vec3                            centre;
			float                           radius{ 0.0f };
			std::array<float, kPuddleBones> heights{};  // world z, game units; kNoHeight where the point is not on it
		};

		struct Pool : Drawn
		{
			explicit Pool(std::uint32_t a_seed) :
				puddles(a_seed) {}

			Puddles                          puddles;
			RE::FormID                       cell{ 0 };
			std::vector<Landing>             landings;  // of this frame, in its own frame
			std::vector<RE::ObjectRefHandle> sources;   // of the pours that fed it; the ground under them is looked for through them
			std::vector<Draped>              draped;    // for the puddles that lie on the landscape
		};

		struct Pour : Drawn
		{
			explicit Pour(std::int32_t a_handle) :
				handle(a_handle), stream(static_cast<std::uint32_t>(a_handle) * 7919u) {}

			std::int32_t          handle;
			Order                 order;
			Stream                stream;
			std::shared_ptr<Pool> pool;  // once something has landed
			RE::FormID            cell{ 0 };
			bool                  flowing{ true };
			bool                  placed{ false };
			bool                  pooling{ true };  // what lands leaves puddles
			float                 time{ 0.0f };
			float                 left{ 0.0f };     // of order.volume
			float                 ending{ -1.0f };  // seconds into closing the mouth, once that began
			float                 absent{ 0.0f };   // seconds without a mouth

			RE::NiPoint3                  mouth;  // where the node was last frame
			Vec3                          motion;
			RE::NiPointer<RE::NiAVObject> model;  // the 3D node was looked up in
			RE::NiPointer<RE::NiAVObject> node;
			float                         lookedUp{ 0.0f };
			float                         scroll{ 0.0f };
		};

		struct Request
		{
			enum class Kind
			{
				kStart,
				kStop,
				kStopFrom,
				kStopAll,
				kClear,
				kFlow,
				kPuddles
			};

			Kind         kind{ Kind::kStart };
			std::int32_t handle{ 0 };
			Order        order;
			bool         on{ false };
		};

		void Queue(Request a_request);
		void Apply(Request& a_request, const Settings& a_settings);
		void  Begin(std::int32_t a_handle, Order& a_order, const Settings& a_settings);
		bool  Advance(Pour& a_pour, float a_delta, const Settings& a_settings);
		bool  Place(Pour& a_pour, float a_delta, Nozzle& a_nozzle);
		void  Schedule(Pour& a_pour, float a_delta, Nozzle& a_nozzle);
		Pool& PoolOf(Pour& a_pour, const Settings& a_settings);
		bool  Settle(Pool& a_pool, std::size_t a_feeding, float a_delta, const Settings& a_settings);
		void  Draw(Pour& a_pour, float a_delta, const Settings& a_settings);
		void  Draw(Pool& a_pool, const Settings& a_settings);
		bool  Mount(Drawn& a_drawn);
		void  Dispose(Drawn& a_drawn);
		void  Publish(bool a_text);  // the poured amounts every frame, the status text when asked

		Mesh*       Acquire(Drawn& a_drawn, const char* a_kind, const char* a_bone, std::size_t a_bones);
		bool        Clone(Mesh& a_mesh, const char* a_bone, std::size_t a_bones);
		static void Shade(Mesh& a_mesh, const Liquid& a_liquid);
		static void Pose(const Drawn& a_drawn, Mesh& a_mesh, std::span<const Bone> a_bones);
		static void Hide(Drawn& a_drawn);  // what this frame did not use
		static void Drape(const Pool& a_pool, const Puddle& a_puddle, float a_lift, float a_remeasure, std::array<Bone, kPuddleBones>& a_bones, std::vector<Draped>& a_kept);

		std::vector<std::unique_ptr<Pour>>                         _pours;
		std::vector<std::shared_ptr<Pool>>                         _pools;  // the pours that feed one hold it as well
		std::uint32_t                                              _lastPool{ 0 };
		std::vector<Mesh>                                          _spares;
		std::unordered_map<std::string, RE::NiPointer<RE::NiNode>> _models;  // null: failed to load
		std::shared_ptr<const Settings>                            _settings;
		std::uint32_t                                              _generation{ 0 };
		int                                                        _cloneBudget{ 0 };
		std::vector<Tube>                                          _tubes;
		std::vector<Bone>                                          _drops;

		// What a frame costs, for "pour status".
		float         _cost{ 0.0f };         // milliseconds, averaged over about a second
		float         _worst{ 0.0f };        // the most in the ten seconds running...
		float         _worstBefore{ 0.0f };  // ...and in the ten before
		float         _window{ 0.0f };       // seconds into the ten running
		float         _rays{ 0.0f };         // a frame, averaged
		std::uint64_t _casts{ 0 };           // Ground::Casts at the last frame
		float         _sinceText{ 0.0f };    // seconds since the status text was written
		std::size_t   _toldOf{ 0 };          // pours and pools it was written for

		mutable std::mutex                      _lock;  // guards what is below
		std::vector<Request>                    _requests;
		std::unordered_map<std::int32_t, float> _live;  // handle, millilitres poured
		std::string                             _status;
		std::int32_t                            _lastHandle{ 0 };
	};
}
