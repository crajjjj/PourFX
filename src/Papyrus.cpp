#include "Papyrus.h"

#include "Pours.h"

namespace PourFX::Papyrus
{
	namespace
	{
		constexpr auto         kScript = "PourFX"sv;
		constexpr std::int32_t kAPIVersion = 2;

		RE::ObjectRefHandle HandleOf(RE::TESObjectREFR* a_ref)
		{
			return a_ref ? a_ref->GetHandle() : RE::ObjectRefHandle{};
		}

		std::int32_t GetAPIVersion(RE::StaticFunctionTag*) { return kAPIVersion; }

		std::int32_t Pour(RE::StaticFunctionTag*, RE::TESObjectREFR* a_source, RE::BSFixedString a_node, RE::BSFixedString a_liquid, float a_flow, float a_seconds)
		{
			Order order{ HandleOf(a_source), a_node.c_str(), a_liquid.c_str() };
			order.flow = a_flow;
			order.seconds = a_seconds;
			return Pours::Get().Start(std::move(order));
		}

		std::int32_t PourVolume(RE::StaticFunctionTag*, RE::TESObjectREFR* a_source, RE::BSFixedString a_node, RE::BSFixedString a_liquid, float a_volume, float a_flow)
		{
			if (!(a_volume > 0.0f)) {
				return 0;
			}
			Order order{ HandleOf(a_source), a_node.c_str(), a_liquid.c_str() };
			order.flow = a_flow;
			order.volume = a_volume;
			return Pours::Get().Start(std::move(order));
		}

		std::int32_t PourEx(RE::StaticFunctionTag*, RE::TESObjectREFR* a_source, RE::BSFixedString a_node, RE::BSFixedString a_liquid, float a_flow, float a_seconds, float a_volume,
			float a_speed, std::int32_t a_space, float a_dirX, float a_dirY, float a_dirZ, float a_offX, float a_offY, float a_offZ)
		{
			Order order{ HandleOf(a_source), a_node.c_str(), a_liquid.c_str(), a_flow, a_seconds, a_volume, a_speed };
			order.space = static_cast<Space>(std::clamp(a_space, 0, 2));
			order.direction = { a_dirX, a_dirY, a_dirZ };
			order.offset = { a_offX, a_offY, a_offZ };
			return Pours::Get().Start(std::move(order));
		}

		void  Stop(RE::StaticFunctionTag*, std::int32_t a_handle) { Pours::Get().Stop(a_handle); }
		void  StopFrom(RE::StaticFunctionTag*, RE::TESObjectREFR* a_source) { Pours::Get().StopFrom(HandleOf(a_source)); }
		void  StopAll(RE::StaticFunctionTag*, bool a_clear) { Pours::Get().StopAll(a_clear); }
		void  SetFlow(RE::StaticFunctionTag*, std::int32_t a_handle, float a_flow) { Pours::Get().SetFlow(a_handle, a_flow); }
		void  SetPuddles(RE::StaticFunctionTag*, std::int32_t a_handle, bool a_on) { Pours::Get().SetPuddles(a_handle, a_on); }
		bool  IsPouring(RE::StaticFunctionTag*, std::int32_t a_handle) { return Pours::Get().IsPouring(a_handle); }
		float GetPoured(RE::StaticFunctionTag*, std::int32_t a_handle) { return Pours::Get().Poured(a_handle); }
		void  ReloadConfig(RE::StaticFunctionTag*) { Settings::Load(); }

		RE::BSFixedString GetStatus(RE::StaticFunctionTag*)
		{
			const auto status = Pours::Get().Status();
			logger::info("status: {}", status);
			return status;
		}

		RE::BSFixedString GetLiquids(RE::StaticFunctionTag*)
		{
			std::string names;
			const auto  settings = Settings::Get();  // held: a reload may put another in its place
			for (const auto& liquid : settings->liquids) {
				names += (names.empty() ? "" : ", ") + liquid.name;
			}
			return names;
		}
	}

	bool Register(RE::BSScript::IVirtualMachine* a_vm)
	{
		a_vm->RegisterFunction("GetAPIVersion"sv, kScript, GetAPIVersion, true);
		a_vm->RegisterFunction("Pour"sv, kScript, Pour);
		a_vm->RegisterFunction("PourVolume"sv, kScript, PourVolume);
		a_vm->RegisterFunction("PourEx"sv, kScript, PourEx);
		a_vm->RegisterFunction("Stop"sv, kScript, Stop);
		a_vm->RegisterFunction("StopFrom"sv, kScript, StopFrom);
		a_vm->RegisterFunction("StopAll"sv, kScript, StopAll);
		a_vm->RegisterFunction("SetFlow"sv, kScript, SetFlow);
		a_vm->RegisterFunction("SetPuddles"sv, kScript, SetPuddles);
		a_vm->RegisterFunction("IsPouring"sv, kScript, IsPouring, true);
		a_vm->RegisterFunction("GetPoured"sv, kScript, GetPoured, true);
		a_vm->RegisterFunction("GetStatus"sv, kScript, GetStatus);
		a_vm->RegisterFunction("GetLiquids"sv, kScript, GetLiquids);
		a_vm->RegisterFunction("ReloadConfig"sv, kScript, ReloadConfig);
		return true;
	}
}
