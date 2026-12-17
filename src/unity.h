#pragma once
// Unity engine calls the colorizers need (UnityEngine.CoreModule, 2.04 addresses). Main thread only.

#include <stdbool.h>
#include <stdint.h>

#include "bridge/il2cpp_bridge.h"

typedef struct Color {
    float r, g, b, a;
} Color;

typedef struct Vector3 {
    float x, y, z;
} Vector3;

typedef struct Quaternion {
    float x, y, z, w;
} Quaternion;

// Resolves the methods. Main thread, after il2cpp_init. Returns the number not found.
int unity_init(void);

int unity_property_id(const char *name);                         // Shader.PropertyToID
int unity_property_id_string(Il2CppString *name);
void unity_renderer_set_block(void *renderer, void *block);      // Renderer.SetPropertyBlock
void *unity_get_component(void *component, Il2CppClass *klass);  // Component.GetComponent(Type)
void *unity_get_component_in_children(void *component, Il2CppClass *klass, bool include_inactive);
bool unity_active_and_enabled(void *behaviour);                  // Behaviour.isActiveAndEnabled
void *unity_shared_material(void *renderer);                     // Renderer.sharedMaterial
Color unity_material_color(void *material, int id);              // Material.GetColor
Color unity_block_color(void *block, int id);                    // MaterialPropertyBlock.GetColor
void unity_block_set_color(void *block, int id, Color c);        // MaterialPropertyBlock.SetColor
void *unity_mpb_controller_block(void *controller);              // MaterialPropertyBlockController.materialPropertyBlock
void unity_mpb_controller_apply(void *controller);               // MaterialPropertyBlockController.ApplyChanges
