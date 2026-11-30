#include "creator_panel.h"

#include "creator_preview.h"
#include "scenes.h"

#include <imgui.h>

#include <cstdio>
#include <cstring>

namespace kiln::sandbox {

namespace {

const char* const kIrisNames[] = {"Brown", "Light brown", "Blue", "Deep blue", "Blue-green", "Green", "Grey", "Ice"};
const char* const kLightNames[] = {"Studio", "Daylight", "Night street"};

}  // namespace

void creator_panel(CreatorPreview& creator, Scene& scene) {
  ImGui::SetNextWindowPos(ImVec2(12, 12), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(340, 680), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Creator")) {
    ImGui::End();
    return;
  }
  ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.48f);
  static uint64_t seed = 1;
  if (ImGui::Button("Random character")) creator.randomize(seed++);
  ImGui::SameLine();
  if (ImGui::Button("Next outfit")) creator.next_outfit();

  // Body: sex reshapes the whole body (rebuilt when the slider is released).
  if (ImGui::CollapsingHeader("Body", ImGuiTreeNodeFlags_DefaultOpen)) {
    static float sex = -1.0f;
    if (sex < 0.0f || !ImGui::IsAnyItemActive()) sex = creator.dna().sex;
    ImGui::SliderFloat("Sex (M - F)", &sex, 0.0f, 1.0f, "%.2f");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      character::CharacterDNA d = creator.dna();
      d.sex = sex;
      creator.set_dna(d);
    }
    character::CharacterDNA& a = creator.appearance();
    ImGui::SliderFloat("Skin tone", &a.skin.melanin, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat("Skin redness", &a.skin.hemoglobin, 0.0f, 1.0f, "%.2f");
    int iris = a.eyes.iris % CreatorPreview::kIrisCount;
    if (ImGui::Combo("Eyes", &iris, kIrisNames, CreatorPreview::kIrisCount)) a.eyes.iris = static_cast<uint16_t>(iris);
  }

  if (ImGui::CollapsingHeader("Hair", ImGuiTreeNodeFlags_DefaultOpen)) {
    const char* current = creator.hair_loaded() ? creator.hair_loaded() : "none";
    if (ImGui::BeginCombo("Style", current)) {
      for (uint32_t i = 0; i <= CreatorPreview::kHairStyleCount; ++i) {
        const char* s = i < CreatorPreview::kHairStyleCount ? CreatorPreview::hair_style(i) : "none";
        if (ImGui::Selectable(s, std::strcmp(s, current) == 0)) creator.set_hair_style(s);
      }
      ImGui::EndCombo();
    }
    character::CharacterDNA& a = creator.appearance();
    ImGui::SliderFloat("Darkness", &a.hair.melanin, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat("Redness", &a.hair.pheomelanin, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat("Grey", &a.hair.grey, 0.0f, 1.0f, "%.2f");
  }

  if (ImGui::CollapsingHeader("Lighting", ImGuiTreeNodeFlags_DefaultOpen)) {
    for (uint32_t i = 0; i < static_cast<uint32_t>(LightPreset::Count); ++i) {
      if (ImGui::RadioButton(kLightNames[i], scene.light() == static_cast<LightPreset>(i))) scene.set_light(static_cast<LightPreset>(i));
      if (i + 1 < static_cast<uint32_t>(LightPreset::Count)) ImGui::SameLine();
    }
  }

  if (ImGui::CollapsingHeader("Motion", ImGuiTreeNodeFlags_DefaultOpen)) {
    bool jig = creator.jiggle(), hop = creator.hop();
    if (ImGui::Checkbox("Jiggle (soft tissue)", &jig)) creator.set_jiggle(jig);
    ImGui::SameLine();
    if (ImGui::Checkbox("Hop test", &hop)) creator.set_hop(hop);
  }
  if (ImGui::CollapsingHeader("Clothes", ImGuiTreeNodeFlags_DefaultOpen)) {
    bool base = creator.base_clothes();
    if (ImGui::Checkbox("Base clothes (briefs / sports top)", &base)) creator.set_base_clothes(base);
    const float sex = creator.dna().sex;
    for (const character::GarmentDef& g : creator.garment_library()) {
      const bool modesty = creator.base_clothes() &&
                           (g.modesty == character::Modesty::Always || (g.modesty == character::Modesty::Female && sex >= 0.5f));
      const bool fits = character::garment_fits(g, sex);
      // A modesty piece hides itself under a garment that replaces it (bikini top, thong, trunks...).
      const bool covered = modesty && !creator.wearing(g.id.view());
      bool on = (modesty && !covered) || creator.requested(g.id.view());
      ImGui::BeginDisabled(modesty || !fits);
      if (ImGui::Checkbox(g.name.s, &on)) creator.toggle_garment(g.id.view());
      ImGui::EndDisabled();
      if (modesty || !fits) {
        ImGui::SameLine();
        ImGui::TextDisabled(covered ? "(hidden: covered)" : modesty ? "(always worn)" : g.sex == character::GarmentSex::Female ? "(female only)" : "(male only)");
      }
    }
  }
  ImGui::TextDisabled("Hold right mouse to look, WASD to move");
  ImGui::PopItemWidth();
  ImGui::End();
}

}  // namespace kiln::sandbox
