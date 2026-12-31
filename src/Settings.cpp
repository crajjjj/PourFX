#include "Settings.h"

#include <map>

#include <toml++/toml.hpp>

#include "Ground.h"
#include "UserFile.h"

namespace PourFX
{
	namespace
	{
		constexpr auto kBaseFile = "Data/SKSE/Plugins/PourFX.toml";
		constexpr auto kAddonFolder = "Data/SKSE/Plugins/PourFX";  // other mods' liquids, read between the two files
		constexpr auto kUserFile = "Data/SKSE/Plugins/PourFX_User.toml";

		std::mutex                         g_lock;
		std::shared_ptr<const Settings>    g_settings = std::make_shared<Settings>();
		std::shared_ptr<const Settings>    g_shipped = g_settings;
		std::map<std::string, std::string> g_unsaved;  // "puddle.lift" to its TOML text: what the menu changed and Save has not written

		// In the order the menu shows them, table by table.
		const Field kFields[]{
			{ "general", "enabled", +[](Settings& a_s) { return &a_s.enabled; }, 0.0f, 0.0f, "PourFX on", nullptr,
				"Off, nothing pours, and running pours and their puddles end." },
			{ "general", "max_pours", +[](Settings& a_s) { return &a_s.maxPours; }, 1.0f, 32.0f, "Pours at once", nullptr,
				"One more closes the one that has run the longest." },
			{ "general", "max_distance", +[](Settings& a_s) { return &a_s.maxDistance; }, 500.0f, 50000.0f, "Draw distance", "%.0f units",
				"Game units from the camera; farther pours are not drawn.", true },
			{ "general", "debug_log", +[](Settings& a_s) { return &a_s.debugLog; }, 0.0f, 0.0f, "Log every pour", nullptr,
				"Every pour that starts and what the ground under it is, in PourFX.log." },

			{ "stream", "width", +[](Settings& a_s) { return &a_s.width; }, 0.25f, 6.0f, "Width", "%.2f",
				"How thick streams and drops are drawn. 1 is true to life, and true to life looks thin." },
			{ "stream", "unsteady", +[](Settings& a_s) { return &a_s.stream.unsteady; }, 0.0f, 2.0f, "Unsteady", "%.2f",
				"0 is straight as from a tap, 1 a shaky hand." },
			{ "stream", "cohesion", +[](Settings& a_s) { return &a_s.stream.cohesion; }, 0.05f, 50.0f, "Cohesion", "%.2f",
				"How long a stream holds before it breaks into drops; below 1 sooner, above 1 later.", true },
			{ "stream", "splash", +[](Settings& a_s) { return &a_s.stream.splash; }, 0.0f, 5.0f, "Splash", "%.2f",
				"Spray thrown up where a stream lands; 0 is none." },
			{ "stream", "max_drops", +[](Settings& a_s) { return &a_s.stream.maxDrops; }, 0.0f, 256.0f, "Drops per pour", nullptr,
				"Drops and spray in the air per pour; every 32 are one draw call." },
			{ "stream", "hit_actors", +[](Settings& a_s) { return &a_s.hitActors; }, 0.0f, 0.0f, "Break on actors", nullptr,
				"Off, streams pass through actors." },

			{ "puddle", "enabled", +[](Settings& a_s) { return &a_s.puddle.enabled; }, 0.0f, 0.0f, "Puddles", nullptr,
				"Off, what lands leaves nothing on the ground." },
			{ "puddle", "per_stream", +[](Settings& a_s) { return &a_s.perStream; }, 1.0f, 12.0f, "Puddles per stream", nullptr,
				"Puddles one stream may keep at once; streams that share their puddles share this too. "
				"Past it a new puddle takes the place of the one left alone longest. Every puddle is drawn on its own, so fewer cost less." },
			{ "puddle", "largest", +[](Settings& a_s) { return &a_s.puddle.largest; }, 0.05f, 3.0f, "Largest", "%.2f m",
				"The radius a puddle stops growing at." },
			{ "puddle", "life", +[](Settings& a_s) { return &a_s.puddle.life; }, 0.0f, 3600.0f, "Stays", "%.0f s",
				"Seconds a puddle stays after the last drop.", true },
			{ "puddle", "drying", +[](Settings& a_s) { return &a_s.puddle.drying; }, 0.1f, 600.0f, "Dries in", "%.1f s",
				"Seconds it then takes to shrink away.", true },
			{ "puddle", "lift", +[](Settings& a_s) { return &a_s.lift; }, 0.0f, 10.0f, "Lift", "%.1f units",
				"Game units a puddle floats above the ground; raise it if puddles flicker or sink into a floor." },
			{ "puddle", "measure_land", +[](Settings& a_s) { return &a_s.measureLand; }, 0.0f, 0.0f, "Measure the landscape", nullptr,
				"Outdoors, lay puddles on the landscape at the height it is drawn at; its collision lies a few units off that on a hillside." },
			{ "puddle", "remeasure", +[](Settings& a_s) { return &a_s.remeasure; }, 0.0f, 50.0f, "Measure again at", "%.0f %%",
				"Percent a puddle on the landscape grows or shrinks by before the ground under it is measured again; "
				"lower keeps a growing puddle closer to rough ground and measures more often." },
		};

		std::string Lower(std::string_view a_text)
		{
			std::string text(a_text);
			std::ranges::transform(text, text.begin(), [](unsigned char a_c) { return static_cast<char>(std::tolower(a_c)); });
			return text;
		}

		// Leaves a_value alone when the key is missing; says so when it is of the wrong kind.
		template <class T>
		void Read(const toml::table& a_table, const char* a_key, T& a_value)
		{
			const auto* node = a_table.get(a_key);
			if (!node) {
				return;
			}
			if (const auto value = node->value<T>()) {
				a_value = *value;
			} else {
				logger::warn("PourFX.toml: \"{}\" on line {} is not of the right kind; ignored", a_key, node->source().begin.line);
			}
		}

		void Read(const toml::table& a_table, const char* a_key, float& a_value, float a_least, float a_most)
		{
			Read(a_table, a_key, a_value);
			a_value = std::isfinite(a_value) ? std::clamp(a_value, a_least, a_most) : a_least;
		}

		void Read(const toml::table& a_table, const char* a_key, int& a_value, int a_least, int a_most)
		{
			Read(a_table, a_key, a_value);
			a_value = std::clamp(a_value, a_least, a_most);
		}

		void Read(const toml::table& a_file, const Field& a_field, Settings& a_settings)
		{
			const auto* table = a_file[a_field.table].as_table();
			if (!table) {
				return;
			}
			std::visit(
				[&](auto a_at) {
					auto& value = *a_at(a_settings);
					using T = std::remove_cvref_t<decltype(value)>;
					if constexpr (std::is_same_v<T, bool>) {
						Read(*table, a_field.key, value);
					} else {
						Read(*table, a_field.key, value, static_cast<T>(a_field.least), static_cast<T>(a_field.most));
					}
				},
				a_field.at);
		}

		std::string Utf8(const std::filesystem::path& a_path)
		{
			const auto text = a_path.generic_u8string();
			return { text.begin(), text.end() };
		}

		// Returns how many liquids the file names.
		std::size_t MergeLiquids(Settings& a_settings, const toml::table& a_file)
		{
			const auto* liquids = a_file["liquid"].as_table();
			if (!liquids) {
				return 0;
			}
			std::size_t count = 0;
			for (const auto& [key, node] : *liquids) {
				const auto* table = node.as_table();
				if (!table) {
					continue;
				}
				const std::string name = Lower(key.str());
				auto              liquid = std::ranges::find(a_settings.liquids, name, &Liquid::name);
				if (liquid == a_settings.liquids.end()) {
					a_settings.liquids.push_back({ name, name });
					liquid = std::prev(a_settings.liquids.end());
				}
				Read(*table, "mesh", liquid->mesh);
				Read(*table, "width", liquid->width, 0.1f, 6.0f);
				Read(*table, "density", liquid->fluid.density, 100.0f, 20000.0f);
				Read(*table, "tension", liquid->fluid.tension, 0.001f, 1.0f);
				Read(*table, "viscosity", liquid->fluid.viscosity, 0.0f, 1000.0f);
				Read(*table, "splash", liquid->fluid.splash, 0.0f, 5.0f);
				Read(*table, "depth", liquid->fluid.depth, 0.0005f, 0.1f);
				Read(*table, "opacity", liquid->opacity, 0.01f, 1.0f);
				Read(*table, "shine", liquid->shine, 0.0f, 20.0f);
				Read(*table, "gloss", liquid->gloss, 1.0f, 1000.0f);
				Read(*table, "reflection", liquid->reflection, 0.0f, 5.0f);
				++count;
			}
			return count;
		}

		void Merge(Settings& a_settings, const toml::table& a_file)
		{
			for (const auto& field : kFields) {
				Read(a_file, field, a_settings);
			}
			if (const auto* puddle = a_file["puddle"].as_table()) {
				if (const auto* lifts = (*puddle)["lifts"].as_table()) {
					for (const auto& [key, node] : *lifts) {
						const std::string name(key.str());
						const auto        layer = Ground::LayerCalled(name);
						if (!layer) {
							logger::warn("PourFX.toml: [puddle.lifts] names no surface \"{}\" on line {}; ignored. The README lists them", name, node.source().begin.line);
							continue;
						}
						float lift = a_settings.LiftOn(*layer);
						Read(*lifts, name.c_str(), lift, 0.0f, 10.0f);
						a_settings.lifts[*layer] = lift;
					}
				}
			}
			MergeLiquids(a_settings, a_file);
		}

		// Another mod's file adds liquids and nothing else: the rest of the settings
		// belong to the player.
		void MergeAddon(Settings& a_settings, const toml::table& a_file, const std::string& a_path)
		{
			for (const char* table : { "general", "stream", "puddle" }) {
				if (a_file.contains(table)) {
					logger::warn("{}: [{}] is ignored; a file in SKSE\\Plugins\\PourFX only adds liquids", a_path, table);
				}
			}
			logger::info("{}: liquids added: {}", a_path, MergeLiquids(a_settings, a_file));
		}

		// The .toml files in the add-on folder, in filename order whatever their case.
		std::vector<std::string> AddonFiles()
		{
			std::vector<std::pair<std::string, std::string>> files;  // sort key, path
			std::error_code                                  error;
			for (std::filesystem::directory_iterator entry(kAddonFolder, error), end; !error && entry != end; entry.increment(error)) {
				std::error_code kind;
				if (!entry->is_regular_file(kind) || Lower(Utf8(entry->path().extension())) != ".toml") {
					continue;
				}
				files.emplace_back(Lower(Utf8(entry->path().filename())), Utf8(entry->path()));
			}
			std::ranges::sort(files);
			std::vector<std::string> paths;
			for (auto& file : files) {
				paths.push_back(std::move(file.second));
			}
			return paths;
		}
	}

	const Liquid* Settings::Find(std::string_view a_name) const
	{
		const auto liquid = std::ranges::find(liquids, Lower(a_name), &Liquid::name);
		return liquid != liquids.end() ? &*liquid : nullptr;
	}

	float Settings::LiftOn(std::uint8_t a_layer) const
	{
		return a_layer < lifts.size() ? lifts[a_layer].value_or(lift) : lift;
	}

	void Settings::Load()
	{
		auto settings = std::make_shared<Settings>();
		// a_path is UTF-8, which toml++ widens on Windows.
		const auto read = [](const std::string& a_path, const auto& a_merge) {
			try {
				a_merge(toml::parse_file(a_path));
			} catch (const toml::parse_error& e) {
				logger::error("{}: {} (line {}); the whole file is ignored", a_path, e.description(), e.source().begin.line);
			}
		};
		const auto merge = [&](const toml::table& a_file) { Merge(*settings, a_file); };

		// PourFX.toml, then other mods' liquids, then the player's own file, which has the last word.
		std::error_code error;
		if (std::filesystem::exists(kBaseFile, error)) {
			read(kBaseFile, merge);
		} else {
			logger::error("{} is missing; no liquids to pour. Reinstall PourFX", kBaseFile);
		}
		for (const auto& path : AddonFiles()) {
			read(path, [&](const toml::table& a_file) { MergeAddon(*settings, a_file, path); });
		}
		auto shipped = std::make_shared<const Settings>(*settings);
		if (std::filesystem::exists(kUserFile, error)) {
			read(kUserFile, merge);
		}
		logger::info("settings: {} liquids, {}", settings->liquids.size(), settings->enabled ? "on" : "off");
		std::scoped_lock guard(g_lock);
		g_settings = std::move(settings);
		g_shipped = std::move(shipped);
		g_unsaved.clear();  // the files have the word again
	}

	std::shared_ptr<const Settings> Settings::Get()
	{
		std::scoped_lock guard(g_lock);
		return g_settings;
	}

	std::span<const Field> Settings::Fields()
	{
		return kFields;
	}

	std::shared_ptr<const Settings> Settings::Shipped()
	{
		std::scoped_lock guard(g_lock);
		return g_shipped;
	}

	Settings::Value Settings::Of(const Field& a_field) const
	{
		// the table's functions only point at a member; nothing is written through them here
		auto& settings = const_cast<Settings&>(*this);
		return std::visit([&](auto a_at) -> Value { return *a_at(settings); }, a_field.at);
	}

	void Settings::Set(const Field& a_field, Value a_value)
	{
		std::scoped_lock guard(g_lock);
		auto             settings = std::make_shared<Settings>(*g_settings);
		std::string      literal;
		std::visit(
			[&](auto a_at) {
				auto& value = *a_at(*settings);
				using T = std::remove_cvref_t<decltype(value)>;
				const auto* given = std::get_if<T>(&a_value);
				if (!given) {
					return;
				}
				T wanted = *given;
				if constexpr (std::is_same_v<T, float>) {
					wanted = std::isfinite(wanted) ? std::clamp(wanted, a_field.least, a_field.most) : a_field.least;
				} else if constexpr (std::is_same_v<T, int>) {
					wanted = std::clamp(wanted, static_cast<int>(a_field.least), static_cast<int>(a_field.most));
				}
				if (wanted != value) {
					value = wanted;
					literal = UserFile::Literal(wanted);
				}
			},
			a_field.at);
		if (!literal.empty()) {
			g_unsaved[std::format("{}.{}", a_field.table, a_field.key)] = std::move(literal);
			g_settings = std::move(settings);
		}
	}

	void Settings::SetLift(std::uint8_t a_layer, float a_lift)
	{
		const auto name = Ground::LayerName(a_layer);
		if (name.empty() || a_layer >= std::tuple_size_v<decltype(Settings::lifts)> || !std::isfinite(a_lift)) {
			return;
		}
		a_lift = std::clamp(a_lift, 0.0f, 10.0f);
		std::scoped_lock guard(g_lock);
		if (g_settings->lifts[a_layer] == a_lift) {
			return;
		}
		auto settings = std::make_shared<Settings>(*g_settings);
		settings->lifts[a_layer] = a_lift;
		g_unsaved["puddle.lifts." + name] = UserFile::Literal(a_lift);
		g_settings = std::move(settings);
	}

	bool Settings::Save()
	{
		std::map<std::string, std::string> edits;
		{
			std::scoped_lock guard(g_lock);
			edits.swap(g_unsaved);
		}
		if (edits.empty()) {
			return true;
		}
		const auto result = UserFile::Rewrite(kUserFile, edits);
		if (result.outcome != UserFile::Outcome::kWritten) {
			logger::error("{}: {}; what the menu changed counts until the game closes and is tried again at the next save", kUserFile, result.why);
			std::scoped_lock guard(g_lock);
			g_unsaved.insert(edits.begin(), edits.end());  // not over what was changed again meanwhile
			return false;
		}
		for (const auto& key : result.refused) {
			logger::warn("{}: {} = {} could not be put in; set it by hand", kUserFile, key, edits[key]);
		}
		logger::info("{}: {} value(s) saved", kUserFile, edits.size() - result.refused.size());
		return result.refused.empty();
	}
}
