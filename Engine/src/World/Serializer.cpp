#include <RTRT/World/Serializer.h>
#include <RTRT/Assets/GreyboxPrimitives.h>
#include <RTRT/Assets/MeshSimplifier.h>
#include <RTRT/Assets/Vfs.h>

#include "EnvMap.h"
#include "PathUtils.h"
#include "stb_image.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <unordered_map>
#include <unordered_set>

namespace RTRT::World
{

namespace
{

using Json = nlohmann::json;

Json Vec2ToJson( const Vec2 & iV )  { return Json::array({ iV.x, iV.y }); }
Json Vec2iToJson( const Vec2i & iV ){ return Json::array({ iV.x, iV.y }); }
Json Vec3ToJson( const Vec3 & iV )  { return Json::array({ iV.x, iV.y, iV.z }); }
Json Vec4ToJson( const Vec4 & iV )  { return Json::array({ iV.x, iV.y, iV.z, iV.w }); }

Vec2 JsonToVec2( const Json & iJ, const Vec2 & iDefault = Vec2(0.f) )
{
  if ( !iJ.is_array() || ( iJ.size() < 2u ) )
    return iDefault;
  return Vec2(iJ[0].get<float>(), iJ[1].get<float>());
}

Vec2i JsonToVec2i( const Json & iJ, const Vec2i & iDefault = Vec2i(0) )
{
  if ( !iJ.is_array() || ( iJ.size() < 2u ) )
    return iDefault;
  return Vec2i(iJ[0].get<int>(), iJ[1].get<int>());
}

Vec3 JsonToVec3( const Json & iJ, const Vec3 & iDefault = Vec3(0.f) )
{
  if ( !iJ.is_array() || ( iJ.size() < 3u ) )
    return iDefault;
  return Vec3(iJ[0].get<float>(), iJ[1].get<float>(), iJ[2].get<float>());
}

Vec4 JsonToVec4( const Json & iJ, const Vec4 & iDefault = Vec4(0.f, 0.f, 0.f, 1.f) )
{
  if ( !iJ.is_array() || ( iJ.size() < 4u ) )
    return iDefault;
  return Vec4(iJ[0].get<float>(), iJ[1].get<float>(), iJ[2].get<float>(), iJ[3].get<float>());
}

std::string MeshKey( const Assets::Mesh & iMesh )
{
  return !iMesh._SourcePath.empty() ? iMesh._SourcePath : iMesh._Name;
}

std::string TextureKey( const Assets::Texture & iTex )
{
  return !iTex._SourcePath.empty() ? iTex._SourcePath : iTex._Name;
}

void CollectSubtreeEntities( Core::EntityHandle iRoot,
                             const EntityWorld & iWorld,
                             std::vector<Core::EntityHandle> & oEntities )
{
  if ( !iWorld.IsAlive(iRoot) )
    return;
  oEntities.push_back(iRoot);
  for ( Core::EntityHandle child : iWorld.GetChildren(iRoot) )
    CollectSubtreeEntities(child, iWorld, oEntities);
}

Json SerializeEntityList( const std::vector<Core::EntityHandle> & iEntities,
                          const EntityWorld & iWorld,
                          const Assets::Registry & iAssets,
                          bool iIsPrefab,
                          Core::EntityHandle iPrefabRoot )
{
  std::unordered_set<Core::EntityHandle> included(iEntities.begin(), iEntities.end());
  std::unordered_set<Core::MeshHandle> usedMeshes;
  std::unordered_set<Core::MaterialHandle> usedMaterials;
  std::unordered_set<Core::TextureHandle> usedTextures;

  for ( Core::EntityHandle entity : iEntities )
  {
    if ( const RenderableComponent * rend = iWorld.GetRenderable(entity) )
    {
      if ( rend->_Mesh.IsValid() )
        usedMeshes.insert(rend->_Mesh);
      if ( rend->_Material.IsValid() )
        usedMaterials.insert(rend->_Material);
    }
    if ( const LodGroupComponent * lod = iWorld.GetComponent<LodGroupComponent>(entity) )
    {
      const uint32_t count = std::min(lod->_LevelCount, LodGroupComponent::kMaxLevels);
      for ( uint32_t i = 0u; i < count; ++i )
      {
        if ( lod->_Meshes[i].IsValid() )
          usedMeshes.insert(lod->_Meshes[i]);
      }
    }
    if ( const TerrainComponent * terrain = iWorld.GetTerrain(entity) )
    {
      if ( terrain->_HeightmapTex.IsValid() )
        usedTextures.insert(terrain->_HeightmapTex);
      for ( Core::MaterialHandle matH : terrain->_SplatMaterials )
      {
        if ( matH.IsValid() )
          usedMaterials.insert(matH);
      }
    }
  }

  for ( Core::MaterialHandle matH : usedMaterials )
  {
    if ( const Assets::Material * mat = iAssets.GetMaterial(matH) )
    {
      if ( mat->_BaseColorTex.IsValid() )          usedTextures.insert(mat->_BaseColorTex);
      if ( mat->_MetallicRoughnessTex.IsValid() )  usedTextures.insert(mat->_MetallicRoughnessTex);
      if ( mat->_NormalMapTex.IsValid() )          usedTextures.insert(mat->_NormalMapTex);
      if ( mat->_EmissionMapTex.IsValid() )        usedTextures.insert(mat->_EmissionMapTex);
    }
  }

  Json root;
  root["version"] = 1;
  root["kind"]    = iIsPrefab ? "prefab" : "world";

  // Assets section
  Json texturesJson = Json::array();
  for ( Core::TextureHandle texH : usedTextures )
  {
    if ( const Assets::Texture * tex = iAssets.GetTexture(texH) )
    {
      texturesJson.push_back({
        { "key",        TextureKey(*tex) },
        { "name",       tex->_Name       },
        { "sourcePath", tex->_SourcePath }
      });
    }
  }

  Json materialsJson = Json::array();
  for ( Core::MaterialHandle matH : usedMaterials )
  {
    if ( const Assets::Material * mat = iAssets.GetMaterial(matH) )
    {
      Json m;
      m["name"]             = mat->_Name;
      m["albedo"]           = Vec3ToJson(mat->_Albedo);
      m["emission"]         = Vec3ToJson(mat->_Emission);
      m["metallic"]         = mat->_Metallic;
      m["roughness"]        = mat->_Roughness;
      m["reflectance"]      = mat->_Reflectance;
      m["anisotropic"]      = mat->_Anisotropic;
      m["subsurface"]       = mat->_Subsurface;
      m["specTint"]         = mat->_SpecTint;
      m["sheen"]            = mat->_Sheen;
      m["sheenTint"]        = mat->_SheenTint;
      m["clearcoat"]        = mat->_Clearcoat;
      m["clearcoatGloss"]   = mat->_ClearcoatGloss;
      m["specTrans"]        = mat->_SpecTrans;
      m["ior"]              = mat->_IOR;
      m["opacity"]          = mat->_Opacity;
      m["alphaMode"]        = static_cast<int>(mat->_AlphaMode);
      m["alphaCutoff"]      = mat->_AlphaCutoff;
      m["mediumColor"]      = Vec3ToJson(mat->_MediumColor);
      m["mediumAnisotropy"] = mat->_MediumAnisotropy;
      m["mediumType"]       = static_cast<int>(mat->_MediumType);
      m["mediumDensity"]    = mat->_MediumDensity;
      m["useOrmOcclusion"]  = mat->_UseOrmOcclusion;
      m["occlusionStrength"] = mat->_OcclusionStrength;

      if ( const Assets::Texture * t = iAssets.GetTexture(mat->_BaseColorTex) )         m["baseColorTex"]         = TextureKey(*t);
      if ( const Assets::Texture * t = iAssets.GetTexture(mat->_MetallicRoughnessTex) ) m["metallicRoughnessTex"] = TextureKey(*t);
      if ( const Assets::Texture * t = iAssets.GetTexture(mat->_NormalMapTex) )         m["normalMapTex"]         = TextureKey(*t);
      if ( const Assets::Texture * t = iAssets.GetTexture(mat->_EmissionMapTex) )       m["emissionMapTex"]       = TextureKey(*t);

      materialsJson.push_back(std::move(m));
    }
  }

  Json meshesJson = Json::array();
  for ( Core::MeshHandle meshH : usedMeshes )
  {
    if ( const Assets::Mesh * mesh = iAssets.GetMesh(meshH) )
    {
      meshesJson.push_back({
        { "key",        MeshKey(*mesh)    },
        { "name",       mesh->_Name       },
        { "sourcePath", mesh->_SourcePath }
      });
    }
  }

  Json envMapsJson = Json::array();
  if ( !iIsPrefab )
  {
    for ( Core::EnvMapHandle envH : iAssets.EnvMapHandles() )
    {
      if ( const Assets::EnvMap * env = iAssets.GetEnvMap(envH) )
      {
        const std::string key = !env->_SourcePath.empty() ? env->_SourcePath : env->_Name;
        envMapsJson.push_back({
          { "key",        key              },
          { "name",       env->_Name       },
          { "sourcePath", env->_SourcePath }
        });
      }
    }
  }

  root["assets"] = {
    { "textures",  texturesJson  },
    { "materials", materialsJson },
    { "meshes",    meshesJson    },
    { "envMaps",   envMapsJson   }
  };

  // Entities section
  Json entitiesJson = Json::array();
  for ( Core::EntityHandle entity : iEntities )
  {
    const TagComponent       * tag       = iWorld.GetTag(entity);
    const TransformComponent * transform = iWorld.GetTransform(entity);
    if ( !tag || !transform )
      continue;

    uint64_t parentGuid = 0u;
    if ( transform->_Parent.IsValid() && included.count(transform->_Parent) && ( !iIsPrefab || ( entity != iPrefabRoot ) ) )
    {
      if ( const TagComponent * parentTag = iWorld.GetTag(transform->_Parent) )
        parentGuid = parentTag->_Guid;
    }

    Json e;
    e["guid"]       = tag->_Guid;
    e["name"]       = tag->_Name;
    e["flags"]      = tag->_Flags;
    e["parentGuid"] = parentGuid;
    e["transform"]  = {
      { "pos",   Vec3ToJson(transform->_LocalPos)   },
      { "rot",   Vec4ToJson(transform->_LocalRot)   },
      { "scale", Vec3ToJson(transform->_LocalScale) }
    };

    if ( const RenderableComponent * rend = iWorld.GetRenderable(entity) )
    {
      Json r;
      if ( const Assets::Mesh * mesh = iAssets.GetMesh(rend->_Mesh) )
        r["meshKey"] = MeshKey(*mesh);
      if ( const Assets::Material * mat = iAssets.GetMaterial(rend->_Material) )
        r["materialKey"] = mat->_Name;
      r["visible"]        = rend->_Visible;
      r["castShadow"]     = rend->_CastShadow;
      r["receivesDecals"] = rend->_ReceivesDecals;
      r["rayTraceMask"]   = rend->_RayTraceMask;
      r["layerMask"]      = rend->_LayerMask;
      e["renderable"]     = std::move(r);
    }

    if ( const SkinInstanceComponent * skin = iWorld.GetSkinInstance(entity) )
    {
      Json sj;
      if ( const Assets::Skeleton * skel = iAssets.GetSkeleton(skin->_Skeleton) )
        sj["skeletonKey"] = skel->_Name;
      Json jointGuids = Json::array();
      for ( Core::EntityHandle je : skin->_JointEntities )
      {
        const TagComponent * jTag = je.IsValid() ? iWorld.GetTag(je) : nullptr;
        jointGuids.push_back(jTag ? jTag->_Guid : static_cast<uint64_t>(0u));
      }
      sj["jointGuids"]  = std::move(jointGuids);
      e["skinInstance"] = std::move(sj);
    }

    if ( const AnimatorComponent * anim = iWorld.GetAnimator(entity) )
    {
      Json aj;
      if ( const Assets::AnimationClip * clip = iAssets.GetAnimClip(anim->_Clip) )
        aj["clipKey"] = clip->_Name;
      aj["time"]     = anim->_Time;
      aj["speed"]    = anim->_Speed;
      aj["playing"]  = anim->_Playing;
      aj["loop"]     = anim->_Loop;
      aj["finished"] = anim->_Finished;

      Json targetGuids = Json::array();
      for ( Core::EntityHandle te : anim->_TargetEntities )
      {
        const TagComponent * tTag = te.IsValid() ? iWorld.GetTag(te) : nullptr;
        targetGuids.push_back(tTag ? tTag->_Guid : static_cast<uint64_t>(0u));
      }
      aj["targetGuids"] = std::move(targetGuids);

      if ( !anim->_TargetRestPoses.empty() )
      {
        Json restArr = Json::array();
        for ( const AnimTargetRestPose & rp : anim->_TargetRestPoses )
        {
          restArr.push_back({
            { "pos",   Vec3ToJson(rp._LocalPos)   },
            { "rot",   Vec4ToJson(rp._LocalRot)   },
            { "scale", Vec3ToJson(rp._LocalScale) }
          });
        }
        aj["targetRestPoses"] = std::move(restArr);
      }
      e["animator"] = std::move(aj);
    }

    if ( const LightComponent * light = iWorld.GetLight(entity) )
    {
      e["light"] = {
        { "type",         static_cast<int>(light->_Type) },
        { "emission",     Vec3ToJson(light->_Emission)   },
        { "dirU",         Vec3ToJson(light->_DirU)       },
        { "dirV",         Vec3ToJson(light->_DirV)       },
        { "intensity",    light->_Intensity              },
        { "radius",       light->_Radius                 },
        { "shadowRadius", light->_ShadowRadius           },
        { "area",         light->_Area                   },
        { "castShadow",   light->_CastShadow             }
      };
    }

    if ( const CameraComponent * cam = iWorld.GetCamera(entity) )
    {
      e["camera"] = {
        { "fovY",          cam->_FovY          },
        { "near",          cam->_Near          },
        { "far",           cam->_Far           },
        { "orbitDistance", cam->_OrbitDistance },
        { "orthographic",  cam->_Orthographic  },
        { "orthoHeight",   cam->_OrthoHeight   },
        { "active",        cam->_Active        }
      };
    }

    if ( const TerrainComponent * terrain = iWorld.GetTerrain(entity) )
    {
      Json t;
      if ( const Assets::Texture * hTex = iAssets.GetTexture(terrain->_HeightmapTex) )
        t["heightmapTex"] = TextureKey(*hTex);
      t["worldSize"]      = Vec2ToJson(terrain->_WorldSize);
      t["maxHeight"]      = terrain->_MaxHeight;
      t["gridResolution"] = Vec2iToJson(terrain->_GridResolution);
      Json splats = Json::array();
      for ( Core::MaterialHandle matH : terrain->_SplatMaterials )
      {
        if ( const Assets::Material * mat = iAssets.GetMaterial(matH) )
          splats.push_back(mat->_Name);
      }
      t["splatMaterials"] = std::move(splats);
      e["terrain"]        = std::move(t);
    }

    if ( const WaterSurfaceComponent * water = iWorld.GetWaterSurface(entity) )
    {
      e["waterSurface"] = {
        { "shallowColor", Vec3ToJson(water->_ShallowColor) },
        { "deepColor",    Vec3ToJson(water->_DeepColor)    },
        { "absorption",   Vec3ToJson(water->_Absorption)   },
        { "roughness",    water->_Roughness                },
        { "ior",          water->_IOR                      },
        { "patchSize0",   water->_PatchSize0               },
        { "patchSize1",   water->_PatchSize1               }
      };
    }

    if ( const SkyAtmosphereComponent * sky = iWorld.GetSkyAtmosphere(entity) )
    {
      const SkyAtmosphereSettings & s = sky->_Settings;
      e["skyAtmosphere"] = {
        { "mode",                   static_cast<int>(s._Mode)       },
        { "driveSunLight",          s._DriveSunLight                },
        { "useDirectSunAngles",     s._UseDirectSunAngles           },
        { "timeOfDayHours",         s._TimeOfDayHours               },
        { "sunAzimuthDeg",          s._SunAzimuthDeg                },
        { "latitudeDeg",            s._LatitudeDeg                  },
        { "dayCycleSpeed",          s._DayCycleSpeed                },
        { "directSunElevationDeg",  s._DirectSunElevationDeg        },
        { "directSunAzimuthDeg",    s._DirectSunAzimuthDeg          },
        { "sunIlluminance",         s._SunIlluminance               },
        { "sunTint",                Vec3ToJson(s._SunTint)          },
        { "sunAngularRadiusDeg",    s._SunAngularRadiusDeg          },
        { "planetRadiusKm",         s._PlanetRadiusKm               },
        { "atmosphereHeightKm",     s._AtmosphereHeightKm           },
        { "cameraAltitudeOffsetKm", s._CameraAltitudeOffsetKm       },
        { "worldUnitScaleKm",       s._WorldUnitScaleKm             },
        { "groundAlbedo",           Vec3ToJson(s._GroundAlbedo)     },
        { "rayleighScattering",     Vec3ToJson(s._RayleighScattering) },
        { "rayleighScaleHeightKm",  s._RayleighScaleHeightKm        },
        { "mieScattering",          Vec3ToJson(s._MieScattering)    },
        { "mieAbsorption",          Vec3ToJson(s._MieAbsorption)    },
        { "mieAnisotropy",          s._MieAnisotropy                },
        { "mieScaleHeightKm",       s._MieScaleHeightKm             },
        { "ozoneAbsorption",        Vec3ToJson(s._OzoneAbsorption)  },
        { "ozoneCenterAltitudeKm",  s._OzoneCenterAltitudeKm        },
        { "ozoneWidthKm",           s._OzoneWidthKm                 },
        { "multiScatteringFactor",  s._MultiScatteringFactor        },
        { "skyLuminanceFactor",     s._SkyLuminanceFactor           },
        { "aerialPerspectiveScale", s._AerialPerspectiveScale       },
        { "aerialPerspectiveMaxKm", s._AerialPerspectiveMaxKm       },
        { "nightEnabled",           s._NightEnabled                 },
        { "moonLightEnabled",       s._MoonLightEnabled             },
        { "starIntensity",          s._StarIntensity                },
        { "starTwinkleSpeed",       s._StarTwinkleSpeed             },
        { "milkyWayIntensity",      s._MilkyWayIntensity            },
        { "moonPhase",              s._MoonPhase                    },
        { "moonAngularRadiusDeg",   s._MoonAngularRadiusDeg         },
        { "moonLightIntensity",     s._MoonLightIntensity           },
        { "moonTint",               Vec3ToJson(s._MoonTint)         },
        { "cloudsEnabled",          s._CloudsEnabled                },
        { "cloudCoverage",          s._CloudCoverage                },
        { "cloudDensity",           s._CloudDensity                 },
        { "cloudAltitudeKm",        s._CloudAltitudeKm              },
        { "cloudScale",             s._CloudScale                   },
        { "cloudWindSpeed",         s._CloudWindSpeed               },
        { "cloudWindDirectionDeg",  s._CloudWindDirectionDeg        },
        { "cirrusCoverage",         s._CirrusCoverage               },
        { "cloudShadowStrength",    s._CloudShadowStrength          },
        { "fogEnabled",             s._FogEnabled                   },
        { "fogDensity",             s._FogDensity                   },
        { "fogHeightFalloff",       s._FogHeightFalloff             },
        { "fogBaseHeight",          s._FogBaseHeight                },
        { "fogStartDistance",       s._FogStartDistance             },
        { "fogMaxOpacity",          s._FogMaxOpacity                },
        { "fogTint",                Vec3ToJson(s._FogTint)          },
        { "fogSunInscattering",     s._FogSunInscattering           },
        { "sunShaftsEnabled",       s._SunShaftsEnabled             },
        { "sunShaftIntensity",      s._SunShaftIntensity            },
        { "sunShaftDecay",          s._SunShaftDecay                },
        { "sunShaftDensity",        s._SunShaftDensity              }
      };
    }

    // Serialize extensible custom component pools
    Json customJson = Json::object();
    for ( const std::unique_ptr<IComponentPool> & pool : iWorld.CustomPools() )
    {
      if ( !pool || !pool->CanSerialize() || !pool->Has(entity) )
        continue;
      Json compObj = Json::object();
      JsonArchiveWriter writer(&compObj);
      if ( pool->SerializeEntity(entity, writer) )
        customJson[pool->TypeName()] = std::move(compObj);
    }
    if ( !customJson.empty() )
      e["customComponents"] = std::move(customJson);

    entitiesJson.push_back(std::move(e));
  }

  root["entities"] = std::move(entitiesJson);
  return root;
}

Core::EntityHandle DeserializeEntities( const Json & iRoot,
                                        EntityWorld & ioWorld,
                                        Assets::Registry & ioAssets,
                                        bool iIsPrefab,
                                        Core::EntityHandle iParentOverride )
{
  if ( !iRoot.is_object() || !iRoot.contains("entities") || !iRoot["entities"].is_array() )
    return Core::EntityHandle::Invalid();

  // Deserialize assets (deduplicated via Registry keys)
  if ( iRoot.contains("assets") && iRoot["assets"].is_object() )
  {
    const Json & assetsJson = iRoot["assets"];
    if ( assetsJson.contains("textures") && assetsJson["textures"].is_array() )
    {
      for ( const Json & tj : assetsJson["textures"] )
      {
        const std::string key = tj.value("key", "");
        if ( !key.empty() && ioAssets.FindTexture(key).IsValid() )
          continue;
        if ( !key.empty() && Assets::GreyboxPrimitives::TryResolveProceduralUri(key, ioAssets) )
          continue;
        Assets::Texture tex;
        tex._Name       = tj.value("name", key);
        tex._SourcePath = tj.value("sourcePath", "");
        if ( !tex._SourcePath.empty() && ( tex._SourcePath.rfind("greybox://", 0u) != 0u ) )
        {
          std::vector<uint8_t> rawBytes;
          if ( Assets::Vfs::Get().ReadBytes(tex._SourcePath, rawBytes) && !rawBytes.empty() )
          {
            const int dataSize = static_cast<int>(rawBytes.size());
            int w = 0;
            int h = 0;
            int c = 0;
            if ( stbi_is_hdr_from_memory(rawBytes.data(), dataSize) )
            {
              if ( float * pixels = stbi_loadf_from_memory(rawBytes.data(), dataSize, &w, &h, &c, 4) )
              {
                tex._Width    = w;
                tex._Height   = h;
                tex._Channels = 4;
                tex._IsFloat  = true;
                tex._PixelsF32.assign(pixels, pixels + ( static_cast<size_t>(w) * static_cast<size_t>(h) * 4u ));
                stbi_image_free(pixels);
              }
            }
            else if ( unsigned char * pixels = stbi_load_from_memory(rawBytes.data(), dataSize, &w, &h, &c, 4) )
            {
              tex._Width    = w;
              tex._Height   = h;
              tex._Channels = 4;
              tex._IsFloat  = false;
              tex._PixelsU8.assign(pixels, pixels + ( static_cast<size_t>(w) * static_cast<size_t>(h) * 4u ));
              stbi_image_free(pixels);
            }
          }
        }
        ioAssets.AddTexture(std::move(tex), key);
      }
    }

    if ( assetsJson.contains("materials") && assetsJson["materials"].is_array() )
    {
      for ( const Json & mj : assetsJson["materials"] )
      {
        const std::string name = mj.value("name", "");
        if ( !name.empty() && ioAssets.FindMaterial(name).IsValid() )
          continue;
        Assets::Material mat;
        mat._Name             = name;
        mat._Albedo           = JsonToVec3(mj.value("albedo", Json{}), mat._Albedo);
        mat._Emission         = JsonToVec3(mj.value("emission", Json{}), mat._Emission);
        mat._Metallic         = mj.value("metallic", mat._Metallic);
        mat._Roughness        = mj.value("roughness", mat._Roughness);
        mat._Reflectance      = mj.value("reflectance", mat._Reflectance);
        mat._Anisotropic      = mj.value("anisotropic", mat._Anisotropic);
        mat._Subsurface       = mj.value("subsurface", mat._Subsurface);
        mat._SpecTint         = mj.value("specTint", mat._SpecTint);
        mat._Sheen            = mj.value("sheen", mat._Sheen);
        mat._SheenTint        = mj.value("sheenTint", mat._SheenTint);
        mat._Clearcoat        = mj.value("clearcoat", mat._Clearcoat);
        mat._ClearcoatGloss   = mj.value("clearcoatGloss", mat._ClearcoatGloss);
        mat._SpecTrans        = mj.value("specTrans", mat._SpecTrans);
        mat._IOR              = mj.value("ior", mat._IOR);
        mat._Opacity          = mj.value("opacity", mat._Opacity);
        mat._AlphaMode        = static_cast<AlphaMode>(mj.value("alphaMode", 0));
        mat._AlphaCutoff      = mj.value("alphaCutoff", mat._AlphaCutoff);
        mat._MediumColor      = JsonToVec3(mj.value("mediumColor", Json{}), mat._MediumColor);
        mat._MediumAnisotropy = mj.value("mediumAnisotropy", mat._MediumAnisotropy);
        mat._MediumType       = static_cast<MediumType>(mj.value("mediumType", 0));
        mat._MediumDensity    = mj.value("mediumDensity", mat._MediumDensity);
        mat._UseOrmOcclusion  = mj.value("useOrmOcclusion", mat._UseOrmOcclusion);
        mat._OcclusionStrength = mj.value("occlusionStrength", mat._OcclusionStrength);

        if ( mj.contains("baseColorTex") )         mat._BaseColorTex         = ioAssets.FindTexture(mj["baseColorTex"].get<std::string>());
        if ( mj.contains("metallicRoughnessTex") ) mat._MetallicRoughnessTex = ioAssets.FindTexture(mj["metallicRoughnessTex"].get<std::string>());
        if ( mj.contains("normalMapTex") )         mat._NormalMapTex         = ioAssets.FindTexture(mj["normalMapTex"].get<std::string>());
        if ( mj.contains("emissionMapTex") )       mat._EmissionMapTex       = ioAssets.FindTexture(mj["emissionMapTex"].get<std::string>());

        ioAssets.AddMaterial(std::move(mat), name);
      }
    }

    if ( assetsJson.contains("meshes") && assetsJson["meshes"].is_array() )
    {
      for ( const Json & mj : assetsJson["meshes"] )
      {
        const std::string key = mj.value("key", "");
        if ( !key.empty() && ioAssets.FindMesh(key).IsValid() )
          continue;
        if ( !key.empty() && Assets::GreyboxPrimitives::TryResolveProceduralUri(key, ioAssets) )
          continue;
        if ( !key.empty() && Assets::MeshSimplifier::TryResolveLodUri(key, ioAssets) )
          continue;
        Assets::Mesh mesh;
        mesh._Name       = mj.value("name", key);
        mesh._SourcePath = mj.value("sourcePath", "");
        ioAssets.AddMesh(std::move(mesh), key);
      }
    }

    if ( !iIsPrefab && assetsJson.contains("envMaps") && assetsJson["envMaps"].is_array() )
    {
      for ( const Json & ej : assetsJson["envMaps"] )
      {
        const std::string key     = ej.value("key", "");
        const std::string srcPath = ej.value("sourcePath", key);
        if ( !key.empty() && ioAssets.FindEnvMap(key).IsValid() )
          continue;
        if ( srcPath.empty() )
          continue;

        std::error_code ec;
        std::string resolvedEnvPath = srcPath;
        if ( !std::filesystem::exists(resolvedEnvPath, ec) )
        {
          const std::string repoCandidate = PathUtils::GetRepoPath(srcPath);
          if ( std::filesystem::exists(repoCandidate, ec) )
          {
            resolvedEnvPath = repoCandidate;
          }
          else
          {
            const std::string assetCandidate = PathUtils::GetAssetPath(srcPath);
            if ( std::filesystem::exists(assetCandidate, ec) )
              resolvedEnvPath = assetCandidate;
          }
        }

        RTRT::EnvMap loader;
        if ( loader.Load(resolvedEnvPath) && loader.IsInitialized() && loader.GetRawData() )
        {
          Assets::EnvMap env;
          env._Name        = ej.value("name", std::filesystem::path(srcPath).filename().string());
          env._SourcePath  = srcPath;
          env._Width       = loader.GetWidth();
          env._Height      = loader.GetHeight();
          env._TotalWeight = loader.GetTotalWeight();
          const size_t pxCount = static_cast<size_t>(env._Width) * static_cast<size_t>(env._Height);
          env._RawRGB.assign(loader.GetRawData(), loader.GetRawData() + pxCount * 3u);
          if ( loader.GetCDF() )
            env._CDF.assign(loader.GetCDF(), loader.GetCDF() + pxCount);

          const Core::EnvMapHandle h = ioAssets.AddEnvMap(std::move(env), key);
          ioAssets.MarkEnvMapDirty(h);
        }
      }
    }
  }

  // Pass 1: Create all entities and populate components
  struct PendingSkinLink
  {
    Core::EntityHandle    _Entity;
    Core::SkeletonHandle  _Skeleton;
    std::vector<uint64_t> _JointGuids;
  };

  struct PendingAnimatorLink
  {
    Core::EntityHandle              _Entity;
    AnimatorComponent               _Animator;
    std::vector<uint64_t>           _TargetGuids;
  };

  std::unordered_map<uint64_t, Core::EntityHandle> guidToEntity;
  std::vector<std::pair<Core::EntityHandle, uint64_t>> pendingParents;
  std::vector<PendingSkinLink> pendingSkins;
  std::vector<PendingAnimatorLink> pendingAnimators;
  Core::EntityHandle firstRoot = Core::EntityHandle::Invalid();
  uint64_t maxRestoredGuid = 0u;

  for ( const Json & ej : iRoot["entities"] )
  {
    const std::string name = ej.value("name", "");
    const uint64_t    guid = ej.value("guid", static_cast<uint64_t>(0u));
    const Core::EntityHandle entity = ioWorld.CreateEntity(name);

    if ( TagComponent * tag = ioWorld.GetTag(entity) )
    {
      tag->_Flags = ej.value("flags", static_cast<uint32_t>(EntityFlag_None));
      if ( !iIsPrefab && ( guid != 0u ) )
      {
        tag->_Guid = guid;
        maxRestoredGuid = std::max(maxRestoredGuid, guid);
      }
    }

    if ( guid != 0u )
      guidToEntity[guid] = entity;

    const uint64_t parentGuid = ej.value("parentGuid", static_cast<uint64_t>(0u));
    if ( parentGuid != 0u )
      pendingParents.emplace_back(entity, parentGuid);
    else if ( !firstRoot.IsValid() )
      firstRoot = entity;

    if ( ej.contains("transform") && ej["transform"].is_object() )
    {
      const Json & tj = ej["transform"];
      if ( TransformComponent * t = ioWorld.GetTransform(entity) )
      {
        t->_LocalPos   = JsonToVec3(tj.value("pos", Json{}), t->_LocalPos);
        t->_LocalRot   = JsonToVec4(tj.value("rot", Json{}), t->_LocalRot);
        t->_LocalScale = JsonToVec3(tj.value("scale", Json{}), t->_LocalScale);
        t->_Dirty      = true;
      }
    }

    if ( ej.contains("renderable") && ej["renderable"].is_object() )
    {
      const Json & rj = ej["renderable"];
      RenderableComponent rend;
      if ( rj.contains("meshKey") )
        rend._Mesh = ioAssets.FindMesh(rj["meshKey"].get<std::string>());
      if ( rj.contains("materialKey") )
        rend._Material = ioAssets.FindMaterial(rj["materialKey"].get<std::string>());
      rend._Visible        = rj.value("visible", true);
      rend._CastShadow     = rj.value("castShadow", true);
      rend._ReceivesDecals = rj.value("receivesDecals", true);
      rend._RayTraceMask   = rj.value("rayTraceMask", 0xFFu);
      rend._LayerMask      = rj.value("layerMask", 0xFFFFFFFFu);
      ioWorld.AddRenderable(entity, rend);
    }

    if ( ej.contains("skinInstance") && ej["skinInstance"].is_object() )
    {
      const Json & sj = ej["skinInstance"];
      PendingSkinLink link;
      link._Entity = entity;
      const std::string skelKey = sj.value("skeletonKey", "");
      if ( !skelKey.empty() )
      {
        link._Skeleton = ioAssets.FindSkeleton(skelKey);
        if ( !link._Skeleton.IsValid() )
        {
          for ( Core::SkeletonHandle sh : ioAssets.SkeletonHandles() )
          {
            const Assets::Skeleton * sk = ioAssets.GetSkeleton(sh);
            if ( sk && ( sk->_Name == skelKey ) )
            {
              link._Skeleton = sh;
              break;
            }
          }
        }
      }
      if ( sj.contains("jointGuids") && sj["jointGuids"].is_array() )
      {
        for ( const Json & jg : sj["jointGuids"] )
          link._JointGuids.push_back(jg.get<uint64_t>());
      }
      pendingSkins.push_back(std::move(link));
    }

    if ( ej.contains("animator") && ej["animator"].is_object() )
    {
      const Json & aj = ej["animator"];
      PendingAnimatorLink link;
      link._Entity = entity;
      const std::string clipKey = aj.value("clipKey", "");
      if ( !clipKey.empty() )
      {
        link._Animator._Clip = ioAssets.FindAnimClip(clipKey);
        if ( !link._Animator._Clip.IsValid() )
        {
          for ( Core::AnimClipHandle ch : ioAssets.AnimClipHandles() )
          {
            const Assets::AnimationClip * cl = ioAssets.GetAnimClip(ch);
            if ( cl && ( cl->_Name == clipKey ) )
            {
              link._Animator._Clip = ch;
              break;
            }
          }
        }
      }
      link._Animator._Time     = aj.value("time", 0.0f);
      link._Animator._Speed    = aj.value("speed", 1.0f);
      link._Animator._Playing  = aj.value("playing", false);
      link._Animator._Loop     = aj.value("loop", true);
      link._Animator._Finished = aj.value("finished", false);

      if ( aj.contains("targetGuids") && aj["targetGuids"].is_array() )
      {
        for ( const Json & tg : aj["targetGuids"] )
          link._TargetGuids.push_back(tg.get<uint64_t>());
      }
      if ( aj.contains("targetRestPoses") && aj["targetRestPoses"].is_array() )
      {
        for ( const Json & rj : aj["targetRestPoses"] )
        {
          AnimTargetRestPose rp;
          rp._LocalPos   = JsonToVec3(rj.value("pos", Json{}), rp._LocalPos);
          rp._LocalRot   = JsonToVec4(rj.value("rot", Json{}), rp._LocalRot);
          rp._LocalScale = JsonToVec3(rj.value("scale", Json{}), rp._LocalScale);
          link._Animator._TargetRestPoses.push_back(rp);
        }
      }
      pendingAnimators.push_back(std::move(link));
    }

    if ( ej.contains("light") && ej["light"].is_object() )
    {
      const Json & lj = ej["light"];
      LightComponent light;
      light._Type         = static_cast<LightType>(lj.value("type", static_cast<int>(LightType::SphereLight)));
      light._Emission     = JsonToVec3(lj.value("emission", Json{}), light._Emission);
      light._DirU         = JsonToVec3(lj.value("dirU", Json{}), light._DirU);
      light._DirV         = JsonToVec3(lj.value("dirV", Json{}), light._DirV);
      light._Intensity    = lj.value("intensity", light._Intensity);
      light._Radius       = lj.value("radius", light._Radius);
      light._ShadowRadius = lj.value("shadowRadius", light._ShadowRadius);
      light._Area         = lj.value("area", light._Area);
      light._CastShadow   = lj.value("castShadow", light._CastShadow);
      ioWorld.AddLight(entity, light);
    }

    if ( ej.contains("camera") && ej["camera"].is_object() )
    {
      const Json & cj = ej["camera"];
      CameraComponent cam;
      cam._FovY          = cj.value("fovY", cam._FovY);
      cam._Near          = cj.value("near", cam._Near);
      cam._Far           = cj.value("far", cam._Far);
      cam._OrbitDistance = cj.value("orbitDistance", cam._OrbitDistance);
      cam._Orthographic  = cj.value("orthographic", cam._Orthographic);
      cam._OrthoHeight   = cj.value("orthoHeight", cam._OrthoHeight);
      cam._Active        = cj.value("active", cam._Active);
      ioWorld.AddCamera(entity, cam);
    }

    if ( ej.contains("terrain") && ej["terrain"].is_object() )
    {
      const Json & tj = ej["terrain"];
      TerrainComponent terrain;
      if ( tj.contains("heightmapTex") )
        terrain._HeightmapTex = ioAssets.FindTexture(tj["heightmapTex"].get<std::string>());
      terrain._WorldSize      = JsonToVec2(tj.value("worldSize", Json{}), terrain._WorldSize);
      terrain._MaxHeight      = tj.value("maxHeight", terrain._MaxHeight);
      terrain._GridResolution = JsonToVec2i(tj.value("gridResolution", Json{}), terrain._GridResolution);
      if ( tj.contains("splatMaterials") && tj["splatMaterials"].is_array() )
      {
        for ( const Json & sm : tj["splatMaterials"] )
          terrain._SplatMaterials.push_back(ioAssets.FindMaterial(sm.get<std::string>()));
      }
      ioWorld.AddTerrain(entity, std::move(terrain));
    }

    if ( ej.contains("waterSurface") && ej["waterSurface"].is_object() )
    {
      const Json & wj = ej["waterSurface"];
      WaterSurfaceComponent water;
      water._ShallowColor = JsonToVec3(wj.value("shallowColor", Json{}), water._ShallowColor);
      water._DeepColor    = JsonToVec3(wj.value("deepColor", Json{}), water._DeepColor);
      water._Absorption   = JsonToVec3(wj.value("absorption", Json{}), water._Absorption);
      water._Roughness    = wj.value("roughness", water._Roughness);
      water._IOR          = wj.value("ior", water._IOR);
      water._PatchSize0   = wj.value("patchSize0", water._PatchSize0);
      water._PatchSize1   = wj.value("patchSize1", water._PatchSize1);
      ioWorld.AddWaterSurface(entity, water);
    }

    if ( ej.contains("skyAtmosphere") && ej["skyAtmosphere"].is_object() )
    {
      const Json & sj = ej["skyAtmosphere"];
      SkyAtmosphereComponent sky;
      SkyAtmosphereSettings & s = sky._Settings;
      s._Mode                   = static_cast<SkyMode>(sj.value("mode", static_cast<int>(s._Mode)));
      s._DriveSunLight          = sj.value("driveSunLight", s._DriveSunLight);
      s._UseDirectSunAngles     = sj.value("useDirectSunAngles", s._UseDirectSunAngles);
      s._TimeOfDayHours         = sj.value("timeOfDayHours", s._TimeOfDayHours);
      s._SunAzimuthDeg          = sj.value("sunAzimuthDeg", s._SunAzimuthDeg);
      s._LatitudeDeg            = sj.value("latitudeDeg", s._LatitudeDeg);
      s._DayCycleSpeed          = sj.value("dayCycleSpeed", s._DayCycleSpeed);
      s._DirectSunElevationDeg  = sj.value("directSunElevationDeg", s._DirectSunElevationDeg);
      s._DirectSunAzimuthDeg    = sj.value("directSunAzimuthDeg", s._DirectSunAzimuthDeg);
      s._SunIlluminance         = sj.value("sunIlluminance", s._SunIlluminance);
      s._SunTint                = JsonToVec3(sj.value("sunTint", Json{}), s._SunTint);
      s._SunAngularRadiusDeg    = sj.value("sunAngularRadiusDeg", s._SunAngularRadiusDeg);
      s._PlanetRadiusKm         = sj.value("planetRadiusKm", s._PlanetRadiusKm);
      s._AtmosphereHeightKm     = sj.value("atmosphereHeightKm", s._AtmosphereHeightKm);
      s._CameraAltitudeOffsetKm = sj.value("cameraAltitudeOffsetKm", s._CameraAltitudeOffsetKm);
      s._WorldUnitScaleKm       = sj.value("worldUnitScaleKm", s._WorldUnitScaleKm);
      s._GroundAlbedo           = JsonToVec3(sj.value("groundAlbedo", Json{}), s._GroundAlbedo);
      s._RayleighScattering     = JsonToVec3(sj.value("rayleighScattering", Json{}), s._RayleighScattering);
      s._RayleighScaleHeightKm  = sj.value("rayleighScaleHeightKm", s._RayleighScaleHeightKm);
      s._MieScattering          = JsonToVec3(sj.value("mieScattering", Json{}), s._MieScattering);
      s._MieAbsorption          = JsonToVec3(sj.value("mieAbsorption", Json{}), s._MieAbsorption);
      s._MieAnisotropy          = sj.value("mieAnisotropy", s._MieAnisotropy);
      s._MieScaleHeightKm       = sj.value("mieScaleHeightKm", s._MieScaleHeightKm);
      s._OzoneAbsorption        = JsonToVec3(sj.value("ozoneAbsorption", Json{}), s._OzoneAbsorption);
      s._OzoneCenterAltitudeKm  = sj.value("ozoneCenterAltitudeKm", s._OzoneCenterAltitudeKm);
      s._OzoneWidthKm           = sj.value("ozoneWidthKm", s._OzoneWidthKm);
      s._MultiScatteringFactor  = sj.value("multiScatteringFactor", s._MultiScatteringFactor);
      s._SkyLuminanceFactor     = sj.value("skyLuminanceFactor", s._SkyLuminanceFactor);
      s._AerialPerspectiveScale = sj.value("aerialPerspectiveScale", s._AerialPerspectiveScale);
      s._AerialPerspectiveMaxKm = sj.value("aerialPerspectiveMaxKm", s._AerialPerspectiveMaxKm);
      s._NightEnabled           = sj.value("nightEnabled", s._NightEnabled);
      s._MoonLightEnabled       = sj.value("moonLightEnabled", s._MoonLightEnabled);
      s._StarIntensity          = sj.value("starIntensity", s._StarIntensity);
      s._StarTwinkleSpeed       = sj.value("starTwinkleSpeed", s._StarTwinkleSpeed);
      s._MilkyWayIntensity      = sj.value("milkyWayIntensity", s._MilkyWayIntensity);
      s._MoonPhase              = sj.value("moonPhase", s._MoonPhase);
      s._MoonAngularRadiusDeg   = sj.value("moonAngularRadiusDeg", s._MoonAngularRadiusDeg);
      s._MoonLightIntensity     = sj.value("moonLightIntensity", s._MoonLightIntensity);
      s._MoonTint               = JsonToVec3(sj.value("moonTint", Json{}), s._MoonTint);
      s._CloudsEnabled          = sj.value("cloudsEnabled", s._CloudsEnabled);
      s._CloudCoverage          = sj.value("cloudCoverage", s._CloudCoverage);
      s._CloudDensity           = sj.value("cloudDensity", s._CloudDensity);
      s._CloudAltitudeKm        = sj.value("cloudAltitudeKm", s._CloudAltitudeKm);
      s._CloudScale             = sj.value("cloudScale", s._CloudScale);
      s._CloudWindSpeed         = sj.value("cloudWindSpeed", s._CloudWindSpeed);
      s._CloudWindDirectionDeg  = sj.value("cloudWindDirectionDeg", s._CloudWindDirectionDeg);
      s._CirrusCoverage         = sj.value("cirrusCoverage", s._CirrusCoverage);
      s._CloudShadowStrength    = sj.value("cloudShadowStrength", s._CloudShadowStrength);
      s._FogEnabled             = sj.value("fogEnabled", s._FogEnabled);
      s._FogDensity             = sj.value("fogDensity", s._FogDensity);
      s._FogHeightFalloff       = sj.value("fogHeightFalloff", s._FogHeightFalloff);
      s._FogBaseHeight          = sj.value("fogBaseHeight", s._FogBaseHeight);
      s._FogStartDistance       = sj.value("fogStartDistance", s._FogStartDistance);
      s._FogMaxOpacity          = sj.value("fogMaxOpacity", s._FogMaxOpacity);
      s._FogTint                = JsonToVec3(sj.value("fogTint", Json{}), s._FogTint);
      s._FogSunInscattering     = sj.value("fogSunInscattering", s._FogSunInscattering);
      s._SunShaftsEnabled       = sj.value("sunShaftsEnabled", s._SunShaftsEnabled);
      s._SunShaftIntensity      = sj.value("sunShaftIntensity", s._SunShaftIntensity);
      s._SunShaftDecay          = sj.value("sunShaftDecay", s._SunShaftDecay);
      s._SunShaftDensity        = sj.value("sunShaftDensity", s._SunShaftDensity);
      ioWorld.AddSkyAtmosphere(entity, sky);
    }

    if ( ej.contains("customComponents") && ej["customComponents"].is_object() )
    {
      for ( auto it = ej["customComponents"].begin(); it != ej["customComponents"].end(); ++it )
      {
        if ( !it.value().is_object() )
          continue;
        if ( IComponentPool * pool = ioWorld.FindCustomPoolByName(it.key()) )
        {
          const JsonArchiveReader reader(&it.value());
          pool->DeserializeEntity(entity, reader);
        }
      }
    }

    // Reconcile procedural GreyboxBrush geometry if present
    if ( ioWorld.HasComponent<GreyboxBrushComponent>(entity) )
    {
      const RenderableComponent * existingRend = ioWorld.GetRenderable(entity);
      if ( !existingRend || !existingRend->_Mesh.IsValid() || !existingRend->_Material.IsValid() )
        Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(ioWorld, ioAssets, entity);
    }

    // Reconcile LodGroupComponent mesh handles (including lod:// URIs)
    if ( LodGroupComponent * lod = ioWorld.GetComponent<LodGroupComponent>(entity) )
    {
      const uint32_t count = std::min(lod->_LevelCount, LodGroupComponent::kMaxLevels);
      for ( uint32_t i = 0u; i < count; ++i )
      {
        if ( lod->_MeshUris[i].empty() )
          continue;
        Core::MeshHandle h = ioAssets.FindMesh(lod->_MeshUris[i]);
        if ( !h.IsValid() )
          Assets::MeshSimplifier::TryResolveLodUri(lod->_MeshUris[i], ioAssets, &h);
        if ( !h.IsValid() )
        {
          Assets::GreyboxPrimitives::TryResolveProceduralUri(lod->_MeshUris[i], ioAssets);
          h = ioAssets.FindMesh(lod->_MeshUris[i]);
        }
        lod->_Meshes[i] = h;
      }
      ioWorld.MarkRenderableDirty(entity);
    }
  }

  if ( !iIsPrefab && ( maxRestoredGuid > 0u ) )
    ioWorld.EnsureMinNextGuid(maxRestoredGuid + 1u);

  // Pass 2: Wire parent-child hierarchy
  for ( const auto & [childEntity, parentGuid] : pendingParents )
  {
    auto it = guidToEntity.find(parentGuid);
    if ( it != guidToEntity.end() )
      ioWorld.SetParent(childEntity, it->second);
  }

  if ( iIsPrefab && firstRoot.IsValid() && iParentOverride.IsValid() )
    ioWorld.SetParent(firstRoot, iParentOverride);

  // Pass 3: Wire SkinInstanceComponent joint handles & AnimatorComponent target handles
  for ( const PendingSkinLink & link : pendingSkins )
  {
    SkinInstanceComponent skin;
    skin._Skeleton = link._Skeleton;
    skin._JointEntities.reserve(link._JointGuids.size());
    for ( uint64_t jGuid : link._JointGuids )
    {
      auto it = guidToEntity.find(jGuid);
      skin._JointEntities.push_back(( it != guidToEntity.end() ) ? it->second : Core::EntityHandle::Invalid());
    }
    ioWorld.AddSkinInstance(link._Entity, std::move(skin));
  }

  for ( PendingAnimatorLink & link : pendingAnimators )
  {
    link._Animator._TargetEntities.reserve(link._TargetGuids.size());
    for ( uint64_t tGuid : link._TargetGuids )
    {
      auto it = guidToEntity.find(tGuid);
      link._Animator._TargetEntities.push_back(( it != guidToEntity.end() ) ? it->second : Core::EntityHandle::Invalid());
    }
    ioWorld.AddAnimator(link._Entity, std::move(link._Animator));
  }

  ioWorld.UpdateTransformHierarchy();
  if ( !ioWorld.SkinInstances().Empty() )
    ioWorld.UpdateSkinning(ioAssets, false);
  return firstRoot;
}

std::vector<Core::EntityHandle> CollectPersistentWorldEntities( const EntityWorld & iWorld )
{
  std::vector<Core::EntityHandle> result;
  const std::vector<Core::EntityHandle> & all = iWorld.Tags().Handles();
  result.reserve(all.size());
  for ( Core::EntityHandle entity : all )
  {
    const TagComponent * tag = iWorld.GetTag(entity);
    if ( tag && ( ( tag->_Flags & EntityFlag_Transient ) != 0u ) )
      continue;
    result.push_back(entity);
  }
  return result;
}

} // namespace

// ----------------------------------------------------------------------------
// SaveWorld
// ----------------------------------------------------------------------------
bool Serializer::SaveWorld( const std::string & iFilePath,
                            const EntityWorld & iWorld,
                            const Assets::Registry & iAssets )
{
  const std::vector<Core::EntityHandle> entities = CollectPersistentWorldEntities(iWorld);
  const Json doc = SerializeEntityList(entities, iWorld, iAssets, false, Core::EntityHandle::Invalid());

  std::ofstream out(iFilePath);
  if ( !out.is_open() )
    return false;
  out << doc.dump(2) << std::endl;
  return out.good();
}

// ----------------------------------------------------------------------------
// LoadWorld
// ----------------------------------------------------------------------------
bool Serializer::LoadWorld( const std::string & iFilePath,
                            EntityWorld & oWorld,
                            Assets::Registry & ioAssets )
{
  std::string jsonText;
  if ( !Assets::Vfs::Get().ReadText(iFilePath, jsonText) )
    return false;

  Json doc;
  try
  {
    doc = Json::parse(jsonText);
  }
  catch ( const std::exception & e )
  {
    std::cerr << "World::Serializer : JSON parse error in " << iFilePath << ": " << e.what() << std::endl;
    return false;
  }

  oWorld.Clear();
  DeserializeEntities(doc, oWorld, ioAssets, false, Core::EntityHandle::Invalid());
  return true;
}

// ----------------------------------------------------------------------------
// SaveWorldToString / LoadWorldFromString
// ----------------------------------------------------------------------------
bool Serializer::SaveWorldToString( const EntityWorld & iWorld,
                                    const Assets::Registry & iAssets,
                                    std::string & oJsonString )
{
  const std::vector<Core::EntityHandle> entities = CollectPersistentWorldEntities(iWorld);
  const Json doc = SerializeEntityList(entities, iWorld, iAssets, false, Core::EntityHandle::Invalid());
  oJsonString = doc.dump();
  return !oJsonString.empty();
}

bool Serializer::LoadWorldFromString( const std::string & iJsonString,
                                      EntityWorld & oWorld,
                                      Assets::Registry & ioAssets )
{
  if ( iJsonString.empty() )
    return false;

  Json doc;
  try
  {
    doc = Json::parse(iJsonString);
  }
  catch ( const std::exception & e )
  {
    std::cerr << "World::Serializer : In-memory JSON parse error: " << e.what() << std::endl;
    return false;
  }

  oWorld.Clear();
  DeserializeEntities(doc, oWorld, ioAssets, false, Core::EntityHandle::Invalid());
  return true;
}

// ----------------------------------------------------------------------------
// SavePrefab
// ----------------------------------------------------------------------------
bool Serializer::SavePrefab( const std::string & iFilePath,
                             Core::EntityHandle iRootEntity,
                             const EntityWorld & iWorld,
                             const Assets::Registry & iAssets )
{
  if ( !iWorld.IsAlive(iRootEntity) )
    return false;

  std::vector<Core::EntityHandle> subtree;
  CollectSubtreeEntities(iRootEntity, iWorld, subtree);
  const Json doc = SerializeEntityList(subtree, iWorld, iAssets, true, iRootEntity);

  std::ofstream out(iFilePath);
  if ( !out.is_open() )
    return false;
  out << doc.dump(2) << std::endl;
  return out.good();
}

// ----------------------------------------------------------------------------
// InstantiatePrefab
// ----------------------------------------------------------------------------
Core::EntityHandle Serializer::InstantiatePrefab( const std::string & iFilePath,
                                                  EntityWorld & ioWorld,
                                                  Assets::Registry & ioAssets,
                                                  Core::EntityHandle iParent )
{
  std::string jsonText;
  if ( !Assets::Vfs::Get().ReadText(iFilePath, jsonText) )
    return Core::EntityHandle::Invalid();

  Json doc;
  try
  {
    doc = Json::parse(jsonText);
  }
  catch ( const std::exception & e )
  {
    std::cerr << "World::Serializer : Prefab JSON parse error in " << iFilePath << ": " << e.what() << std::endl;
    return Core::EntityHandle::Invalid();
  }

  return DeserializeEntities(doc, ioWorld, ioAssets, true, iParent);
}

// ----------------------------------------------------------------------------
// SavePrefabToString / InstantiatePrefabFromString
// ----------------------------------------------------------------------------
bool Serializer::SavePrefabToString( Core::EntityHandle iRootEntity,
                                     const EntityWorld & iWorld,
                                     const Assets::Registry & iAssets,
                                     std::string & oJsonString )
{
  if ( !iWorld.IsAlive(iRootEntity) )
    return false;

  std::vector<Core::EntityHandle> subtree;
  CollectSubtreeEntities(iRootEntity, iWorld, subtree);
  const Json doc = SerializeEntityList(subtree, iWorld, iAssets, true, iRootEntity);
  oJsonString = doc.dump();
  return !oJsonString.empty();
}

Core::EntityHandle Serializer::InstantiatePrefabFromString( const std::string & iJsonString,
                                                            EntityWorld & ioWorld,
                                                            Assets::Registry & ioAssets,
                                                            Core::EntityHandle iParent )
{
  if ( iJsonString.empty() )
    return Core::EntityHandle::Invalid();

  Json doc;
  try
  {
    doc = Json::parse(iJsonString);
  }
  catch ( const std::exception & e )
  {
    std::cerr << "World::Serializer : In-memory prefab JSON parse error: " << e.what() << std::endl;
    return Core::EntityHandle::Invalid();
  }

  return DeserializeEntities(doc, ioWorld, ioAssets, true, iParent);
}

} // namespace RTRT::World
