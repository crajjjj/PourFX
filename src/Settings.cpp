#include "Settings.h"

#include <toml++/toml.hpp>

namespace PourFX
{
	namespace
	{
		constexpr auto kBaseFile = "Data/SKSE/Plugins/PourFX.toml";
		constexpr auto kAddonFolder = "Data/SKSE/Plugins/PourFX";  // other mods' liquids, read between the two files
		constexpr auto kUserFile = "Data/SKSE/Plugins/PourFX_User.toml";

		std::mutex                      g_lock;
		std::shared_ptr<const Settings> g_settings = std::make_shared<Settings>();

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
			if (const auto* general = a_file["general"].as_table()) {
				Read(*general, "enabled", a_settings.enabled);
				Read(*general, "debug_log", a_settings.debugLog);
				Read(*general, "max_pours", a_settings.maxPours, 1, 32);
				Read(*general, "max_distance", a_settings.maxDistance, 500.0f, 50000.0f);
			}
			if (const auto* stream = a_file["stream"].as_table()) {
				Read(*stream, "width", a_settings.width, 0.25f, 6.0f);
				Read(*stream, "unsteady", a_settings.stream.unsteady, 0.0f, 2.0f);
				Read(*stream, "cohesion", a_settings.stream.cohesion, 0.05f, 50.0f);
				Read(*stream, "splash", a_settings.stream.splash, 0.0f, 5.0f);
				Read(*stream, "max_drops", a_settings.stream.maxDrops, 0, 256);
				Read(*stream, "hit_actors", a_settings.hitActors);
			}
			if (const auto* puddle = a_file["puddle"].as_table()) {
				Read(*puddle, "enabled", a_settings.puddle.enabled);
				Read(*puddle, "largest", a_settings.puddle.largest, 0.05f, 3.0f);
				Read(*puddle, "life", a_settings.puddle.life, 0.0f, 3600.0f);
				Read(*puddle, "drying", a_settings.puddle.drying, 0.1f, 600.0f);
				Read(*puddle, "lift", a_settings.lift, 0.0f, 5.0f);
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
		if (std::filesystem::exists(kUserFile, error)) {
			read(kUserFile, merge);
		}
		logger::info("settings: {} liquids, {}", settings->liquids.size(), settings->enabled ? "on" : "off");
		std::scoped_lock guard(g_lock);
		g_settings = std::move(settings);
	}

	std::shared_ptr<const Settings> Settings::Get()
	{
		std::scoped_lock guard(g_lock);
		return g_settings;
	}
}
