#pragma once

#include <array>
#include <vector>

#include "GameObjects.hh"
#include "advanced/World.hh"
#include "ecs/Engine.hh"
#include "ecs/System.hh"
#include "types/Light.hh"
#include "types/Material.hh"
#include "types/RenderSettings.hh"

namespace gamedev
{
/**
 * Forward renderer for all instances with a `Render` component: low-poly meshes under a physically based sky.
 *
 * `Game::render()` pushes the per-frame state (camera, lights, settings, effect parameters, selection, outlines)
 * through the `Update*` / `Switch*` functions and then calls `Update`, which renders one frame:
 *
 *  1. Atmosphere: sky-view LUT and the atmosphere constants (sun color, sky light, fog light) for the sun direction
 *     (`atmo_*` shaders; the transmittance and multiple scattering LUTs are computed once).
 *  2. Shadows: point-light shadow cube map (`depth` shader) and directional shadow map
 *     (`depth_dir` shader, orthographic, fitted to the visible ground, see `RenderDepthMap`).
 *  3. Planar reflection of the scene in the water plane (`background`, `poly`; half resolution), if the water is visible.
 *  4. Scene, multisampled: sky (`background`), all instances (`poly`) and particles (`particles`), each with inline height fog,
 *     into color, ambient light (for the ambient occlusion), picking IDs and depth; then resolved.
 *  5. Water (`water`): refracts the resolved scene, reflects the reflection; resolved again.
 *  6. Half-resolution effects (`effects`, two `blur` passes): ambient occlusion and ray-marched light shafts.
 *  7. Composite (`composite`), bloom mip chain (`bloom_down`, `bloom_up`), and the output to the screen
 *     (`output`: exposure, tone mapping, grading, desaturation, sepia, vignette).
 *  8. Outlines of the selected/highlighted instances (`outline_forward`, `outline_resolve`).
 *
 * The scene, reflection and shadow passes draw only the instances that can be visible in them
 * (bounding sphere against the pass's frustum, from the mesh bounds in `GameObjects`).
 * The terrain has no such bounds and is always drawn; outlines are not culled.
 * Shaders are loaded from `data/shaders/` by `InitResources`.
 * The picking buffer stores the instance handle per pixel for mouse selection.
 * Needs an OpenGL context.
 */
class RenderSystem : public System
{
public:
    /**
     * Stores the ECS and the asset manager.
     *
     * @param ecs The ECS; must outlive this object.
     * @param assets Mesh bounds and materials (by VAO).
     */
    void Init(EngineECS& ecs, SharedGameObjects assets);

    /**
     * Renders one frame (see class description).
     *
     * @param dt Unused.
     */
    void Update(float dt);

    /**
     * Creates render targets and framebuffers, loads shaders and computes the static atmosphere LUTs.
     *
     * Set the shadow resolutions before (the point shadow cube map keeps the resolution it is created with).
     */
    void InitResources();

    /// Sets the particle VAO (cube with per-instance attributes, from the `ParticleSystem`).
    void InitParticles(glow::SharedVertexArray& vao);

    /**
     * Sets the water: its instance is no longer drawn as a mesh but as a finer, animated grid over its bounds.
     *
     * @param handle Water instance (stays the picking target of the water).
     * @param bounds World-space bounds of the water rectangle; `min.y` is the water level.
     */
    void SetWater(InstanceHandle handle, tg::aabb3 const& bounds);

    /**
     * Resizes all screen-sized render targets.
     *
     * @param w Width in pixels.
     * @param h Height in pixels.
     */
    void ResizeRenderTargets(int w, int h);

    /**
     * Reads the picking buffer of the last frame at one pixel.
     *
     * @param x Pixel column, from the left.
     * @param y Pixel row, from the bottom.
     * @return Instance rendered at the pixel, or an invalid handle.
     */
    InstanceHandle ReadPickingBuffer(int x, int y);

    /**
     * Unprojects a pixel with the scene depth buffer of the last frame.
     *
     * @param x Pixel column, from the left.
     * @param y Pixel row, from the bottom.
     * @return World position of the surface at the pixel.
     */
    tg::pos3 MouseToWorld(int x, int y);

    /// Number of draw calls of the last frame.
    long int GetDrawCalls();

    /// Sets the real time and the game time of day (seconds) for animated shaders.
    void UpdateTime(float runtime, float gametime);

    /**
     * Sets the camera and recomputes view and projection (60° vertical field of view, near 0.01, far 500).
     *
     * Uses the aspect ratio of the window size from `UpdateWindowResolution`.
     *
     * @param cameraPos Camera position in world space.
     * @param cameraForward View direction.
     * @param cameraUp Up vector.
     */
    void UpdateCamera(const tg::pos3& cameraPos, const tg::vec3& cameraForward, const tg::vec3& cameraUp);

    /// Sets the window size in pixels (used for the aspect ratio and `MouseToWorld`).
    void UpdateWindowResolution(const tg::isize2& windowDimensions);

    /// Sets the edge length of the directional shadow map; it is recreated on the next frame if changed.
    void UpdateDirShadowResolution(int sqrt_resolution);

    /// Sets the edge length of the point shadow cube map faces (only used when the cube map is created).
    void UpdatePointShadowResolution(int sqrt_resolution);

    /// Sets the artistic parameters (atmosphere, fog, effects, grading); a new MSAA sample count applies at once.
    void UpdateSettings(const RenderSettings& settings);

    /// Sets the tint and scale of the sky light (the sky's own color comes from the atmosphere).
    void UpdateAmbientLight(const AmbientLight& ambLight);

    /// Sets the sun: its direction, and as color the tint and scale of its illuminance outside the atmosphere.
    void UpdateDirectionalLight(const DirectionalLight& dirLight);

    /// Sets the regular point lights (uploaded to the `ubPointLights` uniform buffer).
    void UpdateRegularPointLights(const std::vector<PointLight>& pointLight);

    /// Sets the shadow-casting point light.
    void UpdateShadowingPointLight(const PointLight& pointLight);

    /// Sets the sepia strength [0, 1].
    void UpdateSepia(float strength);

    /// Sets the vignette color, radius, softness and strength (screen-space fractions).
    void UpdateVignette(const tg::vec3& color, float radius, float softness, float strength);

    /// Sets the desaturation strength [0, 1].
    void UpdateDesaturation(float strength);

    /// Sets the number of particles to draw.
    void UpdateParticleCount(long int particleCount);

    /// Sets the selected instance, outlined in orange.
    void UpdateSelected(InstanceHandle handles);

    /// Sets additional instances to outline, each with its RGBA color (both vectors must have the same size).
    void UpdateOutlined(const std::vector<InstanceHandle>& handles, const std::vector<tg::vec4>& colors);

    /// Debug switches: show normals, wireframe, back-face culling.
    void SwitchDebugShading(bool showNormals, bool showWireframe, bool cullFaces);

    /// Enables the ambient, directional and point lights.
    void SwitchLightShading(bool ambientLight, bool directionalLight, bool pointLight);

    /// Enables the point and directional shadows.
    void SwitchShadowShading(bool pointShadows, bool dirShadows);

    /// Enables the fog of war in the scene shader.
    void SwitchGameShading(bool fogOfWar);

    /// Enables the post-processing effects.
    void SwitchPostProcessing(bool sRGB, bool tonemap, bool sepia, bool vignette, bool desaturate, bool bloom);

    /// Enables drawing particles.
    void SwitchParticles(bool particles);

private:
    /// A camera of a pass that shades the scene (the main view or the mirrored view of the reflection).
    struct PassView
    {
        tg::mat4 view;         ///< World to view space.
        tg::mat4 proj;         ///< View to clip space.
        tg::pos3 position;     ///< Camera position (mirrored for the reflection).
        tg::vec4 clipPlane;    ///< `poly.vsh` keeps dot(plane, (p, 1)) >= 0.
        bool mirrored = false; ///< Reflection pass.
    };

    /// An instance prepared for drawing in this frame.
    struct DrawItem
    {
        glow::VertexArray* vao;                 ///< Mesh.
        glow::SharedTexture2D const* texAlbedo; ///< Palette texture (owned by the instance).
        tg::mat4x3 model;                       ///< Model matrix.
        tg::pos3 center;                        ///< World-space bounding sphere center.
        float radius;                           ///< Bounding sphere radius; negative: never culled.
        Material material;                      ///< Surface properties.
        uint32_t pickingId;                     ///< Instance handle value.
        uint32_t albedoBias;                    ///< Packed RGBA tint.
    };

    /// Six planes (inside: dot(xyz, p) + w >= 0) of a view frustum.
    using Frustum = std::array<tg::vec4, 6>;

    /**
     * Extracts the frustum planes of a view-projection matrix (Gribb-Hartmann); works for perspective and orthographic projections.
     *
     * @param viewProj World to clip space.
     * @return The six planes, normalized.
     */
    static Frustum FrustumOf(tg::mat4 const& viewProj);

    /**
     * Tests an item's bounding sphere against a frustum.
     *
     * @param frustum Planes from `FrustumOf`.
     * @param item Item to test; one with a negative radius is never culled.
     * @return True if the sphere intersects the frustum.
     */
    static bool IsVisible(Frustum const& frustum, DrawItem const& item);

    /// Collects the instances, their matrices, bounding spheres and materials (`mDrawItems`).
    void PrepareDrawItems();

    /// Renders the sky-view LUT and the atmosphere constants for the current sun.
    void RenderAtmosphere();

    /// Computes the transmittance and multiple scattering LUTs (once).
    void RenderStaticAtmosphere();

    /**
     * Fits the sun's orthographic shadow camera to the visible ground and renders the directional shadow map.
     *
     * The map covers the smallest circle around the ground the camera sees (view rays clipped to the ground plane y = -1
     * and 150 units of view depth), extruded up to y = 8 for receivers; casters up to y = 24 are rendered.
     * The circle is stable when the camera pans or turns, its radius is quantized, and the map is moved in whole texels,
     * so shadow edges do not flicker while the camera moves.
     * Assumes that the play area is around y = 0.
     */
    void RenderDepthMap();

    /// Renders the six faces of the point shadow cube map around the shadow-casting light (casters within its radius).
    void RenderDepthCubemap();

    /// Renders the scene mirrored in the water plane into the reflection target.
    void RenderReflection();

    /**
     * Draws the sky and the instances visible from a view with the `poly` shader into the bound framebuffer.
     *
     * @param view The camera of the pass.
     */
    void RenderSceneView(PassView const& view);

    /// Draws the water grid into the multisampled scene (after the opaque scene was resolved).
    void RenderWater();

    /**
     * Copies the multisampled scene targets into the single-sampled ones (one sample per pixel for picking IDs and depth).
     *
     * @param withAmbient Also copy the ambient light target (not needed after the water pass, which writes none).
     */
    void ResolveScene(bool withAmbient);

    /// Ambient occlusion and light shafts at half resolution, then blurred.
    void RenderHalfResEffects();

    /// Applies the half-resolution effects, averaged over the MSAA samples like the colors, to the scene (into the composite target).
    void RenderComposite();

    /// Downsamples and upsamples the composited scene into the bloom chain.
    void RenderBloom();

    /// Combines scene and bloom, tone maps and grades into the default framebuffer (`output` shader).
    void RenderPostProcessing();

    /// Draws all particles instanced into the multisampled scene framebuffer.
    void RenderParticles();

    /**
     * Draws an instance into the outline target (depth test against the resolved scene, pulled slightly forward).
     *
     * @param handle Instance to outline; nothing happens if it is not live.
     * @param color RGBA outline color.
     */
    void RenderOutline(InstanceHandle handle, const tg::vec4& color);

    /// Composites the outline target onto the screen.
    void RenderOutlineResolve();

    /**
     * Draws the prepared instances that pass a filter, for depth-only passes.
     *
     * @param shader Bound program; receives `uModel` per instance.
     * @param frustum Instances outside are skipped.
     * @param sphereCenter Instances must also intersect this sphere (radius < 0: no sphere test).
     * @param sphereRadius Radius of that sphere.
     */
    void DrawDepth(glow::UsedProgram& shader, Frustum const& frustum, tg::pos3 sphereCenter = {}, float sphereRadius = -1.f);

    /**
     * Sets the uniforms of `scene.glsli`: atmosphere constants, sun direction, camera and fog.
     *
     * @param shader Bound program that includes `scene.glsli`.
     * @param view Camera of the pass (the fog of the reflection runs via the mirror plane).
     */
    void SetSceneUniforms(glow::UsedProgram& shader, PassView const& view);

    /**
     * Sets the uniforms of `shadows.glsli`: both shadow maps and the shadow-casting point light.
     *
     * @param shader Bound program that includes `shadows.glsli`.
     */
    void SetShadowUniforms(glow::UsedProgram& shader);

    /**
     * Sets the uniforms of the `poly` shader that are the same for all instances.
     *
     * @param shader Bound `poly` program.
     * @param view Camera of the pass.
     */
    void SetupSceneShader(glow::UsedProgram& shader, PassView const& view);

    /// Creates the render targets (1x1 until `ResizeRenderTargets`), the point shadow cube map and the framebuffers.
    void CreateGFXResources();

    /// Loads the shaders and sets up the point light uniform buffer.
    void LoadGFXResources();

    /// (Re)creates the directional shadow map if its resolution changed.
    void UpdateShadowMapTexture();

    /// Sun illuminance outside the atmosphere (tint x scale x `kSunIlluminance`).
    tg::vec3 SunIlluminance() const;

    // ECS Specifics
private:
    EngineECS* mECS = nullptr;        ///< ECS (not owned).
    SharedGameObjects mAssets;        ///< Mesh bounds and materials.
    long int mDrawCalls = 0;          ///< Draw calls of the current frame.
    std::vector<DrawItem> mDrawItems; ///< Instances of the current frame (without the water).

private:
    // Debug
    bool mRenderNormals = false;   ///< Show normals instead of shading.
    bool mRenderWireframe = false; ///< Render polygons as lines.
    bool mEnableCullFaces = true;  ///< Cull back faces.

    // Shadows
    bool mEnablePointShadows = true; ///< Point light shadows on.
    bool mEnableDirShadows = true;   ///< Sun shadows on.

    // Lighting
    bool mEnablePointLight = true; ///< Point lights on.
    bool mEnableDirLight = true;   ///< Sun on.
    bool mEnableAmbLight = true;   ///< Ambient light on.

    // Gamelogic
    bool mEnableFogOfWar = false; ///< Fog of war on.

    // FFX
    bool mEnablePostProcess = false; ///< Passed as `uShowPostProcess` (inverts the foreground); never set (false).
    bool mEnableTonemap = true;      ///< Tonemapping on.
    bool mEnableSRGBCurve = true;    ///< Gamma correction on (without tone mapping; the tone mappers output display values).
    bool mEnableSepia = false;       ///< Sepia on.
    bool mEnableVignette = true;     ///< Vignette on.
    bool mEnableDesaturate = true;   ///< Desaturation on.
    bool mEnableBloom = true;        ///< Bloom on (and `RenderSettings::bloom`).

    // Particles
    bool mEnableParticles = true; ///< Particles on.

    RenderSettings mSettings; ///< Artistic parameters.

private:
    // Camera
    tg::pos3 mCameraPos;             ///< Camera position.
    tg::vec3 mCameraForward;         ///< View direction.
    tg::vec3 mCameraUp;              ///< Up vector.
    tg::isize2 mResolution;          ///< Window size in pixels.
    tg::isize2 mTargetSize = {1, 1}; ///< Size of the full-resolution render targets (`ResizeRenderTargets`).
    float mNearPlane;                ///< Camera near plane.
    float mFarPlane;                 ///< Camera far plane.
    tg::mat4 mProj;                  ///< Camera projection.
    tg::mat4 mView;                  ///< Camera view matrix.

    // Time
    float mRuntime = 0.f;  ///< Real time in seconds.
    float mGametime = 0.f; ///< Game time of day in seconds.

    // Shadows
    int mPointShadowResolution; ///< Edge length of the point shadow cube map faces.
    int mDirShadowResolution;   ///< Edge length of the directional shadow map.

    float mShadowFarPlane = 500.f; ///< Far plane of the point shadow cube map, which stores distance / far (`uFar` in the shaders).

    tg::mat4 mDirShadowViewProj;     ///< World to clip space of the directional shadow map (`uShadowViewProj`).
    float mDirShadowTexelSize = 0.f; ///< Edge length of a directional shadow map texel in world units (`uDirShadowTexel`).

    // Lighting
    AmbientLight mAmbLight = {tg::vec3(1.f)}; ///< Tint and scale of the sky light.
    DirectionalLight mDirLight;               ///< Sun direction and illuminance tint.
    std::vector<PointLight> mPointLights;     ///< Regular point lights.
    PointLight mShadowingPointLight = {};     ///< Shadow-casting point light.

    // Water
    InstanceHandle mWaterHandle; ///< Water instance (drawn by `RenderWater`, not as a mesh).
    float mWaterLevel = 0.f;     ///< Height of the water plane.
    bool mWaterVisible = false;  ///< The water grid intersects the view frustum this frame.
    tg::pos3 mWaterCenter;       ///< Center of the water rectangle.
    float mWaterRadius = 0.f;    ///< Bounding sphere radius of the water rectangle (plus waves).

    // Gamelogic
    InstanceHandle mSelected; ///< Selected instance (outlined).

    // FFX
    float mDesaturationIntensity = 0.f; ///< Desaturation strength.
    float mSepiaIntensity = 0.f;        ///< Sepia strength.
    float mVignetteIntensity = 0.f;     ///< Vignette strength.
    float mVignetteRadius = 1.f;        ///< Vignette radius.
    float mVignetteSoftness = 0.f;      ///< Vignette softness.
    tg::vec3 mVignetteColor;            ///< Vignette color.

    // Particles
    long int mParticleCount = 0; ///< Number of particles to draw.

    // Selection
    std::vector<InstanceHandle> mOutlineHandles; ///< Additionally outlined instances.
    std::vector<tg::vec4> mOutlineColors;        ///< Outline color per entry of `mOutlineHandles`.

    // Shaders
private:
    glow::SharedProgram mShaderOutput;         ///< Post-processing to the screen.
    glow::SharedProgram mShaderOutlineForward; ///< Draws outlined instances.
    glow::SharedProgram mShaderOutlineResolve; ///< Composites the outlines.

    glow::SharedProgram mShaderPoly;       ///< Scene.
    glow::SharedProgram mShaderBackground; ///< Sky.
    glow::SharedProgram mShaderParticle;   ///< Instanced particles.
    glow::SharedProgram mShaderWater;      ///< Water surface.
    glow::SharedProgram mShaderDepth;      ///< Point shadow cube map.
    glow::SharedProgram mShaderDepthDir;   ///< Directional shadow map.

    glow::SharedProgram mShaderAtmoTransmittance; ///< Transmittance LUT.
    glow::SharedProgram mShaderAtmoMultiScatter;  ///< Multiple scattering LUT.
    glow::SharedProgram mShaderAtmoSkyView;       ///< Sky-view LUT.
    glow::SharedProgram mShaderAtmoConstants;     ///< Atmosphere constants.

    glow::SharedProgram mShaderEffects;   ///< Ambient occlusion and light shafts.
    glow::SharedProgram mShaderBlur;      ///< Bilateral blur of the effects.
    glow::SharedProgram mShaderComposite; ///< Applies the effects.
    glow::SharedProgram mShaderBloomDown; ///< Bloom downsample.
    glow::SharedProgram mShaderBloomUp;   ///< Bloom upsample.

    // Render Targets
private:
    // multisampled scene
    int mMsaaSamples = 0;                          ///< Sample count the multisampled targets were created with.
    glow::SharedFramebuffer mFramebufferScene;     ///< Color, ambient, picking and depth (multisampled).
    glow::SharedTexture2DMultisample mMsColor;     ///< HDR color.
    glow::SharedTexture2DMultisample mMsAmbient;   ///< Fogged sky light of the surfaces.
    glow::SharedTexture2DMultisample mMsPicking;   ///< Instance handle per sample.
    glow::SharedTexture2DMultisample mMsDepth;     ///< Depth.
    glow::SharedFramebuffer mFramebufferMsColor;   ///< Resolve source: color only.
    glow::SharedFramebuffer mFramebufferMsAmbient; ///< Resolve source: ambient only.
    glow::SharedFramebuffer mFramebufferMsPicking; ///< Resolve source: picking only.
    glow::SharedFramebuffer mFramebufferMsDepth;   ///< Resolve source: depth only.

    // resolved scene
    glow::SharedTextureRectangle mTargetColor;    ///< HDR color.
    glow::SharedTextureRectangle mTargetAmbient;  ///< Fogged sky light of the surfaces.
    glow::SharedTextureRectangle mTargetPicking;  ///< Instance handle per pixel.
    glow::SharedTextureRectangle mTargetDepth;    ///< Depth.
    glow::SharedFramebuffer mFramebufferColor;    ///< Resolve target: color.
    glow::SharedFramebuffer mFramebufferAmbient;  ///< Resolve target: ambient.
    glow::SharedFramebuffer mFramebufferReadback; ///< Resolve target: picking (also read back for selection).
    glow::SharedFramebuffer mFramebufferDepth;    ///< Resolve target: depth (also read back for `MouseToWorld`).

    glow::SharedFramebuffer mFramebufferOutline;             ///< Outline color + resolved scene depth.
    glow::SharedTextureRectangle mTargetOutlineIntermediate; ///< Outline colors.

    glow::SharedTexture2D mTargetComposite;        ///< Scene with effects applied (HDR).
    glow::SharedFramebuffer mFramebufferComposite; ///< Composite pass.

    // half resolution
    glow::SharedTextureRectangle mTargetEffects;     ///< Light shafts (rgb) and ambient occlusion (a).
    glow::SharedTextureRectangle mTargetEffectsBlur; ///< Horizontally blurred effects.
    glow::SharedFramebuffer mFramebufferEffects;     ///< Effects pass and vertical blur.
    glow::SharedFramebuffer mFramebufferEffectsBlur; ///< Horizontal blur.

    glow::SharedTexture2D mTargetReflection;        ///< Scene seen from the mirrored camera.
    glow::SharedTexture2D mTargetReflectionDepth;   ///< Its depth.
    glow::SharedFramebuffer mFramebufferReflection; ///< Reflection pass.

    // bloom
    static constexpr int kBloomLevels = 6;                               ///< Levels of the bloom chain (half resolution and smaller).
    std::array<glow::SharedTexture2D, kBloomLevels> mBloomLevels;        ///< Bloom chain.
    std::array<glow::SharedFramebuffer, kBloomLevels> mFramebufferBloom; ///< One per level.

    // shadows
    glow::SharedFramebuffer mFramebufferPointShadow; ///< Point shadow pass.
    glow::SharedTextureCubeMap mPointShadowDepthMap; ///< Point shadow depth cube map.
    glow::SharedFramebuffer mFramebufferDirShadow;   ///< Directional shadow pass.
    glow::SharedTexture2D mDirShadowDepthMap;        ///< Directional shadow depth map.

    // atmosphere
    glow::SharedTexture2D mLutTransmittance;           ///< Transmittance to the top of the atmosphere (256 x 64).
    glow::SharedTexture2D mLutMultiScatter;            ///< Multiple scattering (32 x 32).
    glow::SharedTexture2D mLutSkyView;                 ///< Sky radiance around the game world (192 x 108).
    glow::SharedTexture2D mAtmoConstants;              ///< Sky light, sun color and fog light (8 x 1).
    glow::SharedFramebuffer mFramebufferSkyView;       ///< Sky-view pass.
    glow::SharedFramebuffer mFramebufferAtmoConstants; ///< Constants pass.

    // Render Resources
private:
    glow::SharedVertexArray mMeshQuad;     ///< Quad for the sky.
    glow::SharedVertexArray mVaoParticle;  ///< Particle cube with instance attributes.
    glow::SharedVertexArray mVaoWaterGrid; ///< Water surface grid (world positions).

    // Lights
    glow::SharedUniformBuffer mPointLightUBO; ///< `ubPointLights` uniform buffer.
};
}
