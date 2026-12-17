#include "unity.h"

#include <stddef.h>

#include "log.h"

#define CORE "UnityEngine.CoreModule"

static const MethodInfo *m_property_id, *m_get_component, *m_in_children, *m_active_enabled, *m_shared_material,
    *m_material_get_color, *m_block_get_color, *m_block_set_color, *m_mpb_block, *m_mpb_apply, *m_set_block;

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
    const MethodInfo *all[] = {m_property_id,       m_get_component,   m_in_children,     m_active_enabled,
                               m_shared_material,   m_material_get_color, m_block_get_color, m_block_set_color,
                               m_mpb_block,         m_mpb_apply,          m_set_block};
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
