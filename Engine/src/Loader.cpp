/*
  This is a modified version of the original code : https://github.com/knightcrawler25/GLSL-PathTracer
  already derived from: https://github.com/mmacklin/tinsel
*/

#if defined(_MSC_VER)
#pragma warning(disable : 4100) // unreferenced formal parameter
#endif

#include "Loader.h"
#include "Scene.h"
#include "Mesh.h"
#include "Primitive.h"
#include "Light.h"
#include "Camera.h"
#include "RenderSettings.h"
#include <map>
#include <vector>
#include <iostream>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem> // C++17
#include <sstream>
#include <fstream>
#include <set>

#include <glm/gtc/type_ptr.hpp>

#define TINYGLTF_IMPLEMENTATION
#include "tiny_gltf.h"
#include "tiny_obj_loader.h"

namespace fs = std::filesystem;

namespace RTRT
{

enum class State
{
  ExpectNewBlock,
  ExpectOpenBracket,
  ExpectClosingBracket,
};

// ----------------------------------------------------------------------------
// Helper functions
// ----------------------------------------------------------------------------
void Tokenize( std::string iStr, std::vector<std::string> & oTokens )
{
  oTokens.clear();

  //iStr.erase(std::remove(iStr.begin(), iStr.end(), '\t'), iStr.end());
  std::replace(iStr.begin(), iStr.end(), '\t', ' ');

  std::istringstream iss(iStr);
  {
    std::string token;
    while ( std::getline(iss, token, ' ') )
    {
      if ( token.size() )
        oTokens.push_back(token);
    }
  }
}

bool CompareChar( char iC1, char iC2 )
{
  if ( iC1 == iC2 )
    return true;
  else if ( std::toupper(iC1) == std::toupper(iC2) )
    return true;
  return false;
}

 // Case insensitive string comparison
bool IsEqual( const std::string & iStr1, const std::string & iStr2 )
{
  return ( ( iStr1.size() == iStr2.size() )
        && std::equal(iStr1.begin(), iStr1.end(), iStr2.begin(), &CompareChar) );
}

// ----------------------------------------------------------------------------
// Scene loader : SceneDiagnostics
// ----------------------------------------------------------------------------
class SceneDiagnostics
{
public:
  explicit SceneDiagnostics( const std::string & iFilename )
  : _Filename(iFilename)
  {
  }

  void Warn( int iLine, const std::string & iMessage )
  {
    Report(_Warnings, "warning", iLine, iMessage);
  }

  void Error( int iLine, const std::string & iMessage )
  {
    _HasErrors = true;
    Report(_Errors, "error", iLine, iMessage);
  }

  bool HasErrors() const { return _HasErrors; }

private:
  void Report( std::set<std::string> & ioMessages, const char * iSeverity, int iLine, const std::string & iMessage )
  {
    const std::string message = _Filename + ":" + std::to_string(iLine) + ": " + iMessage;
    if ( ioMessages.insert(message).second )
      std::cout << "Scene " << iSeverity << ": " << message << std::endl;
  }

  std::string _Filename;
  std::set<std::string> _Warnings;
  std::set<std::string> _Errors;
  bool _HasErrors = false;
};

// ----------------------------------------------------------------------------
// Scene loader : SceneBlockDiagnostics
// ----------------------------------------------------------------------------
class SceneBlockDiagnostics
{
public:
  SceneBlockDiagnostics( SceneDiagnostics & ioDiagnostics, const std::string & iBlockName, int iStartLine, bool iRecoverable )
  : _Diagnostics(ioDiagnostics)
  , _BlockName(iBlockName)
  , _Line(iStartLine)
  , _Recoverable(iRecoverable)
  {
  }

  void NextLine() { ++_Line; }
  void SetDirective( const std::string & iDirective )
  {
    _Directive = iDirective;
    _DirectiveLine = _Line;
  }

  void ExpectedArgumentCount( int iExpected, int iActual )
  {
    Error("'" + _Directive + "' expects " + std::to_string(iExpected) + " value" + ( 1 == iExpected ? "" : "s" )
      + ", but received " + std::to_string(iActual));
  }

  void InvalidValue( const std::string & iMessage )
  {
    Error("'" + _Directive + "' " + iMessage);
  }

  void ReportFailure( bool iFailed )
  {
    if ( !iFailed )
      return;

    if ( _HasDetailedError )
      return;

    std::string message = "invalid " + _BlockName + " block";
    if ( !_Directive.empty() )
      message += " near '" + _Directive + "'";

    const int line = 0 < _DirectiveLine ? _DirectiveLine : _Line;
    if ( _Recoverable )
      _Diagnostics.Warn(line, message + "; block is ignored");
    else
      _Diagnostics.Error(line, message);
  }

private:
  void Error( const std::string & iMessage )
  {
    _Diagnostics.Error(_Line, iMessage);
    _HasDetailedError = true;
  }

  SceneDiagnostics & _Diagnostics;
  std::string _BlockName;
  std::string _Directive;
  int _Line = 0;
  int _DirectiveLine = 0;
  bool _Recoverable = false;
  bool _HasDetailedError = false;
};

void ConsumeMalformedSceneBlock( std::ifstream & iStr, State & ioState, SceneBlockDiagnostics & ioDiagnostics )
{
  std::string line;
  while ( std::getline(iStr, line) )
  {
    ioDiagnostics.NextLine();
    std::vector<std::string> tokens;
    Tokenize(line, tokens);
    if ( !tokens.empty() && '}' == tokens[0][0] )
    {
      ioState = State::ExpectNewBlock;
      break;
    }
  }
}

// ----------------------------------------------------------------------------
// GLTF loader : GltfDiagnostics
// ----------------------------------------------------------------------------
class GltfDiagnostics
{
public:
  void Warn( const std::string & iMessage )
  {
    if ( _Warnings.insert(iMessage).second )
      std::cout << "GLTF warning: " << iMessage << std::endl;
  }

private:
  std::set<std::string> _Warnings;
};

// ----------------------------------------------------------------------------
// GLTF loader : IsValidIndex
// ----------------------------------------------------------------------------
bool IsValidIndex( int iIndex, size_t iCount )
{
  return ( iIndex >= 0 ) && ( iIndex < static_cast<int>(iCount) );
}

// ----------------------------------------------------------------------------
// GLTF loader : GetBufferData
// ----------------------------------------------------------------------------
bool GetBufferData( const tinygltf::Model & iModel, int iBufferViewIndex, size_t iOffset, size_t iSize, const uint8_t * & oData )
{
  if ( !IsValidIndex(iBufferViewIndex, iModel.bufferViews.size()) )
    return false;

  const tinygltf::BufferView & bufferView = iModel.bufferViews[iBufferViewIndex];
  if ( !IsValidIndex(bufferView.buffer, iModel.buffers.size()) )
    return false;

  const std::vector<unsigned char> & buffer = iModel.buffers[bufferView.buffer].data;
  if ( ( iOffset > bufferView.byteLength ) || ( iSize > ( bufferView.byteLength - iOffset ) ) )
    return false;
  const size_t begin = bufferView.byteOffset + iOffset;
  if ( ( begin > buffer.size() ) || ( iSize > ( buffer.size() - begin ) ) )
    return false;

  oData = buffer.data() + begin;
  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : ReadComponent
// ----------------------------------------------------------------------------
bool ReadComponent( const uint8_t * iData, int iComponentType, bool iNormalized, double & oValue )
{
  switch ( iComponentType )
  {
  case TINYGLTF_COMPONENT_TYPE_BYTE:
    { int8_t value; memcpy(&value, iData, sizeof(value)); oValue = iNormalized ? std::max(-1.0, value / 127.0) : value; return true; }
  case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:
    { uint8_t value; memcpy(&value, iData, sizeof(value)); oValue = iNormalized ? value / 255.0 : value; return true; }
  case TINYGLTF_COMPONENT_TYPE_SHORT:
    { int16_t value; memcpy(&value, iData, sizeof(value)); oValue = iNormalized ? std::max(-1.0, value / 32767.0) : value; return true; }
  case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT:
    { uint16_t value; memcpy(&value, iData, sizeof(value)); oValue = iNormalized ? value / 65535.0 : value; return true; }
  case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT:
    { uint32_t value; memcpy(&value, iData, sizeof(value)); oValue = iNormalized ? value / 4294967295.0 : value; return true; }
  case TINYGLTF_COMPONENT_TYPE_FLOAT:
    { float value; memcpy(&value, iData, sizeof(value)); oValue = value; return true; }
  default:
    return false;
  }
}

// ----------------------------------------------------------------------------
// GLTF loader : ReadAccessor
// ----------------------------------------------------------------------------
bool ReadAccessor( const tinygltf::Model & iModel, const tinygltf::Accessor & iAccessor, std::vector<double> & oValues )
{
  const int componentSize = tinygltf::GetComponentSizeInBytes(iAccessor.componentType);
  const int componentCount = tinygltf::GetNumComponentsInType(iAccessor.type);
  if ( ( componentSize <= 0 ) || ( componentCount <= 0 ) )
    return false;

  oValues.assign( iAccessor.count * componentCount, 0.0 );
  const size_t elementSize = static_cast<size_t>(componentSize * componentCount);
  if ( iAccessor.bufferView >= 0 )
  {
    if ( !IsValidIndex(iAccessor.bufferView, iModel.bufferViews.size()) )
      return false;
    const tinygltf::BufferView & bufferView = iModel.bufferViews[iAccessor.bufferView];
    const int stride = iAccessor.ByteStride(bufferView);
    if ( ( stride < static_cast<int>(elementSize) ) || ( 0 == iAccessor.count ) )
      return ( 0 == iAccessor.count );

    const uint8_t * data = nullptr;
    const size_t dataSize = iAccessor.byteOffset + static_cast<size_t>(stride) * ( iAccessor.count - 1 ) + elementSize;
    if ( !GetBufferData(iModel, iAccessor.bufferView, 0, dataSize, data) )
      return false;

    for ( size_t element = 0; element < iAccessor.count; ++element )
    {
      const uint8_t * source = data + iAccessor.byteOffset + static_cast<size_t>(stride) * element;
      for ( int component = 0; component < componentCount; ++component )
      {
        if ( !ReadComponent(source + component * componentSize, iAccessor.componentType, iAccessor.normalized, oValues[element * componentCount + component]) )
          return false;
      }
    }
  }
  else if ( !iAccessor.sparse.isSparse )
    return false;

  if ( !iAccessor.sparse.isSparse )
    return true;

  const tinygltf::Accessor::Sparse & sparse = iAccessor.sparse;
  if ( ( sparse.count < 0 ) || ( static_cast<size_t>(sparse.count) > iAccessor.count ) )
    return false;
  const int sparseIndexSize = tinygltf::GetComponentSizeInBytes(sparse.indices.componentType);
  if ( ( sparseIndexSize <= 0 )
    || ( ( sparse.indices.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE )
      && ( sparse.indices.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT )
      && ( sparse.indices.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT ) ) )
    return false;

  const uint8_t * sparseIndices = nullptr;
  const uint8_t * sparseValues = nullptr;
  if ( !GetBufferData(iModel, sparse.indices.bufferView, sparse.indices.byteOffset, static_cast<size_t>(sparse.count) * sparseIndexSize, sparseIndices)
    || !GetBufferData(iModel, sparse.values.bufferView, sparse.values.byteOffset, static_cast<size_t>(sparse.count) * elementSize, sparseValues) )
    return false;

  for ( int sparseElement = 0; sparseElement < sparse.count; ++sparseElement )
  {
    double sparseIndexValue = 0.0;
    if ( !ReadComponent(sparseIndices + sparseElement * sparseIndexSize, sparse.indices.componentType, false, sparseIndexValue) )
      return false;
    const size_t element = static_cast<size_t>(sparseIndexValue);
    if ( element >= iAccessor.count )
      return false;

    const uint8_t * source = sparseValues + static_cast<size_t>(sparseElement) * elementSize;
    for ( int component = 0; component < componentCount; ++component )
    {
      if ( !ReadComponent(source + component * componentSize, iAccessor.componentType, iAccessor.normalized, oValues[element * componentCount + component]) )
        return false;
    }
  }

  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : ReadVec3Accessor
// ----------------------------------------------------------------------------
bool ReadVec3Accessor( const tinygltf::Model & iModel, int iAccessorIndex, std::vector<Vec3> & oValues )
{
  if ( !IsValidIndex(iAccessorIndex, iModel.accessors.size()) )
    return false;
  const tinygltf::Accessor & accessor = iModel.accessors[iAccessorIndex];
  if ( TINYGLTF_TYPE_VEC3 != accessor.type )
    return false;

  std::vector<double> values;
  if ( !ReadAccessor(iModel, accessor, values) )
    return false;
  oValues.resize(accessor.count);
  for ( size_t i = 0; i < accessor.count; ++i )
    oValues[i] = Vec3( static_cast<float>(values[3 * i]), static_cast<float>(values[3 * i + 1]), static_cast<float>(values[3 * i + 2]) );
  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : ReadVec2Accessor
// ----------------------------------------------------------------------------
bool ReadVec2Accessor( const tinygltf::Model & iModel, int iAccessorIndex, std::vector<Vec2> & oValues )
{
  if ( !IsValidIndex(iAccessorIndex, iModel.accessors.size()) )
    return false;
  const tinygltf::Accessor & accessor = iModel.accessors[iAccessorIndex];
  if ( TINYGLTF_TYPE_VEC2 != accessor.type )
    return false;

  std::vector<double> values;
  if ( !ReadAccessor(iModel, accessor, values) )
    return false;
  oValues.resize(accessor.count);
  for ( size_t i = 0; i < accessor.count; ++i )
    oValues[i] = Vec2( static_cast<float>(values[2 * i]), static_cast<float>(values[2 * i + 1]) );
  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : ReadVec4Accessor
// ----------------------------------------------------------------------------
bool ReadVec4Accessor( const tinygltf::Model & iModel, int iAccessorIndex, std::vector<Vec4> & oValues )
{
  if ( !IsValidIndex(iAccessorIndex, iModel.accessors.size()) )
    return false;
  const tinygltf::Accessor & accessor = iModel.accessors[iAccessorIndex];
  if ( TINYGLTF_TYPE_VEC4 != accessor.type )
    return false;

  std::vector<double> values;
  if ( !ReadAccessor(iModel, accessor, values) )
    return false;
  oValues.resize(accessor.count);
  for ( size_t i = 0; i < accessor.count; ++i )
    oValues[i] = Vec4( static_cast<float>(values[4 * i]), static_cast<float>(values[4 * i + 1]), static_cast<float>(values[4 * i + 2]), static_cast<float>(values[4 * i + 3]) );
  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : ReadVec4iAccessor
// ----------------------------------------------------------------------------
bool ReadVec4iAccessor( const tinygltf::Model & iModel, int iAccessorIndex, std::vector<Vec4i> & oValues )
{
  if ( !IsValidIndex(iAccessorIndex, iModel.accessors.size()) )
    return false;
  const tinygltf::Accessor & accessor = iModel.accessors[iAccessorIndex];
  if ( TINYGLTF_TYPE_VEC4 != accessor.type )
    return false;

  std::vector<double> values;
  if ( !ReadAccessor(iModel, accessor, values) )
    return false;
  oValues.resize(accessor.count);
  for ( size_t i = 0; i < accessor.count; ++i )
    oValues[i] = Vec4i( static_cast<int>(values[4 * i]), static_cast<int>(values[4 * i + 1]), static_cast<int>(values[4 * i + 2]), static_cast<int>(values[4 * i + 3]) );
  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : ReadScalarFloatAccessor
// ----------------------------------------------------------------------------
bool ReadScalarFloatAccessor( const tinygltf::Model & iModel, int iAccessorIndex, std::vector<float> & oValues )
{
  if ( !IsValidIndex(iAccessorIndex, iModel.accessors.size()) )
    return false;
  const tinygltf::Accessor & accessor = iModel.accessors[iAccessorIndex];
  if ( TINYGLTF_TYPE_SCALAR != accessor.type )
    return false;

  std::vector<double> values;
  if ( !ReadAccessor(iModel, accessor, values) )
    return false;
  oValues.resize(accessor.count);
  for ( size_t i = 0; i < accessor.count; ++i )
    oValues[i] = static_cast<float>(values[i]);
  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : ReadMat4Accessor
// ----------------------------------------------------------------------------
bool ReadMat4Accessor( const tinygltf::Model & iModel, int iAccessorIndex, std::vector<Mat4x4> & oValues )
{
  if ( !IsValidIndex(iAccessorIndex, iModel.accessors.size()) )
    return false;
  const tinygltf::Accessor & accessor = iModel.accessors[iAccessorIndex];
  if ( TINYGLTF_TYPE_MAT4 != accessor.type )
    return false;

  std::vector<double> values;
  if ( !ReadAccessor(iModel, accessor, values) )
    return false;
  oValues.resize(accessor.count);
  for ( size_t i = 0; i < accessor.count; ++i )
  {
    Mat4x4 mat(1.0f);
    for ( int col = 0; col < 4; ++col )
      for ( int row = 0; row < 4; ++row )
        mat[col][row] = static_cast<float>(values[16 * i + 4 * col + row]);
    oValues[i] = mat;
  }
  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : ReadIndices
// ----------------------------------------------------------------------------
bool ReadIndices( const tinygltf::Model & iModel, int iAccessorIndex, size_t iVertexCount, std::vector<int> & oIndices )
{
  if ( !IsValidIndex(iAccessorIndex, iModel.accessors.size()) )
    return false;
  const tinygltf::Accessor & accessor = iModel.accessors[iAccessorIndex];
  if ( ( TINYGLTF_TYPE_SCALAR != accessor.type )
    || ( ( accessor.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE )
      && ( accessor.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT )
      && ( accessor.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT ) ) )
    return false;

  std::vector<double> values;
  if ( !ReadAccessor(iModel, accessor, values) )
    return false;
  oIndices.resize(accessor.count);
  for ( size_t i = 0; i < accessor.count; ++i )
  {
    if ( ( values[i] < 0.0 ) || ( values[i] >= static_cast<double>(iVertexCount) ) )
      return false;
    oIndices[i] = static_cast<int>(values[i]);
  }
  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : WarnTextureInfoLimitations
// ----------------------------------------------------------------------------
void WarnTextureInfoLimitations( const tinygltf::TextureInfo & iTextureInfo, GltfDiagnostics & ioDiagnostics )
{
  if ( iTextureInfo.texCoord > 0 )
    ioDiagnostics.Warn("non-zero texture coordinate sets are ignored");
  if ( iTextureInfo.extensions.find("KHR_texture_transform") != iTextureInfo.extensions.end() )
    ioDiagnostics.Warn("KHR_texture_transform is ignored");
}

// ----------------------------------------------------------------------------
// GLTF loader : GenerateNormals
// ----------------------------------------------------------------------------
void GenerateNormals( const std::vector<Vec3> & iVertices, const std::vector<int> & iIndices, std::vector<Vec3> & oNormals )
{
  oNormals.assign(iVertices.size(), Vec3(0.f));
  for ( size_t i = 0; i + 2 < iIndices.size(); i += 3 )
  {
    const int i0 = iIndices[i], i1 = iIndices[i + 1], i2 = iIndices[i + 2];
    const Vec3 normal = glm::cross(iVertices[i1] - iVertices[i0], iVertices[i2] - iVertices[i0]);
    oNormals[i0] += normal; oNormals[i1] += normal; oNormals[i2] += normal;
  }
  for ( Vec3 & normal : oNormals )
    normal = ( glm::dot(normal, normal) > 0.f ) ? glm::normalize(normal) : Vec3(0.f, 1.f, 0.f);
}

// ----------------------------------------------------------------------------
// GLTF loader : GetTextureName
// ----------------------------------------------------------------------------
void GetTextureName( const tinygltf::Model & iGltfModel, const tinygltf::Texture & iGltfTex, std::string & oTexName )
{
  oTexName = iGltfTex.name;

  if ( oTexName.empty() )
  {
    const tinygltf::Image & image = iGltfModel.images[iGltfTex.source];
    if ( !image.name.empty() )
      oTexName = image.name;
    else if ( !image.uri.empty() )
      oTexName = image.uri;
    else
      oTexName = "EmbeddedImage_" + std::to_string(iGltfTex.source);
  }
}

// ----------------------------------------------------------------------------
// GLTF loader : GetMaterialName
// ----------------------------------------------------------------------------
void GetMaterialName( const tinygltf::Model & iGltfModel, const tinygltf::Material & iGltfMat, int iIndMat, std::string & oMatName )
{
  oMatName = iGltfMat.name;

  if ( iGltfMat.name.empty() )
    oMatName = "Material_" + std::to_string( iIndMat );
}

// ----------------------------------------------------------------------------
// GLTF loader : GetMeshName
// ----------------------------------------------------------------------------
void GetMeshName( const tinygltf::Mesh & iGltfMesh, int iIndMesh, int iIndPrim, std::string& oMeshName )
{
  oMeshName = iGltfMesh.name;

  if ( oMeshName.empty() )
    oMeshName = "Mesh_" + std::to_string( iIndMesh );
  else
    oMeshName += "_Mesh" + std::to_string(iIndMesh);

  if ( iGltfMesh.primitives.size() > 1 )
  {
    oMeshName += "_Prim";
    oMeshName += std::to_string(iIndPrim);
  }
}

// ----------------------------------------------------------------------------
// GLTF loader : GetLocalTransfo
// ----------------------------------------------------------------------------
void GetLocalTransfo( const tinygltf::Node & iGltfNode, Mat4x4 & oLocalTransfoMat )
{
  if ( iGltfNode.matrix.size() > 0 )
  {
    oLocalTransfoMat = glm::make_mat4(iGltfNode.matrix.data());
  }
  else
  {
    Mat4x4 translate( 1.f ), rot( 1.f ), scale( 1.f );

    if ( iGltfNode.translation.size() > 0 )
    {
      translate = glm::translate(Mat4x4(1.f), Vec3(iGltfNode.translation[0], iGltfNode.translation[1], iGltfNode.translation[2]));
    }

    if ( iGltfNode.rotation.size() > 0 )
    {
      rot = MathUtil::QuatToMatrix( iGltfNode.rotation[0], iGltfNode.rotation[1], iGltfNode.rotation[2], iGltfNode.rotation[3] );
    }

    if ( iGltfNode.scale.size() > 0 )
    {
      scale = glm::scale(Mat4x4(1.f), Vec3(iGltfNode.scale[0], iGltfNode.scale[1], iGltfNode.scale[2]));
    }

    oLocalTransfoMat = translate * rot * scale;
  }
}

// ----------------------------------------------------------------------------
// GLTF loader : LoadTextures
// ----------------------------------------------------------------------------
bool LoadTextures( Scene & ioScene, tinygltf::Model & iGltfModel, GltfDiagnostics & ioDiagnostics )
{
  for ( const tinygltf::Texture & gltfTex : iGltfModel.textures )
  {
    if ( !IsValidIndex(gltfTex.source, iGltfModel.images.size()) )
      return false;
    tinygltf::Image & image = iGltfModel.images[gltfTex.source];

    std::string texName;
    GetTextureName(iGltfModel, gltfTex, texName);

    if ( image.image.data() && image.width && image.height && image.component )
      ioScene.AddTexture(texName, image.image.data(), image.width, image.height, image.component);
    else
      return false;

    if ( gltfTex.sampler >= 0 )
      ioDiagnostics.Warn("texture sampler settings are ignored");
  }

  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : LoadMaterials
// ----------------------------------------------------------------------------
bool LoadMaterials( Scene & ioScene, tinygltf::Model & iGltfModel, GltfDiagnostics & ioDiagnostics )
{
  bool ret = true;

  for ( size_t indMat = 0; indMat < iGltfModel.materials.size(); ++indMat )
  {
    const tinygltf::Material & gltfMaterial = iGltfModel.materials[indMat];

    const tinygltf::PbrMetallicRoughness & pbr = gltfMaterial.pbrMetallicRoughness;

    // Convert glTF material
    Material material;

    // Albedo
    material._Albedo = Vec3((float)pbr.baseColorFactor[0], (float)pbr.baseColorFactor[1], (float)pbr.baseColorFactor[2]);
    if ( pbr.baseColorTexture.index > -1 )
    {
      if ( !IsValidIndex(pbr.baseColorTexture.index, iGltfModel.textures.size()) )
        return false;
      const tinygltf::Texture & gltfTex = iGltfModel.textures[pbr.baseColorTexture.index];

      std::string texName;
      GetTextureName(iGltfModel, gltfTex, texName);

      material._BaseColorTexId = static_cast<float>(ioScene.FindTextureID(texName));
      if ( material._BaseColorTexId < 0 )
      {
        ret = false;
        break;
      }
    }

    // Opacity
    material._Opacity = (float)pbr.baseColorFactor[3];

    WarnTextureInfoLimitations(pbr.baseColorTexture, ioDiagnostics);

    // Alpha
    material._AlphaCutoff = (float)gltfMaterial.alphaCutoff;
    if ( !strcmp(gltfMaterial.alphaMode.c_str(), "OPAQUE") )
      material._AlphaMode = (float)AlphaMode::Opaque;
    else if (strcmp(gltfMaterial.alphaMode.c_str(), "BLEND") == 0)
      material._AlphaMode = (float)AlphaMode::Blend;
    else if (strcmp(gltfMaterial.alphaMode.c_str(), "MASK") == 0)
      material._AlphaMode = (float)AlphaMode::Mask;

    // Roughness and Metallic
    material._Roughness = MathUtil::Clamp((float)pbr.roughnessFactor, 0.f, 1.f);
    material._Metallic = (float)pbr.metallicFactor;
    if ( pbr.metallicRoughnessTexture.index > -1 )
    {
      if ( !IsValidIndex(pbr.metallicRoughnessTexture.index, iGltfModel.textures.size()) )
        return false;
      const tinygltf::Texture & gltfTex = iGltfModel.textures[pbr.metallicRoughnessTexture.index];

      std::string texName;
      GetTextureName(iGltfModel, gltfTex, texName);

      material._MetallicRoughnessTexID = static_cast<float>(ioScene.FindTextureID(texName));
      if ( material._MetallicRoughnessTexID < 0 )
      {
        ret = false;
        break;
      }
    }
    WarnTextureInfoLimitations(pbr.metallicRoughnessTexture, ioDiagnostics);

    // Normal Map
    if ( gltfMaterial.normalTexture.index > -1 )
    {
      if ( !IsValidIndex(gltfMaterial.normalTexture.index, iGltfModel.textures.size()) )
        return false;
      const tinygltf::Texture & gltfTex = iGltfModel.textures[gltfMaterial.normalTexture.index];

      std::string texName;
      GetTextureName(iGltfModel, gltfTex, texName);

      material._NormalMapTexID = static_cast<float>(ioScene.FindTextureID(texName));
      if ( material._NormalMapTexID < 0 )
      {
        ret = false;
        break;
      }
    }
    if ( gltfMaterial.normalTexture.texCoord > 0 )
      ioDiagnostics.Warn("non-zero texture coordinate sets are ignored");
    if ( gltfMaterial.normalTexture.extensions.find("KHR_texture_transform") != gltfMaterial.normalTexture.extensions.end() )
      ioDiagnostics.Warn("KHR_texture_transform is ignored");
    if ( ( gltfMaterial.normalTexture.index >= 0 ) && ( std::abs(gltfMaterial.normalTexture.scale - 1.0) > 0.0001 ) )
      ioDiagnostics.Warn("normal texture scale is ignored");

    // Emission
    material._Emission = Vec3((float)gltfMaterial.emissiveFactor[0], (float)gltfMaterial.emissiveFactor[1], (float)gltfMaterial.emissiveFactor[2]);
    if ( gltfMaterial.emissiveTexture.index > -1 )
    {
      if ( !IsValidIndex(gltfMaterial.emissiveTexture.index, iGltfModel.textures.size()) )
        return false;
      const tinygltf::Texture & gltfTex = iGltfModel.textures[gltfMaterial.emissiveTexture.index];

      std::string texName;
      GetTextureName(iGltfModel, gltfTex, texName);

      material._EmissionMapTexID = static_cast<float>(ioScene.FindTextureID(texName));
      if ( material._EmissionMapTexID < 0 )
      {
        ret = false;
        break;
      }
    }
    WarnTextureInfoLimitations(gltfMaterial.emissiveTexture, ioDiagnostics);

    // KHR_materials_transmission
    if ( gltfMaterial.extensions.find("KHR_materials_transmission") != gltfMaterial.extensions.end() )
    {
      const auto & ext = gltfMaterial.extensions.find("KHR_materials_transmission") -> second;
      if ( ext.Has("transmissionFactor") )
        material._SpecTrans = (float)(ext.Get("transmissionFactor").Get<double>());
    }

    const auto emissiveStrength = gltfMaterial.extensions.find("KHR_materials_emissive_strength");
    if ( emissiveStrength != gltfMaterial.extensions.end() && emissiveStrength -> second.Has("emissiveStrength") )
      material._Emission *= static_cast<float>(emissiveStrength -> second.Get("emissiveStrength").Get<double>());

    const auto ior = gltfMaterial.extensions.find("KHR_materials_ior");
    if ( ior != gltfMaterial.extensions.end() && ior -> second.Has("ior") )
      material._IOR = static_cast<float>(ior -> second.Get("ior").Get<double>());

    const auto clearcoat = gltfMaterial.extensions.find("KHR_materials_clearcoat");
    if ( clearcoat != gltfMaterial.extensions.end() )
    {
      if ( clearcoat -> second.Has("clearcoatFactor") )
        material._Clearcoat = static_cast<float>(clearcoat -> second.Get("clearcoatFactor").Get<double>());
      if ( clearcoat -> second.Has("clearcoatRoughnessFactor") )
        material._ClearcoatGloss = 1.f - static_cast<float>(clearcoat -> second.Get("clearcoatRoughnessFactor").Get<double>());
    }

    if ( gltfMaterial.occlusionTexture.index >= 0 )
      ioDiagnostics.Warn("occlusion textures are ignored");
    if ( gltfMaterial.doubleSided )
      ioDiagnostics.Warn("double-sided material semantics are ignored");
    for ( const auto & extension : gltfMaterial.extensions )
    {
      if ( ( "KHR_materials_transmission" != extension.first )
        && ( "KHR_materials_emissive_strength" != extension.first )
        && ( "KHR_materials_ior" != extension.first )
        && ( "KHR_materials_clearcoat" != extension.first ) )
        ioDiagnostics.Warn("material extension '" + extension.first + "' is ignored");
    }
    if ( ( gltfMaterial.extensions.find("KHR_materials_transmission") != gltfMaterial.extensions.end() )
      && gltfMaterial.extensions.find("KHR_materials_transmission") -> second.Has("transmissionTexture") )
      ioDiagnostics.Warn("transmission textures are ignored");
    if ( ( clearcoat != gltfMaterial.extensions.end() )
      && ( clearcoat -> second.Has("clearcoatTexture") || clearcoat -> second.Has("clearcoatRoughnessTexture") || clearcoat -> second.Has("clearcoatNormalTexture") ) )
      ioDiagnostics.Warn("clearcoat textures are ignored");

    std::string matName;
    GetMaterialName(iGltfModel, gltfMaterial, static_cast<int>(indMat), matName);

    ioScene.AddMaterial(material, matName);
  }

  if ( ret && ( ioScene.FindMaterialID("Default Material") < 0 ) )
  {
    Material defaultMat;
    ioScene.AddMaterial(defaultMat, "Default Material");
  }

  return ret;
}

// ----------------------------------------------------------------------------
// GLTF loader : LoadMeshes
// ----------------------------------------------------------------------------
bool LoadMeshes( Scene & ioScene, tinygltf::Model & iGltfModel, GltfDiagnostics & ioDiagnostics )
{
  for ( size_t indMesh = 0; indMesh < iGltfModel.meshes.size(); ++indMesh )
  {
    tinygltf::Mesh & gltfMesh = iGltfModel.meshes[indMesh];
    if ( !gltfMesh.primitives.empty() && !gltfMesh.weights.empty() )
      ioDiagnostics.Warn("morph target weights are ignored");

    for ( size_t indPrim = 0; indPrim < gltfMesh.primitives.size(); ++indPrim )
    {
      tinygltf::Primitive & prim = gltfMesh.primitives[indPrim];
      const int mode = ( prim.mode >= 0 ) ? prim.mode : TINYGLTF_MODE_TRIANGLES;
      if ( ( TINYGLTF_MODE_POINTS == mode ) || ( TINYGLTF_MODE_LINE == mode ) || ( TINYGLTF_MODE_LINE_LOOP == mode ) || ( TINYGLTF_MODE_LINE_STRIP == mode ) )
      {
        ioDiagnostics.Warn("point and line primitives are ignored");
        continue;
      }
      if ( ( TINYGLTF_MODE_TRIANGLES != mode ) && ( TINYGLTF_MODE_TRIANGLE_STRIP != mode ) && ( TINYGLTF_MODE_TRIANGLE_FAN != mode ) )
        return false;

      const auto positionIt = prim.attributes.find("POSITION");
      if ( positionIt == prim.attributes.end() ) return false;
      std::vector<Vec3> vertices;
      if ( !ReadVec3Accessor(iGltfModel, positionIt -> second, vertices) || vertices.empty() )
        return false;
      std::vector<int> sourceIndices;
      if ( prim.indices >= 0 )
      {
        if ( !ReadIndices(iGltfModel, prim.indices, vertices.size(), sourceIndices) )
          return false;
      }
      else
      {
        sourceIndices.resize(vertices.size());
        for ( size_t i = 0; i < vertices.size(); ++i ) sourceIndices[i] = static_cast<int>(i);
      }

      std::vector<int> triangleIndices;
      if ( TINYGLTF_MODE_TRIANGLES == mode )
      {
        if ( 0 != ( sourceIndices.size() % 3 ) ) return false;
        triangleIndices = sourceIndices;
      }
      else if ( sourceIndices.size() >= 3 )
      {
        for ( size_t i = 2; i < sourceIndices.size(); ++i )
        {
          if ( TINYGLTF_MODE_TRIANGLE_FAN == mode )
          {
            triangleIndices.push_back(sourceIndices[0]); triangleIndices.push_back(sourceIndices[i - 1]); triangleIndices.push_back(sourceIndices[i]);
          }
          else if ( 0 == ( i % 2 ) )
          {
            triangleIndices.push_back(sourceIndices[i - 2]); triangleIndices.push_back(sourceIndices[i - 1]); triangleIndices.push_back(sourceIndices[i]);
          }
          else
          {
            triangleIndices.push_back(sourceIndices[i - 1]); triangleIndices.push_back(sourceIndices[i - 2]); triangleIndices.push_back(sourceIndices[i]);
          }
        }
      }
      if ( triangleIndices.empty() ) return false;

      std::vector<Vec3> normals;
      const auto normalIt = prim.attributes.find("NORMAL");
      if ( normalIt != prim.attributes.end() )
      {
        if ( !ReadVec3Accessor(iGltfModel, normalIt -> second, normals) || ( normals.size() != vertices.size() ) ) return false;
      }
      else
      {
        ioDiagnostics.Warn("missing normals are generated");
        GenerateNormals(vertices, triangleIndices, normals);
      }

      std::vector<Vec2> uvs;
      const auto uvIt = prim.attributes.find("TEXCOORD_0");
      if ( ( uvIt != prim.attributes.end() ) && ( !ReadVec2Accessor(iGltfModel, uvIt -> second, uvs) || ( uvs.size() != vertices.size() ) ) ) return false;

      std::vector<Vec4i> joints;
      std::vector<Vec4>  weights;
      const auto jointsIt  = prim.attributes.find("JOINTS_0");
      const auto weightsIt = prim.attributes.find("WEIGHTS_0");
      if ( ( jointsIt != prim.attributes.end() ) && ( weightsIt != prim.attributes.end() ) )
      {
        if ( !ReadVec4iAccessor(iGltfModel, jointsIt -> second, joints) || ( joints.size() != vertices.size() ) )
          return false;
        if ( !ReadVec4Accessor(iGltfModel, weightsIt -> second, weights) || ( weights.size() != vertices.size() ) )
          return false;
      }
      else if ( ( jointsIt != prim.attributes.end() ) || ( weightsIt != prim.attributes.end() ) )
      {
        ioDiagnostics.Warn("incomplete skinning attributes (JOINTS_0 or WEIGHTS_0 missing)");
      }

      if ( ( prim.attributes.find("JOINTS_1") != prim.attributes.end() ) || ( prim.attributes.find("WEIGHTS_1") != prim.attributes.end() ) )
        ioDiagnostics.Warn("extra skinning attributes (JOINTS_1/WEIGHTS_1) are ignored");
      if ( prim.attributes.find("TANGENT") != prim.attributes.end() ) ioDiagnostics.Warn("tangent attributes are ignored");
      if ( !prim.targets.empty() ) ioDiagnostics.Warn("morph targets are ignored");

      std::vector<Vec3i> indices;
      indices.reserve(triangleIndices.size());
      for ( int index : triangleIndices ) indices.push_back(Vec3i(index));

      std::string meshName;
      GetMeshName( gltfMesh, static_cast<int>(indMesh), static_cast<int>(indPrim), meshName );
      Mesh * newMesh = new Mesh( meshName, vertices, normals, uvs, indices );
      if ( !joints.empty() && !weights.empty() )
      {
        newMesh -> SetJoints(std::move(joints));
        newMesh -> SetWeights(std::move(weights));
        newMesh -> InitializeSkinningBindPose();
      }
      if ( -1 == ioScene.AddMesh(newMesh) ) return false;
    }
  }
  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : LoadNodes
// ----------------------------------------------------------------------------
bool LoadNodes( Scene & ioScene, tinygltf::Model & iGltfModel, const Mat4x4 & iRootTransfoMat, size_t & oNodeOffset )
{
  oNodeOffset = ioScene.GetNodes().size();
  if ( iGltfModel.nodes.empty() )
    return true;

  const size_t nbGltfNodes = iGltfModel.nodes.size();
  std::vector<SceneNode> & sceneNodes = ioScene.GetNodes();
  sceneNodes.resize(oNodeOffset + 1 + nbGltfNodes);

  // Virtual root wrapper preserves iRootTransfoMat from .scene placements without clobbering glTF TRS
  SceneNode & rootNode = sceneNodes[oNodeOffset];
  rootNode._Name               = "__gltf_root__";
  rootNode._ParentIndex        = -1;
  rootNode._HasTRS             = false;
  rootNode._InitialLocalMatrix = iRootTransfoMat;
  rootNode._LocalTransform     = iRootTransfoMat;
  rootNode._GlobalTransform    = iRootTransfoMat;

  for ( size_t i = 0; i < nbGltfNodes; ++i )
  {
    const tinygltf::Node & gltfNode = iGltfModel.nodes[i];
    if ( ( !gltfNode.matrix.empty() && ( 16 != gltfNode.matrix.size() ) )
      || ( !gltfNode.translation.empty() && ( 3 != gltfNode.translation.size() ) )
      || ( !gltfNode.rotation.empty() && ( 4 != gltfNode.rotation.size() ) )
      || ( !gltfNode.scale.empty() && ( 3 != gltfNode.scale.size() ) ) )
      return false;

    SceneNode & node = sceneNodes[oNodeOffset + 1 + i];
    node._Name = gltfNode.name;

    if ( !gltfNode.matrix.empty() )
    {
      node._HasTRS             = false;
      node._InitialLocalMatrix = glm::make_mat4(gltfNode.matrix.data());
    }
    else
    {
      node._HasTRS = true;
      if ( gltfNode.translation.size() == 3 )
      {
        node._InitialTranslation = Vec3(static_cast<float>(gltfNode.translation[0]),
                                        static_cast<float>(gltfNode.translation[1]),
                                        static_cast<float>(gltfNode.translation[2]));
      }
      if ( gltfNode.rotation.size() == 4 )
      {
        node._InitialRotation = Vec4(static_cast<float>(gltfNode.rotation[0]),
                                     static_cast<float>(gltfNode.rotation[1]),
                                     static_cast<float>(gltfNode.rotation[2]),
                                     static_cast<float>(gltfNode.rotation[3]));
      }
      if ( gltfNode.scale.size() == 3 )
      {
        node._InitialScale = Vec3(static_cast<float>(gltfNode.scale[0]),
                                  static_cast<float>(gltfNode.scale[1]),
                                  static_cast<float>(gltfNode.scale[2]));
      }
    }

    node.ResetToInitialPose();
    if ( node._HasTRS )
      node._InitialLocalMatrix = node._LocalTransform;

    for ( int childIdx : gltfNode.children )
    {
      if ( !IsValidIndex(childIdx, nbGltfNodes) )
        return false;
      const int mappedChild = static_cast<int>(oNodeOffset) + 1 + childIdx;
      node._ChildrenIndices.push_back(mappedChild);
      sceneNodes[mappedChild]._ParentIndex = static_cast<int>(oNodeOffset) + 1 + static_cast<int>(i);
    }
  }

  // Attach top-level nodes (scene roots and any unparented skeleton roots) to the virtual root
  for ( size_t i = 0; i < nbGltfNodes; ++i )
  {
    const size_t nodeIdx = oNodeOffset + 1 + i;
    if ( sceneNodes[nodeIdx]._ParentIndex < 0 )
    {
      sceneNodes[nodeIdx]._ParentIndex = static_cast<int>(oNodeOffset);
      sceneNodes[oNodeOffset]._ChildrenIndices.push_back(static_cast<int>(nodeIdx));
    }
  }

  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : LoadSkins
// ----------------------------------------------------------------------------
bool LoadSkins( Scene & ioScene, const tinygltf::Model & iGltfModel, size_t iNodeOffset, size_t & oSkinOffset )
{
  oSkinOffset = ioScene.GetSkins().size();
  const size_t nbGltfNodes = iGltfModel.nodes.size();

  for ( size_t s = 0; s < iGltfModel.skins.size(); ++s )
  {
    const tinygltf::Skin & gltfSkin = iGltfModel.skins[s];
    Skin skin;
    skin._Name = gltfSkin.name.empty() ? ( "Skin_" + std::to_string(s) ) : gltfSkin.name;

    if ( gltfSkin.skeleton >= 0 )
    {
      if ( !IsValidIndex(gltfSkin.skeleton, nbGltfNodes) )
        return false;
      skin._SkeletonRootNode = static_cast<int>(iNodeOffset) + 1 + gltfSkin.skeleton;
    }

    skin._JointNodeIndices.reserve(gltfSkin.joints.size());
    for ( int jointIdx : gltfSkin.joints )
    {
      if ( !IsValidIndex(jointIdx, nbGltfNodes) )
        return false;
      skin._JointNodeIndices.push_back(static_cast<int>(iNodeOffset) + 1 + jointIdx);
    }

    if ( gltfSkin.inverseBindMatrices >= 0 )
    {
      if ( !ReadMat4Accessor(iGltfModel, gltfSkin.inverseBindMatrices, skin._InverseBindMatrices) )
        return false;
    }
    if ( skin._InverseBindMatrices.size() < skin._JointNodeIndices.size() )
      skin._InverseBindMatrices.resize(skin._JointNodeIndices.size(), Mat4x4(1.0f));

    ioScene.GetSkins().push_back(std::move(skin));
  }

  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : LoadAnimations
// ----------------------------------------------------------------------------
bool LoadAnimations( Scene & ioScene, const tinygltf::Model & iGltfModel, size_t iNodeOffset, GltfDiagnostics & ioDiagnostics )
{
  const size_t nbGltfNodes = iGltfModel.nodes.size();

  for ( size_t animIdx = 0; animIdx < iGltfModel.animations.size(); ++animIdx )
  {
    const tinygltf::Animation & gltfAnim = iGltfModel.animations[animIdx];
    AnimationClip clip;
    clip._Name = gltfAnim.name.empty() ? ( "Anim_" + std::to_string(animIdx) ) : gltfAnim.name;

    clip._Samplers.reserve(gltfAnim.samplers.size());
    for ( const tinygltf::AnimationSampler & gltfSampler : gltfAnim.samplers )
    {
      AnimationSampler sampler;
      if ( "STEP" == gltfSampler.interpolation )
        sampler._Interpolation = AnimationInterpolation::Step;
      else if ( "CUBICSPLINE" == gltfSampler.interpolation )
        sampler._Interpolation = AnimationInterpolation::CubicSpline;
      else
        sampler._Interpolation = AnimationInterpolation::Linear;

      if ( !ReadScalarFloatAccessor(iGltfModel, gltfSampler.input, sampler._InputTimes) )
        return false;

      if ( !IsValidIndex(gltfSampler.output, iGltfModel.accessors.size()) )
        return false;
      const tinygltf::Accessor & outAccessor = iGltfModel.accessors[gltfSampler.output];
      if ( TINYGLTF_TYPE_VEC3 == outAccessor.type )
      {
        std::vector<Vec3> vec3Vals;
        if ( !ReadVec3Accessor(iGltfModel, gltfSampler.output, vec3Vals) )
          return false;
        sampler._OutputValues.reserve(vec3Vals.size());
        for ( const Vec3 & v : vec3Vals )
          sampler._OutputValues.emplace_back(v, 0.0f);
      }
      else if ( TINYGLTF_TYPE_VEC4 == outAccessor.type )
      {
        if ( !ReadVec4Accessor(iGltfModel, gltfSampler.output, sampler._OutputValues) )
          return false;
      }
      else
      {
        // Scalar morph weight tracks or unsupported types: preserve empty/fallback
        std::vector<float> scalarVals;
        if ( ReadScalarFloatAccessor(iGltfModel, gltfSampler.output, scalarVals) )
        {
          sampler._OutputValues.reserve(scalarVals.size());
          for ( float sVal : scalarVals )
            sampler._OutputValues.emplace_back(sVal, 0.0f, 0.0f, 0.0f);
        }
      }

      clip._Samplers.push_back(std::move(sampler));
    }

    for ( const tinygltf::AnimationChannel & gltfChannel : gltfAnim.channels )
    {
      if ( ( gltfChannel.target_node < 0 ) || !IsValidIndex(gltfChannel.target_node, nbGltfNodes) )
        continue;
      if ( !IsValidIndex(gltfChannel.sampler, clip._Samplers.size()) )
        return false;

      AnimationChannel channel;
      channel._SamplerIndex    = gltfChannel.sampler;
      channel._TargetNodeIndex = static_cast<int>(iNodeOffset) + 1 + gltfChannel.target_node;

      if ( "translation" == gltfChannel.target_path )
        channel._Path = AnimationTargetPath::Translation;
      else if ( "rotation" == gltfChannel.target_path )
        channel._Path = AnimationTargetPath::Rotation;
      else if ( "scale" == gltfChannel.target_path )
        channel._Path = AnimationTargetPath::Scale;
      else
      {
        ioDiagnostics.Warn("morph target animations are ignored");
        continue;
      }

      clip._Channels.push_back(channel);
    }

    clip.ComputeDuration();
    ioScene.GetAnimations().push_back(std::move(clip));
  }

  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : TraverseNodes
// ----------------------------------------------------------------------------
bool TraverseNodes( Scene & ioScene, tinygltf::Model & iGltfModel, int iNodeIdx, size_t iNodeOffset, size_t iSkinOffset, const Mat4x4 & iParentTransfoMat, const RenderSettings & iRenderSettings, GltfDiagnostics & ioDiagnostics, std::set<int> & ioAncestors )
{
  if ( !IsValidIndex(iNodeIdx, iGltfModel.nodes.size()) || !ioAncestors.insert(iNodeIdx).second )
    return false;
  tinygltf::Node gltfNode = iGltfModel.nodes[iNodeIdx];

  if ( ( !gltfNode.matrix.empty() && ( 16 != gltfNode.matrix.size() ) )
    || ( !gltfNode.translation.empty() && ( 3 != gltfNode.translation.size() ) )
    || ( !gltfNode.rotation.empty() && ( 4 != gltfNode.rotation.size() ) )
    || ( !gltfNode.scale.empty() && ( 3 != gltfNode.scale.size() ) ) )
    return false;

  Mat4x4 localTransfoMat;
  GetLocalTransfo( gltfNode , localTransfoMat );

  Mat4x4 transfoMat = iParentTransfoMat * localTransfoMat;

  if ( gltfNode.mesh >= 0 )
  {
    if ( !IsValidIndex(gltfNode.mesh, iGltfModel.meshes.size()) ) return false;
    tinygltf::Mesh & gltfMesh = iGltfModel.meshes[gltfNode.mesh];

    for ( size_t indPrim = 0; indPrim < gltfMesh.primitives.size(); ++indPrim )
    {
      tinygltf::Primitive & prim = gltfMesh.primitives[indPrim];
      const int mode = ( prim.mode >= 0 ) ? prim.mode : TINYGLTF_MODE_TRIANGLES;
      if ( ( TINYGLTF_MODE_TRIANGLES != mode ) && ( TINYGLTF_MODE_TRIANGLE_STRIP != mode ) && ( TINYGLTF_MODE_TRIANGLE_FAN != mode ) )
        continue;

      std::string meshName;
      GetMeshName( gltfMesh, gltfNode.mesh, static_cast<int>(indPrim), meshName );

      int meshID = ioScene.FindMeshID( meshName );
      if ( meshID < 0 )
        continue;

      int matID = 0;
      if ( prim.material >= 0 )
      {
        if ( !IsValidIndex(prim.material, iGltfModel.materials.size()) ) return false;
        const tinygltf::Material & gltfMaterial = iGltfModel.materials[prim.material];

        std::string matName;
        GetMaterialName(iGltfModel, gltfMaterial, prim.material, matName);
        matID = ioScene.FindMaterialID( matName );
      }
      else
        matID = ioScene.FindMaterialID( "Default Material" );
      if ( matID < 0 )
        return false;

      std::string instanceName( gltfNode.name );
      instanceName += "_inst";
      instanceName += std::to_string(indPrim);

      MeshInstance instance( instanceName, meshID, matID, transfoMat );
      const int instIdx = ioScene.AddMeshInstance(instance);

      const size_t mappedNodeIdx = iNodeOffset + 1 + static_cast<size_t>(iNodeIdx);
      if ( mappedNodeIdx < ioScene.GetNodes().size() )
        ioScene.GetNodes()[mappedNodeIdx]._MeshInstanceIndices.push_back(instIdx);

      if ( gltfNode.skin >= 0 )
      {
        const size_t mappedSkinIdx = iSkinOffset + static_cast<size_t>(gltfNode.skin);
        if ( mappedNodeIdx < ioScene.GetNodes().size() )
          ioScene.GetNodes()[mappedNodeIdx]._SkinIndex = static_cast<int>(mappedSkinIdx);
        if ( ( meshID >= 0 ) && ( meshID < ioScene.GetNbMeshes() ) && ioScene.GetMeshes()[meshID] )
          ioScene.GetMeshes()[meshID] -> SetSkinIndex(static_cast<int>(mappedSkinIdx));
        if ( ( mappedSkinIdx < ioScene.GetSkins().size() ) && ( ioScene.GetSkins()[mappedSkinIdx]._OwnerNodeIndex < 0 ) )
          ioScene.GetSkins()[mappedSkinIdx]._OwnerNodeIndex = static_cast<int>(mappedNodeIdx);
      }
    }
  }

  if ( gltfNode.light >= 0 )
  {
    if ( !IsValidIndex(gltfNode.light, iGltfModel.lights.size()) ) return false;
    const tinygltf::Light & gltfLight = iGltfModel.lights[gltfNode.light];

    Light newLight;
    if ( gltfLight.color.size() >= 3 )
    {
      newLight._Emission = Vec3( static_cast<float>(gltfLight.color[0]),
                                 static_cast<float>(gltfLight.color[1]),
                                 static_cast<float>(gltfLight.color[2]) );
    }

    if ( "directional" == gltfLight.type )
    {
      // glTF lights emit along their local -Z axis. This renderer stores the
      // opposite, surface-to-light direction in _Pos for distant lights.
      newLight._Pos = glm::normalize( Vec3( transfoMat[2][0], transfoMat[2][1], transfoMat[2][2] ) );
      newLight._Type = (float)LightType::DistantLight;
      newLight._Area = 0.f;
      newLight._Radius = 0.f;
      newLight._Intensity = static_cast<float>(gltfLight.intensity);
    }
    else if ( ( "point" == gltfLight.type ) || ( "spot" == gltfLight.type ) )
    {
      // Point and spot lights are represented as small spherical emitters.
      // Spot cone and range are not supported by the renderer's Light type.
      const float radius = 0.1f;
      newLight._Pos = Vec3( transfoMat[3][0], transfoMat[3][1], transfoMat[3][2] );
      newLight._Radius = radius;
      newLight._Area = 4.f * static_cast<float>(M_PI) * radius * radius;
      newLight._Type = (float)LightType::SphereLight;
      newLight._Intensity = static_cast<float>(gltfLight.intensity) / ( static_cast<float>(M_PI) * radius * radius );
      if ( "spot" == gltfLight.type )
        ioDiagnostics.Warn("spot light cone and range are approximated as point lights");
    }
    else
      return false;

    ioScene.AddLight( newLight );
  }

  if ( gltfNode.camera >= 0 )
  {
    if ( !IsValidIndex(gltfNode.camera, iGltfModel.cameras.size()) ) return false;
    const tinygltf::Camera & curCam = iGltfModel.cameras[gltfNode.camera];
    if ( "perspective" == curCam.type )
    {
      float aspectRatio = static_cast<float>(curCam.perspective.aspectRatio);
      if ( aspectRatio <= 0.f )
      {
        if ( ( iRenderSettings._RenderResolution.x > 0 ) && ( iRenderSettings._RenderResolution.y > 0 ) )
          aspectRatio = static_cast<float>(iRenderSettings._RenderResolution.x) / iRenderSettings._RenderResolution.y;
        else
        {
          aspectRatio = 1.f;
          ioDiagnostics.Warn("camera aspect ratio is unavailable; using 1:1 to convert vertical FOV");
        }
      }
      const float fov = MathUtil::ToDegrees(2.f * atan(tan(static_cast<float>(curCam.perspective.yfov) * .5f) * aspectRatio));
      float focalDist = -1.f;
      float aperture = -1.f;
      float nearPlane = (float)curCam.perspective.znear;
      float farPlane = (float)curCam.perspective.zfar;

      Vec3 forward = { -transfoMat[2][0], -transfoMat[2][1], -transfoMat[2][2] };
      Vec3 pos = { transfoMat[3][0], transfoMat[3][1], transfoMat[3][2] };
      Vec3 lookAt = pos + forward;

      Camera newCamera( pos, lookAt, fov );
      if ( aperture >= 0 )
        newCamera.SetAperture( aperture );
      if ( focalDist >= 0 )
        newCamera.SetFocalDist( focalDist );

      if ( ( nearPlane > 0.f ) || ( farPlane > 0.f ) )
      {
        float nNear, nFar;
        newCamera.GetZNearFar( nNear, nFar );

        if ( nearPlane > 0.f )
          nNear = nearPlane;
        if ( farPlane > 0.f )
          nFar = farPlane;

        newCamera.SetZNearFar( nNear, nFar );
      }

      ioScene.SetCamera( newCamera );
    }
    else if ( "orthographic" == curCam.type )
    {
      Vec3 forward = { -transfoMat[2][0], -transfoMat[2][1], -transfoMat[2][2] };
      Vec3 pos = { transfoMat[3][0], transfoMat[3][1], transfoMat[3][2] };
      Camera newCamera( pos, pos + forward, 80.f );
      newCamera.SetProjection(CameraProjection::Orthographic);

      float height = 2.f * static_cast<float>(curCam.orthographic.ymag);
      if ( height <= 0.f )
      {
        height = 2.f * static_cast<float>(curCam.orthographic.xmag);
        ioDiagnostics.Warn("orthographic camera has no vertical magnification; using horizontal magnification as the view height");
      }
      newCamera.SetOrthographicHeight(height);

      const float nearPlane = static_cast<float>(curCam.orthographic.znear);
      const float farPlane = static_cast<float>(curCam.orthographic.zfar);
      if ( ( nearPlane > 0.f ) && ( farPlane > nearPlane ) )
        newCamera.SetZNearFar(nearPlane, farPlane);
      else
        ioDiagnostics.Warn("orthographic camera has an invalid clipping range; using default clipping planes");

      ioScene.SetCamera( newCamera );
    }
  }

  for ( size_t i = 0; i < gltfNode.children.size(); ++i )
  {
    if ( !TraverseNodes(ioScene, iGltfModel, gltfNode.children[i], iNodeOffset, iSkinOffset, transfoMat, iRenderSettings, ioDiagnostics, ioAncestors) )
      return false;
  }

  ioAncestors.erase(iNodeIdx);
  return true;
}

// ----------------------------------------------------------------------------
// GLTF loader : LoadInstances
// ----------------------------------------------------------------------------
bool LoadInstances( Scene & ioScene, tinygltf::Model & iGltfModel, size_t iNodeOffset, size_t iSkinOffset, const Mat4x4 & iTransfoMat, const RenderSettings & iRenderSettings, GltfDiagnostics & ioDiagnostics )
{
  if ( iGltfModel.scenes.empty() ) return false;
  const int sceneIndex = ( iGltfModel.defaultScene >= 0 ) ? iGltfModel.defaultScene : 0;
  if ( !IsValidIndex(sceneIndex, iGltfModel.scenes.size()) )
    return false;

  const tinygltf::Scene gltfScene = iGltfModel.scenes[sceneIndex];

  for ( int nodeIdx : gltfScene.nodes )
  {
    std::set<int> ancestors;
    if ( !TraverseNodes(ioScene, iGltfModel, nodeIdx, iNodeOffset, iSkinOffset, iTransfoMat, iRenderSettings, ioDiagnostics, ancestors) ) return false;
  }
  return true;
}

// ----------------------------------------------------------------------------
// OBJ loader : ObjDiagnostics
// ----------------------------------------------------------------------------
class ObjDiagnostics
{
public:
  void Warn( const std::string & iMessage )
  {
    if ( _Warnings.insert(iMessage).second )
      std::cout << "OBJ warning: " << iMessage << std::endl;
  }
private:
  std::set<std::string> _Warnings;
};

// ----------------------------------------------------------------------------
// OBJ loader : ObjSubmesh
// ----------------------------------------------------------------------------
struct ObjSubmesh
{
  std::string               _Name;
  int                       _MaterialIndex = -1;
  std::vector<Vec3>         _Vertices;
  std::vector<Vec3>         _Normals;
  std::vector<Vec2>         _UVs;
  std::vector<Vec3i>        _Indices;
  std::vector<int>          _SourceVertexIndices;
  std::vector<unsigned int> _SmoothingGroups;
};

// ----------------------------------------------------------------------------
// OBJ loader : LoadObjTexture
// ----------------------------------------------------------------------------
bool LoadObjTexture( Scene & ioScene, const fs::path & iDirectory, const std::string & iFilename, float & oTextureID, ObjDiagnostics & ioDiagnostics )
{
  if ( iFilename.empty() ) return true;
  const fs::path filepath = iDirectory / iFilename;
  const int textureID = ioScene.AddTexture(filepath.string());
  if ( textureID < 0 )
  {
    ioDiagnostics.Warn("unable to load MTL texture '" + filepath.string() + "'");
    return true;
  }
  oTextureID = static_cast<float>(textureID);
  return true;
}

// ----------------------------------------------------------------------------
// OBJ loader : AddObjMaterial
// ----------------------------------------------------------------------------
int AddObjMaterial( Scene & ioScene, const tinyobj::material_t & iObjMaterial, const fs::path & iDirectory, const std::string & iPrefix, ObjDiagnostics & ioDiagnostics )
{
  const std::string materialName = iPrefix + iObjMaterial.name;
  const int existingID = ioScene.FindMaterialID(materialName);
  if ( existingID >= 0 ) return existingID;

  Material material;
  material._Albedo = Vec3(iObjMaterial.diffuse[0], iObjMaterial.diffuse[1], iObjMaterial.diffuse[2]);
  material._Emission = Vec3(iObjMaterial.emission[0], iObjMaterial.emission[1], iObjMaterial.emission[2]);
  material._Opacity = MathUtil::Clamp(iObjMaterial.dissolve, 0.f, 1.f);
  material._AlphaMode = (float)(( material._Opacity < .999f ) ? AlphaMode::Blend : AlphaMode::Opaque);
  material._IOR = std::max(1.f, static_cast<float>(iObjMaterial.ior));
  material._Roughness = ( iObjMaterial.roughness > 0.f ) ? MathUtil::Clamp(iObjMaterial.roughness, 0.f, 1.f) : powf(2.f / std::max(2.f, static_cast<float>(iObjMaterial.shininess) + 2.f), 0.25f);
  material._Metallic = MathUtil::Clamp(iObjMaterial.metallic, 0.f, 1.f);

  LoadObjTexture(ioScene, iDirectory, iObjMaterial.diffuse_texname, material._BaseColorTexId, ioDiagnostics);
  LoadObjTexture(ioScene, iDirectory, iObjMaterial.emissive_texname, material._EmissionMapTexID, ioDiagnostics);
  const std::string normalMap = !iObjMaterial.normal_texname.empty() ? iObjMaterial.normal_texname : iObjMaterial.bump_texname;
  LoadObjTexture(ioScene, iDirectory, normalMap, material._NormalMapTexID, ioDiagnostics);

  if ( !iObjMaterial.specular_texname.empty() || !iObjMaterial.specular_highlight_texname.empty() || !iObjMaterial.reflection_texname.empty() )
    ioDiagnostics.Warn("specular and reflection maps are ignored");
  if ( !iObjMaterial.displacement_texname.empty() || !iObjMaterial.alpha_texname.empty() )
    ioDiagnostics.Warn("displacement and alpha maps are ignored");
  if ( !iObjMaterial.metallic_texname.empty() || !iObjMaterial.roughness_texname.empty() )
    ioDiagnostics.Warn("separate metallic and roughness maps are ignored");
  if ( !iObjMaterial.unknown_parameter.empty() )
    ioDiagnostics.Warn("unsupported MTL parameters are ignored");

  return ioScene.AddMaterial(material, materialName);
}

// ----------------------------------------------------------------------------
// OBJ loader : BuildObjSubmeshes
// ----------------------------------------------------------------------------
bool BuildObjSubmeshes( const std::string & iFilename, std::vector<tinyobj::material_t> & oMaterials, std::vector<ObjSubmesh> & oSubmeshes, ObjDiagnostics & ioDiagnostics )
{
  tinyobj::attrib_t attrib;
  std::vector<tinyobj::shape_t> shapes;
  std::string warning, error;
  const fs::path filepath = iFilename;
  const std::string baseDir = filepath.parent_path().string();
  if ( !tinyobj::LoadObj(&attrib, &shapes, &oMaterials, &warning, &error, iFilename.c_str(), baseDir.c_str(), true) )
  {
    std::cout << "OBJ error: " << error << std::endl;
    return false;
  }
  if ( !warning.empty() ) ioDiagnostics.Warn(warning);

  for ( size_t shapeIndex = 0; shapeIndex < shapes.size(); ++shapeIndex )
  {
    const tinyobj::mesh_t & shape = shapes[shapeIndex].mesh;
    std::map<int, ObjSubmesh> materialGroups;
    size_t indexOffset = 0;
    for ( size_t face = 0; face < shape.num_face_vertices.size(); ++face )
    {
      const int vertexCount = shape.num_face_vertices[face];
      const int materialIndex = ( face < shape.material_ids.size() ) ? shape.material_ids[face] : -1;
      if ( 3 != vertexCount )
      {
        ioDiagnostics.Warn("non-triangle faces are ignored");
        indexOffset += vertexCount;
        continue;
      }
      if ( ( materialIndex >= static_cast<int>(oMaterials.size()) ) || ( materialIndex < -1 ) ) return false;

      ObjSubmesh & submesh = materialGroups[materialIndex];
      submesh._MaterialIndex = materialIndex;
      const unsigned int smoothingGroup = ( face < shape.smoothing_group_ids.size() ) ? shape.smoothing_group_ids[face] : 0;
      submesh._SmoothingGroups.push_back(smoothingGroup);
      for ( int corner = 0; corner < 3; ++corner )
      {
        if ( ( indexOffset + corner ) >= shape.indices.size() )
          return false;
        const tinyobj::index_t & index = shape.indices[indexOffset + corner];
        if ( ( index.vertex_index < 0 ) || ( 3 * index.vertex_index + 2 >= static_cast<int>(attrib.vertices.size()) ) )
          return false;
        submesh._Vertices.emplace_back(attrib.vertices[3 * index.vertex_index], attrib.vertices[3 * index.vertex_index + 1], attrib.vertices[3 * index.vertex_index + 2]);
        const int vertexIndex = static_cast<int>(submesh._Vertices.size() - 1);
        submesh._SourceVertexIndices.push_back(index.vertex_index);

        int normalIndex = -1;
        if ( index.normal_index >= 0 )
        {
          if ( 3 * index.normal_index + 2 >= static_cast<int>(attrib.normals.size()) ) return false;
          submesh._Normals.emplace_back(attrib.normals[3 * index.normal_index], attrib.normals[3 * index.normal_index + 1], attrib.normals[3 * index.normal_index + 2]);
          normalIndex = static_cast<int>(submesh._Normals.size() - 1);
        }

        int uvIndex = -1;
        if ( index.texcoord_index >= 0 )
        {
          if ( 2 * index.texcoord_index + 1 >= static_cast<int>(attrib.texcoords.size()) ) return false;
          submesh._UVs.emplace_back(attrib.texcoords[2 * index.texcoord_index], 1.f - attrib.texcoords[2 * index.texcoord_index + 1]);
          uvIndex = static_cast<int>(submesh._UVs.size() - 1);
        }
        submesh._Indices.emplace_back(vertexIndex, normalIndex, uvIndex);
      }
      indexOffset += vertexCount;
    }

    for ( auto & group : materialGroups )
    {
      ObjSubmesh & submesh = group.second;
      if ( submesh._Indices.empty() )
        continue;

      bool missingNormals = false;
      for ( const Vec3i & index : submesh._Indices )
      {
        if ( index.y < 0 )
        {
          missingNormals = true;
          break;
        }
      }
      if ( missingNormals )
      {
        ioDiagnostics.Warn("missing OBJ normals are generated");
        std::map<std::pair<int, int>, Vec3> accumulatedNormals;
        for ( size_t i = 0; i + 2 < submesh._Indices.size(); i += 3 )
        {
          const Vec3 normal = glm::cross(submesh._Vertices[submesh._Indices[i + 1].x] - submesh._Vertices[submesh._Indices[i].x], submesh._Vertices[submesh._Indices[i + 2].x] - submesh._Vertices[submesh._Indices[i].x]);
          const unsigned int smoothingGroup = submesh._SmoothingGroups[i / 3];
          for ( int corner = 0; corner < 3; ++corner )
          {
            const int vertexIndex = submesh._Indices[i + corner].x;
            const int groupKey = ( smoothingGroup > 0 ) ? static_cast<int>(smoothingGroup) : -static_cast<int>(i / 3 + 1);
            accumulatedNormals[{ submesh._SourceVertexIndices[vertexIndex], groupKey }] += normal;
          }
        }
        submesh._Normals.clear();
        std::map<std::pair<int, int>, int> normalIndices;
        for ( const auto & normal : accumulatedNormals )
        {
          const Vec3 normalized = ( glm::dot(normal.second, normal.second) > 0.f ) ? glm::normalize(normal.second) : Vec3(0.f, 1.f, 0.f);
          normalIndices[normal.first] = static_cast<int>(submesh._Normals.size());
          submesh._Normals.push_back(normalized);
        }
        for ( size_t i = 0; i < submesh._Indices.size(); ++i )
        {
          const unsigned int smoothingGroup = submesh._SmoothingGroups[i / 3];
          const int groupKey = ( smoothingGroup > 0 ) ? static_cast<int>(smoothingGroup) : -static_cast<int>(i / 3 + 1);
          submesh._Indices[i].y = normalIndices[{ submesh._SourceVertexIndices[submesh._Indices[i].x], groupKey }];
        }
      }
      const std::string shapeName = shapes[shapeIndex].name.empty() ? ( "Shape_" + std::to_string(shapeIndex) ) : shapes[shapeIndex].name;
      const std::string materialName = ( group.first >= 0 ) ? oMaterials[group.first].name : "Default";
      submesh._Name = shapeName + "_" + materialName;
      oSubmeshes.push_back(std::move(submesh));
    }
  }

  return !oSubmeshes.empty();
}

// ----------------------------------------------------------------------------
// LoadFromOBJ
// ----------------------------------------------------------------------------
bool Loader::LoadFromOBJ(const std::string & iObjFilename, const Mat4x4 & iTransfoMat, Scene & ioScene, const std::string & iInstanceName, int iMaterialOverride)
{
  ObjDiagnostics diagnostics;
  std::vector<tinyobj::material_t> objMaterials;
  std::vector<ObjSubmesh> submeshes;
  if ( !BuildObjSubmeshes(iObjFilename, objMaterials, submeshes, diagnostics) )
    return false;

  if ( ioScene.FindMaterialID("Default Material") < 0 )
  {
    Material defaultMaterial;
    ioScene.AddMaterial(defaultMaterial, "Default Material");
  }

  const fs::path filepath = iObjFilename;
  const std::string materialPrefix = "OBJ_" + filepath.stem().string() + "_";
  std::vector<int> materialIDs(objMaterials.size(), -1);
  for ( size_t i = 0; i < objMaterials.size(); ++i )
    materialIDs[i] = AddObjMaterial(ioScene, objMaterials[i], filepath.parent_path(), materialPrefix, diagnostics);

  for ( size_t i = 0; i < submeshes.size(); ++i )
  {
    ObjSubmesh & submesh = submeshes[i];
    const std::string meshName = filepath.string() + "#" + submesh._Name;
    int meshID = ioScene.FindMeshID(meshName);
    if ( meshID < 0 )
    {
      Mesh * mesh = new Mesh(meshName, submesh._Vertices, submesh._Normals, submesh._UVs, submesh._Indices);
      meshID = ioScene.AddMesh(mesh);
      if ( meshID < 0 )
      { delete mesh; return false; }
    }
    int materialID = iMaterialOverride;
    if ( materialID < 0 )
      materialID = ( submesh._MaterialIndex >= 0 ) ? materialIDs[submesh._MaterialIndex] : ioScene.FindMaterialID("Default Material");
    if ( materialID < 0 )
      return false;
    const std::string instanceName = iInstanceName.empty() ? ( filepath.filename().string() + "_" + submesh._Name ) : ( iInstanceName + "_" + submesh._Name );
    MeshInstance instance(instanceName, meshID, materialID, iTransfoMat);
    ioScene.AddMeshInstance(instance);
  }
  return true;
}

// ----------------------------------------------------------------------------
// LoadScene
// ----------------------------------------------------------------------------
bool Loader::LoadScene(const std::string & iFilename, Scene & oScene, RenderSettings & oRenderSettings)
{
  fs::path filepath = iFilename;

  if ( ".scene" == filepath.extension() )
    return Loader::LoadFromSceneFile(iFilename, oScene, oRenderSettings);
  else if ( ".gltf" == filepath.extension() )
    return Loader::LoadFromGLTF(iFilename, Mat4x4{1.f}, oScene, oRenderSettings);
  else if ( ".glb" == filepath.extension() )
    return Loader::LoadFromGLTF(iFilename, Mat4x4{ 1.f }, oScene, oRenderSettings, true);
  else if ( ".obj" == filepath.extension() )
    return Loader::LoadFromOBJ(iFilename, Mat4x4{ 1.f }, oScene);

  return false;
}

// ----------------------------------------------------------------------------
// LoadFromSceneFile
// ----------------------------------------------------------------------------
bool Loader::LoadFromSceneFile(const std::string & iFilename, Scene & oScene, RenderSettings & oRenderSettings )
{
  fs::path filepath = iFilename;
  filepath.remove_filename();
  std::string path = filepath.string();

  std::ifstream file(iFilename);

  if ( !file.is_open() )
  {
    printf("Loader : Couldn't open %s for reading\n", iFilename.c_str());
    return false;
  }

  printf("Loading Scene...\n");

  SceneDiagnostics diagnostics(iFilename);

  std::string line;
  int lineNumber = 0;
  while( std::getline( file, line ) )
  {
    ++lineNumber;
    std::vector<std::string> tokens;
    Tokenize(line, tokens);
    int nbTokens = static_cast<int>(tokens.size());
    if ( !nbTokens || ( '#' == tokens[0][0] ) )
      continue;

    if ( '}' == tokens[0][0] )
    {
      diagnostics.Error(lineNumber, "unexpected closing bracket");
      continue;
    }

    if ( ( 2 == nbTokens ) && ( IsEqual("material", tokens[0]) ) )
    {
      std::cout << "New material : " << tokens[1] << std::endl;
      try
      {
        Loader::ParseMaterial(file, path, tokens[1], oScene, diagnostics, lineNumber);
      }
      catch ( const std::exception & error )
      {
        diagnostics.Error(lineNumber, "unable to parse material block '" + tokens[1] + "': " + error.what());
      }
    }
    else if ( IsEqual("mesh", tokens[0]) )
    {
      std::cout << "New mesh" << std::endl;
      try
      {
        Loader::ParseMeshData(file, path, oScene, diagnostics, lineNumber);
      }
      catch ( const std::exception & error )
      {
        diagnostics.Warn(lineNumber, "mesh block was skipped: " + std::string(error.what()));
      }
    }
    else if ( IsEqual("sphere", tokens[0]) )
    {
      std::cout << "New sphere" << std::endl;
      try
      {
        Loader::ParseSphere(file, oScene, diagnostics, lineNumber);
      }
      catch ( const std::exception & error )
      {
        diagnostics.Error(lineNumber, "unable to parse sphere block: " + std::string(error.what()));
      }
    }
    else if ( IsEqual("box", tokens[0]) )
    {
      std::cout << "New box" << std::endl;
      try
      {
        Loader::ParseBox(file, oScene, diagnostics, lineNumber);
      }
      catch ( const std::exception & error )
      {
        diagnostics.Error(lineNumber, "unable to parse box block: " + std::string(error.what()));
      }
    }
    else if ( IsEqual("plane", tokens[0]) )
    {
      std::cout << "New plane" << std::endl;
      try
      {
        Loader::ParsePlane(file, oScene, diagnostics, lineNumber);
      }
      catch ( const std::exception & error )
      {
        diagnostics.Error(lineNumber, "unable to parse plane block: " + std::string(error.what()));
      }
    }
    else if ( IsEqual("light", tokens[0]) )
    {
      std::cout << "New light" << std::endl;
      try
      {
        Loader::ParseLight(file, oScene, diagnostics, lineNumber);
      }
      catch ( const std::exception & error )
      {
        diagnostics.Error(lineNumber, "unable to parse light block: " + std::string(error.what()));
      }
    }
    else if ( IsEqual("camera", tokens[0]) )
    {
      std::cout << "New camera" << std::endl;
      try
      {
        Loader::ParseCamera(file, oScene, diagnostics, lineNumber);
      }
      catch ( const std::exception & error )
      {
        diagnostics.Error(lineNumber, "unable to parse camera block: " + std::string(error.what()));
      }
    }
    else if ( IsEqual("renderer", tokens[0]) )
    {
      std::cout << "New renderer" << std::endl;

      RenderSettings settings;
      try
      {
        if ( !Loader::ParseRenderSettings(file, path, settings, oScene, diagnostics, lineNumber) )
          oRenderSettings = settings;
      }
      catch ( const std::exception & error )
      {
        diagnostics.Warn(lineNumber, "renderer settings block was ignored: " + std::string(error.what()));
      }
    }
    else if ( IsEqual("gltf", tokens[0]) )
    {
      std::cout << "New gltf model" << std::endl;
      try
      {
        Loader::ParseGLTF(file, path, oScene, oRenderSettings, diagnostics, lineNumber);
      }
      catch ( const std::exception & error )
      {
        diagnostics.Warn(lineNumber, "glTF block was skipped: " + std::string(error.what()));
      }
    }
    else
      diagnostics.Warn(lineNumber, "unknown scene directive '" + tokens[0] + "' is ignored");
  }

  if ( diagnostics.HasErrors() )
  {
    printf("ERROR\n");
    oScene.Clear();
    return false;
  }
  else
    printf("DONE\n");

  return true;
}

// ----------------------------------------------------------------------------
// LoadFromGLTF
// Adapted from accompanying code for Ray Tracing Gems II, Chapter 14: The Reference Path Tracer
// https://github.com/boksajak/referencePT
// ----------------------------------------------------------------------------
bool Loader::LoadFromGLTF(const std::string & iGltfFilename, const Mat4x4 & iTransfoMat, Scene & ioScene, RenderSettings & ioRenderSettings, bool isBinary)
{
  bool ret = false;

  do
  {
    printf("Loading GLTF %s\n", iGltfFilename.c_str());

    tinygltf::Model gltfModel;
    {
      tinygltf::TinyGLTF loader;
      std::string err;
      std::string warn;
  if ( isBinary )
        ret = loader.LoadBinaryFromFile(&gltfModel, &err, &warn, iGltfFilename);
      else
        ret = loader.LoadASCIIFromFile(&gltfModel, &err, &warn, iGltfFilename);

      if ( !ret )
      {
        printf("Unable to load file %s. Error: %s\n", iGltfFilename.c_str(), err.c_str());
        break;
      }
    }

    printf("Loading Scene from gltf...\n");

    GltfDiagnostics diagnostics;

    size_t nodeOffset = 0;
    size_t skinOffset = 0;
    const size_t animOffset = ioScene.GetAnimations().size();

    ret = LoadTextures(ioScene, gltfModel, diagnostics);
    if ( ret )
      ret = LoadMaterials(ioScene, gltfModel, diagnostics);
    if ( ret )
      ret = LoadMeshes(ioScene, gltfModel, diagnostics);
    if ( ret )
      ret = LoadNodes(ioScene, gltfModel, iTransfoMat, nodeOffset);
    if ( ret )
      ret = LoadSkins(ioScene, gltfModel, nodeOffset, skinOffset);
    if ( ret )
      ret = LoadInstances(ioScene, gltfModel, nodeOffset, skinOffset, iTransfoMat, ioRenderSettings, diagnostics);
    if ( ret )
      ret = LoadAnimations(ioScene, gltfModel, nodeOffset, diagnostics);

    if ( !ret )
    {
      printf("Error while to loading scene from gltf file %s\n", iGltfFilename.c_str());
      break;
    }

    if ( !gltfModel.animations.empty() )
      ioScene.EvaluateAnimationAtTime(static_cast<int>(animOffset), 0.0f);
    else if ( !gltfModel.skins.empty() )
      ioScene.UpdateNodeHierarchyAndSkinning();

  } while ( 0 );

  return ret;
}

// ----------------------------------------------------------------------------
// ParseMaterial
// ----------------------------------------------------------------------------
int Loader::ParseMaterial( std::ifstream & iStr, const std::string & iPath, const std::string & iMaterialName, Scene & ioScene, SceneDiagnostics & ioDiagnostics, int iStartLine )
{
  int parsingError = 0;
  SceneBlockDiagnostics blockDiagnostics(ioDiagnostics, "material '" + iMaterialName + "'", iStartLine, false);

  Material newMaterial;

  std::string albedoTexName;
  std::string metallicRoughnessTexName;
  std::string normalTexName;
  std::string emissionTexName;
  std::string alphaMode;
  std::string mediumType;

  State curState = State::ExpectOpenBracket;
  std::string line;
  while( std::getline( iStr, line ) && !parsingError )
  {
    blockDiagnostics.NextLine();
    std::vector<std::string> tokens;
    Tokenize(line, tokens);
    int nbTokens = static_cast<int>(tokens.size());
    if ( !nbTokens || ( '#' == tokens[0][0] ) )
      continue;
    if ( "{" != tokens[0] && "}" != tokens[0] )
      blockDiagnostics.SetDirective(tokens[0]);

    if ( State::ExpectOpenBracket == curState )
    {
      if ( '{' == tokens[0][0] )
        curState = State::ExpectClosingBracket;
      else if ( '}' == tokens[0][0] )
        parsingError++;
      continue;
    }

    if ( State::ExpectClosingBracket == curState )
    {
      if ( '}' == tokens[0][0] )
      {
        curState = State::ExpectNewBlock;
        break;
      }
      else if ( '{' == tokens[0][0] )
      {
        parsingError++;
        continue;
      }
    }

    if ( IsEqual("color", tokens[0]) )
    {
      if ( 4 == nbTokens )
        newMaterial._Albedo = Vec3(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
      else
        parsingError++;
    }
    else if ( IsEqual("emission", tokens[0]) )
    {
      if ( 4 == nbTokens )
        newMaterial._Emission = Vec3(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
      else
        parsingError++;
    }
    else if ( IsEqual("mediumcolor", tokens[0]) )
    {
      if ( 4 == nbTokens )
        newMaterial._MediumColor = Vec3(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
      else
        parsingError++;
    }
    else if ( IsEqual("opacity", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._Opacity = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("alphaCutoff", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._AlphaCutoff = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("metallic", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._Metallic = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("roughness", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._Roughness = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("subsurface", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._Subsurface = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("speculartint", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._SpecTint = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("anisotropic", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._Anisotropic = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("sheen", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._Sheen = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("sheenTint", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._SheenTint = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("clearcoat", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._Clearcoat = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("clearcoatgloss", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._ClearcoatGloss = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("spectrans", tokens[0]) || IsEqual("transmission", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._SpecTrans = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("ior", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._IOR = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("mediumdensity", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._MediumDensity = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("mediumanisotropy", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newMaterial._MediumAnisotropy = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("albedotexture", tokens[0]) )
    {
      if ( 2 == nbTokens )
        albedoTexName = tokens[1];
      else
        parsingError++;
    }
    else if ( IsEqual("metallicroughnesstexture", tokens[0]) )
    {
      if ( 2 == nbTokens )
        metallicRoughnessTexName = tokens[1];
      else
        parsingError++;
    }
    else if ( IsEqual("normaltexture", tokens[0]) )
    {
      if ( 2 == nbTokens )
        normalTexName = tokens[1];
      else
        parsingError++;
    }
    else if ( IsEqual("emissiontexture", tokens[0]) )
    {
      if ( 2 == nbTokens )
        emissionTexName = tokens[1];
      else
        parsingError++;
    }
    else if ( IsEqual("alphamode", tokens[0]) )
    {
      if ( 2 == nbTokens )
        alphaMode = tokens[1];
      else
        parsingError++;
    }
    else if ( IsEqual("mediumtype", tokens[0]) )
    {
      if ( 2 == nbTokens )
        mediumType = tokens[1];
      else
        parsingError++;
    }
  }
  if ( parsingError && State::ExpectNewBlock != curState )
    ConsumeMalformedSceneBlock(iStr, curState, blockDiagnostics);
  if ( State::ExpectNewBlock != curState )
    parsingError++;

  if ( !parsingError )
  {
    if ( "opaque" == alphaMode )
      newMaterial._AlphaMode = (float)AlphaMode::Opaque;
    else if ( "blend" == alphaMode )
      newMaterial._AlphaMode = (float)AlphaMode::Blend;
    else if ( "mask" == alphaMode )
      newMaterial._AlphaMode = (float)AlphaMode::Mask;

    if ( "absorb" == mediumType )
      newMaterial._MediumType = (float)MediumType::Absorb;
    else if ( "scatter" == mediumType )
      newMaterial._MediumType = (float)MediumType::Scatter;
    else if ( "emissive" == mediumType )
      newMaterial._MediumType = (float)MediumType::Emissive;

    if ( !albedoTexName.empty() )
      newMaterial._BaseColorTexId = static_cast<float>(ioScene.AddTexture(iPath + albedoTexName));
    if ( !metallicRoughnessTexName.empty() )
      newMaterial._MetallicRoughnessTexID = static_cast<float>(ioScene.AddTexture(iPath + metallicRoughnessTexName));
    if ( !normalTexName.empty() )
      newMaterial._NormalMapTexID = static_cast<float>(ioScene.AddTexture(iPath + normalTexName));
    if ( !emissionTexName.empty() )
      newMaterial._EmissionMapTexID = static_cast<float>(ioScene.AddTexture(iPath + emissionTexName));

     ioScene.AddMaterial(newMaterial, iMaterialName);
  }

  blockDiagnostics.ReportFailure( 0 != parsingError );
  return parsingError;
}

// ----------------------------------------------------------------------------
// ParseLight
// ----------------------------------------------------------------------------
int Loader::ParseLight( std::ifstream & iStr, Scene & ioScene, SceneDiagnostics & ioDiagnostics, int iStartLine )
{
  int parsingError = 0;
  SceneBlockDiagnostics blockDiagnostics(ioDiagnostics, "light", iStartLine, false);

  Light newLight;
  Vec3 v1, v2;

  State curState = State::ExpectOpenBracket;
  std::string line;
  while( std::getline( iStr, line ) && !parsingError )
  {
    blockDiagnostics.NextLine();
    std::vector<std::string> tokens;
    Tokenize(line, tokens);
    int nbTokens = static_cast<int>(tokens.size());
    if ( !nbTokens || ( '#' == tokens[0][0] ) )
      continue;
    if ( "{" != tokens[0] && "}" != tokens[0] )
      blockDiagnostics.SetDirective(tokens[0]);

    if ( State::ExpectOpenBracket == curState )
    {
      if ( '{' == tokens[0][0] )
        curState = State::ExpectClosingBracket;
      else if ( '}' == tokens[0][0] )
        parsingError++;
      continue;
    }

    if ( State::ExpectClosingBracket == curState )
    {
      if ( '}' == tokens[0][0] )
      {
        curState = State::ExpectNewBlock;
        break;
      }
      else if ( '{' == tokens[0][0] )
      {
        parsingError++;
        continue;
      }
    }

    if ( IsEqual("position", tokens[0]) )
    {
      if ( 4 == nbTokens )
        newLight._Pos = Vec3(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
      else
      {
        blockDiagnostics.ExpectedArgumentCount(3, nbTokens - 1);
        parsingError++;
      }
    }
    else if ( IsEqual("emission", tokens[0]) )
    {
      if ( 4 == nbTokens )
      {
        Vec3 emission( std::stof( tokens[1] ), std::stof( tokens[2] ), std::stof( tokens[3] ) );
        newLight._Intensity = std::max(std::max(std::max( emission.r, emission.g), emission.b ), 1.f );
        newLight._Emission = glm::min( emission, Vec3(1.f) );
      }
      else
      {
        blockDiagnostics.ExpectedArgumentCount(3, nbTokens - 1);
        parsingError++;
      }
    }
    else if ( IsEqual("intensity", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newLight._Intensity = std::max(0.f, std::stof(tokens[1]));
      else
      {
        blockDiagnostics.ExpectedArgumentCount(1, nbTokens - 1);
        parsingError++;
      }
    }
    else if ( IsEqual("v1", tokens[0]) )
    {
      if ( 4 == nbTokens )
        v1 = Vec3(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
      else
      {
        blockDiagnostics.ExpectedArgumentCount(3, nbTokens - 1);
        parsingError++;
      }
    }
    else if ( IsEqual("v2", tokens[0]) )
    {
      if ( 4 == nbTokens )
        v2 = Vec3(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
      else
      {
        blockDiagnostics.ExpectedArgumentCount(3, nbTokens - 1);
        parsingError++;
      }
    }
    else if ( IsEqual("radius", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newLight._Radius = std::stof(tokens[1]);
      else
      {
        blockDiagnostics.ExpectedArgumentCount(1, nbTokens - 1);
        parsingError++;
      }
    }
    else if ( IsEqual("castshadow", tokens[0]) )
    {
      if ( 2 == nbTokens )
      {
        if ( IsEqual("true", tokens[1]) || IsEqual("1", tokens[1]) )
          newLight._CastShadow = true;
        else if ( IsEqual("false", tokens[1]) || IsEqual("0", tokens[1]) )
          newLight._CastShadow = false;
        else
        {
          blockDiagnostics.InvalidValue("must be true, false, 1, or 0");
          parsingError++;
        }
      }
      else
      {
        blockDiagnostics.ExpectedArgumentCount(1, nbTokens - 1);
        parsingError++;
      }
    }
    else if ( IsEqual("shadowradius", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newLight._ShadowRadius = std::max(0.f, std::stof(tokens[1]));
      else
      {
        blockDiagnostics.ExpectedArgumentCount(1, nbTokens - 1);
        parsingError++;
      }
    }
    else if ( IsEqual("type", tokens[0]) )
    {
      if ( 2 == nbTokens )
      {
        if ( IsEqual("quad", tokens[1]) )
          newLight._Type = (float) LightType::RectLight;
        else if ( IsEqual("sphere", tokens[1]) )
          newLight._Type = (float) LightType::SphereLight;
        else if ( IsEqual("distant", tokens[1]) )
          newLight._Type = (float) LightType::DistantLight;
        else
        {
          blockDiagnostics.InvalidValue("must be quad, sphere, or distant");
          parsingError++;
        }
      }
      else
      {
        blockDiagnostics.ExpectedArgumentCount(1, nbTokens - 1);
        parsingError++;
      }
    }
  }
  if ( parsingError && State::ExpectNewBlock != curState )
    ConsumeMalformedSceneBlock(iStr, curState, blockDiagnostics);
  if ( State::ExpectNewBlock != curState )
    parsingError++;

  if ( !parsingError )
  {
    if ( LightType::RectLight == (LightType)newLight._Type )
    {
      newLight._DirU = v1 - newLight._Pos;
      newLight._DirV = v2 - newLight._Pos;
      newLight._Area = glm::length(glm::cross(newLight._DirU, newLight._DirV));
    }
    else if ( LightType::SphereLight == (LightType)newLight._Type )
    {
      newLight._Area = 4.0f * static_cast<float>(M_PI) * newLight._Radius * newLight._Radius;
    }
    else if ( LightType::DistantLight == (LightType)newLight._Type )
    {
      newLight._Area = 0.f;
    }

    ioScene.AddLight(newLight);
  }

  blockDiagnostics.ReportFailure( 0 != parsingError );
  return parsingError;
}

// ----------------------------------------------------------------------------
// ParseCamera
// ----------------------------------------------------------------------------
int Loader::ParseCamera( std::ifstream & iStr, Scene & ioScene, SceneDiagnostics & ioDiagnostics, int iStartLine )
{
  int parsingError = 0;
  SceneBlockDiagnostics blockDiagnostics(ioDiagnostics, "camera", iStartLine, false);

  Vec3 pos({0.f, 0.f, -1.f});
  Vec3 lookAt({0.f, 0.f, 0.f});
  float fov = 80.f;
  float focalDist = -1.f;
  float aperture  = -1.f;
  float nearPlane = -1.f;
  float farPlane  = -1.f;
  std::string projectionType = "perspective";
  float orthographicHeight = 10.f;

  Mat4x4 xform;
  bool hasMatrix = false;

  State curState = State::ExpectOpenBracket;
  std::string line;
  while( std::getline( iStr, line ) && !parsingError )
  {
    blockDiagnostics.NextLine();
    std::vector<std::string> tokens;
    Tokenize(line, tokens);
    int nbTokens = static_cast<int>(tokens.size());
    if ( !nbTokens || ( '#' == tokens[0][0] ) )
      continue;
    if ( "{" != tokens[0] && "}" != tokens[0] )
      blockDiagnostics.SetDirective(tokens[0]);

    if ( State::ExpectOpenBracket == curState )
    {
      if ( '{' == tokens[0][0] )
        curState = State::ExpectClosingBracket;
      else if ( '}' == tokens[0][0] )
        parsingError++;
      continue;
    }

    if ( State::ExpectClosingBracket == curState )
    {
      if ( '}' == tokens[0][0] )
      {
        curState = State::ExpectNewBlock;
        break;
      }
      else if ( '{' == tokens[0][0] )
      {
        parsingError++;
        continue;
      }
    }

    if ( IsEqual("position", tokens[0]) )
    {
      if ( 4 == nbTokens )
        pos = Vec3(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
      else
        parsingError++;
    }
    else if ( IsEqual("lookat", tokens[0]) )
    {
      if ( 4 == nbTokens )
        lookAt = Vec3(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
      else
        parsingError++;
    }
    else if ( IsEqual("aperture", tokens[0]) )
    {
      if ( 2 == nbTokens )
        aperture = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("focaldist", tokens[0]) )
    {
      if ( 2 == nbTokens )
        focalDist = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("fov", tokens[0]) )
    {
      if ( 2 == nbTokens )
        fov = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("type", tokens[0]) )
    {
      if ( 2 == nbTokens )
        projectionType = tokens[1];
      else
        parsingError++;
    }
    else if ( IsEqual("orthographicheight", tokens[0]) || IsEqual("orthoheight", tokens[0]) )
    {
      if ( 2 == nbTokens )
        orthographicHeight = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("near", tokens[0]) )
    {
      if ( 2 == nbTokens )
        nearPlane = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("far", tokens[0]) )
    {
      if ( 2 == nbTokens )
        farPlane = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("matrix", tokens[0]) )
    {
      if ( 17 == nbTokens )
      {
        xform[0][0] = std::stof(tokens[1]);
        xform[1][0] = std::stof(tokens[2]);
        xform[2][0] = std::stof(tokens[3]);
        xform[3][0] = std::stof(tokens[4]);
        xform[0][1] = std::stof(tokens[5]);
        xform[1][1] = std::stof(tokens[6]);
        xform[2][1] = std::stof(tokens[7]);
        xform[3][1] = std::stof(tokens[8]);
        xform[0][2] = std::stof(tokens[9]);
        xform[1][2] = std::stof(tokens[10]);
        xform[2][2] = std::stof(tokens[11]);
        xform[3][2] = std::stof(tokens[12]);
        xform[0][3] = std::stof(tokens[13]);
        xform[1][3] = std::stof(tokens[14]);
        xform[2][3] = std::stof(tokens[15]);
        xform[3][3] = std::stof(tokens[16]);
        hasMatrix = true;
      }
      else
        parsingError++;
    }

  }
  if ( parsingError && State::ExpectNewBlock != curState )
    ConsumeMalformedSceneBlock(iStr, curState, blockDiagnostics);
  if ( State::ExpectNewBlock != curState )
    parsingError++;

  if ( !parsingError )
  {
    if ( hasMatrix )
    {
      Vec3 forward = Vec3(xform[2][0], xform[2][1], xform[2][2]);
      pos = Vec3(xform[3][0], xform[3][1], xform[3][2]);
      lookAt = pos + forward;
    }

    Camera newCamera(pos, lookAt, fov);
    if ( IsEqual("orthographic", projectionType) )
    {
      newCamera.SetProjection(CameraProjection::Orthographic);
      newCamera.SetOrthographicHeight(orthographicHeight);
    }
    else if ( !IsEqual("perspective", projectionType) )
    {
      ioDiagnostics.Error(iStartLine, "camera type must be perspective or orthographic");
      blockDiagnostics.ReportFailure(true);
      return 1;
    }
    if ( aperture >= 0 )
      newCamera.SetAperture(aperture);
    if ( focalDist >= 0 )
      newCamera.SetFocalDist(focalDist);

    if ( ( nearPlane > 0.f ) || ( farPlane > 0.f ) )
    {
      float nNear, nFar;
      newCamera.GetZNearFar(nNear, nFar);

      if ( nearPlane > 0.f )
        nNear = nearPlane;
      if ( farPlane > 0.f )
        nFar = farPlane;

      newCamera.SetZNearFar(nNear, nFar);
    }

    ioScene.SetCamera(newCamera);
  }

  blockDiagnostics.ReportFailure( 0 != parsingError );
  return parsingError;
}

// ----------------------------------------------------------------------------
// ParseRenderSettings
// ----------------------------------------------------------------------------
int Loader::ParseRenderSettings( std::ifstream & iStr, const std::string & iPath, RenderSettings & oSettings, Scene & ioScene, SceneDiagnostics & ioDiagnostics, int iStartLine )
{
  int parsingError = 0;
  SceneBlockDiagnostics blockDiagnostics(ioDiagnostics, "renderer", iStartLine, true);

  bool hasRenderResolution = false;
  bool hasWindowResolution = false;
  Vec2i tileResolution = { -1, -1 };
  std::string envMapFile = "none";

  State curState = State::ExpectOpenBracket;
  std::string line;
  while( std::getline( iStr, line ) && !parsingError )
  {
    blockDiagnostics.NextLine();
    std::vector<std::string> tokens;
    Tokenize(line, tokens);
    int nbTokens = static_cast<int>(tokens.size());
    if ( !nbTokens || ( '#' == tokens[0][0] ) )
      continue;
    if ( "{" != tokens[0] && "}" != tokens[0] )
      blockDiagnostics.SetDirective(tokens[0]);

    if ( State::ExpectOpenBracket == curState )
    {
      if ( '{' == tokens[0][0] )
        curState = State::ExpectClosingBracket;
      else if ( '}' == tokens[0][0] )
        parsingError++;
      continue;
    }

    if ( State::ExpectClosingBracket == curState )
    {
      if ( '}' == tokens[0][0] )
      {
        curState = State::ExpectNewBlock;
        break;
      }
      else if ( '{' == tokens[0][0] )
      {
        parsingError++;
        continue;
      }
    }

    if ( IsEqual("resolution", tokens[0]) )
    {
      if ( 3 == nbTokens )
      {
        hasRenderResolution = true;
        oSettings._RenderResolution = Vec2i(std::stoi(tokens[1]), std::stoi(tokens[2]));
      }
      else
        parsingError++;
    }
    else if ( IsEqual("windowresolution", tokens[0]) )
    {
      if ( 3 == nbTokens )
      {
        hasWindowResolution = true;
        oSettings._WindowResolution = Vec2i(std::stoi(tokens[1]), std::stoi(tokens[2]));
      }
      else
        parsingError++;
    }
    else if ( IsEqual("backgroundcolor", tokens[0]) )
    {
      if ( 4 == nbTokens )
        oSettings._BackgroundColor = Vec3(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
      else
        parsingError++;
    }
    else if ( IsEqual("uniformlightcolor", tokens[0]) )
    {
      if ( 4 == nbTokens )
        oSettings._UniformLightCol = Vec3(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
      else
        parsingError++;
    }
    else if ( IsEqual("enablebackground", tokens[0]) )
    {
      if ( 2 == nbTokens )
      {
        if ( IsEqual("true", tokens[1]) )
          oSettings._EnableBackGround = true;
        else if ( IsEqual("false", tokens[1]) )
          oSettings._EnableBackGround = false;
        else
          parsingError++;
      }
      else
        parsingError++;
    }
    else if ( IsEqual("enableskybox", tokens[0]) )
    {
      if ( 2 == nbTokens )
      {
        if ( IsEqual("true", tokens[1]) )
          oSettings._EnableSkybox = true;
        else if ( IsEqual("false", tokens[1]) )
          oSettings._EnableSkybox = false;
        else
          parsingError++;
      }
      else
        parsingError++;
    }
    else if ( IsEqual("envmap", tokens[0]) || IsEqual( "envmapfile", tokens[0] ) )
    {
      if ( 2 == nbTokens )
      {
        envMapFile = tokens[1];
        oSettings._EnableSkybox = true;
      }
      else
        parsingError++;
    }
    else if ( IsEqual("enableuniformlight", tokens[0]) )
    {
      if ( 2 == nbTokens )
      {
        if ( IsEqual("true", tokens[1]) )
          oSettings._EnableUniformLight = true;
        else if ( IsEqual("false", tokens[1]) )
          oSettings._EnableUniformLight = false;
        else
          parsingError++;
      }
      else
        parsingError++;
    }
    else if ( IsEqual("bounces", tokens[0]) )
    {
      if ( 2 == nbTokens )
        oSettings._Bounces =  std::stoi(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("maxdepth", tokens[0]) )
    {
      if ( 2 == nbTokens )
        oSettings._Bounces =  std::stoi(tokens[1]);
      else
        parsingError++;
    }
    //else if ( IsEqual("background", tokens[0]) )
    //{
    //  if ( 2 == nbTokens )
    //  {
    //  }
    //  else
    //    parsingError++;
    //}
    else if ( IsEqual("tilewidth", tokens[0]) )
    {
      if ( 2 == nbTokens )
        tileResolution.x =  std::stoi(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("tileheight", tokens[0]) )
    {
      if ( 2 == nbTokens )
        tileResolution.y =  std::stoi(tokens[1]);
      else
        parsingError++;
    }
  }
  if ( parsingError && State::ExpectNewBlock != curState )
    ConsumeMalformedSceneBlock(iStr, curState, blockDiagnostics);
  if ( State::ExpectNewBlock != curState )
    parsingError++;

  if ( !parsingError )
  {
    if ( hasRenderResolution && !hasWindowResolution )
      oSettings._WindowResolution = oSettings._RenderResolution;
    else if ( !hasRenderResolution && hasWindowResolution )
      oSettings._RenderResolution = oSettings._WindowResolution;
    else if ( !hasRenderResolution && !hasWindowResolution )
      oSettings._RenderResolution = oSettings._WindowResolution = { 1920, 1080 };

    if ( ( tileResolution.x > 0 ) || ( tileResolution.y > 0 ) )
    {
      if ( tileResolution.y <= 0 )
        tileResolution.y = tileResolution.x;
      else if ( tileResolution.x <= 0 )
        tileResolution.x = tileResolution.y;

      oSettings._TiledRendering = true;
      oSettings._TileResolution = tileResolution;
    }

    if ( envMapFile != "none" )
      ioScene.LoadEnvMap(iPath + envMapFile);
  }

  blockDiagnostics.ReportFailure( 0 != parsingError );
  return parsingError;
}

// ----------------------------------------------------------------------------
// ParseSphere
// ----------------------------------------------------------------------------
int Loader::ParseSphere( std::ifstream & iStr, Scene & ioScene, SceneDiagnostics & ioDiagnostics, int iStartLine )
{
  int parsingError = 0;
  SceneBlockDiagnostics blockDiagnostics(ioDiagnostics, "sphere", iStartLine, false);

  std::string materialName;
  Mat4x4 transMat(1.f), rotMat(1.f), scaleMat(1.f);
  Mat4x4 xform(1.f);
  bool hasMatrix = false;

  Sphere newSphere;

  State curState = State::ExpectOpenBracket;
  std::string line;
  while( std::getline( iStr, line ) && !parsingError )
  {
    blockDiagnostics.NextLine();
    std::vector<std::string> tokens;
    Tokenize(line, tokens);
    int nbTokens = static_cast<int>(tokens.size());
    if ( !nbTokens || ( '#' == tokens[0][0] ) )
      continue;
    if ( "{" != tokens[0] && "}" != tokens[0] )
      blockDiagnostics.SetDirective(tokens[0]);

    if ( State::ExpectOpenBracket == curState )
    {
      if ( '{' == tokens[0][0] )
        curState = State::ExpectClosingBracket;
      else if ( '}' == tokens[0][0] )
        parsingError++;
      continue;
    }

    if ( State::ExpectClosingBracket == curState )
    {
      if ( '}' == tokens[0][0] )
      {
        curState = State::ExpectNewBlock;
        break;
      }
      else if ( '{' == tokens[0][0] )
      {
        parsingError++;
        continue;
      }
    }

    if ( IsEqual("radius", tokens[0]) )
    {
      if ( 2 == nbTokens )
        newSphere._Radius = std::stof(tokens[1]);
      else
        parsingError++;
    }
    else if ( IsEqual("material", tokens[0]) )
    {
      if ( 2 == nbTokens )
        materialName = tokens[1];
      else
        parsingError++;
    }
    else if ( IsEqual("position", tokens[0]) )
    {
      if ( 4 == nbTokens )
      {
        transMat[3][0] = std::stof(tokens[1]);
        transMat[3][1] = std::stof(tokens[2]);
        transMat[3][2] = std::stof(tokens[3]);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("scale", tokens[0]) )
    {
      if ( 4 == nbTokens )
      {
        scaleMat[0][0] = std::stof(tokens[1]);
        scaleMat[1][1] = std::stof(tokens[2]);
        scaleMat[2][2] = std::stof(tokens[3]);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("rotation", tokens[0]) )
    {
      if ( 5 == nbTokens )
      {
        Vec4 quaternion; // { x, y, z, s } -> q = s + ix + jy + kz
        quaternion.x = std::stof(tokens[1]);
        quaternion.y = std::stof(tokens[2]);
        quaternion.z = std::stof(tokens[3]);
        quaternion.w = std::stof(tokens[4]);

        rotMat = MathUtil::QuatToMatrix(quaternion.x, quaternion.y, quaternion.z, quaternion.w);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("matrix", tokens[0]) )
    {
      if ( 17 == nbTokens )
      {
        xform[0][0] = std::stof(tokens[1]);
        xform[1][0] = std::stof(tokens[2]);
        xform[2][0] = std::stof(tokens[3]);
        xform[3][0] = std::stof(tokens[4]);
        xform[0][1] = std::stof(tokens[5]);
        xform[1][1] = std::stof(tokens[6]);
        xform[2][1] = std::stof(tokens[7]);
        xform[3][1] = std::stof(tokens[8]);
        xform[0][2] = std::stof(tokens[9]);
        xform[1][2] = std::stof(tokens[10]);
        xform[2][2] = std::stof(tokens[11]);
        xform[3][2] = std::stof(tokens[12]);
        xform[0][3] = std::stof(tokens[13]);
        xform[1][3] = std::stof(tokens[14]);
        xform[2][3] = std::stof(tokens[15]);
        xform[3][3] = std::stof(tokens[16]);
        hasMatrix = true;
      }
      else
        parsingError++;
    }
  }
  if ( parsingError && State::ExpectNewBlock != curState )
    ConsumeMalformedSceneBlock(iStr, curState, blockDiagnostics);
  if ( State::ExpectNewBlock != curState )
    parsingError++;

  if ( !parsingError )
  {
    int sphereID = ioScene.AddPrimitive(newSphere);
    if ( sphereID >= 0 )
    {
      int matID = -1;
      if ( !materialName.empty() )
      {
        matID = ioScene.FindMaterialID(materialName);
        if ( matID < 0 )
          std::cout << "Loader : ERROR could not find material " << materialName << std::endl;
      }

      if ( !hasMatrix )
        xform = transMat * rotMat * scaleMat;

      PrimitiveInstance instance(sphereID, matID, xform);
      ioScene.AddPrimitiveInstance(instance);
    }
  }

  blockDiagnostics.ReportFailure( 0 != parsingError );
  return parsingError;
}

// ----------------------------------------------------------------------------
// ParseBox
// ----------------------------------------------------------------------------
int Loader::ParseBox( std::ifstream & iStr, Scene & ioScene, SceneDiagnostics & ioDiagnostics, int iStartLine )
{
  int parsingError = 0;
  SceneBlockDiagnostics blockDiagnostics(ioDiagnostics, "box", iStartLine, false);

  std::string materialName;
  Mat4x4 transMat(1.f), rotMat(1.f), scaleMat(1.f);
  Mat4x4 xform(1.f);
  bool hasMatrix = false;

  Box newBox;

  State curState = State::ExpectOpenBracket;
  std::string line;
  while( std::getline( iStr, line ) && !parsingError )
  {
    blockDiagnostics.NextLine();
    std::vector<std::string> tokens;
    Tokenize(line, tokens);
    int nbTokens = static_cast<int>(tokens.size());
    if ( !nbTokens || ( '#' == tokens[0][0] ) )
      continue;
    if ( "{" != tokens[0] && "}" != tokens[0] )
      blockDiagnostics.SetDirective(tokens[0]);

    if ( State::ExpectOpenBracket == curState )
    {
      if ( '{' == tokens[0][0] )
        curState = State::ExpectClosingBracket;
      else if ( '}' == tokens[0][0] )
        parsingError++;
      continue;
    }

    if ( State::ExpectClosingBracket == curState )
    {
      if ( '}' == tokens[0][0] )
      {
        curState = State::ExpectNewBlock;
        break;
      }
      else if ( '{' == tokens[0][0] )
      {
        parsingError++;
        continue;
      }
    }

    if ( IsEqual("low", tokens[0]) )
    {
      if ( 4 == nbTokens )
        newBox._Low = { std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]) };
      else
        parsingError++;
    }
    else if ( IsEqual("high", tokens[0]) )
    {
      if ( 4 == nbTokens )
        newBox._High = { std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]) };
      else
        parsingError++;
    }
    else if ( IsEqual("material", tokens[0]) )
    {
      if ( 2 == nbTokens )
        materialName = tokens[1];
      else
        parsingError++;
    }
    else if ( IsEqual("position", tokens[0]) )
    {
      if ( 4 == nbTokens )
      {
        transMat[3][0] = std::stof(tokens[1]);
        transMat[3][1] = std::stof(tokens[2]);
        transMat[3][2] = std::stof(tokens[3]);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("scale", tokens[0]) )
    {
      if ( 4 == nbTokens )
      {
        scaleMat[0][0] = std::stof(tokens[1]);
        scaleMat[1][1] = std::stof(tokens[2]);
        scaleMat[2][2] = std::stof(tokens[3]);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("rotation", tokens[0]) )
    {
      if ( 5 == nbTokens )
      {
        Vec4 quaternion; // { x, y, z, s } -> q = s + ix + jy + kz
        quaternion.x = std::stof(tokens[1]);
        quaternion.y = std::stof(tokens[2]);
        quaternion.z = std::stof(tokens[3]);
        quaternion.w = std::stof(tokens[4]);

        rotMat = MathUtil::QuatToMatrix(quaternion.x, quaternion.y, quaternion.z, quaternion.w);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("matrix", tokens[0]) )
    {
      if ( 17 == nbTokens )
      {
        xform[0][0] = std::stof(tokens[1]);
        xform[1][0] = std::stof(tokens[2]);
        xform[2][0] = std::stof(tokens[3]);
        xform[3][0] = std::stof(tokens[4]);
        xform[0][1] = std::stof(tokens[5]);
        xform[1][1] = std::stof(tokens[6]);
        xform[2][1] = std::stof(tokens[7]);
        xform[3][1] = std::stof(tokens[8]);
        xform[0][2] = std::stof(tokens[9]);
        xform[1][2] = std::stof(tokens[10]);
        xform[2][2] = std::stof(tokens[11]);
        xform[3][2] = std::stof(tokens[12]);
        xform[0][3] = std::stof(tokens[13]);
        xform[1][3] = std::stof(tokens[14]);
        xform[2][3] = std::stof(tokens[15]);
        xform[3][3] = std::stof(tokens[16]);
        hasMatrix = true;
      }
      else
        parsingError++;
    }
  }
  if ( parsingError && State::ExpectNewBlock != curState )
    ConsumeMalformedSceneBlock(iStr, curState, blockDiagnostics);
  if ( State::ExpectNewBlock != curState )
    parsingError++;

  if ( !parsingError )
  {
    int boxID = ioScene.AddPrimitive(newBox);
    if ( boxID >= 0 )
    {
      int matID = -1;
      if ( !materialName.empty() )
      {
        matID = ioScene.FindMaterialID(materialName);
        if ( matID < 0 )
          std::cout << "Loader : ERROR could not find material " << materialName << std::endl;
      }

      if ( !hasMatrix )
        xform = transMat * rotMat * scaleMat;

      PrimitiveInstance instance(boxID, matID, xform);
      ioScene.AddPrimitiveInstance(instance);
    }
  }

  blockDiagnostics.ReportFailure( 0 != parsingError );
  return parsingError;
}

// ----------------------------------------------------------------------------
// ParsePlane
// ----------------------------------------------------------------------------
int Loader::ParsePlane( std::ifstream & iStr, Scene & ioScene, SceneDiagnostics & ioDiagnostics, int iStartLine )
{
  int parsingError = 0;
  SceneBlockDiagnostics blockDiagnostics(ioDiagnostics, "plane", iStartLine, false);

  std::string materialName;
  Mat4x4 transMat(1.f), rotMat(1.f), scaleMat(1.f);
  Mat4x4 xform(1.f);
  bool hasMatrix = false;

  Plane newPlane;

  State curState = State::ExpectOpenBracket;
  std::string line;
  while( std::getline( iStr, line ) && !parsingError )
  {
    blockDiagnostics.NextLine();
    std::vector<std::string> tokens;
    Tokenize(line, tokens);
    int nbTokens = static_cast<int>(tokens.size());
    if ( !nbTokens || ( '#' == tokens[0][0] ) )
      continue;
    if ( "{" != tokens[0] && "}" != tokens[0] )
      blockDiagnostics.SetDirective(tokens[0]);

    if ( State::ExpectOpenBracket == curState )
    {
      if ( '{' == tokens[0][0] )
        curState = State::ExpectClosingBracket;
      else if ( '}' == tokens[0][0] )
        parsingError++;
      continue;
    }

    if ( State::ExpectClosingBracket == curState )
    {
      if ( '}' == tokens[0][0] )
      {
        curState = State::ExpectNewBlock;
        break;
      }
      else if ( '{' == tokens[0][0] )
      {
        parsingError++;
        continue;
      }
    }

    if ( IsEqual("origin", tokens[0]) )
    {
      if ( 4 == nbTokens )
        newPlane._Origin = { std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]) };
      else
        parsingError++;
    }
    else if ( IsEqual("normal", tokens[0]) )
    {
      if ( 4 == nbTokens )
        newPlane._Normal = { std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]) };
      else
        parsingError++;
    }
    else if ( IsEqual("material", tokens[0]) )
    {
      if ( 2 == nbTokens )
        materialName = tokens[1];
      else
        parsingError++;
    }
    else if ( IsEqual("position", tokens[0]) )
    {
      if ( 4 == nbTokens )
      {
        transMat[3][0] = std::stof(tokens[1]);
        transMat[3][1] = std::stof(tokens[2]);
        transMat[3][2] = std::stof(tokens[3]);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("scale", tokens[0]) )
    {
      if ( 4 == nbTokens )
      {
        scaleMat[0][0] = std::stof(tokens[1]);
        scaleMat[1][1] = std::stof(tokens[2]);
        scaleMat[2][2] = std::stof(tokens[3]);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("rotation", tokens[0]) )
    {
      if ( 5 == nbTokens )
      {
        Vec4 quaternion; // { x, y, z, s } -> q = s + ix + jy + kz
        quaternion.x = std::stof(tokens[1]);
        quaternion.y = std::stof(tokens[2]);
        quaternion.z = std::stof(tokens[3]);
        quaternion.w = std::stof(tokens[4]);

        rotMat = MathUtil::QuatToMatrix(quaternion.x, quaternion.y, quaternion.z, quaternion.w);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("matrix", tokens[0]) )
    {
      if ( 17 == nbTokens )
      {
        xform[0][0] = std::stof(tokens[1]);
        xform[1][0] = std::stof(tokens[2]);
        xform[2][0] = std::stof(tokens[3]);
        xform[3][0] = std::stof(tokens[4]);
        xform[0][1] = std::stof(tokens[5]);
        xform[1][1] = std::stof(tokens[6]);
        xform[2][1] = std::stof(tokens[7]);
        xform[3][1] = std::stof(tokens[8]);
        xform[0][2] = std::stof(tokens[9]);
        xform[1][2] = std::stof(tokens[10]);
        xform[2][2] = std::stof(tokens[11]);
        xform[3][2] = std::stof(tokens[12]);
        xform[0][3] = std::stof(tokens[13]);
        xform[1][3] = std::stof(tokens[14]);
        xform[2][3] = std::stof(tokens[15]);
        xform[3][3] = std::stof(tokens[16]);
        hasMatrix = true;
      }
      else
        parsingError++;
    }
  }
  if ( parsingError && State::ExpectNewBlock != curState )
    ConsumeMalformedSceneBlock(iStr, curState, blockDiagnostics);
  if ( State::ExpectNewBlock != curState )
    parsingError++;

  if ( !parsingError )
  {
    int planeID = ioScene.AddPrimitive(newPlane);
    if ( planeID >= 0 )
    {
      int matID = -1;
      if ( !materialName.empty() )
      {
        matID = ioScene.FindMaterialID(materialName);
        if ( matID < 0 )
          std::cout << "Loader : ERROR could not find material " << materialName << std::endl;
      }

      if ( !hasMatrix )
        xform = transMat * rotMat * scaleMat;

      PrimitiveInstance instance(planeID, matID, xform);
      ioScene.AddPrimitiveInstance(instance);
    }
  }

  blockDiagnostics.ReportFailure( 0 != parsingError );
  return parsingError;
}

// ----------------------------------------------------------------------------
// ParseMeshData
// ----------------------------------------------------------------------------
int Loader::ParseMeshData( std::ifstream & iStr, const std::string & iPath, Scene & ioScene, SceneDiagnostics & ioDiagnostics, int iStartLine )
{
  int parsingError = 0;
  SceneBlockDiagnostics blockDiagnostics(ioDiagnostics, "mesh", iStartLine, true);

  std::string meshName;
  std::string meshFileName;
  std::string materialName;
  Mat4x4 transMat(1.f), rotMat(1.f), scaleMat(1.f);
  Mat4x4 xform(1.f);
  bool hasMatrix = false;


  State curState = State::ExpectOpenBracket;
  std::string line;
  while( std::getline( iStr, line ) && !parsingError )
  {
    blockDiagnostics.NextLine();
    std::vector<std::string> tokens;
    Tokenize(line, tokens);
    int nbTokens = static_cast<int>(tokens.size());
    if ( !nbTokens || ( '#' == tokens[0][0] ) )
      continue;
    if ( "{" != tokens[0] && "}" != tokens[0] )
      blockDiagnostics.SetDirective(tokens[0]);

    if ( State::ExpectOpenBracket == curState )
    {
      if ( '{' == tokens[0][0] )
        curState = State::ExpectClosingBracket;
      else if ( '}' == tokens[0][0] )
        parsingError++;
      continue;
    }

    if ( State::ExpectClosingBracket == curState )
    {
      if ( '}' == tokens[0][0] )
      {
        curState = State::ExpectNewBlock;
        break;
      }
      else if ( '{' == tokens[0][0] )
      {
        parsingError++;
        continue;
      }
    }

    if ( IsEqual("name", tokens[0]) )
    {
      if ( 2 == nbTokens )
        meshName = tokens[1];
      else
        parsingError++;
    }
    else if ( IsEqual("file", tokens[0]) )
    {
      if ( 2 == nbTokens )
      {
        meshFileName = tokens[1];
        blockDiagnostics.SetDirective("file '" + meshFileName + "'");
      }
      else
        parsingError++;
    }
    else if ( IsEqual("material", tokens[0]) )
    {
      if ( 2 == nbTokens )
        materialName = tokens[1];
      else
        parsingError++;
    }
    else if ( IsEqual("position", tokens[0]) )
    {
      if ( 4 == nbTokens )
      {
        transMat[3][0] = std::stof(tokens[1]);
        transMat[3][1] = std::stof(tokens[2]);
        transMat[3][2] = std::stof(tokens[3]);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("scale", tokens[0]) )
    {
      if ( 4 == nbTokens )
      {
        scaleMat[0][0] = std::stof(tokens[1]);
        scaleMat[1][1] = std::stof(tokens[2]);
        scaleMat[2][2] = std::stof(tokens[3]);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("rotation", tokens[0]) )
    {
      if ( 5 == nbTokens )
      {
        Vec4 quaternion; // { x, y, z, s } -> q = s + ix + jy + kz
        quaternion.x = std::stof(tokens[1]);
        quaternion.y = std::stof(tokens[2]);
        quaternion.z = std::stof(tokens[3]);
        quaternion.w = std::stof(tokens[4]);

        rotMat = MathUtil::QuatToMatrix(quaternion.x, quaternion.y, quaternion.z, quaternion.w);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("matrix", tokens[0]) )
    {
      if ( 17 == nbTokens )
      {
        xform[0][0] = std::stof(tokens[1]);
        xform[1][0] = std::stof(tokens[2]);
        xform[2][0] = std::stof(tokens[3]);
        xform[3][0] = std::stof(tokens[4]);
        xform[0][1] = std::stof(tokens[5]);
        xform[1][1] = std::stof(tokens[6]);
        xform[2][1] = std::stof(tokens[7]);
        xform[3][1] = std::stof(tokens[8]);
        xform[0][2] = std::stof(tokens[9]);
        xform[1][2] = std::stof(tokens[10]);
        xform[2][2] = std::stof(tokens[11]);
        xform[3][2] = std::stof(tokens[12]);
        xform[0][3] = std::stof(tokens[13]);
        xform[1][3] = std::stof(tokens[14]);
        xform[2][3] = std::stof(tokens[15]);
        xform[3][3] = std::stof(tokens[16]);
        hasMatrix = true;
      }
      else
        parsingError++;
    }
  }
  if ( parsingError && State::ExpectNewBlock != curState )
    ConsumeMalformedSceneBlock(iStr, curState, blockDiagnostics);
  if ( State::ExpectNewBlock != curState )
    parsingError++;

  if ( !parsingError && !meshFileName.empty() )
  {
    if ( meshName.empty() )
    {
      fs::path filepath = meshFileName;
      meshName = filepath.filename().string();
    }

    int matID = -1;
    if ( !materialName.empty() )
    {
      matID = ioScene.FindMaterialID(materialName);
      if ( matID < 0 )
      {
        std::cout << "Loader : ERROR could not find material " << materialName << std::endl;
        parsingError++;
      }
    }

    if ( !hasMatrix )
      xform = transMat * rotMat * scaleMat;

    if ( !parsingError && !Loader::LoadFromOBJ(iPath + meshFileName, xform, ioScene, meshName, matID) )
      parsingError++;
  }

  blockDiagnostics.ReportFailure( 0 != parsingError );
  return parsingError;
}

// ----------------------------------------------------------------------------
// ParseGLTF
// ----------------------------------------------------------------------------
int Loader::ParseGLTF( std::ifstream & iStr, const std::string & iPath, Scene & ioScene, RenderSettings & ioSettings, SceneDiagnostics & ioDiagnostics, int iStartLine )
{
  int parsingError = 0;
  SceneBlockDiagnostics blockDiagnostics(ioDiagnostics, "glTF", iStartLine, true);

  fs::path filepath;
  Mat4x4 transMat(1.f), rotMat(1.f), scaleMat(1.f);
  Mat4x4 xform(1.f);
  bool hasMatrix = false;
  bool isBinary = false;

  State curState = State::ExpectOpenBracket;
  std::string line;
  while( std::getline( iStr, line ) && !parsingError )
  {
    blockDiagnostics.NextLine();
    std::vector<std::string> tokens;
    Tokenize(line, tokens);
    int nbTokens = static_cast<int>(tokens.size());
    if ( !nbTokens || ( '#' == tokens[0][0] ) )
      continue;
    if ( "{" != tokens[0] && "}" != tokens[0] )
    if ( "{" != tokens[0] && "}" != tokens[0] )
      blockDiagnostics.SetDirective(tokens[0]);

    if ( State::ExpectOpenBracket == curState )
    {
      if ( '{' == tokens[0][0] )
        curState = State::ExpectClosingBracket;
      else if ( '}' == tokens[0][0] )
        parsingError++;
      continue;
    }

    if ( State::ExpectClosingBracket == curState )
    {
      if ( '}' == tokens[0][0] )
      {
        curState = State::ExpectNewBlock;
        break;
      }
      else if ( '{' == tokens[0][0] )
      {
        parsingError++;
        continue;
      }
    }

    if ( IsEqual("file", tokens[0]) )
    {
      if ( 2 == nbTokens )
      {
        filepath = iPath + tokens[1];
        blockDiagnostics.SetDirective("file '" + tokens[1] + "'");

        if ( filepath.extension() == ".gltf" )
          isBinary = false;
        else if ( filepath.extension() == ".glb" )
          isBinary = true;
        else
          parsingError++;
      }
      else
        parsingError++;
    }
    else if ( IsEqual("position", tokens[0]) )
    {
      if ( 4 == nbTokens )
      {
        transMat[3][0] = std::stof(tokens[1]);
        transMat[3][1] = std::stof(tokens[2]);
        transMat[3][2] = std::stof(tokens[3]);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("scale", tokens[0]) )
    {
      if ( 4 == nbTokens )
      {
        scaleMat[0][0] = std::stof(tokens[1]);
        scaleMat[1][1] = std::stof(tokens[2]);
        scaleMat[2][2] = std::stof(tokens[3]);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("rotation", tokens[0]) )
    {
      if ( 5 == nbTokens )
      {
        Vec4 quaternion; // { x, y, z, s } -> q = s + ix + jy + kz
        quaternion.x = std::stof(tokens[1]);
        quaternion.y = std::stof(tokens[2]);
        quaternion.z = std::stof(tokens[3]);
        quaternion.w = std::stof(tokens[4]);

        rotMat = MathUtil::QuatToMatrix(quaternion.x, quaternion.y, quaternion.z, quaternion.w);
      }
      else
        parsingError++;
    }
    else if ( IsEqual("matrix", tokens[0]) )
    {
      if ( 17 == nbTokens )
      {
        xform[0][0] = std::stof(tokens[1]);
        xform[1][0] = std::stof(tokens[2]);
        xform[2][0] = std::stof(tokens[3]);
        xform[3][0] = std::stof(tokens[4]);
        xform[0][1] = std::stof(tokens[5]);
        xform[1][1] = std::stof(tokens[6]);
        xform[2][1] = std::stof(tokens[7]);
        xform[3][1] = std::stof(tokens[8]);
        xform[0][2] = std::stof(tokens[9]);
        xform[1][2] = std::stof(tokens[10]);
        xform[2][2] = std::stof(tokens[11]);
        xform[3][2] = std::stof(tokens[12]);
        xform[0][3] = std::stof(tokens[13]);
        xform[1][3] = std::stof(tokens[14]);
        xform[2][3] = std::stof(tokens[15]);
        xform[3][3] = std::stof(tokens[16]);
        hasMatrix = true;
      }
      else
        parsingError++;
    }
  }
  if ( parsingError && State::ExpectNewBlock != curState )
    ConsumeMalformedSceneBlock(iStr, curState, blockDiagnostics);
  if ( State::ExpectNewBlock != curState )
    parsingError++;

  if ( !parsingError && fs::exists(filepath) )
  {
    if ( !hasMatrix )
      xform = transMat * rotMat * scaleMat;

    if ( !Loader::LoadFromGLTF(filepath.string(), xform, ioScene, ioSettings, isBinary) )
      parsingError++;

    if ( parsingError )
      printf("Unable to load gltf %s\n", filepath.string().c_str());
  }

  if ( !parsingError && filepath.empty() )
  {
    blockDiagnostics.SetDirective("file");
    parsingError++;
  }
  else if ( !parsingError && !fs::exists(filepath) )
    parsingError++;

  blockDiagnostics.ReportFailure( 0 != parsingError );
  return parsingError;
}

}
