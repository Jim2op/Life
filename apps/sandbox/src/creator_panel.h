#pragma once

// The creator scene's dev panel (Dear ImGui): character, hair, clothes and lighting toggles.
// A development view only; the player-facing creator UI is M12.

namespace kiln::sandbox {

class CreatorPreview;
class Scene;

void creator_panel(CreatorPreview& creator, Scene& scene);

}  // namespace kiln::sandbox
