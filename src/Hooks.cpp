#include "Hooks.h"

#include "Pours.h"

// The frame driver of Lacrima 0.5.1, cut down to this plugin's needs: a call early in
// the game's main update, or, where that site holds no call on this runtime, an input
// event sink that queues one main-thread task a frame (adapted there from OStrands'
// Hooks.cpp by LeonVanWinkle (Saint), GPL-3.0).

namespace PourFX::Hooks
{
	namespace
	{
		void Frame()
		{
			auto* ui = RE::UI::GetSingleton();
			if (ui && (ui->IsMenuOpen(RE::MainMenu::MENU_NAME) || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME) || ui->GameIsPaused())) {
				return;
			}
			try {
				// the game's own frame time: it follows slow motion and the time scale
				Pours::Get().Update(std::clamp(RE::GetSecondsSinceLastFrame(), 0.0f, 0.1f));
			} catch (const std::exception& error) {
				logger::error("frame update failed, all pours dropped: {}", error.what());
				Pours::Get().Reset();
			}
		}

		struct MainUpdate
		{
			static void thunk()
			{
				func();
				Frame();
			}

			static inline REL::Relocation<decltype(thunk)> func;
		};

		class InputDriver : public RE::BSTEventSink<RE::InputEvent*>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const*, RE::BSTEventSource<RE::InputEvent*>*) override
			{
				auto* tasks = SKSE::GetTaskInterface();
				if (tasks && !_queued.exchange(true)) {
					tasks->AddTask([this]() {
						_queued = false;
						Frame();
					});
				}
				return RE::BSEventNotifyControl::kContinue;
			}

		private:
			std::atomic_bool _queued{ false };
		};

		bool HookMainUpdate()
		{
			// The offset moved with the game. On 1.7.x the 1.6 offset is a call as well, to
			// another function, so it is picked by version, never probed.
			const std::ptrdiff_t ae = REL::Module::IsAtLeast(SKSE::RUNTIME_SSE_1_7_99) ? 0xC38 : 0xC26;
			const std::uintptr_t site = REL::VariantID(35565, 36564, 0x5BAB10).address() + REL::VariantOffset(0x748, ae, 0x7EE).offset();
			if (*reinterpret_cast<const std::uint8_t*>(site) != 0xE8) {
				logger::warn("main update: no call at {:X}, the offset does not fit this runtime", site - REL::Module::get().base());
				return false;
			}
			auto& trampoline = SKSE::GetTrampoline();
			if (trampoline.free_size() < 14) {
				logger::warn("main update: no trampoline memory");
				return false;
			}
			MainUpdate::func = trampoline.write_call<5>(site, MainUpdate::thunk);
			return true;
		}
	}

	void Install()
	{
		if (HookMainUpdate()) {
			logger::info("frame driver: main update hook");
			return;
		}
		auto* input = RE::BSInputDeviceManager::GetSingleton();
		if (!input || !SKSE::GetTaskInterface()) {
			logger::error("no way to run once a frame; PourFX stays off");
			return;
		}
		static InputDriver driver;
		input->PrependEventSink(&driver);
		logger::info("frame driver: input events (fallback)");
	}
}
