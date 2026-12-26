#include <RTRT/Assets/AnimMetadata.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <iostream>

namespace RTRT::Assets
{

namespace
{

using Json = nlohmann::json;

Json Vec3ToJson( const Vec3 & iV ) { return Json::array({ iV.x, iV.y, iV.z }); }
Json Vec4ToJson( const Vec4 & iV ) { return Json::array({ iV.x, iV.y, iV.z, iV.w }); }

Vec3 JsonToVec3( const Json & iJ, const Vec3 & iDefault )
{
  if ( !iJ.is_array() || ( iJ.size() < 3u ) )
    return iDefault;
  return Vec3(iJ[0].get<float>(), iJ[1].get<float>(), iJ[2].get<float>());
}

Vec4 JsonToVec4( const Json & iJ, const Vec4 & iDefault )
{
  if ( !iJ.is_array() || ( iJ.size() < 4u ) )
    return iDefault;
  return Vec4(iJ[0].get<float>(), iJ[1].get<float>(), iJ[2].get<float>(), iJ[3].get<float>());
}

Skeleton * FindSkeletonByName( Registry & ioAssets, const std::string & iName )
{
  for ( Core::SkeletonHandle h : ioAssets.SkeletonHandles() )
  {
    Skeleton * s = ioAssets.GetSkeleton(h);
    if ( s && ( iName.empty() || ( s->_Name == iName ) ) )
      return s;
  }
  return nullptr;
}

AnimationClip * FindClipByName( Registry & ioAssets, const std::string & iName )
{
  for ( Core::AnimClipHandle h : ioAssets.AnimClipHandles() )
  {
    AnimationClip * c = ioAssets.GetAnimClip(h);
    if ( c && ( c->_Name == iName ) )
      return c;
  }
  return nullptr;
}

} // namespace

// ----------------------------------------------------------------------------
// SaveToString / LoadFromString
// ----------------------------------------------------------------------------
bool AnimMetadata::SaveToString( const Registry & iAssets,
                                 const std::vector<Core::SkeletonHandle> & iSkeletons,
                                 const std::vector<Core::AnimClipHandle> & iClips,
                                 std::string & oJsonString )
{
  Json root;
  root["version"] = 1;

  Json skeletonsJson = Json::array();
  for ( Core::SkeletonHandle sh : iSkeletons )
  {
    const Skeleton * skel = iAssets.GetSkeleton(sh);
    if ( !skel )
      continue;

    Json sj;
    sj["name"] = skel->_Name;
    Json socks = Json::array();
    for ( const SkeletonSocket & sock : skel->_Sockets )
    {
      socks.push_back({
        { "name",       sock._Name                },
        { "jointName",  sock._JointName           },
        { "jointIndex", sock._JointIndex          },
        { "localPos",   Vec3ToJson(sock._LocalPos)   },
        { "localRot",   Vec4ToJson(sock._LocalRot)   },
        { "localScale", Vec3ToJson(sock._LocalScale) }
      });
    }
    sj["sockets"] = std::move(socks);
    skeletonsJson.push_back(std::move(sj));
  }
  root["skeletons"] = std::move(skeletonsJson);

  Json clipsJson = Json::array();
  for ( Core::AnimClipHandle ch : iClips )
  {
    const AnimationClip * clip = iAssets.GetAnimClip(ch);
    if ( !clip )
      continue;

    Json cj;
    cj["name"] = clip->_Name;
    Json evs   = Json::array();
    for ( const AnimEvent & ev : clip->_Events )
    {
      evs.push_back({
        { "normalizedTime", ev._NormalizedTime },
        { "eventName",      ev._EventName      }
      });
    }
    cj["events"] = std::move(evs);
    clipsJson.push_back(std::move(cj));
  }
  root["clips"] = std::move(clipsJson);

  oJsonString = root.dump(2);
  return !oJsonString.empty();
}

bool AnimMetadata::LoadFromString( const std::string & iJsonString,
                                   Registry & ioAssets )
{
  if ( iJsonString.empty() )
    return false;

  Json root;
  try
  {
    root = Json::parse(iJsonString);
  }
  catch ( const std::exception & e )
  {
    std::cerr << "Assets::AnimMetadata : JSON parse error: " << e.what() << std::endl;
    return false;
  }

  if ( !root.is_object() )
    return false;

  if ( root.contains("skeletons") && root["skeletons"].is_array() )
  {
    for ( const Json & sj : root["skeletons"] )
    {
      const std::string skelName = sj.value("name", "");
      Skeleton * skel = FindSkeletonByName(ioAssets, skelName);
      if ( !skel )
        continue;

      skel->_Sockets.clear();
      if ( sj.contains("sockets") && sj["sockets"].is_array() )
      {
        for ( const Json & sockJ : sj["sockets"] )
        {
          SkeletonSocket sock;
          sock._Name       = sockJ.value("name", "");
          sock._JointName  = sockJ.value("jointName", "");
          sock._JointIndex = sockJ.value("jointIndex", -1);
          sock._LocalPos   = JsonToVec3(sockJ.value("localPos", Json{}), sock._LocalPos);
          sock._LocalRot   = JsonToVec4(sockJ.value("localRot", Json{}), sock._LocalRot);
          sock._LocalScale = JsonToVec3(sockJ.value("localScale", Json{}), sock._LocalScale);

          if ( !sock._JointName.empty() )
          {
            const int resolved = skel->FindJointIndex(sock._JointName);
            if ( resolved >= 0 )
              sock._JointIndex = resolved;
          }
          skel->_Sockets.push_back(std::move(sock));
        }
      }
    }
  }

  if ( root.contains("clips") && root["clips"].is_array() )
  {
    for ( const Json & cj : root["clips"] )
    {
      const std::string clipName = cj.value("name", "");
      AnimationClip * clip = FindClipByName(ioAssets, clipName);
      if ( !clip )
        continue;

      clip->_Events.clear();
      if ( cj.contains("events") && cj["events"].is_array() )
      {
        for ( const Json & evJ : cj["events"] )
        {
          AnimEvent ev;
          ev._NormalizedTime = std::clamp(evJ.value("normalizedTime", 0.0f), 0.0f, 1.0f);
          ev._EventName      = evJ.value("eventName", "");
          if ( !ev._EventName.empty() )
            clip->_Events.push_back(std::move(ev));
        }
        std::sort(clip->_Events.begin(), clip->_Events.end(),
          []( const AnimEvent & iA, const AnimEvent & iB ) { return iA._NormalizedTime < iB._NormalizedTime; });
      }
    }
  }

  return true;
}

bool AnimMetadata::SaveSidecarFile( const std::string & iFilePath,
                                    const Registry & iAssets,
                                    const std::vector<Core::SkeletonHandle> & iSkeletons,
                                    const std::vector<Core::AnimClipHandle> & iClips )
{
  std::string jsonStr;
  if ( !SaveToString(iAssets, iSkeletons, iClips, jsonStr) )
    return false;

  std::ofstream out(iFilePath);
  if ( !out.is_open() )
    return false;
  out << jsonStr << std::endl;
  return out.good();
}

bool AnimMetadata::LoadSidecarFile( const std::string & iFilePath,
                                    Registry & ioAssets )
{
  std::ifstream in(iFilePath);
  if ( !in.is_open() )
    return false;

  std::string content(( std::istreambuf_iterator<char>(in) ), std::istreambuf_iterator<char>());
  return LoadFromString(content, ioAssets);
}

} // namespace RTRT::Assets
