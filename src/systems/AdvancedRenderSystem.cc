#include "systems/AdvancedRenderSystem.hh"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>

#include <typed-geometry/tg.hh>

#include <glow/common/log.hh>
#include <glow/common/scoped_gl.hh>
#include <glow/objects/ArrayBuffer.hh>
#include <glow/objects/Framebuffer.hh>
#include <glow/objects/Program.hh>
#include <glow/objects/Texture2D.hh>
#include <glow/objects/Texture2DMultisample.hh>
#include <glow/objects/TextureCubeMap.hh>
#include <glow/objects/TextureRectangle.hh>
#include <glow/objects/UniformBuffer.hh>
#include <glow/objects/VertexArray.hh>

#include <glow-extras/geometry/FullscreenTriangle.hh>
#include <glow-extras/geometry/Quad.hh>

namespace
{
// Coverage of the directional (sun) shadow map, in world units; the play area is around y = 0 (see RenderDepthMap)
constexpr float kDirShadowDistance = 150.f;   // farthest view depth that gets sun shadows (and light shafts)
constexpr float kDirShadowGroundY = -1.f;     // ground plane that clips the view rays (water is at -1.6, the base at 0)
constexpr float kDirShadowReceiverTopY = 8.f; // receivers above the visible ground are covered up to this height
constexpr float kDirShadowCasterTopY = 24.f;  // casters up to this height (towers) are rendered into the shadow map
constexpr int kDirShadowRaysPerEdge = 8;      // view rays per screen edge that sample the visible ground

// Atmosphere and sun
constexpr float kSunIlluminance = 10.f;       // sun illuminance outside the atmosphere at intensity 1, in scene light units
constexpr float kSunAngularRadius = 0.00465f; // radians (0.27Â°)
constexpr float kSunDiscBrightness = 0.05f;   // fraction of the physical disc radiance (the full value only makes the bloom glare)
constexpr int kTransmittanceWidth = 256, kTransmittanceHeight = 64;
constexpr int kMultiScatterSize = 32;
constexpr int kSkyViewWidth = 192, kSkyViewHeight = 108;
constexpr int kAtmoConstantsWidth = 8;

// Water: grid spacing in world units; the vertices are jittered by up to this fraction of a cell for irregular facets
constexpr float kWaterGridSpacing = 1.f;
constexpr float kWaterGridJitter = 0.35f;

constexpr int kMaxPointLights = 256; // size of the point light uniform buffer (MAX_POINTLIGHTS in the shaders)

struct Circle
{
    tg::pos2 center;
    float radius;
};

bool Contains(Circle const& c, tg::pos2 p) { return tg::length_sqr(p - c.center) <= c.radius * c.radius * 1.0001f + 1e-6f; }

Circle CircleThrough(tg::pos2 a, tg::pos2 b) { return {a + (b - a) * 0.5f, tg::length(b - a) * 0.5f}; }

Circle CircleThrough(tg::pos2 a, tg::pos2 b, tg::pos2 c)
{
    auto const ab = b - a;
    auto const ac = c - a;
    float const abLen = tg::length_sqr(ab);
    float const acLen = tg::length_sqr(ac);
    float const d = 2.f * (ab.x * ac.y - ab.y * ac.x);

    // (nearly) collinear: the circle around the two points farthest apart
    if (std::abs(d) <= 1e-6f * (abLen + acLen))
    {
        auto const bc = c - b;
        if (abLen >= acLen && abLen >= tg::length_sqr(bc))
            return CircleThrough(a, b);
        return acLen >= tg::length_sqr(bc) ? CircleThrough(a, c) : CircleThrough(b, c);
    }

    // circumcircle
    tg::vec2 const offset = {(ac.y * abLen - ab.y * acLen) / d, (ab.x * acLen - ac.x * abLen) / d};
    return {a + offset, tg::length(offset)};
}

// Smallest circle containing all points (incremental Welzl, worst case cubic: fine for a few dozen points).
Circle SmallestEnclosingCircle(std::span<tg::pos2 const> points)
{
    Circle circle = {points[0], 0.f};
    for (size_t i = 1; i < points.size(); ++i)
    {
        if (Contains(circle, points[i]))
            continue;

        circle = {points[i], 0.f};
        for (size_t j = 0; j < i; ++j)
        {
            if (Contains(circle, points[j]))
                continue;

            circle = CircleThrough(points[i], points[j]);
            for (size_t k = 0; k < j; ++k)
                if (!Contains(circle, points[k]))
                    circle = CircleThrough(points[i], points[j], points[k]);
        }
    }
    return circle;
}

// Deterministic hash in [0, 1) (the game's RNG must not be touched: benchmarks replay a seeded run)
float Hash(int x, int y)
{
    auto h = std::uint32_t(x) * 0x8da6b343u ^ std::uint32_t(y) * 0xd8163841u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    return float(h & 0xffffffu) / float(0x1000000);
}

// Linear sampling without mipmaps, clamped at the border
template <class BoundTexture>
void SetLinearClamp(BoundTexture&& tex)
{
    tex.setFilter(GL_LINEAR, GL_LINEAR);
    tex.setWrap(GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE);
}

glow::SharedTexture2D CreateTexture2D(int w, int h, GLenum format)
{
    auto tex = glow::Texture2D::create(w, h, format);
    SetLinearClamp(tex->bind());
    return tex;
}

void DrawFullscreen(long int& drawCalls)
{
    glow::geometry::FullscreenTriangle::draw();
    ++drawCalls;
}
}

// System Stuff
// ============
void gamedev::RenderSystem::Init(EngineECS& ecs, SharedGameObjects assets)
{
    mECS = &ecs;
    mAssets = std::move(assets);
    mMeshQuad = glow::geometry::Quad<>().generate();
}

void gamedev::RenderSystem::InitResources()
{
    CreateGFXResources();
    LoadGFXResources();
    RenderStaticAtmosphere();
}

void gamedev::RenderSystem::InitParticles(glow::SharedVertexArray& vao) { mVaoParticle = vao; }

void gamedev::RenderSystem::SetWater(InstanceHandle handle, tg::aabb3 const& bounds)
{
    mWaterHandle = handle;
    mWaterLevel = bounds.min.y;

    auto const size = bounds.max - bounds.min;
    mWaterCenter = bounds.min + size * 0.5f;
    mWaterRadius = 0.5f * std::hypot(size.x, size.z) + 1.f;

    int const nx = std::max(1, int(std::ceil(size.x / kWaterGridSpacing)));
    int const nz = std::max(1, int(std::ceil(size.z / kWaterGridSpacing)));
    float const cellX = size.x / float(nx);
    float const cellZ = size.z / float(nz);

    // inner vertices are jittered for irregular facets; border vertices stay on the border
    auto const vertex = [&](int i, int j)
    {
        float x = bounds.min.x + cellX * float(i);
        float z = bounds.min.z + cellZ * float(j);
        if (i > 0 && i < nx)
            x += (Hash(i, j) - 0.5f) * 2.f * kWaterGridJitter * cellX;
        if (j > 0 && j < nz)
            z += (Hash(j + 7919, i) - 0.5f) * 2.f * kWaterGridJitter * cellZ;
        return tg::pos3(x, mWaterLevel, z);
    };

    std::vector<tg::pos3> positions;
    positions.reserve(size_t(nx) * size_t(nz) * 6);
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i)
        {
            auto const a = vertex(i, j), b = vertex(i + 1, j), c = vertex(i, j + 1), d = vertex(i + 1, j + 1);
            // counter-clockwise seen from above; alternating diagonals
            if ((i + j) % 2 == 0)
                positions.insert(positions.end(), {a, c, b, b, c, d});
            else
                positions.insert(positions.end(), {a, d, b, a, c, d});
        }

    mVaoWaterGrid = glow::VertexArray::create(glow::ArrayBuffer::create("aPosition", positions), GL_TRIANGLES);
}

void gamedev::RenderSystem::Update(float dt)
{
    mDrawCalls = 0;

    int const samples = std::clamp(mSettings.msaaSamples, 1, 8);
    if (samples != mMsaaSamples)
        ResizeRenderTargets(mTargetSize.width, mTargetSize.height);

    PrepareDrawItems();

    // the point light buffer, padded to its declared size
    {
        auto lights = mPointLights;
        lights.resize(kMaxPointLights);
        mPointLightUBO->bind().setData(lights);
    }

    RenderAtmosphere();

    bool const pointShadows = mEnablePointShadows && mEnablePointLight;
    bool const dirShadows = mEnableDirShadows && mEnableDirLight;

    if (pointShadows || dirShadows)
        UpdateShadowMapTexture();

    if (pointShadows)
        RenderDepthCubemap();

    if (dirShadows)
        RenderDepthMap();

    // water: visible from above only
    mWaterVisible = false;
    if (mVaoWaterGrid && mCameraPos.y > mWaterLevel)
    {
        DrawItem water = {};
        water.center = mWaterCenter;
        water.radius = mWaterRadius;
        mWaterVisible = IsVisible(FrustumOf(mProj * mView), water);
    }

    if (mWaterVisible && mSettings.waterReflections)
        RenderReflection();

    // scene
    {
        GLOW_SCOPED(enable, GL_DEPTH_TEST);
        GLOW_SCOPED(enable, GL_CULL_FACE);
        GLOW_SCOPED(polygonMode, mRenderWireframe ? GL_LINE : GL_FILL);
        if (!mEnableCullFaces)
            glDisable(GL_CULL_FACE);

        float const depthVal = 1.f;
        std::uint32_t const pickingVal = std::uint32_t(-1);
        // (glow declares Texture2DMultisample::clear but does not define it)
        glClearTexImage(mMsColor->getObjectName(), 0, GL_RGBA, GL_FLOAT, tg::data_ptr(tg::vec4::zero));
        glClearTexImage(mMsAmbient->getObjectName(), 0, GL_RGBA, GL_FLOAT, tg::data_ptr(tg::vec4::zero));
        glClearTexImage(mMsPicking->getObjectName(), 0, GL_RED_INTEGER, GL_UNSIGNED_INT, &pickingVal);
        glClearTexImage(mMsDepth->getObjectName(), 0, GL_DEPTH_COMPONENT, GL_FLOAT, &depthVal);

        auto fb = mFramebufferScene->bind();
        RenderSceneView({mView, mProj, mCameraPos, tg::vec4(0, 0, 0, 1), false});

        if (mEnableParticles)
            RenderParticles();
    }

    ResolveScene(true);

    if (mWaterVisible)
    {
        RenderWater();
        ResolveScene(false);
    }

    // post-processing does not need depth test or culling
    GLOW_SCOPED(disable, GL_DEPTH_TEST);
    GLOW_SCOPED(disable, GL_CULL_FACE);

    RenderHalfResEffects();
    RenderComposite();

    if (mEnableBloom && mSettings.bloom)
        RenderBloom();

    RenderPostProcessing();

    // outlines
    mTargetOutlineIntermediate->clear(GL_RGBA, GL_FLOAT, tg::data_ptr(tg::vec4::zero));
    {
        GLOW_SCOPED(enable, GL_BLEND);
        GLOW_SCOPED(blendFunc, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        if (mECS->IsLiveHandle(mSelected))
            RenderOutline(mSelected, tg::vec4(1.f, 0.55f, 0.f, 1.f));

        for (size_t i = 0; i < mOutlineHandles.size(); i++)
            RenderOutline(mOutlineHandles[i], mOutlineColors[i]);

        RenderOutlineResolve();
    }
}

// Updating Stuff
// ==============
void gamedev::RenderSystem::UpdateOutlined(const std::vector<InstanceHandle>& handles, const std::vector<tg::vec4>& colors)
{
    mOutlineHandles = handles;
    mOutlineColors = colors;
}

void gamedev::RenderSystem::UpdateSelected(InstanceHandle handle) { mSelected = handle; }

void gamedev::RenderSystem::UpdateParticleCount(long int particleCount) { mParticleCount = particleCount; }

void gamedev::RenderSystem::UpdateWindowResolution(const tg::isize2& windowDimensions) { mResolution = windowDimensions; }
void gamedev::RenderSystem::UpdateDirShadowResolution(int sqrt_resolution) { mDirShadowResolution = sqrt_resolution; }
void gamedev::RenderSystem::UpdatePointShadowResolution(int sqrt_resolution) { mPointShadowResolution = sqrt_resolution; }

void gamedev::RenderSystem::UpdateSettings(const RenderSettings& settings) { mSettings = settings; }

void gamedev::RenderSystem::UpdateAmbientLight(const AmbientLight& ambLight) { mAmbLight = ambLight; }
void gamedev::RenderSystem::UpdateDirectionalLight(const DirectionalLight& dirLight) { mDirLight = dirLight; }
void gamedev::RenderSystem::UpdateRegularPointLights(const std::vector<PointLight>& pointLights)
{
    mPointLights = pointLights;
    if (mPointLights.size() > kMaxPointLights)
        mPointLights.resize(kMaxPointLights);
}
void gamedev::RenderSystem::UpdateShadowingPointLight(const PointLight& pointLight) { mShadowingPointLight = pointLight; }

void gamedev::RenderSystem::UpdateSepia(float sepiaStrength) { mSepiaIntensity = sepiaStrength; }

void gamedev::RenderSystem::UpdateVignette(const tg::vec3& color, float radius, float softness, float strength)
{
    mVignetteColor = color;
    mVignetteRadius = radius;
    mVignetteSoftness = softness;
    mVignetteIntensity = strength;
}

void gamedev::RenderSystem::UpdateDesaturation(float desaturationStrength) { mDesaturationIntensity = desaturationStrength; }

void gamedev::RenderSystem::UpdateTime(float runtime, float gametime)
{
    mRuntime = runtime;
    mGametime = gametime;
}

void gamedev::RenderSystem::UpdateCamera(const tg::pos3& cameraPos, const tg::vec3& cameraForward, const tg::vec3& cameraUp)
{
    auto aspectRatio = float(mResolution.width) / float(mResolution.height);

    mCameraPos = cameraPos;
    mCameraForward = cameraForward;
    mCameraUp = cameraUp;

    mNearPlane = 0.01f;
    mFarPlane = 500.f;

    // perspective_opengl takes the horizontal FOV; convert from the 60Â° vertical FOV
    auto const horizontalFov = 2.f * tg::atan(tg::tan(60_deg / 2.f) * aspectRatio);
    mProj = tg::perspective_opengl(tg::horizontal_fov_t(horizontalFov), aspectRatio, mNearPlane, mFarPlane);
    mView = tg::look_at_opengl(cameraPos, cameraForward, cameraUp);
}

void gamedev::RenderSystem::UpdateShadowMapTexture()
{
    if (mDirShadowDepthMap && (int)mDirShadowDepthMap->getWidth() == mDirShadowResolution)
        return; // already done

    glow::info() << "Creating " << mDirShadowResolution << " x " << mDirShadowResolution << " shadow map";

    mDirShadowDepthMap = glow::Texture2D::createStorageImmutable(mDirShadowResolution, mDirShadowResolution, GL_DEPTH_COMPONENT32F, 1);
    {
        auto tex = mDirShadowDepthMap->bind();
        // linear filtering of a depth compare texture: each lookup is a bilinear 2x2 PCF
        tex.setFilter(GL_LINEAR, GL_LINEAR);
        tex.setWrap(GL_CLAMP_TO_BORDER, GL_CLAMP_TO_BORDER);
        tex.setBorderColor({1.0f, 1.0f, 1.0f, 1.0f});

        // set depth compare parameters for shadow mapping
        tex.setCompareMode(GL_COMPARE_REF_TO_TEXTURE);
        tex.setCompareFunc(GL_LESS);
    }
    mFramebufferDirShadow = glow::Framebuffer::createDepthOnly(mDirShadowDepthMap);
}

tg::vec3 gamedev::RenderSystem::SunIlluminance() const { return mDirLight.color * kSunIlluminance; }

// Switching Stuff
// ===============
void gamedev::RenderSystem::SwitchLightShading(bool ambientLight, bool directionalLight, bool pointLight)
{
    mEnableAmbLight = ambientLight;
    mEnableDirLight = directionalLight;
    mEnablePointLight = pointLight;
}

void gamedev::RenderSystem::SwitchDebugShading(bool showNormals, bool showWireframe, bool cullFaces)
{
    mRenderNormals = showNormals;
    mRenderWireframe = showWireframe;
    mEnableCullFaces = cullFaces;
}

void gamedev::RenderSystem::SwitchShadowShading(bool pointShadows, bool dirShadows)
{
    mEnablePointShadows = pointShadows;
    mEnableDirShadows = dirShadows;
}

void gamedev::RenderSystem::SwitchGameShading(bool fogOfWar) { mEnableFogOfWar = fogOfWar; }

void gamedev::RenderSystem::SwitchPostProcessing(bool sRGB, bool tonemap, bool sepia, bool vignette, bool desaturate, bool bloom)
{
    mEnableSRGBCurve = sRGB;
    mEnableTonemap = tonemap;
    mEnableSepia = sepia;
    mEnableVignette = vignette;
    mEnableDesaturate = desaturate;
    mEnableBloom = bloom;
}

void gamedev::RenderSystem::SwitchParticles(bool particles) { mEnableParticles = particles; }

long int gamedev::RenderSystem::GetDrawCalls() { return mDrawCalls; }

// Culling
// =======
gamedev::RenderSystem::Frustum gamedev::RenderSystem::FrustumOf(tg::mat4 const& m)
{
    // rows of the matrix (tg matrices are indexed [column][row])
    auto const row = [&](int r) { return tg::vec4(m[0][r], m[1][r], m[2][r], m[3][r]); };
    Frustum planes = {row(3) + row(0), row(3) - row(0), row(3) + row(1), row(3) - row(1), row(3) + row(2), row(3) - row(2)};
    for (auto& p : planes)
        p /= tg::length(tg::vec3(p));
    return planes;
}

bool gamedev::RenderSystem::IsVisible(Frustum const& frustum, DrawItem const& item)
{
    if (item.radius < 0.f)
        return true;
    for (auto const& p : frustum)
        if (p.x * item.center.x + p.y * item.center.y + p.z * item.center.z + p.w < -item.radius)
            return false;
    return true;
}

void gamedev::RenderSystem::PrepareDrawItems()
{
    mDrawItems.clear();
    mDrawItems.reserve(mEntities.size());

    for (const auto& handle : mEntities)
    {
        if (handle == mWaterHandle && mVaoWaterGrid)
            continue; // drawn by RenderWater

        Instance const& instance = mECS->GetInstance(handle);

        DrawItem item;
        item.vao = instance.vao.get();
        item.texAlbedo = &instance.texAlbedo;
        item.model = instance.xform.transform_mat();
        item.pickingId = handle._value;
        item.albedoBias = instance.albedoBias;
        item.radius = -1.f;
        item.material = {0.9f, 0.f}; // the terrain

        if (auto const* info = mAssets ? mAssets->getMeshInfo(item.vao) : nullptr)
        {
            item.material = info->material;
            auto const localCenter = info->bounds.min + (info->bounds.max - info->bounds.min) * 0.5f;
            auto const halfExtent = (info->bounds.max - info->bounds.min) * 0.5f;
            auto const& s = instance.xform.scaling;
            float const maxScale = std::max({std::abs(s.width), std::abs(s.height), std::abs(s.depth)});
            item.center = tg::pos3(item.model * tg::vec4(localCenter.x, localCenter.y, localCenter.z, 1.f));
            item.radius = tg::length(halfExtent) * maxScale;
        }

        mDrawItems.push_back(item);
    }
}

// Atmosphere
// ==========
void gamedev::RenderSystem::RenderStaticAtmosphere()
{
    GLOW_SCOPED(disable, GL_DEPTH_TEST);
    GLOW_SCOPED(disable, GL_CULL_FACE);
    GLOW_SCOPED(disable, GL_BLEND);

    {
        auto const framebuffer = glow::Framebuffer::create("fColor", mLutTransmittance);
        auto fb = framebuffer->bind();
        auto shader = mShaderAtmoTransmittance->use();
        shader["uSize"] = tg::vec2(kTransmittanceWidth, kTransmittanceHeight);
        DrawFullscreen(mDrawCalls);
    }
    {
        auto const framebuffer = glow::Framebuffer::create("fColor", mLutMultiScatter);
        auto fb = framebuffer->bind();
        auto shader = mShaderAtmoMultiScatter->use();
        shader["uTransmittance"] = mLutTransmittance;
        shader["uSize"] = tg::vec2(kMultiScatterSize, kMultiScatterSize);
        DrawFullscreen(mDrawCalls);
    }
}

void gamedev::RenderSystem::RenderAtmosphere()
{
    GLOW_SCOPED(disable, GL_DEPTH_TEST);
    GLOW_SCOPED(disable, GL_CULL_FACE);
    GLOW_SCOPED(disable, GL_BLEND);

    auto const sunDir = tg::normalize(mDirLight.direction);
    {
        auto fb = mFramebufferSkyView->bind();
        auto shader = mShaderAtmoSkyView->use();
        shader["uTransmittance"] = mLutTransmittance;
        shader["uMultiScatter"] = mLutMultiScatter;
        shader["uSunDir"] = sunDir;
        shader["uSize"] = tg::vec2(kSkyViewWidth, kSkyViewHeight);
        DrawFullscreen(mDrawCalls);
    }
    {
        auto fb = mFramebufferAtmoConstants->bind();
        auto shader = mShaderAtmoConstants->use();
        shader["uTransmittance"] = mLutTransmittance;
        shader["uSkyView"] = mLutSkyView;
        shader["uSunDir"] = sunDir;
        shader["uSunIlluminance"] = SunIlluminance();
        DrawFullscreen(mDrawCalls);
    }
}

// Shadows
// =======
void gamedev::RenderSystem::DrawDepth(glow::UsedProgram& shader, Frustum const& frustum, tg::pos3 sphereCenter, float sphereRadius)
{
    for (auto const& item : mDrawItems)
    {
        if (!IsVisible(frustum, item))
            continue;
        if (sphereRadius >= 0.f && item.radius >= 0.f && tg::distance(item.center, sphereCenter) > sphereRadius + item.radius)
            continue;

        shader["uModel"] = item.model;
        item.vao->bind().draw();
        ++mDrawCalls;
    }
}

void gamedev::RenderSystem::RenderDepthCubemap()
{
    float const shadowNear = 0.01f;
    float const shadowFar = mShadowFarPlane;
    tg::pos3 const lightPos = mShadowingPointLight.position;

    // the six cube faces
    tg::mat4 const shadowProj = tg::perspective_opengl(tg::horizontal_fov_t(90_deg), 1.f, shadowNear, shadowFar);
    std::array<tg::mat4, 6> const faces = {
        shadowProj * tg::look_at_opengl(lightPos, lightPos + tg::vec3(1.0f, 0.0f, 0.0f), tg::vec3(0.0f, -1.0f, 0.0f)),
        shadowProj * tg::look_at_opengl(lightPos, lightPos + tg::vec3(-1.0f, 0.0f, 0.0f), tg::vec3(0.0f, -1.0f, 0.0f)),
        shadowProj * tg::look_at_opengl(lightPos, lightPos + tg::vec3(0.0f, 1.0f, 0.0f), tg::vec3(0.0f, 0.0f, 1.0f)),
        shadowProj * tg::look_at_opengl(lightPos, lightPos + tg::vec3(0.0f, -1.0f, 0.0f), tg::vec3(0.0f, 0.0f, -1.0f)),
        shadowProj * tg::look_at_opengl(lightPos, lightPos + tg::vec3(0.0f, 0.0f, 1.0f), tg::vec3(0.0f, -1.0f, 0.0f)),
        shadowProj * tg::look_at_opengl(lightPos, lightPos + tg::vec3(0.0f, 0.0f, -1.0f), tg::vec3(0.0f, -1.0f, 0.0f)),
    };

    float const depthVal = 1.f;
    mPointShadowDepthMap->clear(GL_DEPTH_COMPONENT, GL_FLOAT, &depthVal);

    GLOW_SCOPED(enable, GL_DEPTH_TEST);
    GLOW_SCOPED(enable, GL_CULL_FACE);

    auto fb = mFramebufferPointShadow->bind();
    auto shader = mShaderDepth->use();
    shader["uFar"] = shadowFar;
    shader["uLightPos"] = lightPos;

    // a caster farther from the light than its radius can only shade points that the light does not reach
    float const reach = std::max(mShadowingPointLight.radius, 0.f);
    for (int i = 0; i < 6; i++)
    {
        fb.attachDepth(mPointShadowDepthMap, 0, i);
        shader["uShadowMatrix"] = faces[i];
        DrawDepth(shader, FrustumOf(faces[i]), lightPos, reach);
    }
}

void gamedev::RenderSystem::RenderDepthMap()
{
    // The shadow map covers the visible ground: the footprint of the view frustum, clipped to the ground plane and the shadow distance.
    // Its smallest enclosing circle (in xz) keeps its radius when the camera pans or turns about the y axis, and the shadow map is
    // aligned to the sun and moved in whole texels, so shadow edges stay put while the camera moves.
    std::array<tg::pos2, 1 + 4 * kDirShadowRaysPerEdge> footprint;
    footprint[0] = {mCameraPos.x, mCameraPos.z};
    {
        auto const invView = tg::inverse(mView);
        float const tanHalfX = 1.f / mProj[0][0];
        float const tanHalfY = 1.f / mProj[1][1];

        auto next = footprint.begin() + 1;
        for (int edge = 0; edge < 4; ++edge)
            for (int i = 0; i < kDirShadowRaysPerEdge; ++i)
            {
                // walk around the screen border in normalized device coordinates
                float const s = -1.f + 2.f * float(i) / kDirShadowRaysPerEdge;
                tg::vec2 const ndc = edge == 0   ? tg::vec2(s, -1.f)
                                     : edge == 1 ? tg::vec2(1.f, s)
                                     : edge == 2 ? tg::vec2(-s, 1.f)
                                                 : tg::vec2(-1.f, -s);

                // world-space ray direction per unit of view depth
                auto const dir = tg::vec3(invView * tg::vec4(ndc.x * tanHalfX, ndc.y * tanHalfY, -1.f, 0.f));
                float depth = kDirShadowDistance;
                if (dir.y < 0.f)
                    depth = std::min(depth, (kDirShadowGroundY - mCameraPos.y) / dir.y);
                auto const p = mCameraPos + std::max(depth, 0.f) * dir;
                *next++ = {p.x, p.z};
            }
    }
    auto const circle = SmallestEnclosingCircle(footprint);

    // quantize the radius in 5% steps, so that the texel size (and with it the shadow edges) only changes in steps while zooming
    float const radius = std::pow(1.05f, std::ceil(std::log(std::max(circle.radius, 1.f)) / std::log(1.05f)));

    // sun view: a rotation only (the eye is at the origin), so moving the orthographic box by whole texels keeps the texel grid
    auto const L = tg::normalize(mDirLight.direction); // towards the sun
    auto const lightView = tg::look_at_opengl(tg::pos3::zero, -L, std::abs(L.y) < 0.99f ? tg::vec3::unit_y : tg::vec3::unit_z);

    // light-space half extents of the receiver cylinder (the circle extruded from the ground plane to the receiver top),
    // x and y padded by a texel on each side for the snapping below
    float const halfHeight = (kDirShadowReceiverTopY - kDirShadowGroundY) / 2.f;
    auto const halfExtent = [&](int axis)
    {
        tg::vec3 const a = {lightView[0][axis], lightView[1][axis], lightView[2][axis]};
        return radius * std::hypot(a.x, a.z) + halfHeight * std::abs(a.y);
    };
    float const resolution = float(mDirShadowResolution);
    float const halfX = halfExtent(0) * resolution / (resolution - 2.f);
    float const halfY = halfExtent(1) * resolution / (resolution - 2.f);
    float const halfZ = halfExtent(2);
    float const texelX = 2.f * halfX / resolution;
    float const texelY = 2.f * halfY / resolution;

    auto center = lightView * tg::pos3(circle.center.x, kDirShadowGroundY + halfHeight, circle.center.y);
    center.x = std::floor(center.x / texelX) * texelX;
    center.y = std::floor(center.y / texelY) * texelY;

    // depth range: the cylinder, extended towards the sun so that casters up to kDirShadowCasterTopY are not clipped
    float const casterReach = (kDirShadowCasterTopY - kDirShadowGroundY) / std::max(L.y, 0.1f);
    auto const lightProj
        = tg::orthographic(center.x - halfX, center.x + halfX, center.y - halfY, center.y + halfY, -center.z - halfZ - casterReach, -center.z + halfZ);

    mDirShadowViewProj = lightProj * lightView;
    mDirShadowTexelSize = std::max(texelX, texelY);

    {
        GLOW_SCOPED(enable, GL_DEPTH_TEST);
        GLOW_SCOPED(enable, GL_CULL_FACE);

        auto fb = mFramebufferDirShadow->bind();
        glClear(GL_DEPTH_BUFFER_BIT);

        auto shader = mShaderDepthDir->use();
        shader["uProj"] = lightProj;
        shader["uView"] = lightView;

        // back faces only: lit surfaces never shadow themselves (no acne), and the ground does not need to cast
        GLOW_SCOPED(cullFace, GL_FRONT);

        DrawDepth(shader, FrustumOf(mDirShadowViewProj));
    }
}

// Scene
// =====
void gamedev::RenderSystem::SetSceneUniforms(glow::UsedProgram& shader, PassView const& view)
{
    shader["uAtmoConstants"] = mAtmoConstants;
    shader["uSunDir"] = tg::normalize(mDirLight.direction);
    shader["uCamPos"] = view.position;
    shader["uAmbientScale"] = mAmbLight.color;

    shader["uFogEnabled"] = mSettings.fog;
    shader["uHazeDensity"] = mSettings.hazeDensity;
    shader["uHazeFalloff"] = std::max(mSettings.hazeFalloff, 1e-4f);
    shader["uHazeColor"] = mSettings.hazeColor;
    shader["uGroundFogDensity"] = mSettings.groundFogDensity;
    shader["uGroundFogFalloff"] = std::max(mSettings.groundFogFalloff, 1e-4f);
    shader["uFogHeight"] = mSettings.fogHeight;
    shader["uFogAnisotropy"] = std::clamp(mSettings.fogAnisotropy, -0.95f, 0.95f);
    shader["uFogAlbedo"] = mSettings.fogAlbedo;
    shader["uFogMaxDistance"] = mSettings.fogMaxDistance;

    shader["uMirrored"] = view.mirrored;
    shader["uMirrorHeight"] = mWaterLevel;
    shader["uRealCamPos"] = mCameraPos;
}

void gamedev::RenderSystem::SetShadowUniforms(glow::UsedProgram& shader)
{
    shader["uDirShadowMap"] = mDirShadowDepthMap;
    shader["uShadowViewProj"] = mDirShadowViewProj;
    shader["uDirShadowTexel"] = mDirShadowTexelSize;
    shader["uDirShadows"] = mEnableDirShadows && mEnableDirLight;

    shader["uPointShadowMap"] = mPointShadowDepthMap;
    shader["uLightPos"] = mShadowingPointLight.position;
    shader["uFar"] = mShadowFarPlane;
    shader["uPointShadows"] = mEnablePointShadows && mEnablePointLight;
}

void gamedev::RenderSystem::SetupSceneShader(glow::UsedProgram& shader, PassView const& view)
{
    SetSceneUniforms(shader, view);
    SetShadowUniforms(shader);

    shader["uProj"] = view.proj;
    shader["uView"] = view.view;
    shader["uClipPlane"] = view.clipPlane;

    shader["uEnableAmbientL"] = mEnableAmbLight;
    shader["uEnableDirectionalL"] = mEnableDirLight;
    shader["uEnablePointL"] = mEnablePointLight;

    shader["uPointLightCount"] = int(mPointLights.size());
    shader["uLightColor"] = mShadowingPointLight.color;
    shader["uLightIntensity"] = mShadowingPointLight.intensity;
    shader["uLightRadius"] = std::max(mShadowingPointLight.radius, 1e-3f);

    shader["uRenderNormals"] = mRenderNormals;
    shader["uFogOfWar"] = mEnableFogOfWar;
}

void gamedev::RenderSystem::RenderSceneView(PassView const& view)
{
    // sky
    {
        auto shader = mShaderBackground->use();
        SetSceneUniforms(shader, view);
        shader["uInvProj"] = tg::inverse(view.proj);
        shader["uInvView"] = tg::inverse(view.view);
        shader["uSkyView"] = mLutSkyView;
        shader["uTransmittance"] = mLutTransmittance;
        shader["uSunIlluminance"] = SunIlluminance();

        float const discRadius = kSunAngularRadius * std::max(mSettings.sunDiscSize, 0.1f);
        shader["uSunDiscCos"] = std::cos(discRadius);
        shader["uSunDiscRadiance"] = kSunDiscBrightness / (tg::pi_scalar<float> * discRadius * discRadius);

        GLOW_SCOPED(disable, GL_DEPTH_TEST);
        GLOW_SCOPED(disable, GL_CULL_FACE);
        GLOW_SCOPED(disable, GL_CLIP_DISTANCE0); // the sky's vertex shader writes no clip distance
        mMeshQuad->bind().draw();
        ++mDrawCalls;
    }

    // instances
    auto shader = mShaderPoly->use();
    SetupSceneShader(shader, view);

    auto const frustum = FrustumOf(view.proj * view.view);
    glow::SharedTexture2D const* boundTexture = nullptr;
    Material boundMaterial = {-1.f, -1.f};
    for (auto const& item : mDrawItems)
    {
        if (!IsVisible(frustum, item))
            continue;
        if (view.mirrored && item.radius >= 0.f && item.center.y + item.radius < mWaterLevel)
            continue; // entirely below the water

        if (item.texAlbedo != boundTexture && *item.texAlbedo)
        {
            shader["uTexAlbedo"] = *item.texAlbedo;
            boundTexture = item.texAlbedo;
        }
        if (item.material.roughness != boundMaterial.roughness || item.material.translucency != boundMaterial.translucency)
        {
            shader["uRoughness"] = item.material.roughness;
            shader["uTranslucency"] = item.material.translucency;
            boundMaterial = item.material;
        }

        shader["uModel"] = item.model;
        shader["uPickingID"] = item.pickingId;
        shader["uAlbedoBiasPacked"] = item.albedoBias;

        item.vao->bind().draw();
        ++mDrawCalls;
    }
}

void gamedev::RenderSystem::RenderReflection()
{
    // mirror about the plane y = waterLevel
    tg::mat4 mirror = tg::mat4::identity;
    mirror[1][1] = -1.f;
    mirror[3][1] = 2.f * mWaterLevel;

    PassView view;
    view.view = mView * mirror;
    view.proj = mProj;
    view.position = tg::pos3(mCameraPos.x, 2.f * mWaterLevel - mCameraPos.y, mCameraPos.z);
    view.clipPlane = tg::vec4(0.f, 1.f, 0.f, -mWaterLevel + 0.05f); // keep a sliver below the surface against gaps at the shore
    view.mirrored = true;

    GLOW_SCOPED(enable, GL_DEPTH_TEST);
    GLOW_SCOPED(enable, GL_CULL_FACE);
    GLOW_SCOPED(enable, GL_CLIP_DISTANCE0);
    GLOW_SCOPED(frontFace, GL_CW); // the mirror flips the winding

    float const depthVal = 1.f;
    mTargetReflection->clear(GL_RGBA, GL_FLOAT, tg::data_ptr(tg::vec4::zero));
    mTargetReflectionDepth->clear(GL_DEPTH_COMPONENT, GL_FLOAT, &depthVal);

    auto fb = mFramebufferReflection->bind();
    RenderSceneView(view);
}

void gamedev::RenderSystem::RenderParticles()
{
    auto shader = mShaderParticle->use();
    SetSceneUniforms(shader, {mView, mProj, mCameraPos, tg::vec4(0, 0, 0, 1), false});
    shader["uProj"] = mProj;
    shader["uView"] = mView;
    shader["uEmissive"] = mSettings.emissiveStrength;

    // the particle shader writes neither ambient light nor picking IDs: keep those of whatever is behind
    glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glColorMaski(2, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    mVaoParticle->bind().draw(mParticleCount);
    glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glColorMaski(2, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    ++mDrawCalls;
}

void gamedev::RenderSystem::RenderWater()
{
    GLOW_SCOPED(enable, GL_DEPTH_TEST);
    GLOW_SCOPED(enable, GL_CULL_FACE);

    auto fb = mFramebufferScene->bind();
    auto shader = mShaderWater->use();

    PassView const view = {mView, mProj, mCameraPos, tg::vec4(0, 0, 0, 1), false};
    SetSceneUniforms(shader, view);
    SetShadowUniforms(shader);

    shader["uProj"] = mProj;
    shader["uView"] = mView;
    shader["uInvProj"] = tg::inverse(mProj);
    shader["uInvView"] = tg::inverse(mView);
    shader["uRuntime"] = mRuntime;
    shader["uWaveHeight"] = mSettings.waveHeight;

    shader["uTexSceneColor"] = mTargetColor;
    shader["uTexSceneDepth"] = mTargetDepth;
    shader["uTexReflection"] = mTargetReflection;
    shader["uReflections"] = mSettings.waterReflections;
    shader["uSkyView"] = mLutSkyView;
    shader["uSunIlluminance"] = SunIlluminance();

    shader["uWaterAbsorption"] = mSettings.waterAbsorption;
    shader["uWaterScatter"] = mSettings.waterScatter;
    shader["uFoamWidth"] = std::max(mSettings.foamWidth, 0.01f);
    shader["uPickingID"] = mWaterHandle._value;
    shader["uEnableDirectionalL"] = mEnableDirLight;

    mVaoWaterGrid->bind().draw();
    ++mDrawCalls;
}

void gamedev::RenderSystem::ResolveScene(bool withAmbient)
{
    int const w = mTargetSize.width, h = mTargetSize.height;
    auto const blit = [&](glow::SharedFramebuffer const& src, glow::SharedFramebuffer const& dst, GLbitfield mask)
    {
        // glow sets the draw buffers on bind(), and these framebuffers were only bound while empty (at creation):
        // their draw buffer is still GL_NONE, which would silently skip the color copy
        if (mask & GL_COLOR_BUFFER_BIT)
        {
            glNamedFramebufferReadBuffer(src->getObjectName(), GL_COLOR_ATTACHMENT0);
            glNamedFramebufferDrawBuffer(dst->getObjectName(), GL_COLOR_ATTACHMENT0);
        }
        glBlitNamedFramebuffer(src->getObjectName(), dst->getObjectName(), 0, 0, w, h, 0, 0, w, h, mask, GL_NEAREST);
    };

    blit(mFramebufferMsColor, mFramebufferColor, GL_COLOR_BUFFER_BIT);
    if (withAmbient)
        blit(mFramebufferMsAmbient, mFramebufferAmbient, GL_COLOR_BUFFER_BIT);
    blit(mFramebufferMsPicking, mFramebufferReadback, GL_COLOR_BUFFER_BIT);
    blit(mFramebufferMsDepth, mFramebufferDepth, GL_DEPTH_BUFFER_BIT);
}

// Post-processing
// ===============
void gamedev::RenderSystem::RenderHalfResEffects()
{
    bool const ao = mSettings.ambientOcclusion && mEnableAmbLight;
    bool const shafts = mSettings.lightShafts && mSettings.fog;
    if (!ao && !shafts)
        return;

    {
        auto fb = mFramebufferEffects->bind();
        auto shader = mShaderEffects->use();
        PassView const view = {mView, mProj, mCameraPos, tg::vec4(0, 0, 0, 1), false};
        SetSceneUniforms(shader, view);
        SetShadowUniforms(shader);

        shader["uTexDepth"] = mTargetDepth;
        shader["uProj"] = mProj;
        shader["uInvProj"] = tg::inverse(mProj);
        shader["uInvView"] = tg::inverse(mView);

        shader["uAO"] = ao;
        shader["uAORadius"] = std::max(mSettings.aoRadius, 0.01f);
        shader["uAOStrength"] = mSettings.aoStrength;

        shader["uShafts"] = shafts;
        shader["uShaftSteps"] = std::clamp(mSettings.lightShaftSteps, 4, 128);
        shader["uShaftDistance"] = kDirShadowDistance;
        shader["uSunShafts"] = mEnableDirLight && mEnableDirShadows;
        shader["uPointShafts"] = mEnablePointLight;
        shader["uLightColor"] = mShadowingPointLight.color;
        shader["uLightIntensity"] = mShadowingPointLight.intensity;
        shader["uLightRadius"] = std::max(mShadowingPointLight.radius, 1e-3f);
        shader["uPointLightCount"] = int(mPointLights.size());

        DrawFullscreen(mDrawCalls);
    }

    // separable bilateral blur: horizontal into the blur target, vertical back
    auto shader = mShaderBlur->use();
    shader["uTexDepth"] = mTargetDepth;
    shader["uDepthParams"] = tg::vec2(mProj[3][2], mProj[2][2]);
    {
        auto fb = mFramebufferEffectsBlur->bind();
        shader["uTexInput"] = mTargetEffects;
        shader["uDirection"] = tg::vec2(1, 0);
        DrawFullscreen(mDrawCalls);
    }
    {
        auto fb = mFramebufferEffects->bind();
        shader["uTexInput"] = mTargetEffectsBlur;
        shader["uDirection"] = tg::vec2(0, 1);
        DrawFullscreen(mDrawCalls);
    }
}

void gamedev::RenderSystem::RenderComposite()
{
    auto fb = mFramebufferComposite->bind();
    auto shader = mShaderComposite->use();

    shader["uTexColor"] = mTargetColor;
    shader["uTexAmbient"] = mTargetAmbient;
    shader["uTexDepth"] = mTargetDepth;
    shader["uTexDepthSamples"] = mMsDepth;
    shader["uTexEffects"] = mTargetEffects;
    shader["uDepthParams"] = tg::vec2(mProj[3][2], mProj[2][2]);
    shader["uAO"] = mSettings.ambientOcclusion && mEnableAmbLight;
    shader["uShafts"] = mSettings.lightShafts && mSettings.fog;
    shader["uDebugView"] = mSettings.debugView;

    DrawFullscreen(mDrawCalls);
}

void gamedev::RenderSystem::RenderBloom()
{
    // downsample: composite -> level 0 -> ... -> level n-1
    {
        auto shader = mShaderBloomDown->use();
        for (int i = 0; i < kBloomLevels; ++i)
        {
            auto const& source = i == 0 ? mTargetComposite : mBloomLevels[i - 1];
            auto const& target = mBloomLevels[i];
            auto fb = mFramebufferBloom[i]->bind();
            shader["uTexSource"] = source;
            shader["uSourceTexel"] = tg::vec2(1.f / float(source->getWidth()), 1.f / float(source->getHeight()));
            shader["uTargetSize"] = tg::vec2(float(target->getWidth()), float(target->getHeight()));
            shader["uFirstLevel"] = i == 0;
            DrawFullscreen(mDrawCalls);
        }
    }

    // upsample: add each level, blurred, onto the next larger one
    {
        GLOW_SCOPED(enable, GL_BLEND);
        GLOW_SCOPED(blendFunc, GL_ONE, GL_ONE);
        auto shader = mShaderBloomUp->use();
        for (int i = kBloomLevels - 1; i > 0; --i)
        {
            auto const& source = mBloomLevels[i];
            auto const& target = mBloomLevels[i - 1];
            auto fb = mFramebufferBloom[i - 1]->bind();
            shader["uTexSource"] = source;
            shader["uSourceTexel"] = tg::vec2(1.f / float(source->getWidth()), 1.f / float(source->getHeight()));
            shader["uTargetSize"] = tg::vec2(float(target->getWidth()), float(target->getHeight()));
            DrawFullscreen(mDrawCalls);
        }
    }
}

void gamedev::RenderSystem::RenderPostProcessing()
{
    auto shader = mShaderOutput->use();

    shader["uTexColor"] = mTargetComposite;
    shader["uTexBloom"] = mBloomLevels[0];
    shader["uTexDepth"] = mTargetDepth;
    shader["uEnableBloom"] = mEnableBloom && mSettings.bloom;
    shader["uBloomStrength"] = mSettings.bloomStrength;
    shader["uBloomLevels"] = float(kBloomLevels);
    shader["uExposure"] = mSettings.exposure;
    shader["uEnableTonemap"] = mEnableTonemap;
    shader["uTonemapper"] = int(mSettings.tonemapper);
    shader["uSaturation"] = mSettings.saturation;
    shader["uContrast"] = mSettings.contrast;
    shader["uEnableGamma"] = mEnableSRGBCurve;
    shader["uShowPostProcess"] = mEnablePostProcess;
    shader["uEnableSepia"] = mEnableSepia;
    shader["uEnableVignette"] = mEnableVignette;
    shader["uEnableDesaturate"] = mEnableDesaturate;
    shader["uDesaturationStrength"] = mDesaturationIntensity;
    shader["uSepiaStrength"] = mSepiaIntensity;
    shader["uVignetteColor"] = mVignetteColor;
    shader["uVignetteRadius"] = mVignetteRadius;
    shader["uVignetteSoftness"] = mVignetteSoftness;
    shader["uVignetteStrength"] = mVignetteIntensity;

    DrawFullscreen(mDrawCalls);
}

void gamedev::RenderSystem::RenderOutlineResolve()
{
    auto shader = mShaderOutlineResolve->use();
    shader["uTexOutline"] = mTargetOutlineIntermediate;
    DrawFullscreen(mDrawCalls);
}

void gamedev::RenderSystem::RenderOutline(InstanceHandle handle, const tg::vec4& color)
{
    if (!mECS->IsLiveHandle(handle))
        return;

    auto fb = mFramebufferOutline->bind();

    // the resolved depth is not exactly the rasterized depth of the instance (multisampling): pull it slightly forward
    GLOW_SCOPED(enable, GL_DEPTH_TEST);
    GLOW_SCOPED(enable, GL_CULL_FACE);
    GLOW_SCOPED(enable, GL_POLYGON_OFFSET_FILL);
    GLOW_SCOPED(polygonOffset, -2.f, -8.f);
    GLOW_SCOPED(depthFunc, GL_LEQUAL);
    GLOW_SCOPED(depthMask, GL_FALSE);

    auto shader = mShaderOutlineForward->use();
    shader["uProj"] = mProj;
    shader["uView"] = mView;

    auto const& instance = mECS->GetInstance(handle);
    shader["uModel"] = tg::mat4x3(instance.xform.transform_mat());
    shader["uColor"] = color;

    instance.vao->bind().draw();
    ++mDrawCalls;
}

// Targets
// =======
void gamedev::RenderSystem::ResizeRenderTargets(int w, int h)
{
    w = std::max(w, 1);
    h = std::max(h, 1);
    mTargetSize = {w, h};
    int const hw = std::max(w / 2, 1), hh = std::max(h / 2, 1);

    mMsaaSamples = std::clamp(mSettings.msaaSamples, 1, 8);
    for (auto const& t : {mMsColor, mMsAmbient, mMsPicking, mMsDepth})
        t->bind().resize(w, h, mMsaaSamples, GL_TRUE);

    for (auto const& t : {mTargetColor, mTargetAmbient, mTargetPicking, mTargetDepth, mTargetOutlineIntermediate})
        t->bind().resize(w, h);
    mTargetComposite->bind().resize(w, h);

    mTargetEffects->bind().resize(hw, hh);
    mTargetEffectsBlur->bind().resize(hw, hh);
    mTargetReflection->bind().resize(hw, hh);
    mTargetReflectionDepth->bind().resize(hw, hh);

    for (int i = 0; i < kBloomLevels; ++i)
        mBloomLevels[i]->bind().resize(std::max(w >> (i + 1), 1), std::max(h >> (i + 1), 1));
}

gamedev::InstanceHandle gamedev::RenderSystem::ReadPickingBuffer(int x, int y)
{
    // note: this is naive, efficient readback in OpenGL should be done with a PBO and n-buffering
    uint32_t readValue = uint32_t(-1);
    {
        auto fb = mFramebufferReadback->bind();
        glReadPixels(x, y, 1, 1, GL_RED_INTEGER, GL_UNSIGNED_INT, &readValue);
    }
    return {readValue};
}

tg::pos3 gamedev::RenderSystem::MouseToWorld(int x, int y)
{
    auto const resolution = mResolution;

    tg::vec4 p;
    p.x = x / float(resolution.width) * 2 - 1;
    p.y = y / float(resolution.height) * 2 - 1;
    p.w = 1.0;
    {
        auto fb = mFramebufferDepth->bind();
        glReadPixels(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &p.z);
    }
    p.z = 2 * p.z - 1;

    p = tg::inverse(mProj) * p;
    p /= p.w;
    p = tg::inverse(mView) * p;

    return tg::pos3(p);
}

void gamedev::RenderSystem::CreateGFXResources()
{
    // multisampled scene (sized in ResizeRenderTargets)
    mMsColor = glow::Texture2DMultisample::create(1, 1, GL_RGBA16F);
    mMsAmbient = glow::Texture2DMultisample::create(1, 1, GL_R11F_G11F_B10F);
    mMsPicking = glow::Texture2DMultisample::create(1, 1, GL_R32UI);
    mMsDepth = glow::Texture2DMultisample::create(1, 1, GL_DEPTH_COMPONENT32F);

    // resolved scene
    mTargetColor = glow::TextureRectangle::create(1, 1, GL_RGBA16F);
    mTargetAmbient = glow::TextureRectangle::create(1, 1, GL_R11F_G11F_B10F);
    mTargetPicking = glow::TextureRectangle::create(1, 1, GL_R32UI);
    mTargetDepth = glow::TextureRectangle::create(1, 1, GL_DEPTH_COMPONENT32F);
    mTargetOutlineIntermediate = glow::TextureRectangle::create(1, 1, GL_RGBA8);
    mTargetComposite = CreateTexture2D(1, 1, GL_RGBA16F);

    // half resolution
    mTargetEffects = glow::TextureRectangle::create(1, 1, GL_RGBA16F);
    mTargetEffectsBlur = glow::TextureRectangle::create(1, 1, GL_RGBA16F);
    for (auto const& t : {mTargetEffects, mTargetEffectsBlur})
    {
        auto tex = t->bind();
        tex.setFilter(GL_NEAREST, GL_NEAREST);
        tex.setWrap(GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE);
    }
    mTargetReflection = CreateTexture2D(1, 1, GL_RGBA16F);
    mTargetReflectionDepth = CreateTexture2D(1, 1, GL_DEPTH_COMPONENT32F);

    for (int i = 0; i < kBloomLevels; ++i)
        mBloomLevels[i] = CreateTexture2D(1, 1, GL_R11F_G11F_B10F);

    ResizeRenderTargets(std::max(mResolution.width, 1), std::max(mResolution.height, 1));

    // framebuffers
    mFramebufferScene = glow::Framebuffer::create({{"fColor", mMsColor}, {"fAmbient", mMsAmbient}, {"fPickID", mMsPicking}}, mMsDepth);
    mFramebufferMsColor = glow::Framebuffer::create("fColor", mMsColor);
    mFramebufferMsAmbient = glow::Framebuffer::create("fColor", mMsAmbient);
    mFramebufferMsPicking = glow::Framebuffer::create("fColor", mMsPicking);
    mFramebufferMsDepth = glow::Framebuffer::createDepthOnly(mMsDepth);

    mFramebufferColor = glow::Framebuffer::create("fColor", mTargetColor);
    mFramebufferAmbient = glow::Framebuffer::create("fColor", mTargetAmbient);
    mFramebufferReadback = glow::Framebuffer::create("fPickID", mTargetPicking);
    mFramebufferDepth = glow::Framebuffer::createDepthOnly(mTargetDepth);
    mFramebufferOutline = glow::Framebuffer::create("fColor", mTargetOutlineIntermediate, mTargetDepth);
    mFramebufferComposite = glow::Framebuffer::create("fColor", mTargetComposite);

    mFramebufferEffects = glow::Framebuffer::create("fColor", mTargetEffects);
    mFramebufferEffectsBlur = glow::Framebuffer::create("fColor", mTargetEffectsBlur);
    mFramebufferReflection = glow::Framebuffer::create({{"fColor", mTargetReflection}}, mTargetReflectionDepth);

    for (int i = 0; i < kBloomLevels; ++i)
        mFramebufferBloom[i] = glow::Framebuffer::create("fColor", mBloomLevels[i]);

    // shadows
    mFramebufferPointShadow = glow::Framebuffer::create();
    {
        mPointShadowDepthMap = glow::TextureCubeMap::create(mPointShadowResolution, mPointShadowResolution, GL_DEPTH_COMPONENT32F);
        {
            auto boundSm = mPointShadowDepthMap->bind();
            for (int i = 0; i < 6; i++)
                boundSm.setData(GL_DEPTH_COMPONENT, GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, mPointShadowResolution, mPointShadowResolution,
                                GL_DEPTH_COMPONENT, GL_FLOAT, NULL, 0);
            boundSm.setWrap(GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE);
            boundSm.setFilter(GL_NEAREST, GL_NEAREST);
        }
        auto boundFb = mFramebufferPointShadow->bind();
        boundFb.attachDepth(mPointShadowDepthMap);
        boundFb.checkComplete();
    }
    UpdateShadowMapTexture(); // the shaders always sample it, also with sun shadows off

    // atmosphere
    mLutTransmittance = CreateTexture2D(kTransmittanceWidth, kTransmittanceHeight, GL_RGBA16F);
    mLutMultiScatter = CreateTexture2D(kMultiScatterSize, kMultiScatterSize, GL_RGBA16F);
    mLutSkyView = CreateTexture2D(kSkyViewWidth, kSkyViewHeight, GL_RGBA16F);
    mAtmoConstants = glow::Texture2D::create(kAtmoConstantsWidth, 1, GL_RGBA32F);
    {
        auto tex = mAtmoConstants->bind();
        tex.setFilter(GL_NEAREST, GL_NEAREST);
        tex.setWrap(GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE);
    }
    mFramebufferSkyView = glow::Framebuffer::create("fColor", mLutSkyView);
    mFramebufferAtmoConstants = glow::Framebuffer::create("fColor", mAtmoConstants);
}

void gamedev::RenderSystem::LoadGFXResources()
{
    auto const fullscreen = [](char const* fsh) { return glow::Program::createFromFiles({"../data/shaders/fullscreen_tri.vsh", fsh}); };

    mShaderOutput = fullscreen("../data/shaders/output.fsh");
    mShaderOutlineForward = glow::Program::createFromFile("../data/shaders/outline_forward");
    mShaderOutlineResolve = fullscreen("../data/shaders/outline_resolve.fsh");

    mShaderPoly = glow::Program::createFromFile("../data/shaders/poly");
    mShaderBackground = glow::Program::createFromFile("../data/shaders/background");
    mShaderParticle = glow::Program::createFromFile("../data/shaders/particles");
    mShaderWater = glow::Program::createFromFile("../data/shaders/water");
    mShaderDepth = glow::Program::createFromFiles({"../data/shaders/depth.vsh", "../data/shaders/depth.fsh"});
    mShaderDepthDir = glow::Program::createFromFile("../data/shaders/depth_dir");

    mShaderAtmoTransmittance = fullscreen("../data/shaders/atmo_transmittance.fsh");
    mShaderAtmoMultiScatter = fullscreen("../data/shaders/atmo_multiscatter.fsh");
    mShaderAtmoSkyView = fullscreen("../data/shaders/atmo_skyview.fsh");
    mShaderAtmoConstants = fullscreen("../data/shaders/atmo_constants.fsh");

    mShaderEffects = fullscreen("../data/shaders/effects.fsh");
    mShaderBlur = fullscreen("../data/shaders/blur.fsh");
    mShaderComposite = fullscreen("../data/shaders/composite.fsh");
    mShaderBloomDown = fullscreen("../data/shaders/bloom_down.fsh");
    mShaderBloomUp = fullscreen("../data/shaders/bloom_up.fsh");

    // point lights (the shaders read them from the uniform block "PointLightUBO")
    mPointLightUBO = glow::UniformBuffer::create();
    mShaderPoly->setUniformBuffer("PointLightUBO", mPointLightUBO);
    mShaderEffects->setUniformBuffer("PointLightUBO", mPointLightUBO);

    glow::geometry::FullscreenTriangle::init();
}
