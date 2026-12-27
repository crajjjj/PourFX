#include "API/PourFXAPI.h"

#include "Pours.h"

// The exports other plugins look up; exports.def lists them, include/API/PourFXAPI.h
// documents them. They do what the natives in Papyrus.cpp do.

namespace
{
	using namespace PourFX;

	Order OrderOf(RE::TESObjectREFR* a_source, const char* a_node, const char* a_liquid, float a_flow)
	{
		Order order;
		order.source = a_source ? a_source->GetHandle() : RE::ObjectRefHandle{};
		order.node = a_node ? a_node : "";
		order.liquid = a_liquid ? a_liquid : "";
		order.flow = a_flow;
		return order;
	}
}

extern "C" {

std::uint32_t PourFX_GetVersion()
{
	const auto version = SKSE::PluginDeclaration::GetSingleton()->GetVersion();
	return version.major() * 10000u + version.minor() * 100u + version.patch();
}

std::uint32_t PourFX_GetInterfaceVersion() { return 2; }

std::int32_t PourFX_Start(RE::TESObjectREFR* source, const char* node, const char* liquid, float flow)
{
	return Pours::Get().Start(OrderOf(source, node, liquid, flow));
}

std::int32_t PourFX_Pour(RE::TESObjectREFR* source, const char* node, const char* liquid, float flow, float seconds)
{
	auto order = OrderOf(source, node, liquid, flow);
	order.seconds = seconds;
	return Pours::Get().Start(std::move(order));
}

std::int32_t PourFX_PourVolume(RE::TESObjectREFR* source, const char* node, const char* liquid, float volume, float flow)
{
	if (!(volume > 0.0f)) {
		return 0;
	}
	auto order = OrderOf(source, node, liquid, flow);
	order.volume = volume;
	return Pours::Get().Start(std::move(order));
}

std::int32_t PourFX_PourEx(RE::TESObjectREFR* source, const char* node, const char* liquid, float flow, float seconds, float volume, float speed,
	std::int32_t space, float dirX, float dirY, float dirZ, float offsetX, float offsetY, float offsetZ)
{
	auto order = OrderOf(source, node, liquid, flow);
	order.seconds = seconds;
	order.volume = volume;
	order.speed = speed;
	order.space = static_cast<Space>(std::clamp(space, 0, 2));
	order.direction = { dirX, dirY, dirZ };
	order.offset = { offsetX, offsetY, offsetZ };
	return Pours::Get().Start(std::move(order));
}

void PourFX_Stop(std::int32_t handle) { Pours::Get().Stop(handle); }

void PourFX_StopFrom(RE::TESObjectREFR* source)
{
	if (source) {
		Pours::Get().StopFrom(source->GetHandle());
	}
}

void PourFX_StopAll(bool clear) { Pours::Get().StopAll(clear); }

void PourFX_SetFlow(std::int32_t handle, float flow) { Pours::Get().SetFlow(handle, flow); }

void PourFX_SetPuddles(std::int32_t handle, bool on) { Pours::Get().SetPuddles(handle, on); }

bool PourFX_IsPouring(std::int32_t handle) { return Pours::Get().IsPouring(handle); }

float PourFX_GetPoured(std::int32_t handle) { return Pours::Get().Poured(handle); }
}
