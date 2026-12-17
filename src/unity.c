#include "unity.h"

#include <math.h>
#include <stddef.h>

#include "log.h"

#define CORE "UnityEngine.CoreModule"

static const MethodInfo *m_property_id, *m_get_component, *m_in_children, *m_active_enabled, *m_shared_material,
    *m_material_get_color, *m_block_get_color, *m_block_set_color, *m_mpb_block, *m_mpb_apply, *m_set_block,
    *m_get_transform, *m_position, *m_set_local_rotation, *m_set_enabled, *m_frame_count, *m_fixed_delta,
    *m_random_value, *m_random_range, *m_get_name, *m_find_objects, *m_parent;

#define FN(m) ((m)->methodPointer)

typedef int (*property_id_fn)(Il2CppString *name, const MethodInfo *mi);
typedef void *(*get_component_fn)(void *self, Il2CppObject *type, const MethodInfo *mi);
typedef void *(*in_children_fn)(void *self, Il2CppObject *type, bool include_inactive, const MethodInfo *mi);
typedef bool (*bool_getter_fn)(void *self, const MethodInfo *mi);
typedef void *(*ptr_getter_fn)(void *self, const MethodInfo *mi);
typedef void (*get_color_fn)(void *self, int id, Color *out, const MethodInfo *mi);
typedef void (*set_color_fn)(void *self, int id, const Color *value, const MethodInfo *mi);
typedef void (*void_fn)(void *self, const MethodInfo *mi);

int unity_init(void)
{
    m_property_id = bridge_find_method_rva(CORE, "UnityEngine", "Shader", 0x02E11C80);
    m_get_component = bridge_find_method_rva(CORE, "UnityEngine", "Component", 0x02E5D530);
    m_in_children = bridge_find_method_rva(CORE, "UnityEngine", "Component", 0x02E5D8C0);
    m_active_enabled = bridge_find_method_rva(CORE, "UnityEngine", "Behaviour", 0x02E5C3B0);
    m_shared_material = bridge_find_method_rva(CORE, "UnityEngine", "Renderer", 0x02E13090);
    m_material_get_color = bridge_find_method_rva(CORE, "UnityEngine", "Material", 0x02E1EA50);
    m_block_get_color = bridge_find_method_rva(CORE, "UnityEngine", "MaterialPropertyBlock", 0x02E10D00);
    m_block_set_color = bridge_find_method_rva(CORE, "UnityEngine", "MaterialPropertyBlock", 0x02E110A0);
    m_set_block = bridge_find_method_rva(CORE, "UnityEngine", "Renderer", 0x02E126D0);
    m_mpb_block = bridge_find_method(NULL, "", "MaterialPropertyBlockController", "get_materialPropertyBlock", 0);
    m_mpb_apply = bridge_find_method(NULL, "", "MaterialPropertyBlockController", "ApplyChanges", 0);
    m_get_transform = bridge_find_method_rva(CORE, "UnityEngine", "Component", 0x02E5D490);
    m_position = bridge_find_method_rva(CORE, "UnityEngine", "Transform", 0x02E74380);
    m_set_local_rotation = bridge_find_method_rva(CORE, "UnityEngine", "Transform", 0x02E75A80); // _Injected(ref)
    m_set_enabled = bridge_find_method_rva(CORE, "UnityEngine", "Behaviour", 0x02E5C350);
    m_frame_count = bridge_find_method_rva(CORE, "UnityEngine", "Time", 0x02E6ED00);
    m_fixed_delta = bridge_find_method_rva(CORE, "UnityEngine", "Time", 0x02E6EBB0);
    m_random_value = bridge_find_method_rva(CORE, "UnityEngine", "Random", 0x02E5A290);
    m_random_range = bridge_find_method_rva(CORE, "UnityEngine", "Random", 0x02E5A160);
    m_get_name = bridge_find_method_rva(CORE, "UnityEngine", "Object", 0x02E69820);
    m_find_objects = bridge_find_method_rva(CORE, "UnityEngine", "Object", 0x02E6AFE0);
    m_parent = bridge_find_method_rva(CORE, "UnityEngine", "Transform", 0x02E75E30);
    const MethodInfo *all[] = {m_property_id,       m_get_component,   m_in_children,     m_active_enabled,
                               m_shared_material,   m_material_get_color, m_block_get_color, m_block_set_color,
                               m_mpb_block,         m_mpb_apply,          m_set_block,       m_get_transform,
                               m_position,          m_set_local_rotation, m_set_enabled,     m_frame_count,
                               m_fixed_delta,       m_random_value,       m_random_range,    m_get_name,
                               m_find_objects,      m_parent};
    int missing = 0;
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++)
        if (!all[i]) {
            LOG("unity: method %zu not found", i);
            missing++;
        }
    return missing;
}

int unity_property_id(const char *name)
{
    return ((property_id_fn)FN(m_property_id))(il2cpp.string_new(name), m_property_id);
}

int unity_property_id_string(Il2CppString *name)
{
    return ((property_id_fn)FN(m_property_id))(name, m_property_id);
}

void unity_renderer_set_block(void *renderer, void *block)
{
    ((void (*)(void *, void *, const MethodInfo *))FN(m_set_block))(renderer, block, m_set_block);
}

void *unity_get_component(void *component, Il2CppClass *klass)
{
    return ((get_component_fn)FN(m_get_component))(component, bridge_type_object(klass), m_get_component);
}

void *unity_get_component_in_children(void *component, Il2CppClass *klass, bool include_inactive)
{
    return ((in_children_fn)FN(m_in_children))(component, bridge_type_object(klass), include_inactive, m_in_children);
}

bool unity_active_and_enabled(void *behaviour)
{
    return ((bool_getter_fn)FN(m_active_enabled))(behaviour, m_active_enabled);
}

void *unity_shared_material(void *renderer)
{
    return ((ptr_getter_fn)FN(m_shared_material))(renderer, m_shared_material);
}

Color unity_material_color(void *material, int id)
{
    Color c = {0, 0, 0, 0};
    ((get_color_fn)FN(m_material_get_color))(material, id, &c, m_material_get_color);
    return c;
}

Color unity_block_color(void *block, int id)
{
    Color c = {0, 0, 0, 0};
    ((get_color_fn)FN(m_block_get_color))(block, id, &c, m_block_get_color);
    return c;
}

void unity_block_set_color(void *block, int id, Color c)
{
    ((set_color_fn)FN(m_block_set_color))(block, id, &c, m_block_set_color);
}

void *unity_mpb_controller_block(void *controller)
{
    return ((ptr_getter_fn)FN(m_mpb_block))(controller, m_mpb_block);
}

void unity_mpb_controller_apply(void *controller)
{
    ((void_fn)FN(m_mpb_apply))(controller, m_mpb_apply);
}

// ---- rings and lasers ----------------------------------------------------------------------------------------------

void *unity_transform(void *component)
{
    return ((ptr_getter_fn)FN(m_get_transform))(component, m_get_transform);
}

Vector3 unity_position(void *transform)
{
    return ((Vector3(*)(void *, const MethodInfo *))FN(m_position))(transform, m_position);
}

void unity_set_local_rotation(void *transform, Quaternion q)
{
    ((void (*)(void *, Quaternion *, const MethodInfo *))FN(m_set_local_rotation))(transform, &q, m_set_local_rotation);
}

void unity_set_enabled(void *behaviour, bool on)
{
    ((void (*)(void *, bool, const MethodInfo *))FN(m_set_enabled))(behaviour, on, m_set_enabled);
}

int unity_frame_count(void) { return ((int (*)(const MethodInfo *))FN(m_frame_count))(m_frame_count); }

float unity_fixed_delta_time(void) { return ((float (*)(const MethodInfo *))FN(m_fixed_delta))(m_fixed_delta); }

float unity_random_value(void) { return ((float (*)(const MethodInfo *))FN(m_random_value))(m_random_value); }

float unity_random_range(float min, float max)
{
    return ((float (*)(float, float, const MethodInfo *))FN(m_random_range))(min, max, m_random_range);
}

void unity_name(void *object, char *out, int cap)
{
    out[0] = 0;
    Il2CppString *s = object ? ((Il2CppString * (*)(void *, const MethodInfo *)) FN(m_get_name))(object, m_get_name) : NULL;
    if (s)
        bridge_string_utf8(s, out, (size_t)cap);
}

Quaternion quat_mul(Quaternion a, Quaternion b)
{
    return (Quaternion){a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y + a.y * b.w + a.z * b.x - a.x * b.z,
                        a.w * b.z + a.z * b.w + a.x * b.y - a.y * b.x, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

#define DEG2RAD 0.017453292f

Quaternion quat_angle_axis(float angle, Vector3 axis)
{
    float len = sqrtf(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
    if (len < 1e-6f)
        return (Quaternion){0, 0, 0, 1};
    float h = angle * DEG2RAD * 0.5f, s = sinf(h) / len;
    return (Quaternion){axis.x * s, axis.y * s, axis.z * s, cosf(h)};
}

Quaternion quat_euler(Vector3 e)
{
    float hx = e.x * DEG2RAD * 0.5f, hy = e.y * DEG2RAD * 0.5f, hz = e.z * DEG2RAD * 0.5f;
    float cx = cosf(hx), sx = sinf(hx), cy = cosf(hy), sy = sinf(hy), cz = cosf(hz), sz = sinf(hz);
    return (Quaternion){cy * sx * cz + sy * cx * sz, sy * cx * cz - cy * sx * sz, cy * cx * sz - sy * sx * cz,
                        cy * cx * cz + sy * sx * sz};
}

Il2CppArray *unity_find_objects(Il2CppClass *klass)
{
    return ((Il2CppArray * (*)(Il2CppObject *, const MethodInfo *)) FN(m_find_objects))(bridge_type_object(klass),
                                                                                         m_find_objects);
}

void *unity_parent(void *transform) { return ((ptr_getter_fn)FN(m_parent))(transform, m_parent); }
