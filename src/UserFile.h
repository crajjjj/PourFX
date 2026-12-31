#pragma once

// What the menu writes into PourFX_User.toml: single values spliced into the text, so
// the player's comments, liquids and layout stay as they are. Text, files and toml++
// only, no game: test/main.cpp runs it.

#include <cerrno>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <io.h>
#include <map>
#include <share.h>
#include <optional>
#include <string>
#include <vector>

#include "TomlEdit.h"

namespace PourFX::UserFile
{
	// A value as TOML text, the way toml++ writes it: TomlEdit checks its work against that.
	inline std::string Literal(bool a_value) { return TomlEdit::Literal(a_value); }
	inline std::string Literal(int a_value) { return TomlEdit::Literal(static_cast<std::int64_t>(a_value)); }

	// The shortest decimal that reads back as the same float: 0.1, not 0.10000000149.
	inline std::string Literal(float a_value)
	{
		char       text[64];
		const auto end = std::to_chars(text, text + sizeof(text), a_value).ptr;
		double     value = a_value;
		std::from_chars(text, end, value);
		return TomlEdit::Literal(value);
	}

	struct Spliced
	{
		std::string              text;
		std::vector<std::string> refused;  // keys that could not be put in safely
	};

	// A table that is only there as the parent of [puddle.lifts] has no header line to put a
	// key under: it gets one at the end of the text, which TOML allows after its sub-table.
	inline std::optional<std::string> UnderNewHeader(const std::string& a_text, const std::string& a_key, const std::string& a_literal)
	{
		const auto dot = a_key.rfind('.');
		if (dot == std::string::npos) {
			return std::nullopt;
		}
		std::string text = a_text;
		if (!text.empty() && text.back() != '\n') {
			text += '\n';
		}
		text += "\n[" + a_key.substr(0, dot) + "]\n" + a_key.substr(dot + 1) + " = " + a_literal + "\n";
		try {
			if (TomlEdit::detail::RoundTrip(toml::parse(text), a_key) != a_literal) {
				return std::nullopt;
			}
		} catch (const toml::parse_error&) {
			return std::nullopt;  // the table has a header after all, or is no table
		}
		return text;
	}

	// a_text with every key of a_edits set ("puddle.lift" to "0.5"). A key the text holds
	// changes where it stands; a new one goes under its [table], which is added when it is
	// missing. Throws toml::parse_error when a_text does not parse: that file is left alone.
	inline Spliced Splice(const std::string& a_text, const std::map<std::string, std::string>& a_edits)
	{
		(void)toml::parse(a_text);
		Spliced spliced{ a_text, {} };
		for (const auto& [key, literal] : a_edits) {
			if (auto next = TomlEdit::SetInText(spliced.text, key, literal)) {
				spliced.text = std::move(*next);
			} else if (auto headed = UnderNewHeader(spliced.text, key, literal)) {
				spliced.text = std::move(*headed);
			} else {
				spliced.refused.push_back(key);
			}
		}
		if (a_text.find("\r\n") != std::string::npos) {
			// new lines come with a bare line feed; the file keeps its own kind
			std::string text;
			text.reserve(spliced.text.size() + 16);
			for (const char c : spliced.text) {
				if (c == '\n' && (text.empty() || text.back() != '\r')) {
					text += '\r';
				}
				text += c;
			}
			spliced.text = std::move(text);
		}
		return spliced;
	}
	enum class Outcome
	{
		kWritten,
		kNotOpened,
		kNotRead,
		kNotParsed,
		kNotWritten
	};

	struct Rewritten
	{
		Outcome                  outcome{ Outcome::kWritten };
		std::string              why;      // for the log, unless written
		std::vector<std::string> refused;  // as Splice has them
	};

	// Sets a_edits in the file, which is made when it is missing. One handle nobody shares,
	// from the read to the write: the text that is edited is the text on disk, never a file
	// an editor is half-way through saving. In place, no rename: under Mod Organizer a renamed
	// file could land in Overwrite instead of the mod's folder. Unless it is written, the
	// file is as it was.
	inline Rewritten Rewrite(const char* a_path, const std::map<std::string, std::string>& a_edits)
	{
		std::FILE* file = _fsopen(a_path, "r+b", _SH_DENYRW);
		if (!file && errno == ENOENT) {
			file = _fsopen(a_path, "w+b", _SH_DENYRW);
		}
		if (!file) {
			return { Outcome::kNotOpened, "it could not be opened; another program may hold it" };
		}
		std::string text;
		char        part[4096];
		for (std::size_t got = 0; (got = std::fread(part, 1, sizeof(part), file)) > 0;) {
			text.append(part, got);
		}
		if (std::ferror(file)) {
			std::fclose(file);
			return { Outcome::kNotRead, "it could not be read" };
		}
		const std::string before = text;
		if (text.find_first_not_of(" \t\r\n") == std::string::npos) {
			text = "# Your own PourFX values, read after PourFX.toml and other mods' liquids, so these win.\n"
				   "# The PourFX menu writes what you change there into this file.\n";
		}
		Spliced spliced;
		try {
			spliced = Splice(text, a_edits);
		} catch (const toml::parse_error& e) {
			std::fclose(file);
			return { Outcome::kNotParsed, std::string(e.description()) + " on line " + std::to_string(e.source().begin.line) };
		}
		bool written = true;
		if (spliced.text != before) {
			std::rewind(file);
			written = std::fwrite(spliced.text.data(), 1, spliced.text.size(), file) == spliced.text.size() && std::fflush(file) == 0 &&
			          _chsize_s(_fileno(file), static_cast<long long>(spliced.text.size())) == 0;
		}
		std::fclose(file);
		if (!written) {
			return { Outcome::kNotWritten, "it could not be written" };
		}
		return { Outcome::kWritten, {}, std::move(spliced.refused) };
	}
}
