#pragma once

#include <typed-geometry/types/objects/aabb.hh>

namespace gamedev
{
/**
 * Surface properties of a mesh for the scene shader.
 *
 * All meshes share the palette texture for their color, so a mesh has one material for all its faces.
 * `GameObjects` assigns them by file name when it registers a mesh (see `GameObjects::registerObject`).
 */
struct Material
{
    float roughness = 0.8f;   ///< GGX roughness [0.025, 1]; flat-shaded facets with low roughness catch sharp highlights.
    float translucency = 0.f; ///< Sunlight passing through thin surfaces such as leaves and grass [0, 1].
};

/// What the renderer needs to know about a registered mesh.
struct MeshInfo
{
    tg::aabb3 bounds;  ///< Local-space bounds (for frustum culling).
    Material material; ///< Surface properties.
};
}
