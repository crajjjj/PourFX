#pragma once

namespace PourFX::Hooks
{
	// Runs the pours once a frame on the main thread. Call at kInputLoaded.
	void Install();
}
