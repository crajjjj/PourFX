// Checks the fluid core against physics worked out by hand, and writes posed frames
// for tools/preview.py. No game needed: xmake build fluidtest && xmake run fluidtest

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "UserFile.h"
#include "fluid/Pose.h"

using namespace PourFX;

namespace
{
	int failures = 0;

	void Check(bool a_ok, const std::string& a_what)
	{
		std::printf("%s  %s\n", a_ok ? "ok  " : "FAIL", a_what.c_str());
		failures += a_ok ? 0 : 1;
	}

	std::string Number(double a_value)
	{
		char text[32];
		std::snprintf(text, sizeof text, "%.4g", a_value);
		return text;
	}

	bool Near(float a_value, float a_wanted, float a_share) { return std::abs(a_value - a_wanted) <= std::abs(a_wanted) * a_share; }

	const Fluid kWater{};
	const Fluid kHoney{ 1420.0f, 0.06f, 8.0f, 0.0f, 0.012f };

	// A floor at z = 0; a table 0.5 m high that ends at y = 0.2; a wall at y = 1.
	std::optional<Contact> Plane(const Vec3& a_from, const Vec3& a_to, float a_height)
	{
		if (a_from.z < a_height || a_to.z >= a_height) {
			return std::nullopt;
		}
		return Contact{ Lerp(a_from, a_to, (a_from.z - a_height) / (a_from.z - a_to.z)) };
	}

	std::optional<Contact> Floor(const Vec3& a_from, const Vec3& a_to) { return Plane(a_from, a_to, 0.0f); }

	std::optional<Contact> Table(const Vec3& a_from, const Vec3& a_to)
	{
		const auto top = Plane(a_from, a_to, 0.5f);
		return top && top->point.y < 0.2f ? top : Floor(a_from, a_to);
	}

	std::optional<Contact> Wall(const Vec3& a_from, const Vec3& a_to)
	{
		const auto floor = Floor(a_from, a_to);
		if (a_from.y < 1.0f && a_to.y >= 1.0f) {
			const float t = (1.0f - a_from.y) / (a_to.y - a_from.y);
			const Vec3  point = Lerp(a_from, a_to, t);
			if (!floor || point.z > 0.0f) {
				return Contact{ point, { 0.0f, -1.0f, 0.0f }, Surface::kWall };
			}
		}
		return floor;
	}

	struct Scene
	{
		Stream       stream{ 77 };
		Puddles      puddles{ 78 };
		Nozzle       nozzle;
		Fluid        fluid{ kWater };
		Tuning       tuning;
		PuddleTuning pool;
		Trace        trace{ Floor };
		float        landed{ 0.0f };
		float        time{ 0.0f };

		void Step(float a_delta)
		{
			stream.Step(a_delta, nozzle, fluid, tuning, trace);
			for (const auto& landing : stream.Landings()) {
				landed += landing.volume;
			}
			puddles.Step(a_delta, stream.Landings(), fluid, pool, trace);
			time += a_delta;
		}

		void Run(float a_seconds, float a_delta = 1.0f / 60.0f)
		{
			for (float t = 0.0f; t < a_seconds - 1e-4f; t += a_delta) {
				Step(a_delta);
			}
		}
	};

	Scene Jet(float a_millilitres, float a_speed, float a_height)
	{
		Scene scene;
		scene.nozzle.position = { 0.0f, 0.0f, a_height };
		scene.nozzle.flow = a_millilitres * kMillilitre;
		scene.nozzle.speed = a_speed;
		return scene;
	}

	void Shape()
	{
		auto scene = Jet(120.0f, 0.8f, 1.0f);
		scene.tuning.unsteady = 0.0f;
		scene.tuning.cohesion = 100.0f;
		scene.Run(2.0f);
		float worst = 0.0f;
		const auto nodes = scene.stream.Nodes();
		for (std::size_t i = 0; i + 2 < nodes.size(); ++i) {
			if (nodes[i].landed) {
				continue;
			}
			const float z = 0.5f * (nodes[i].position.z + nodes[i + 1].position.z);
			const float speed = std::sqrt(0.8f * 0.8f + 2.0f * 9.81f * (1.0f - z));
			const float wanted = std::sqrt(scene.nozzle.flow / (kPi * speed));
			worst = std::max(worst, std::abs(scene.stream.RadiusOf(i) / wanted - 1.0f));
		}
		Check(nodes.size() > 10 && worst < 0.03f, "a falling stream thins as flow = area x speed says, worst error " + Number(worst * 100) + " percent of the width");

		std::vector<Tube> tubes;
		PoseTubes(scene.stream, {}, tubes);
		Check(tubes.size() == 1 && std::abs(tubes[0].bones[kTubeBones - 1].position.z) < 1e-3f, "one tube, and it ends exactly on the floor");
		Check(tubes.size() == 1 && Length(tubes[0].bones[0].position - scene.nozzle.position) < 1e-4f, "and starts exactly at the mouth");
	}

	void Reach()
	{
		auto scene = Jet(120.0f, 2.0f, 1.0f);
		scene.nozzle.direction = { 0.0f, 1.0f, 0.0f };
		scene.tuning.unsteady = 0.0f;
		scene.Run(2.0f);
		const float wanted = 2.0f * std::sqrt(2.0f / 9.81f);
		const auto  pools = scene.puddles.All();
		Check(pools.size() == 1 && Near(pools[0].centre.y, wanted, 0.01f), "a level jet lands where a thrown stone would: " + Number(pools.empty() ? 0 : pools[0].centre.y) + " m, by hand " + Number(wanted));
	}

	void Conservation()
	{
		Random random(5);
		for (const auto& [name, trace] : { std::pair<const char*, Trace>{ "floor", Floor }, { "table edge", Table }, { "wall", Wall } }) {
			auto scene = Jet(150.0f, 1.5f, 1.2f);
			scene.trace = trace;
			float widest = 0.0f;
			std::size_t mostTubes = 0;
			bool  sane = true;
			for (int frame = 0; frame < 1500; ++frame) {
				const float t = scene.time;
				scene.nozzle.position = { 0.2f * std::sin(t * 3.0f), 0.3f * std::sin(t * 2.0f), 1.2f + 0.1f * std::sin(t * 5.0f) };
				scene.nozzle.velocity = { 0.6f * std::cos(t * 3.0f), 0.6f * std::cos(t * 2.0f), 0.5f * std::cos(t * 5.0f) };
				scene.nozzle.direction = Normalize({ std::sin(t), 1.0f, -0.5f }, { 0.0f, 0.0f, -1.0f });
				scene.nozzle.flow = (frame / 200 % 2 ? 0.5f : 150.0f) * kMillilitre * (frame < 1200 ? 1.0f : 0.0f);
				scene.Step(random.Range(0.004f, 0.06f));
				std::vector<Tube> tubes;
				std::vector<Bone> bones;
				PoseTubes(scene.stream, {}, tubes);
				PoseDrops(scene.stream, {}, bones);
				mostTubes = std::max(mostTubes, tubes.size());
				for (const auto& tube : tubes) {
					for (const auto& bone : tube.bones) {
						widest = std::max(widest, bone.scale);
						sane = sane && std::isfinite(Length(bone.position)) && std::isfinite(bone.scale) && std::abs(Length(bone.frame.x) - 1.0f) < 1e-3f &&
						       std::abs(Dot(bone.frame.x, bone.frame.y)) < 1e-3f && bone.position.z > -0.01f;
					}
				}
				for (const auto& bone : bones) {
					sane = sane && std::isfinite(Length(bone.position)) && std::isfinite(bone.scale) && bone.scale < 0.05f;
				}
			}
			const float out = scene.stream.Emitted();
			const float in = scene.landed + scene.stream.Airborne() + scene.stream.Lost();
			Check(Near(in, out, 0.005f), std::string("no liquid appears or goes missing, ") + name + ": " + Number(out / kMillilitre) + " ml out, " + Number(in / kMillilitre) + " accounted for, " + Number(scene.stream.Lost() / kMillilitre) + " lost");
			Check(scene.stream.Idle(), std::string("and all of it comes down once the mouth is closed, ") + name);
			Check(sane && widest < 0.03f, std::string("poses stay sane under a swinging mouth and uneven frames, ") + name + ": widest " + Number(widest * 1000) + " mm, most tubes " + Number(static_cast<double>(mostTubes)));
		}
	}

	void FrameRate()
	{
		float landed[3]{};
		int   at = 0;
		for (const float fps : { 24.0f, 60.0f, 240.0f }) {
			auto scene = Jet(120.0f, 0.8f, 1.0f);
			scene.Run(5.0f, 1.0f / fps);
			landed[at++] = scene.landed / kMillilitre;
		}
		Check(Near(landed[0], landed[1], 0.02f) && Near(landed[2], landed[1], 0.02f),
			"the same pour at 24, 60 and 240 frames a second: " + Number(landed[0]) + ", " + Number(landed[1]) + ", " + Number(landed[2]) + " ml landed in 5 s");
	}

	void Breakup()
	{
		const auto dropsOf = [](float a_flow, const Fluid& a_fluid) {
			auto scene = Jet(a_flow, 0.6f, 1.2f);
			scene.fluid = a_fluid;
			scene.Run(1.5f);
			int seen = 0;
			for (int i = 0; i < 60; ++i) {
				scene.Step(1.0f / 60.0f);
				for (const auto& drop : scene.stream.Drops()) {
					seen += drop.spray ? 0 : 1;
				}
			}
			return seen / 60.0f;
		};
		const float thin = dropsOf(6.0f, kWater), thick = dropsOf(150.0f, kWater), honey = dropsOf(6.0f, kHoney);
		Check(thin > 2.0f && thick < 1.0f && honey < 0.5f, "a thin stream of water breaks into drops (" + Number(thin) + " in the air), a thick one (" + Number(thick) + ") and honey (" + Number(honey) + ") hold");
		auto drip = Jet(1.0f, 0.6f, 1.0f);
		drip.Run(5.0f);
		Check(drip.stream.Nodes().empty() && drip.landed > 3.5f * kMillilitre, "a trickle of 1 ml/s drips instead of streaming");
	}

	void Ground()
	{
		auto scene = Jet(200.0f, 0.5f, 1.0f);
		scene.nozzle.position.y = 0.05f;
		scene.trace = Table;
		scene.Run(6.0f);
		bool over = false;
		float widest = 0.0f;
		for (const auto& pool : scene.puddles.All()) {
			for (std::size_t i = 0; i < Puddle::kRim; ++i) {
				const Vec3 edge = pool.At(i, 1.0f);
				over = over || (edge.z > 0.4f && edge.y > 0.21f);
				widest = std::max(widest, Length(edge - pool.centre));
			}
		}
		Check(!over && widest > 0.15f, "a puddle on a table spreads (" + Number(widest) + " m) but not past the edge");

		auto drying = Jet(120.0f, 0.8f, 1.0f);
		drying.pool = { true, 0.6f, 2.0f, 2.0f };
		drying.Run(3.0f);
		drying.nozzle.flow = 0.0f;
		drying.Run(3.0f);
		const bool there = !drying.puddles.All().empty();
		drying.Run(3.0f);
		Check(there && drying.puddles.All().empty(), "a puddle outlives the pour, then dries up");

		auto wall = Jet(120.0f, 3.5f, 1.0f);
		wall.nozzle.direction = { 0.0f, 1.0f, 0.0f };
		wall.trace = Wall;
		wall.Run(3.0f);
		const auto pools = wall.puddles.All();
		Check(!pools.empty() && pools[0].centre.z < 0.01f && pools[0].centre.y > 0.9f, "liquid thrown at a wall collects at its foot");
	}

	// Two streams of one liquid with one set of puddles, as the plugin gives every pour of a
	// liquid in a cell.
	std::size_t Shared(float a_apart, float a_seconds, const Trace& a_ground = Floor)
	{
		Stream       left{ 91 }, right{ 92 };
		Puddles      shared{ 93 };
		Nozzle       one, other;
		const Tuning tuning;
		PuddleTuning pool;
		pool.life = 60.0f;
		one.position = { 0.0f, 0.0f, 0.6f };
		other.position = { a_apart, 0.0f, 0.6f };
		one.flow = other.flow = 200.0f * kMillilitre;
		shared.Limit(2 * Puddles::kMost);
		std::vector<Landing> landings;
		for (float t = 0.0f; t < a_seconds; t += 1.0f / 60.0f) {
			left.Step(1.0f / 60.0f, one, kWater, tuning, a_ground);
			right.Step(1.0f / 60.0f, other, kWater, tuning, a_ground);
			landings.assign(left.Landings().begin(), left.Landings().end());
			landings.insert(landings.end(), right.Landings().begin(), right.Landings().end());
			shared.Step(1.0f / 60.0f, landings, kWater, pool, a_ground);
		}
		return shared.All().size();
	}

	void Share()
	{
		const auto close = Shared(0.03f, 3.0f);
		Check(close == 1, "a stream that lands in another's puddle feeds it, no puddle on top: " + Number(static_cast<double>(close)));
		const auto early = Shared(0.25f, 1.0f);
		const auto late = Shared(0.25f, 6.0f);
		Check(early == 2 && late == 1, "two streams 25 cm apart make two puddles (" + Number(static_cast<double>(early)) + "), one once a puddle grows over the other's middle (" +
										   Number(static_cast<double>(late)) + ")");
		// The floor is 6 cm higher past x = 0.15: a step no edge crosses, close enough in height to count as one level.
		const auto step = Shared(0.25f, 6.0f, [](const Vec3& a_from, const Vec3& a_to) { return Plane(a_from, a_to, a_from.x + a_to.x > 0.3f ? 0.06f : 0.0f); });
		Check(step == 2, "but not over a step between them: " + Number(static_cast<double>(step)));
	}

	// What the menu does to PourFX_User.toml.
	void Menu()
	{
		const std::string file =
			"# mine\r\n"
			"[general]\r\n"
			"debug_log = true  # for a test\r\n"
			"\r\n"
			"[liquid.diluted_milk]\r\n"
			"width = 1.25\r\n";
		const auto spliced = UserFile::Splice(file, { { "general.debug_log", UserFile::Literal(false) },
														{ "general.max_pours", UserFile::Literal(12) },
														{ "puddle.remeasure", UserFile::Literal(2.5f) },
														{ "puddle.lifts.land", UserFile::Literal(0.1f) } });
		const auto read = toml::parse(spliced.text);
		Check(spliced.refused.empty() && read["general"]["debug_log"].value<bool>() == false && read["general"]["max_pours"].value<int>() == 12 &&
				  read["puddle"]["remeasure"].value<double>() == 2.5 && read["puddle"]["lifts"]["land"].value<double>() == 0.1,
			"what the menu changes lands in the player's file");
		Check(spliced.text.starts_with("# mine\r\n") && spliced.text.find("debug_log = false  # for a test\r\n") != std::string::npos &&
				  spliced.text.find("[liquid.diluted_milk]\r\nwidth = 1.25\r\n") != std::string::npos,
			"and the comments, liquids and layout in it stay");
		std::size_t bare = 0;
		for (std::size_t i = 0; i < spliced.text.size(); ++i) {
			bare += spliced.text[i] == '\n' && (i == 0 || spliced.text[i - 1] != '\r') ? 1 : 0;
		}
		Check(bare == 0, "in the file's own line endings");

		const auto lifted = UserFile::Splice("[puddle.lifts]\nground = 3\n", { { "puddle.per_stream", UserFile::Literal(4) }, { "puddle.lifts.ground", UserFile::Literal(2.0f) } });
		const auto again = toml::parse(lifted.text);
		Check(lifted.refused.empty() && again["puddle"]["per_stream"].value<int>() == 4 && again["puddle"]["lifts"]["ground"].value<double>() == 2.0,
			"a file with [puddle.lifts] and no [puddle] takes a [puddle] value too");

		const auto fresh = UserFile::Splice("# new\n", { { "stream.width", UserFile::Literal(1.25f) } });
		Check(fresh.refused.empty() && fresh.text == "# new\n\n[stream]\nwidth = 1.25\n", "a new file gets the table and the value");

		Check(UserFile::Literal(0.1f) == "0.1" && UserFile::Literal(5.0f) == "5.0" && UserFile::Literal(12) == "12" && UserFile::Literal(true) == "true",
			"a number is written as it was set: " + UserFile::Literal(0.1f) + ", " + UserFile::Literal(5.0f));

		const auto inlined = UserFile::Splice("[puddle]\nlifts = { ground = 3 }\n", { { "puddle.lifts.land", UserFile::Literal(1.0f) }, { "puddle.lift", UserFile::Literal(0.5f) } });
		Check(inlined.refused == std::vector<std::string>{ "puddle.lifts.land" } && toml::parse(inlined.text)["puddle"]["lift"].value<double>() == 0.5,
			"a value that cannot be put in safely is refused, and the others still go in");

		bool threw = false;
		try {
			UserFile::Splice("[general\nenabled = true\n", { { "general.enabled", "false" } });
		} catch (const toml::parse_error&) {
			threw = true;
		}
		Check(threw, "a file that does not parse is left alone");

		const auto path = (std::filesystem::temp_directory_path() / "PourFX_User_test.toml").string();
		const auto on_disk = [&] {
			std::ifstream stream(path, std::ios::binary);
			return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
		};
		std::filesystem::remove(path);
		const auto made = UserFile::Rewrite(path.c_str(), { { "puddle.per_stream", UserFile::Literal(3) } });
		Check(made.outcome == UserFile::Outcome::kWritten && on_disk().starts_with("# Your own PourFX values") && on_disk().ends_with("\n[puddle]\nper_stream = 3\n"),
			"a missing PourFX_User.toml is made, with a line saying what it is");
		std::ofstream(path, std::ios::binary) << "[stream]\nwidth = 1.2500000  # mine\n[liquid.x]\nopacity = 0.5\n";
		const auto shorter = UserFile::Rewrite(path.c_str(), { { "stream.width", UserFile::Literal(2.0f) } });
		Check(shorter.outcome == UserFile::Outcome::kWritten && on_disk() == "[stream]\nwidth = 2.0  # mine\n[liquid.x]\nopacity = 0.5\n",
			"a value that gets shorter leaves nothing of the old text behind");
		std::ofstream(path, std::ios::binary) << "[stream\nwidth = 1\n";
		const auto broken = UserFile::Rewrite(path.c_str(), { { "stream.width", UserFile::Literal(2.0f) } });
		Check(broken.outcome == UserFile::Outcome::kNotParsed && on_disk() == "[stream\nwidth = 1\n", "a broken file on disk stays as it is: " + broken.why);
		std::ofstream(path, std::ios::binary) << "[stream]\nwidth = 1.0\n";
		std::FILE* held = _fsopen(path.c_str(), "r+b", _SH_DENYRW);
		const auto locked = UserFile::Rewrite(path.c_str(), { { "stream.width", UserFile::Literal(2.0f) } });
		if (held) {
			std::fclose(held);
		}
		Check(held && locked.outcome == UserFile::Outcome::kNotOpened && on_disk() == "[stream]\nwidth = 1.0\n", "and so does one another program holds");
		std::filesystem::remove(path);
	}

	void Cost()
	{
		auto scene = Jet(250.0f, 0.8f, 1.2f);
		scene.Run(3.0f);
		std::vector<Tube>             tubes;
		std::vector<Bone>             bones;
		std::array<Bone, kPuddleBones> pool;
		int                           traces = 0;
		scene.trace = [&](const Vec3& a_from, const Vec3& a_to) {
			++traces;
			return Floor(a_from, a_to);
		};
		constexpr int kFrames = 6000;
		const auto    start = std::chrono::steady_clock::now();
		for (int i = 0; i < kFrames; ++i) {
			scene.Step(1.0f / 60.0f);
			PoseTubes(scene.stream, {}, tubes);
			PoseDrops(scene.stream, {}, bones);
			for (const auto& puddle : scene.puddles.All()) {
				PosePuddle(puddle, 0.005f, pool);
			}
		}
		const double micros = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / kFrames;
		Check(micros < 200.0, "simulating and posing one 250 ml/s stream costs " + Number(micros) + " microseconds a frame, " + Number(static_cast<double>(traces) / kFrames) + " raycasts");
	}

	// ------------------------------------------------------------------ preview frames

	void Write(std::ofstream& a_file, const Bone& a_bone)
	{
		const auto& [x, y, z] = a_bone.frame;
		for (const float v : { a_bone.position.x, a_bone.position.y, a_bone.position.z, x.x, x.y, x.z, y.x, y.y, y.z, z.x, z.y, z.z }) {
			a_file << v << ' ';
		}
		a_file << a_bone.scale << '\n';
	}

	void Save(const Scene& a_scene, const std::filesystem::path& a_folder, const std::string& a_name, const char* a_liquid)
	{
		std::ofstream     file(a_folder / (a_name + ".pose"));
		std::vector<Tube> tubes;
		std::vector<Bone> bones;
		PoseTubes(a_scene.stream, {}, tubes);
		PoseDrops(a_scene.stream, {}, bones);
		file << "liquid " << a_liquid << '\n';
		const auto& mouth = a_scene.nozzle;
		file << "mouth " << mouth.position.x << ' ' << mouth.position.y << ' ' << mouth.position.z << ' ' << mouth.direction.x << ' ' << mouth.direction.y << ' ' << mouth.direction.z << '\n';
		for (const auto& tube : tubes) {
			file << "mesh stream " << kTubeBones << '\n';
			for (const auto& bone : tube.bones) {
				Write(file, bone);
			}
		}
		for (std::size_t i = 0; i < bones.size(); i += kDropsPerMesh * 2) {
			file << "mesh drops " << kDropsPerMesh * 2 << '\n';
			for (std::size_t b = 0; b < kDropsPerMesh * 2; ++b) {
				Write(file, bones[i + b]);
			}
		}
		for (const auto& puddle : a_scene.puddles.All()) {
			std::array<Bone, kPuddleBones> pool;
			PosePuddle(puddle, 0.004f, pool);
			file << "mesh puddle " << kPuddleBones << '\n';
			for (const auto& bone : pool) {
				Write(file, bone);
			}
		}
	}

	void Preview(const std::filesystem::path& a_folder)
	{
		std::filesystem::create_directories(a_folder);
		const auto pour = [&](const char* a_name, const char* a_liquid, const Fluid& a_fluid, float a_flow, float a_speed, const Trace& a_trace, float a_seconds) {
			auto scene = Jet(a_flow, a_speed, 1.0f);
			scene.nozzle.position.y = -0.1f;
			scene.nozzle.direction = Normalize({ 0.0f, 1.0f, -0.35f }, {});
			scene.fluid = a_fluid;
			scene.trace = a_trace;
			scene.Run(a_seconds);
			Save(scene, a_folder, a_name, a_liquid);
			return scene;
		};
		pour("1_start", "water", kWater, 180.0f, 0.9f, Floor, 0.3f);
		auto scene = pour("2_water", "water", kWater, 180.0f, 0.9f, Floor, 3.0f);
		scene.nozzle.flow = 0.0f;
		scene.Run(0.18f);
		Save(scene, a_folder, "3_cut", "water");
		pour("4_wine", "wine", { 990.0f, 0.05f, 0.0015f, 0.8f, 0.004f }, 60.0f, 0.7f, Floor, 3.0f);
		pour("5_trickle", "ale", kWater, 8.0f, 0.5f, Floor, 3.0f);
		pour("6_honey", "honey", kHoney, 40.0f, 0.25f, Floor, 5.0f);
		pour("7_table", "milk", { 1030.0f, 0.05f, 0.002f, 0.7f, 0.005f }, 150.0f, 0.5f, Table, 4.0f);
		auto sway = pour("8_sway", "water", kWater, 180.0f, 0.9f, Floor, 0.5f);
		for (int i = 0; i < 90; ++i) {
			const float t = static_cast<float>(i) / 60.0f;
			sway.nozzle.position.x = 0.25f * std::sin(t * 6.0f);
			sway.nozzle.velocity.x = 1.5f * std::cos(t * 6.0f);
			sway.Step(1.0f / 60.0f);
		}
		Save(sway, a_folder, "8_sway", "water");
	}
}

int main(int a_count, char** a_args)
{
	Shape();
	Reach();
	Conservation();
	FrameRate();
	Breakup();
	Ground();
	Share();
	Menu();
	Cost();
	if (a_count > 1) {
		Preview(a_args[1]);
	}
	std::printf("%d failed\n", failures);
	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
