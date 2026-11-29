#pragma once

#include <typed-geometry/types/vec.hh>

namespace gamedev
{
/// Tone mapping curve of the `output` shader (HDR scene to display).
enum class Tonemapper
{
    AgX = 0,       ///< AgX (Troy Sobotka's filmic curve, Blender 4 default): desaturates very bright colors towards white.
    AgXPunchy = 1, ///< AgX with more contrast and saturation.
    Aces = 2,      ///< ACES filmic fit (Narkowicz): saturated and contrasty, bright colors shift towards yellow.
};

/**
 * Artistic parameters of the renderer: atmosphere, fog, light shafts, ambient occlusion, water, bloom and color grading.
 *
 * `Game` owns one instance, edits it in the debug UI and passes it to `RenderSystem::UpdateSettings` every frame.
 * The defaults are the game's look.
 *
 * World units: the ground mesh is about 240 x 240 units; a person is about 0.5 units tall.
 */
struct RenderSettings
{
    // Anti-aliasing

    int msaaSamples = 4; ///< Requested samples per pixel of the scene targets: 1, 2, 4 or 8. Drivers may use more (NVIDIA: 2 for 1).

    // Exposure and grading

    float exposure = 0.5f;                         ///< Exposure in stops (EV), applied before tone mapping.
    Tonemapper tonemapper = Tonemapper::AgXPunchy; ///< Tone mapping curve.
    float saturation = 1.15f;                      ///< Saturation after tone mapping (1: unchanged).
    float contrast = 1.05f;                        ///< Contrast around mid grey after tone mapping (1: unchanged).

    // Sky

    float sunDiscSize = 3.f; ///< Angular size of the visible sun disc relative to the real sun (0.53°).

    // Fog: two exponential height layers (haze and ground fog), lit by the sun (with shadows: light shafts), the sky and the point lights

    bool fog = true;                          ///< Inline height fog in all forward shaders.
    float fogHeight = -1.6f;                  ///< Reference height of both layers (the water level).
    float hazeDensity = 0.003f;               ///< Haze extinction per unit at `fogHeight` (blue; the others scaled by `hazeColor`).
    float hazeFalloff = 0.02f;                ///< Exponential decay of the haze per unit of height (1 / scale height).
    tg::vec3 hazeColor = {0.45f, 0.65f, 1.f}; ///< Relative haze extinction per channel (air scatters blue most).
    float groundFogDensity = 0.015f;          ///< Ground fog extinction per unit at `fogHeight`.
    float groundFogFalloff = 0.45f;           ///< Exponential decay of the ground fog per unit of height.
    float fogAnisotropy = 0.6f;               ///< Henyey-Greenstein g of the sun scattering: how much brighter the fog is towards the sun.
    tg::vec3 fogAlbedo = {0.95f, 0.97f, 1.f}; ///< Fraction of the extinction that scatters, per channel.
    float fogMaxDistance = 600.f;             ///< Distance the sky is fogged at (the horizon haze).

    bool lightShafts = true;  ///< Ray-marched sun shadows and point light scattering in the fog.
    int lightShaftSteps = 32; ///< Ray-marching steps per pixel (at half resolution).

    // Ambient occlusion (ground-truth-based, at half resolution); only darkens the ambient (sky) light

    bool ambientOcclusion = true; ///< Screen-space ambient occlusion on.
    float aoRadius = 1.2f;        ///< World-space radius.
    float aoStrength = 1.f;       ///< Exponent on the visibility (> 1: darker).

    // Water

    bool waterReflections = true;                     ///< Planar reflections (half resolution); off: sky only.
    tg::vec3 waterAbsorption = {0.45f, 0.11f, 0.07f}; ///< Absorption per unit of view distance through the water.
    tg::vec3 waterScatter = {0.02f, 0.10f, 0.11f};    ///< Color of light scattered inside deep water (times the sky irradiance).
    float waveHeight = 0.12f;                         ///< Amplitude of the faceted waves.
    float foamWidth = 0.35f;                          ///< Water depth below which the shore foam appears.

    // Bloom

    bool bloom = true;           ///< Bloom on.
    float bloomStrength = 0.05f; ///< Fraction of the blurred image mixed in (energy conserving).

    // Light sources

    float emissiveStrength = 6.f; ///< Brightness of the fire and ember particles.

    // Debugging

    int debugView = 0; ///< 0: the image, 1: ambient occlusion, 2: light shafts (gray: none, dark: shadowed, bright: lit), 3: sky light.
};
}
