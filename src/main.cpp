#include "Hooks.h"
#include "Menu.h"
#include "Papyrus.h"
#include "Pours.h"

namespace
{
	void OnMessage(SKSE::MessagingInterface::Message* a_message)
	{
		switch (a_message->type) {
		case SKSE::MessagingInterface::kInputLoaded:
			PourFX::Hooks::Install();
			break;
		case SKSE::MessagingInterface::kDataLoaded:
			PourFX::Menu::Register();  // every SKSE plugin is loaded by now
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			PourFX::Pours::Get().Reset();
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	// 14 bytes: the one call hook of src/Hooks.cpp
	SKSE::Init(a_skse, { .trampoline = true, .trampolineSize = 14 });
	// a missing Address Library fails here, at game start, not mid-session
	(void)REL::IDDB::get();

	PourFX::Settings::Load();

	auto* papyrus = SKSE::GetPapyrusInterface();
	if (!papyrus || !papyrus->Register(PourFX::Papyrus::Register)) {
		logger::error("could not register the Papyrus functions");
	}
	auto* messaging = SKSE::GetMessagingInterface();
	if (!messaging || !messaging->RegisterListener(OnMessage)) {
		logger::error("could not register the SKSE message listener; PourFX stays off");
		return false;
	}
	return true;
}
