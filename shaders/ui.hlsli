// Dev UI push constants and vertex (must match apps/sandbox/src/dev_ui.cpp; ImDrawVert = 20 bytes).
#ifndef KILN_UI_HLSLI
#define KILN_UI_HLSLI
#include "common.hlsli"

struct UiPush {
  float2 scale;
  float2 translate;
  uint64_t vertices;
  uint texture;
  uint sampler_index;
};
[[vk::push_constant]] UiPush g_ui;

struct UiVertex {
  float2 pos;
  float2 uv;
  uint col;
};

struct UiOut {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
  float4 color : COLOR0;
};
#endif
