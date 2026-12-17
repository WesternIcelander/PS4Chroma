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

// Rings and lasers (PLAN.md step 11).
void *unity_transform(void *component);                          // Component.transform
Vector3 unity_position(void *transform);                         // Transform.position
void unity_set_local_rotation(void *transform, Quaternion q);    // Transform.localRotation
void unity_set_enabled(void *behaviour, bool on);                // Behaviour.enabled
int unity_frame_count(void);                                     // Time.frameCount
float unity_fixed_delta_time(void);                              // Time.fixedDeltaTime
float unity_random_value(void);                                  // UnityEngine.Random.value
float unity_random_range(float min, float max);                  // UnityEngine.Random.Range(float, float)
void unity_name(void *object, char *out, int cap);               // Object.name, as UTF-8 ("" if none)
Il2CppArray *unity_find_objects(Il2CppClass *klass);             // Object.FindObjectsOfType(Type)
void *unity_parent(void *transform);                             // Transform.parent

// Quaternion math as Unity's (degrees).
Quaternion quat_mul(Quaternion a, Quaternion b);
Quaternion quat_angle_axis(float angle, Vector3 axis);           // Quaternion.AngleAxis
Quaternion quat_euler(Vector3 e);                                // Quaternion.Euler (Z, then X, then Y)
