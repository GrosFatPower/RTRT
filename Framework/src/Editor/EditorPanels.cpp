#include <RTRT/Framework/Editor/EditorPanels.h>

#include "NativeFileDialog.h"
#include "PathUtils.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace RTRT::Framework
{

namespace
{

const char * AlphaModeLabel( AlphaMode iMode )
{
  switch ( iMode )
  {
    case AlphaMode::Opaque: return "Opaque";
    case AlphaMode::Blend:  return "Blend";
    case AlphaMode::Mask:   return "Mask";
    default:                return "Opaque";
  }
}

bool IsTransparentMat( const Assets::Material & iMat )
{
  return ( iMat._AlphaMode == AlphaMode::Blend )
      || ( iMat._Opacity < 0.995f )
      || ( iMat._SpecTrans > 0.01f );
}

std::string TextureLabel( const Assets::Registry & iAssets, Core::TextureHandle iHandle )
{
  if ( !iHandle.IsValid() )
    return "<None>";
  if ( const Assets::Texture * tex = iAssets.GetTexture(iHandle) )
  {
    std::string name = tex->_Name.empty() ? "Texture" : tex->_Name;
    return name + " (" + std::to_string(tex->_Width) + "x" + std::to_string(tex->_Height) + ")";
  }
  return "<Invalid>";
}

} // namespace

// ----------------------------------------------------------------------------
// DiscoverEnvMaps
// ----------------------------------------------------------------------------

void EditorPanels::DiscoverEnvMaps( BackgroundPanelState & ioState )
{
  ioState._EnvMapFiles.clear();
  ioState._EnvMapNames.clear();

  const std::filesystem::path hdrDir = PathUtils::GetAssetPath("HDR");
  if ( !std::filesystem::exists(hdrDir) )
    return;

  std::vector<std::filesystem::path> found;
  for ( const auto & entry : std::filesystem::directory_iterator(hdrDir) )
  {
    if ( !entry.is_regular_file() )
      continue;
    std::string ext = entry.path().extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), []( unsigned char c ) { return static_cast<char>(std::tolower(c)); });
    if ( ( ext == ".hdr" ) || ( ext == ".exr" ) )
      found.push_back(entry.path());
  }

  std::sort(found.begin(), found.end());
  for ( const auto & p : found )
  {
    ioState._EnvMapFiles.push_back(p.string());
    ioState._EnvMapNames.push_back(p.filename().string());
  }
}

// ----------------------------------------------------------------------------
// DrawMaterialsPanel
// ----------------------------------------------------------------------------

EditorPanelFlags EditorPanels::DrawMaterialsPanel(
  bool &               ioOpen,
  World::EntityWorld & ioWorld,
  Assets::Registry &   ioAssets,
  Core::EntityHandle   iSelectedEntity )
{
  EditorPanelFlags flags;
  if ( !ioOpen )
    return flags;

  // Auto-follow selected entity's material when selection changes
  if ( iSelectedEntity != _LastSyncedEntity )
  {
    _LastSyncedEntity = iSelectedEntity;
    if ( iSelectedEntity.IsValid() )
    {
      if ( const World::RenderableComponent * r = ioWorld.GetRenderable(iSelectedEntity) )
      {
        if ( r->_Material.IsValid() )
          _SelectedMaterial = r->_Material;
      }
    }
  }

  ImGui::SetNextWindowPos(ImVec2(400.0f, 32.0f), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(360.0f, 540.0f), ImGuiCond_FirstUseEver);

  if ( !ImGui::Begin("Materials", &ioOpen) )
  {
    ImGui::End();
    return flags;
  }

  const auto & handles = ioAssets.MaterialHandles();
  if ( handles.empty() )
  {
    ImGui::TextDisabled("No materials in current scene.");
    ImGui::End();
    return flags;
  }

  if ( !_SelectedMaterial.IsValid() || !ioAssets.GetMaterial(_SelectedMaterial) )
    _SelectedMaterial = handles.front();

  auto materialDisplayName = [&]( Core::MaterialHandle iH, size_t iIdx ) -> std::string {
    const Assets::Material * m = ioAssets.GetMaterial(iH);
    if ( m && !m->_Name.empty() )
      return m->_Name;
    return "Material #" + std::to_string(iIdx);
  };

  size_t selectedIdx = 0u;
  for ( size_t i = 0u; i < handles.size(); ++i )
  {
    if ( handles[i] == _SelectedMaterial )
    {
      selectedIdx = i;
      break;
    }
  }

  const std::string preview = materialDisplayName(_SelectedMaterial, selectedIdx);
  if ( ImGui::BeginCombo("Material", preview.c_str()) )
  {
    for ( size_t i = 0u; i < handles.size(); ++i )
    {
      const bool sel = ( handles[i] == _SelectedMaterial );
      const std::string label = materialDisplayName(handles[i], i) + "##mat_" + std::to_string(i);
      if ( ImGui::Selectable(label.c_str(), sel) )
        _SelectedMaterial = handles[i];
      if ( sel )
        ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  ImGui::TextDisabled("%u materials loaded", static_cast<unsigned int>(handles.size()));
  ImGui::Separator();

  Assets::Material * mat = ioAssets.GetMaterial(_SelectedMaterial);
  if ( !mat )
  {
    ImGui::End();
    return flags;
  }

  const bool wasTransparent = IsTransparentMat(*mat);
  bool modified = false;

  if ( ImGui::CollapsingHeader("Base PBR", ImGuiTreeNodeFlags_DefaultOpen) )
  {
    modified |= ImGui::ColorEdit3("Albedo", &mat->_Albedo.x);
    modified |= ImGui::SliderFloat("Metallic", &mat->_Metallic, 0.0f, 1.0f, "%.3f");
    modified |= ImGui::SliderFloat("Roughness", &mat->_Roughness, 0.0f, 1.0f, "%.3f");
    modified |= ImGui::SliderFloat("Reflectance", &mat->_Reflectance, 0.0f, 1.0f, "%.3f");
    modified |= ImGui::Checkbox("ORM Ambient Occlusion (R)", &mat->_UseOrmOcclusion);
    if ( mat->_UseOrmOcclusion )
      modified |= ImGui::SliderFloat("AO Strength", &mat->_OcclusionStrength, 0.0f, 1.0f, "%.3f");
    modified |= ImGui::ColorEdit3("Emission", &mat->_Emission.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
  }

  if ( ImGui::CollapsingHeader("Transparency & Transmission", ImGuiTreeNodeFlags_DefaultOpen) )
  {
    int alphaMode = static_cast<int>(mat->_AlphaMode);
    const char * alphaModes[] = { "Opaque", "Blend", "Mask" };
    if ( ImGui::Combo("Alpha Mode", &alphaMode, alphaModes, 3) )
    {
      mat->_AlphaMode = static_cast<AlphaMode>(alphaMode);
      modified = true;
    }
    modified |= ImGui::SliderFloat("Opacity", &mat->_Opacity, 0.0f, 1.0f, "%.3f");
    if ( mat->_AlphaMode == AlphaMode::Mask )
      modified |= ImGui::SliderFloat("Alpha Cutoff", &mat->_AlphaCutoff, 0.0f, 1.0f, "%.3f");
    modified |= ImGui::SliderFloat("Spec Transmission", &mat->_SpecTrans, 0.0f, 1.0f, "%.3f");
    modified |= ImGui::SliderFloat("IOR", &mat->_IOR, 1.0f, 2.5f, "%.3f");
  }

  if ( ImGui::CollapsingHeader("Disney / Advanced") )
  {
    modified |= ImGui::SliderFloat("Subsurface", &mat->_Subsurface, 0.0f, 1.0f, "%.3f");
    modified |= ImGui::SliderFloat("Specular Tint", &mat->_SpecTint, 0.0f, 1.0f, "%.3f");
    modified |= ImGui::SliderFloat("Anisotropic", &mat->_Anisotropic, 0.0f, 1.0f, "%.3f");
    modified |= ImGui::SliderFloat("Sheen", &mat->_Sheen, 0.0f, 1.0f, "%.3f");
    modified |= ImGui::SliderFloat("Sheen Tint", &mat->_SheenTint, 0.0f, 1.0f, "%.3f");
    modified |= ImGui::SliderFloat("Clearcoat", &mat->_Clearcoat, 0.0f, 1.0f, "%.3f");
    modified |= ImGui::SliderFloat("Clearcoat Gloss", &mat->_ClearcoatGloss, 0.0f, 1.0f, "%.3f");

    int medType = static_cast<int>(mat->_MediumType);
    const char * medTypes[] = { "None", "Absorb", "Scatter", "Emissive" };
    if ( ImGui::Combo("Medium Type", &medType, medTypes, 4) )
    {
      mat->_MediumType = static_cast<MediumType>(medType);
      modified = true;
    }
    if ( mat->_MediumType != MediumType::None )
    {
      modified |= ImGui::ColorEdit3("Medium Color", &mat->_MediumColor.x);
      modified |= ImGui::SliderFloat("Medium Density", &mat->_MediumDensity, 0.0f, 10.0f, "%.3f");
      modified |= ImGui::SliderFloat("Medium Anisotropy", &mat->_MediumAnisotropy, -0.95f, 0.95f, "%.3f");
    }
  }

  if ( ImGui::CollapsingHeader("Bound Textures") )
  {
    ImGui::Text("BaseColor: %s", TextureLabel(ioAssets, mat->_BaseColorTex).c_str());
    ImGui::Text("MetalRough: %s", TextureLabel(ioAssets, mat->_MetallicRoughnessTex).c_str());
    ImGui::Text("Normal: %s", TextureLabel(ioAssets, mat->_NormalMapTex).c_str());
    ImGui::Text("Emission: %s", TextureLabel(ioAssets, mat->_EmissionMapTex).c_str());
    ImGui::TextDisabled("Pass: %s", AlphaModeLabel(mat->_AlphaMode));
  }

  if ( modified )
  {
    ioAssets.MarkMaterialDirty(_SelectedMaterial);
    flags._AssetsModified = true;

    const bool isTransparent = IsTransparentMat(*mat);
    if ( isTransparent != wasTransparent )
    {
      flags._TransparencyChanged = true;
      // Mark all entities using this material dirty so GpuScene updates their transparency flags & RT mask
      const auto & rendHandles = ioWorld.Renderables().Handles();
      for ( Core::EntityHandle e : rendHandles )
      {
        const World::RenderableComponent * rc = ioWorld.GetRenderable(e);
        if ( rc && ( rc->_Material == _SelectedMaterial ) )
          ioWorld.MarkRenderableDirty(e);
      }
      flags._WorldModified = true;
    }
  }

  ImGui::End();
  return flags;
}

// ----------------------------------------------------------------------------
// DrawSkyAtmosphereControls
// Reusable Unreal-style Sky Atmosphere & Time-of-Day ImGui controls.
// ----------------------------------------------------------------------------

bool EditorPanels::DrawSkyAtmosphereControls( SkyAtmosphereSettings & ioSky )
{
  bool changed = false;

  const char * modeItems[] = { "HDR EnvMap", "Sky Atmosphere" };
  int modeIdx = ( ioSky._Mode == SkyMode::Atmosphere ) ? 1 : 0;
  if ( ImGui::Combo("Sky Mode", &modeIdx, modeItems, 2) )
  {
    ioSky._Mode = ( modeIdx == 1 ) ? SkyMode::Atmosphere : SkyMode::EnvMap;
    changed = true;
  }

  if ( !ioSky.IsAtmosphereActive() )
    return changed;

  ImGui::Separator();
  ImGui::TextDisabled("Presets");
  if ( ImGui::Button("Clear Earth") )  { ApplySkyAtmospherePreset(ioSky, SkyAtmospherePreset::ClearEarth);  changed = true; }
  ImGui::SameLine();
  if ( ImGui::Button("Golden Hour") )  { ApplySkyAtmospherePreset(ioSky, SkyAtmospherePreset::GoldenHour);  changed = true; }
  ImGui::SameLine();
  if ( ImGui::Button("Hazy/Dusty") )   { ApplySkyAtmospherePreset(ioSky, SkyAtmospherePreset::HazyDusty);   changed = true; }
  ImGui::SameLine();
  if ( ImGui::Button("Mars") )         { ApplySkyAtmospherePreset(ioSky, SkyAtmospherePreset::Mars);        changed = true; }
  if ( ImGui::Button("Moonlit Night") ) { ApplySkyAtmospherePreset(ioSky, SkyAtmospherePreset::MoonlitNight); changed = true; }
  ImGui::SameLine();
  if ( ImGui::Button("Misty Dawn") )    { ApplySkyAtmospherePreset(ioSky, SkyAtmospherePreset::MistyDawn);    changed = true; }

  ImGui::Separator();
  if ( ImGui::Checkbox("Drive Sun Directional Light", &ioSky._DriveSunLight) )
    changed = true;

  if ( ImGui::Checkbox("Use Direct Sun Angles", &ioSky._UseDirectSunAngles) )
    changed = true;

  if ( !ioSky._UseDirectSunAngles )
  {
    const int hours = static_cast<int>(ioSky._TimeOfDayHours) % 24;
    const int mins  = static_cast<int>((ioSky._TimeOfDayHours - std::floor(ioSky._TimeOfDayHours)) * 60.0f);
    char todLabel[32];
    std::snprintf(todLabel, sizeof(todLabel), "%02d:%02d (%.2fh)", hours, mins, ioSky._TimeOfDayHours);
    if ( ImGui::SliderFloat("Time of Day", &ioSky._TimeOfDayHours, 0.0f, 24.0f, todLabel) )
      changed = true;
    if ( ImGui::SliderFloat("Compass Azimuth", &ioSky._SunAzimuthDeg, 0.0f, 360.0f, "%.1f deg") )
      changed = true;
    if ( ImGui::SliderFloat("Latitude / Tilt", &ioSky._LatitudeDeg, -85.0f, 85.0f, "%.1f deg") )
      changed = true;
    if ( ImGui::SliderFloat("Day Cycle Speed", &ioSky._DayCycleSpeed, 0.0f, 4.0f, "%.2f h/s") )
      changed = true;
  }
  else
  {
    if ( ImGui::SliderFloat("Sun Elevation", &ioSky._DirectSunElevationDeg, -15.0f, 90.0f, "%.1f deg") )
      changed = true;
    if ( ImGui::SliderFloat("Sun Azimuth", &ioSky._DirectSunAzimuthDeg, 0.0f, 360.0f, "%.1f deg") )
      changed = true;
  }

  if ( ImGui::SliderFloat("Sun Illuminance", &ioSky._SunIlluminance, 0.0f, 60.0f, "%.1f") )
    changed = true;
  if ( ImGui::ColorEdit3("Sun Tint", &ioSky._SunTint.x) )
    changed = true;
  if ( ImGui::SliderFloat("Sun Angular Radius", &ioSky._SunAngularRadiusDeg, 0.1f, 5.0f, "%.2f deg") )
    changed = true;
  if ( ImGui::SliderFloat("Sky Luminance", &ioSky._SkyLuminanceFactor, 0.0f, 4.0f, "%.2f") )
    changed = true;
  if ( ImGui::SliderFloat("Aerial Perspective", &ioSky._AerialPerspectiveScale, 0.0f, 4.0f, "%.2f") )
    changed = true;

  if ( ImGui::TreeNode("Night Sky & Moon") )
  {
    if ( ImGui::Checkbox("Enable Night Sky", &ioSky._NightEnabled) )
      changed = true;
    if ( ImGui::Checkbox("Moon Directional Light", &ioSky._MoonLightEnabled) )
      changed = true;
    if ( ImGui::SliderFloat("Star Intensity", &ioSky._StarIntensity, 0.0f, 4.0f, "%.2f") )
      changed = true;
    if ( ImGui::SliderFloat("Star Twinkle Speed", &ioSky._StarTwinkleSpeed, 0.0f, 6.0f, "%.2f") )
      changed = true;
    if ( ImGui::SliderFloat("Milky Way Intensity", &ioSky._MilkyWayIntensity, 0.0f, 2.0f, "%.2f") )
      changed = true;
    if ( ImGui::SliderFloat("Moon Phase", &ioSky._MoonPhase, 0.0f, 1.0f, "%.2f") )
      changed = true;
    if ( ImGui::SliderFloat("Moon Angular Radius", &ioSky._MoonAngularRadiusDeg, 0.1f, 5.0f, "%.2f deg") )
      changed = true;
    if ( ImGui::SliderFloat("Moon Light Intensity", &ioSky._MoonLightIntensity, 0.0f, 5.0f, "%.2f") )
      changed = true;
    if ( ImGui::ColorEdit3("Moon Tint", &ioSky._MoonTint.x) )
      changed = true;
    ImGui::TreePop();
  }

  if ( ImGui::TreeNode("Procedural Clouds") )
  {
    if ( ImGui::Checkbox("Enable Clouds", &ioSky._CloudsEnabled) )
      changed = true;
    if ( ImGui::SliderFloat("Cloud Coverage", &ioSky._CloudCoverage, 0.0f, 1.0f, "%.2f") )
      changed = true;
    if ( ImGui::SliderFloat("Cloud Density", &ioSky._CloudDensity, 0.0f, 3.0f, "%.2f") )
      changed = true;
    if ( ImGui::SliderFloat("Cloud Altitude (km)", &ioSky._CloudAltitudeKm, 0.4f, 10.0f, "%.2f") )
      changed = true;
    if ( ImGui::SliderFloat("Cloud Scale", &ioSky._CloudScale, 0.02f, 0.6f, "%.3f") )
      changed = true;
    if ( ImGui::SliderFloat("Cloud Wind Speed", &ioSky._CloudWindSpeed, 0.0f, 0.5f, "%.3f") )
      changed = true;
    if ( ImGui::SliderFloat("Cloud Wind Direction", &ioSky._CloudWindDirectionDeg, 0.0f, 360.0f, "%.1f deg") )
      changed = true;
    if ( ImGui::SliderFloat("Cirrus Coverage", &ioSky._CirrusCoverage, 0.0f, 1.0f, "%.2f") )
      changed = true;
    if ( ImGui::SliderFloat("Cloud Shadow Strength", &ioSky._CloudShadowStrength, 0.0f, 1.0f, "%.2f") )
      changed = true;
    ImGui::TreePop();
  }

  if ( ImGui::TreeNode("Exponential Height Fog") )
  {
    if ( ImGui::Checkbox("Enable Height Fog", &ioSky._FogEnabled) )
      changed = true;
    if ( ImGui::SliderFloat("Fog Density", &ioSky._FogDensity, 0.0f, 0.15f, "%.4f") )
      changed = true;
    if ( ImGui::SliderFloat("Height Falloff", &ioSky._FogHeightFalloff, 0.001f, 1.0f, "%.3f") )
      changed = true;
    if ( ImGui::DragFloat("Base Height", &ioSky._FogBaseHeight, 0.5f, -500.0f, 500.0f, "%.1f") )
      changed = true;
    if ( ImGui::SliderFloat("Start Distance", &ioSky._FogStartDistance, 0.0f, 200.0f, "%.1f") )
      changed = true;
    if ( ImGui::SliderFloat("Max Opacity", &ioSky._FogMaxOpacity, 0.0f, 1.0f, "%.2f") )
      changed = true;
    if ( ImGui::ColorEdit3("Fog Tint", &ioSky._FogTint.x) )
      changed = true;
    if ( ImGui::SliderFloat("Sun/Moon Inscattering", &ioSky._FogSunInscattering, 0.0f, 2.0f, "%.2f") )
      changed = true;
    ImGui::TreePop();
  }

  if ( ImGui::TreeNode("Screen-Space Sun Shafts (Deferred)") )
  {
    if ( ImGui::Checkbox("Enable Sun Shafts", &ioSky._SunShaftsEnabled) )
      changed = true;
    if ( ImGui::SliderFloat("Shaft Intensity", &ioSky._SunShaftIntensity, 0.0f, 2.0f, "%.2f") )
      changed = true;
    if ( ImGui::SliderFloat("Shaft Decay", &ioSky._SunShaftDecay, 0.70f, 0.99f, "%.3f") )
      changed = true;
    if ( ImGui::SliderFloat("Shaft Density", &ioSky._SunShaftDensity, 0.1f, 2.0f, "%.2f") )
      changed = true;
    ImGui::TreePop();
  }

  if ( ImGui::TreeNode("Advanced Atmosphere Parameters") )
  {
    if ( ImGui::DragFloat("Planet Radius (km)", &ioSky._PlanetRadiusKm, 10.0f, 500.0f, 20000.0f, "%.1f") )
      changed = true;
    if ( ImGui::DragFloat("Atmosphere Height (km)", &ioSky._AtmosphereHeightKm, 1.0f, 10.0f, 300.0f, "%.1f") )
      changed = true;
    if ( ImGui::DragFloat("Camera Altitude Offset (km)", &ioSky._CameraAltitudeOffsetKm, 0.01f, 0.001f, 50.0f, "%.3f") )
      changed = true;
    if ( ImGui::DragFloat("World Unit Scale (km/unit)", &ioSky._WorldUnitScaleKm, 0.0001f, 0.00001f, 0.1f, "%.5f") )
      changed = true;
    if ( ImGui::ColorEdit3("Ground Albedo", &ioSky._GroundAlbedo.x) )
      changed = true;

    ImGui::Separator();
    if ( ImGui::DragFloat3("Rayleigh Scattering (1/km)", &ioSky._RayleighScattering.x, 0.0005f, 0.0f, 0.2f, "%.5f") )
      changed = true;
    if ( ImGui::SliderFloat("Rayleigh Scale Height (km)", &ioSky._RayleighScaleHeightKm, 0.5f, 30.0f, "%.2f") )
      changed = true;

    ImGui::Separator();
    if ( ImGui::DragFloat3("Mie Scattering (1/km)", &ioSky._MieScattering.x, 0.0005f, 0.0f, 0.2f, "%.5f") )
      changed = true;
    if ( ImGui::DragFloat3("Mie Absorption (1/km)", &ioSky._MieAbsorption.x, 0.0002f, 0.0f, 0.2f, "%.5f") )
      changed = true;
    if ( ImGui::SliderFloat("Mie Anisotropy (g)", &ioSky._MieAnisotropy, 0.0f, 0.99f, "%.3f") )
      changed = true;
    if ( ImGui::SliderFloat("Mie Scale Height (km)", &ioSky._MieScaleHeightKm, 0.1f, 15.0f, "%.2f") )
      changed = true;

    ImGui::Separator();
    if ( ImGui::DragFloat3("Ozone Absorption (1/km)", &ioSky._OzoneAbsorption.x, 0.0001f, 0.0f, 0.05f, "%.5f") )
      changed = true;
    if ( ImGui::SliderFloat("Ozone Center Altitude (km)", &ioSky._OzoneCenterAltitudeKm, 5.0f, 60.0f, "%.1f") )
      changed = true;
    if ( ImGui::SliderFloat("Ozone Width (km)", &ioSky._OzoneWidthKm, 1.0f, 40.0f, "%.1f") )
      changed = true;

    ImGui::Separator();
    if ( ImGui::SliderFloat("Multi-Scattering Factor", &ioSky._MultiScatteringFactor, 0.0f, 3.0f, "%.2f") )
      changed = true;
    if ( ImGui::SliderFloat("Aerial Perspective Max (km)", &ioSky._AerialPerspectiveMaxKm, 1.0f, 128.0f, "%.1f") )
      changed = true;

    ImGui::TreePop();
  }

  return changed;
}

// ----------------------------------------------------------------------------
// DrawBackgroundPanel
// ----------------------------------------------------------------------------

EditorPanelFlags EditorPanels::DrawBackgroundPanel(
  bool &                 ioOpen,
  BackgroundPanelState & ioState )
{
  EditorPanelFlags flags;
  if ( !ioOpen )
    return flags;

  ImGui::SetNextWindowPos(ImVec2(400.0f, 32.0f), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(380.0f, 420.0f), ImGuiCond_FirstUseEver);

  if ( !ImGui::Begin("Background", &ioOpen) )
  {
    ImGui::End();
    return flags;
  }

  if ( DrawSkyAtmosphereControls(ioState._SkyAtmosphere) )
    flags._BackgroundModified = true;

  if ( ioState._SkyAtmosphere.IsAtmosphereActive() )
  {
    ImGui::End();
    return flags;
  }

  ImGui::Separator();

  if ( ImGui::Checkbox("Enable HDR Skybox / Environment Map", &ioState._EnableSkybox) )
    flags._BackgroundModified = true;

  if ( !ioState._EnvMapNames.empty() )
  {
    const char * preview = ( ioState._CurrentEnvMapIdx >= 0 && ioState._CurrentEnvMapIdx < static_cast<int>(ioState._EnvMapNames.size()) )
      ? ioState._EnvMapNames[static_cast<size_t>(ioState._CurrentEnvMapIdx)].c_str()
      : ( ioState._CurrentEnvMapPath.empty() ? "<Scene Default / None>" : ioState._CurrentEnvMapPath.c_str() );

    if ( ImGui::BeginCombo("Environment Map", preview) )
    {
      for ( int i = 0; i < static_cast<int>(ioState._EnvMapNames.size()); ++i )
      {
        const bool sel = ( i == ioState._CurrentEnvMapIdx );
        if ( ImGui::Selectable(ioState._EnvMapNames[static_cast<size_t>(i)].c_str(), sel) )
        {
          ioState._CurrentEnvMapIdx    = i;
          ioState._RequestedEnvMapPath = ioState._EnvMapFiles[static_cast<size_t>(i)];
          ioState._LoadEnvMapRequested = true;
          ioState._EnableSkybox        = true;
          flags._BackgroundModified    = true;
        }
        if ( sel )
          ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
  }

  if ( ImGui::Button("Load HDR File...") )
  {
    std::filesystem::path selected;
    std::string err;
    const NativeFileDialogResult res = OpenFileDialog(
      "hdr,exr",
      std::filesystem::path(PathUtils::GetAssetPath("HDR")),
      selected,
      err);
    if ( res == NativeFileDialogResult::Selected )
    {
      ioState._CurrentEnvMapIdx    = -1;
      ioState._RequestedEnvMapPath = selected.string();
      ioState._LoadEnvMapRequested = true;
      ioState._EnableSkybox        = true;
      flags._BackgroundModified    = true;
    }
  }

  if ( ImGui::SliderFloat("Sky Rotation (deg)", &ioState._SkyRotationDeg, -180.0f, 180.0f, "%.1f") )
    flags._BackgroundModified = true;

  ImGui::Separator();
  if ( ImGui::ColorEdit3("Fallback Background Color", &ioState._BackgroundColor.x) )
    flags._BackgroundModified = true;

  ImGui::End();
  return flags;
}

// ----------------------------------------------------------------------------
// DrawLightsPanel
// ----------------------------------------------------------------------------

EditorPanelFlags EditorPanels::DrawLightsPanel(
  bool &               ioOpen,
  World::EntityWorld & ioWorld,
  Core::EntityHandle & ioSelectedEntity,
  bool *               ioShowLights )
{
  EditorPanelFlags flags;
  if ( !ioOpen )
    return flags;

  ImGui::SetNextWindowPos(ImVec2(400.0f, 280.0f), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(360.0f, 360.0f), ImGuiCond_FirstUseEver);

  if ( !ImGui::Begin("Lights", &ioOpen) )
  {
    ImGui::End();
    return flags;
  }

  if ( ioShowLights )
  {
    if ( ImGui::Checkbox("Show lights", ioShowLights) )
      flags._WorldModified = true;
    ImGui::Separator();
  }

  if ( ImGui::Button("Add Sphere Light") )
  {
    const Core::EntityHandle e = ioWorld.CreateEntity("SphereLight");
    if ( World::TransformComponent * tr = ioWorld.GetTransform(e) )
    {
      tr->_LocalPos = Vec3(0.0f, 3.0f, 0.0f);
      ioWorld.MarkTransformDirty(e);
    }
    World::LightComponent lc;
    lc._Type      = LightType::SphereLight;
    lc._Emission  = Vec3(1.0f, 0.96f, 0.9f);
    lc._Intensity = 15.0f;
    lc._Radius    = 0.5f;
    ioWorld.AddLight(e, lc);
    ioSelectedEntity = e;
    flags._WorldModified = true;
  }
  ImGui::SameLine();
  if ( ImGui::Button("Add Sun Light") )
  {
    const Core::EntityHandle e = ioWorld.CreateEntity("DistantLight");
    if ( World::TransformComponent * tr = ioWorld.GetTransform(e) )
    {
      tr->_LocalPos = Vec3(0.4f, 0.85f, 0.35f);
      ioWorld.MarkTransformDirty(e);
    }
    World::LightComponent lc;
    lc._Type      = LightType::DistantLight;
    lc._Emission  = Vec3(1.0f, 0.95f, 0.85f);
    lc._Intensity = 2.5f;
    ioWorld.AddLight(e, lc);
    ioSelectedEntity = e;
    flags._WorldModified = true;
  }

  const auto & lightHandles = ioWorld.Lights().Handles();
  if ( lightHandles.empty() )
  {
    ImGui::TextDisabled("No lights in current scene.");
    ImGui::End();
    return flags;
  }

  if ( ioSelectedEntity.IsValid() )
  {
    for ( size_t i = 0u; i < lightHandles.size(); ++i )
    {
      if ( lightHandles[i] == ioSelectedEntity )
      {
        _SelectedLightIndex = static_cast<int>(i);
        break;
      }
    }
  }

  _SelectedLightIndex = std::clamp(_SelectedLightIndex, 0, static_cast<int>(lightHandles.size()) - 1);

  auto lightName = [&]( size_t iIdx ) -> std::string {
    const Core::EntityHandle e = lightHandles[iIdx];
    const World::TagComponent * tag = ioWorld.GetTag(e);
    if ( tag && !tag->_Name.empty() )
      return tag->_Name + " (#" + std::to_string(iIdx) + ")";
    return "Light #" + std::to_string(iIdx);
  };

  if ( ImGui::BeginCombo("Light", lightName(static_cast<size_t>(_SelectedLightIndex)).c_str()) )
  {
    for ( size_t i = 0u; i < lightHandles.size(); ++i )
    {
      const bool sel = ( static_cast<int>(i) == _SelectedLightIndex );
      if ( ImGui::Selectable(lightName(i).c_str(), sel) )
      {
        _SelectedLightIndex = static_cast<int>(i);
        ioSelectedEntity = lightHandles[i];
      }
      if ( sel )
        ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }

  const Core::EntityHandle activeEntity = lightHandles[static_cast<size_t>(_SelectedLightIndex)];
  World::LightComponent * light = ioWorld.GetLight(activeEntity);
  World::TransformComponent * tr = ioWorld.GetTransform(activeEntity);

  if ( light )
  {
    ImGui::Separator();
    bool changed = false;

    int ltype = static_cast<int>(light->_Type);
    const char * lightTypes[] = { "Rect (Area)", "Sphere / Point", "Distant (Sun)" };
    if ( ImGui::Combo("Type", &ltype, lightTypes, 3) )
    {
      light->_Type = static_cast<LightType>(ltype);
      changed = true;
    }

    if ( tr )
    {
      const char * posLabel = ( light->_Type == LightType::DistantLight ) ? "Direction" : "Position";
      if ( ImGui::DragFloat3(posLabel, &tr->_LocalPos.x, 0.1f) )
      {
        ioWorld.MarkTransformDirty(activeEntity);
        changed = true;
      }
    }

    changed |= ImGui::ColorEdit3("Emission", &light->_Emission.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
    changed |= ImGui::DragFloat("Intensity", &light->_Intensity, 0.1f, 0.0f, 10000.0f, "%.2f");

    if ( light->_Type == LightType::SphereLight )
      changed |= ImGui::DragFloat("Radius", &light->_Radius, 0.02f, 0.01f, 100.0f, "%.3f");
    else if ( light->_Type == LightType::RectLight )
    {
      changed |= ImGui::DragFloat3("Dir U", &light->_DirU.x, 0.05f);
      changed |= ImGui::DragFloat3("Dir V", &light->_DirV.x, 0.05f);
      light->_Area = glm::length(glm::cross(light->_DirU, light->_DirV));
      ImGui::TextDisabled("Computed Area: %.3f", light->_Area);
    }

    changed |= ImGui::Checkbox("Cast Shadow", &light->_CastShadow);

    if ( changed )
    {
      ioWorld.MarkLightsDirty();
      ioSelectedEntity = activeEntity;
      flags._WorldModified = true;
    }

    ImGui::Separator();
    if ( ImGui::Button("Select in Scene Editor") )
      ioSelectedEntity = activeEntity;
    ImGui::SameLine();
    if ( ImGui::Button("Remove Light") )
    {
      ioWorld.RemoveLight(activeEntity);
      if ( !ioWorld.GetRenderable(activeEntity) )
        ioWorld.DestroyEntity(activeEntity);
      flags._WorldModified = true;
    }
  }

  ImGui::End();
  return flags;
}

// ----------------------------------------------------------------------------
// DrawCameraPanel
// ----------------------------------------------------------------------------

EditorPanelFlags EditorPanels::DrawCameraPanel(
  bool &             ioOpen,
  Camera &           ioCamera,
  CameraPanelState & ioState )
{
  EditorPanelFlags flags;
  if ( !ioOpen )
    return flags;

  ImGui::SetNextWindowPos(ImVec2(780.0f, 32.0f), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(330.0f, 340.0f), ImGuiCond_FirstUseEver);

  if ( !ImGui::Begin("Camera", &ioOpen) )
  {
    ImGui::End();
    return flags;
  }

  Vec3 pos   = ioCamera.GetPos();
  Vec3 pivot = ioCamera.GetPivot();
  float fov  = ioCamera.GetFOVInDegrees();
  float zNear = 0.1f;
  float zFar  = 200.0f;
  ioCamera.GetZNearFar(zNear, zFar);

  bool camChanged = false;
  if ( ImGui::DragFloat3("Position", &pos.x, 0.05f) )
  {
    ioCamera.Initialize(pos, pivot, fov);
    camChanged = true;
  }
  if ( ImGui::DragFloat3("Look-At Pivot", &pivot.x, 0.05f) )
  {
    ioCamera.Initialize(pos, pivot, fov);
    camChanged = true;
  }

  int proj = ioCamera.IsOrthographic() ? 1 : 0;
  const char * projItems[] = { "Perspective", "Orthographic" };
  if ( ImGui::Combo("Projection", &proj, projItems, 2) )
  {
    ioCamera.SetProjection(proj == 1 ? CameraProjection::Orthographic : CameraProjection::Perspective);
    camChanged = true;
  }

  if ( !ioCamera.IsOrthographic() )
  {
    if ( ImGui::SliderFloat("Horizontal FOV", &fov, 15.0f, 120.0f, "%.1f deg") )
    {
      ioCamera.SetFOVInDegrees(fov);
      camChanged = true;
    }
  }
  else
  {
    float orthoH = ioCamera.GetOrthographicHeight();
    if ( ImGui::DragFloat("Ortho Height", &orthoH, 0.1f, 0.1f, 500.0f, "%.2f") )
    {
      ioCamera.SetOrthographicHeight(orthoH);
      camChanged = true;
    }
  }

  if ( ImGui::DragFloat("Near Plane", &zNear, 0.01f, 0.001f, 100.0f, "%.3f") )
  {
    ioCamera.SetZNearFar(zNear, zFar);
    camChanged = true;
  }
  if ( ImGui::DragFloat("Far Plane", &zFar, 1.0f, 1.0f, 10000.0f, "%.1f") )
  {
    ioCamera.SetZNearFar(zNear, zFar);
    camChanged = true;
  }

  ImGui::Separator();
  ImGui::SliderFloat("Move Speed", &ioState._MoveSpeed, 0.2f, 50.0f, "%.1f");
  ImGui::Checkbox("Invert Scroll Zoom", &ioState._InvertScrollZoom);

  if ( ImGui::Button("Reset Camera") )
  {
    ioCamera.SetProjection(CameraProjection::Perspective);
    ioCamera.Initialize(ioState._DefaultPos, ioState._DefaultTarget, ioState._DefaultFovDeg);
    camChanged = true;
  }

  if ( ImGui::TreeNode("Controls") )
  {
    ImGui::BulletText("Right mouse: free-look (+ W/A/S/D/E/Q fly)");
    ImGui::BulletText("Middle mouse: pan | Middle+Left or Alt+Left: orbit");
    ImGui::BulletText("Scroll or W/S: zoom | A/D: orbit yaw");
    ImGui::TreePop();
  }

  if ( camChanged )
    flags._CameraModified = true;

  ImGui::End();
  return flags;
}

// ----------------------------------------------------------------------------
// DrawAnimationPanel
// ----------------------------------------------------------------------------

EditorPanelFlags EditorPanels::DrawAnimationPanel(
  bool &                   ioOpen,
  World::EntityWorld &     ioWorld,
  const Assets::Registry & iAssets,
  AnimationPanelState &    ioState )
{
  EditorPanelFlags flags;
  if ( !ioOpen )
    return flags;

  ImGui::SetNextWindowPos(ImVec2(780.0f, 390.0f), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(340.0f, 260.0f), ImGuiCond_FirstUseEver);

  if ( !ImGui::Begin("Animation", &ioOpen) )
  {
    ImGui::End();
    return flags;
  }

  const auto & animHandles = ioWorld.Animators().Handles();
  const auto & clipHandles = iAssets.AnimClipHandles();

  if ( animHandles.empty() )
  {
    ImGui::TextDisabled("No animated entities in current scene.");
    ImGui::End();
    return flags;
  }

  bool anyPlaying = false;
  for ( Core::EntityHandle e : animHandles )
  {
    if ( const World::AnimatorComponent * a = ioWorld.GetAnimator(e) )
      anyPlaying = anyPlaying || a->_Playing;
  }
  ioState._GlobalPlaying = anyPlaying;

  if ( ImGui::Button(ioState._GlobalPlaying ? "Pause All" : "Play All") )
  {
    ioState._GlobalPlaying = !ioState._GlobalPlaying;
    for ( Core::EntityHandle e : animHandles )
    {
      if ( World::AnimatorComponent * a = ioWorld.GetAnimator(e) )
      {
        if ( ioState._GlobalPlaying && a->_Finished )
        {
          a->_Time     = 0.0f;
          a->_Finished = false;
          ioWorld.EvaluateAnimatorPose(e, iAssets, true);
        }
        a->_Playing = ioState._GlobalPlaying;
      }
    }
    flags._WorldModified = true;
  }
  ImGui::SameLine();
  if ( ImGui::Button("Reset Time") )
  {
    for ( Core::EntityHandle e : animHandles )
    {
      if ( World::AnimatorComponent * a = ioWorld.GetAnimator(e) )
      {
        a->_Time     = 0.0f;
        a->_Finished = false;
        ioWorld.EvaluateAnimatorPose(e, iAssets, true);
      }
    }
    flags._WorldModified = true;
  }

  if ( ImGui::SliderFloat("Global Speed", &ioState._GlobalSpeed, 0.0f, 4.0f, "%.2fx") )
  {
    for ( Core::EntityHandle e : animHandles )
    {
      if ( World::AnimatorComponent * a = ioWorld.GetAnimator(e) )
        a->_Speed = ioState._GlobalSpeed;
    }
  }

  ImGui::Separator();

  for ( size_t i = 0u; i < animHandles.size(); ++i )
  {
    const Core::EntityHandle e = animHandles[i];
    World::AnimatorComponent * anim = ioWorld.GetAnimator(e);
    if ( !anim )
      continue;

    const World::TagComponent * tag = ioWorld.GetTag(e);
    const std::string title = ( tag && !tag->_Name.empty() )
      ? ( tag->_Name + "##anim_" + std::to_string(i) )
      : ( "Animator #" + std::to_string(i) + "##anim_" + std::to_string(i) );

    if ( ImGui::TreeNodeEx(title.c_str(), ImGuiTreeNodeFlags_DefaultOpen) )
    {
      const Assets::AnimationClip * curClip = iAssets.GetAnimClip(anim->_Clip);
      const float duration = ( curClip && curClip->_Duration > 1e-4f ) ? curClip->_Duration : 1.0f;

      if ( !clipHandles.empty() )
      {
        const std::string clipPreview = ( curClip && !curClip->_Name.empty() ) ? curClip->_Name : "<Clip>";
        if ( ImGui::BeginCombo("Clip", clipPreview.c_str()) )
        {
          for ( size_t c = 0u; c < clipHandles.size(); ++c )
          {
            const Assets::AnimationClip * cl = iAssets.GetAnimClip(clipHandles[c]);
            const std::string cName = ( cl && !cl->_Name.empty() )
              ? cl->_Name
              : ( "Clip #" + std::to_string(c) );
            const bool sel = ( clipHandles[c] == anim->_Clip );
            if ( ImGui::Selectable((cName + "##clip_" + std::to_string(c)).c_str(), sel) )
            {
              anim->_Clip     = clipHandles[c];
              anim->_Time     = 0.0f;
              anim->_Finished = false;
              ioWorld.EvaluateAnimatorPose(e, iAssets, true);
              flags._WorldModified = true;
            }
            if ( sel )
              ImGui::SetItemDefaultFocus();
          }
          ImGui::EndCombo();
        }
      }

      if ( curClip )
        ImGui::TextDisabled("Duration: %.2fs | %zu tracks", curClip->_Duration, curClip->_Channels.size());

      if ( ImGui::Checkbox("Playing", &anim->_Playing) )
      {
        if ( anim->_Playing && anim->_Finished )
        {
          anim->_Time     = 0.0f;
          anim->_Finished = false;
          ioWorld.EvaluateAnimatorPose(e, iAssets, true);
        }
        flags._WorldModified = true;
      }
      ImGui::SameLine();
      ImGui::Checkbox("Loop", &anim->_Loop);

      if ( ImGui::SliderFloat("Time", &anim->_Time, 0.0f, duration, "%.3f s") )
      {
        anim->_Finished = false;
        ioWorld.EvaluateAnimatorPose(e, iAssets, false);
        flags._WorldModified = true;
      }
      ImGui::SliderFloat("Speed", &anim->_Speed, 0.0f, 4.0f, "%.2fx");

      ImGui::TreePop();
    }
  }

  ImGui::End();
  return flags;
}

} // namespace RTRT::Framework
