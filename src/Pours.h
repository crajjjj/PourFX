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

		struct Pour
		{
			explicit Pour(std::int32_t a_handle) :
				handle(a_handle), stream(static_cast<std::uint32_t>(a_handle) * 7919u), puddles(static_cast<std::uint32_t>(a_handle) * 104729u) {}

			std::int32_t handle;
			Order        order;
			Liquid       liquid;
			Stream       stream;
			Puddles      puddles;
			RE::FormID   cell{ 0 };
			RE::NiPoint3 origin;  // the world position of the simulation's zero
			bool         flowing{ true };
			bool         placed{ false };
			bool         pooling{ true };  // what lands leaves puddles
			float        time{ 0.0f };
			float        left{ 0.0f };     // of order.volume
			float        ending{ -1.0f };  // seconds into closing the mouth, once that began
			float        absent{ 0.0f };   // seconds without a mouth

			RE::NiPoint3                  mouth;  // where the node was last frame
			Vec3                          motion;
			RE::NiPointer<RE::NiAVObject> model;  // the 3D node was looked up in
			RE::NiPointer<RE::NiAVObject> node;
			float                         lookedUp{ 0.0f };

			RE::NiPointer<RE::NiNode> root;
			std::vector<Mesh>         meshes;
			float                     scroll{ 0.0f };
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
		void Begin(std::int32_t a_handle, Order& a_order, const Settings& a_settings);
		bool Advance(Pour& a_pour, float a_delta, const Settings& a_settings);
		bool Place(Pour& a_pour, float a_delta, Nozzle& a_nozzle);
		void Schedule(Pour& a_pour, float a_delta, Nozzle& a_nozzle);
		void Draw(Pour& a_pour, float a_delta, const Settings& a_settings);
		bool Mount(Pour& a_pour);
		void Dispose(Pour& a_pour);
		void Publish();

		Mesh*       Acquire(Pour& a_pour, const char* a_kind, const char* a_bone, std::size_t a_bones);
		bool        Clone(Mesh& a_mesh, const char* a_bone, std::size_t a_bones);
		static void Shade(Mesh& a_mesh, const Liquid& a_liquid);
		static void Pose(const Pour& a_pour, Mesh& a_mesh, std::span<const Bone> a_bones);

		std::vector<std::unique_ptr<Pour>>                         _pours;
		std::vector<Mesh>                                          _spares;
		std::unordered_map<std::string, RE::NiPointer<RE::NiNode>> _models;  // null: failed to load
		std::shared_ptr<const Settings>                            _settings;
		std::uint32_t                                              _generation{ 0 };
		int                                                        _cloneBudget{ 0 };
		std::vector<Tube>                                          _tubes;
		std::vector<Bone>                                          _drops;

		mutable std::mutex                      _lock;  // guards what is below
		std::vector<Request>                    _requests;
		std::unordered_map<std::int32_t, float> _live;  // handle, millilitres poured
		std::string                             _status;
		std::int32_t                            _lastHandle{ 0 };
	};
}
