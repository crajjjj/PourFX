#include "Menu.h"

#include "Ground.h"
#include "Pours.h"
#include "Settings.h"

// The ONLY include site of the vendored SKSE Menu Framework header (see
// vendor\SKSEMenuFramework\README.txt). Its ImGui wrappers resolve the framework's
// exports with GetProcAddress and do not check for null, so every one used below is
// on kFrameworkExports, probed at registration: a framework that lacks one leaves
// the menu off instead of crashing. Text from settings or the game goes through
// TextUnformatted, never a printf-style wrapper.
#pragma warning(push, 0)
#include "SKSEMenuFramework/SKSEMenuFramework.h"
#pragma warning(pop)

namespace PourFX::Menu
{
	namespace
	{
		namespace Ui = ImGuiMCP;

		constexpr std::array kFrameworkExports{
			"AddSectionItem",
			"RegisterEventPriority",
			"igBeginTooltip",
			"igButton",
			"igCheckbox",
			"igEndTooltip",
			"igGetFontSize",
			"igIsItemHovered",
			"igPopID",
			"igPopTextWrapPos",
			"igPushID_Int",
			"igPushTextWrapPos",
			"igSameLine",
			"igSeparator",
			"igSliderFloat",
			"igSliderInt",
			"igTextUnformatted",
		};

		void Text(const std::string& a_text)
		{
			Ui::TextUnformatted(a_text.c_str());
		}

		void Wrapped(const std::string& a_text)
		{
			Ui::PushTextWrapPos(0.0f);
			Ui::TextUnformatted(a_text.c_str());
			Ui::PopTextWrapPos();
		}

		// For the item drawn last, while the pointer is on it.
		template <class... Args>
		void Tip(std::format_string<Args...> a_format, Args&&... a_args)
		{
			if (Ui::IsItemHovered()) {
				Ui::BeginTooltip();
				Ui::PushTextWrapPos(Ui::GetFontSize() * 30.0f);
				Ui::TextUnformatted(std::format(a_format, std::forward<Args>(a_args)...).c_str());
				Ui::PopTextWrapPos();
				Ui::EndTooltip();
			}
		}

		std::string Shown(const Settings::Value& a_value)
		{
			return std::visit(
				[](auto a_held) -> std::string {
					if constexpr (std::is_same_v<decltype(a_held), bool>) {
						return a_held ? "on" : "off";
					} else {
						return std::format("{}", a_held);
					}
				},
				a_value);
		}

		void Row(const Field& a_field, int a_id)
		{
			Ui::PushID(a_id);
			std::visit(
				[&](auto a_value) {
					auto edited = a_value;
					bool changed = false;
					if constexpr (std::is_same_v<decltype(a_value), bool>) {
						changed = Ui::Checkbox(a_field.label, &edited);
					} else if constexpr (std::is_same_v<decltype(a_value), int>) {
						changed = Ui::SliderInt(a_field.label, &edited, static_cast<int>(a_field.least), static_cast<int>(a_field.most), a_field.format ? a_field.format : "%d");
					} else {
						changed = Ui::SliderFloat(a_field.label, &edited, a_field.least, a_field.most, a_field.format ? a_field.format : "%.2f",
							a_field.wide ? Ui::ImGuiSliderFlags_Logarithmic : Ui::ImGuiSliderFlags_None);
					}
					if (changed) {
						Settings::Set(a_field, edited);  // keeps it within what a file may say
					}
				},
				Settings::Get()->Of(a_field));
			if (Ui::IsItemHovered()) {  // asked here as well: the shipped value is looked up only for the row pointed at
				Tip("{}\n[{}] {}, shipped as {}", a_field.tip ? a_field.tip : "", a_field.table, a_field.key, Shown(Settings::Shipped()->Of(a_field)));
			}
			Ui::PopID();
		}

		void Rows(std::string_view a_table)
		{
			int id = 0;
			for (const auto& field : Settings::Fields()) {
				++id;
				if (a_table == field.table) {
					Row(field, id);
				}
			}
		}

		// One slider for every surface [puddle.lifts] names.
		void Lifts()
		{
			const auto settings = Settings::Get();
			for (std::size_t i = 0; i < settings->lifts.size(); ++i) {
				if (!settings->lifts[i]) {
					continue;
				}
				const auto layer = static_cast<std::uint8_t>(i);
				const auto name = Ground::LayerName(layer);
				float      lift = *settings->lifts[i];
				Ui::PushID(1000 + static_cast<int>(i));
				if (Ui::SliderFloat(std::format("Lift on {}", name).c_str(), &lift, 0.0f, 10.0f, "%.1f units")) {
					Settings::SetLift(layer, lift);
				}
				Tip("In place of Lift, for a puddle that lies on this. The status text on the General page names what each puddle lies on.\n[puddle.lifts] {}", name);
				Ui::PopID();
			}
		}

		// As "pour above" does: straight down from a point in front of the player.
		void Try(const std::string& a_liquid)
		{
			RE::TESObjectREFR* player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return;
			}
			const auto  position = player->GetPosition();
			const float angle = player->GetAngleZ();
			Order       order{ player->GetHandle(), {}, a_liquid };
			order.flow = 150.0f;
			order.seconds = 8.0f;
			order.space = Space::kWorld;
			order.direction = { 0.0f, 0.0f, -1.0f };
			order.offset = { position.x + 100.0f * std::sin(angle), position.y + 100.0f * std::cos(angle), position.z + 100.0f };
			Pours::Get().Start(std::move(order));
		}

		void Save()
		{
			Settings::Save();  // says in the log what went wrong
		}

		void Reset()
		{
			const auto shipped = Settings::Shipped();
			for (const auto& field : Settings::Fields()) {
				Settings::Set(field, shipped->Of(field));
			}
			const auto settings = Settings::Get();
			for (std::size_t i = 0; i < settings->lifts.size(); ++i) {
				// a surface only PourFX_User.toml names goes back to the plain lift
				if (settings->lifts[i]) {
					Settings::SetLift(static_cast<std::uint8_t>(i), shipped->LiftOn(static_cast<std::uint8_t>(i)));
				}
			}
			Save();
		}

		void __stdcall RenderGeneral()
		{
			Text("Changes count at once and are saved to PourFX_User.toml when the menu closes.");
			Ui::Separator();
			Rows("general");
			Ui::Separator();
			Text("Try one: 8 seconds, straight down in front of you. Close the menu to watch.");
			const auto settings = Settings::Get();  // held: a reload may put another in its place
			int        shown = 0;
			for (const auto& liquid : settings->liquids) {
				if (shown++ % 5 != 0) {
					Ui::SameLine();
				}
				if (Ui::Button(liquid.name.c_str())) {
					Try(liquid.name);
				}
			}
			if (Ui::Button("Stop every pour")) {
				Pours::Get().StopAll(false);
			}
			Ui::SameLine();
			if (Ui::Button("Stop and clear the puddles")) {
				Pours::Get().StopAll(true);
			}
			Ui::Separator();
			Wrapped(Pours::Get().Status());
			Ui::Separator();
			if (Ui::Button("Save now")) {
				Save();
			}
			Ui::SameLine();
			if (Ui::Button("Back to the shipped values")) {
				Reset();
			}
			Tip("Every setting on these pages goes back to what PourFX.toml says. Liquids and anything else in PourFX_User.toml stay as they are.");
		}

		void __stdcall RenderStreams()
		{
			Text("The liquid in the air. Each liquid's own look and physics are in PourFX.toml.");
			Ui::Separator();
			Rows("stream");
		}

		void __stdcall RenderPuddles()
		{
			Text("The liquid on the ground.");
			Ui::Separator();
			Rows("puddle");
			Ui::Separator();
			Text("Lift by what the puddle lies on. Another surface is added by its name under [puddle.lifts] in PourFX_User.toml.");
			Lifts();
		}

		void __stdcall OnEvent(SKSEMenuFramework::Model::EventType a_event) noexcept
		{
			try {
				if (a_event == SKSEMenuFramework::Model::EventType::kCloseMenu) {
					Save();
				}
			} catch (...) {
			}
		}
	}

	void Register()
	{
		const HMODULE module = ::GetModuleHandleW(L"SKSEMenuFramework");
		if (!module) {
			logger::info("menu: off, SKSE Menu Framework is not installed; the settings are in PourFX.toml");
			return;
		}
		std::string missing;
		for (const char* name : kFrameworkExports) {
			if (!::GetProcAddress(module, name)) {
				missing += missing.empty() ? "" : ", ";
				missing += name;
			}
		}
		if (!missing.empty()) {
			logger::warn("menu: off, this SKSE Menu Framework lacks {}", missing);
			return;
		}
		SKSEMenuFramework::SetSection("PourFX");
		SKSEMenuFramework::AddSectionItem("General", &RenderGeneral);
		SKSEMenuFramework::AddSectionItem("Streams", &RenderStreams);
		SKSEMenuFramework::AddSectionItem("Puddles", &RenderPuddles);
		SKSEMenuFramework::AddEvent(&OnEvent, 0.0f);  // lives as long as the game
		logger::info("menu: registered");
	}
}
