#pragma once

#include <GfxRenderer.h>

#include "MappedInputManager.h"
#include "components/TouchHeaderBackButton.h"

namespace articles {

// Lets Back end a network request that holds the main loop: pass `check()` as
// the request's stop callback, and call `finish()` once it has returned.
class StopOnBack {
 public:
  StopOnBack(MappedInputManager& input, const GfxRenderer& renderer) : input(input), renderer(renderer) {}

  // Stays true once Back was pressed, so the requests that follow stop as well.
  bool check() {
    if (stopped) return true;
    input.update();  // nothing else reads the buttons meanwhile
    stopped = input.isPressed(MappedInputManager::Button::Back) || input.wasPressed(MappedInputManager::Button::Back) ||
              TouchHeaderBackButton::wasTapped(input, renderer);
    return stopped;
  }

  // Whether Back was pressed. Its release is not for the next screen.
  bool finish() const {
    if (stopped && input.isPressed(MappedInputManager::Button::Back)) input.suppressNextBackRelease();
    return stopped;
  }

 private:
  MappedInputManager& input;
  const GfxRenderer& renderer;
  bool stopped = false;
};

}  // namespace articles
