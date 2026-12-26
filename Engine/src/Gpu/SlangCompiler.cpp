#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Gpu/ShaderPack.h"

#include "PathUtils.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

#if defined(RTRT_HAS_SLANG) && RTRT_HAS_SLANG
#include <slang-com-ptr.h>
#include <slang.h>
#endif

namespace RTRT
{
namespace Gpu
{

// ----------------------------------------------------------------------------
// Internal Helpers
// ----------------------------------------------------------------------------

#if defined(RTRT_HAS_SLANG) && RTRT_HAS_SLANG

namespace
{

SlangStage ToSlangStage( ShaderStage iStage )
{
  switch ( iStage )
  {
    case ShaderStage::Vertex:        return SLANG_STAGE_VERTEX;
    case ShaderStage::Fragment:      return SLANG_STAGE_FRAGMENT;
    case ShaderStage::Compute:       return SLANG_STAGE_COMPUTE;
    case ShaderStage::RayGeneration: return SLANG_STAGE_RAY_GENERATION;
    case ShaderStage::Miss:          return SLANG_STAGE_MISS;
    case ShaderStage::ClosestHit:    return SLANG_STAGE_CLOSEST_HIT;
    case ShaderStage::AnyHit:        return SLANG_STAGE_ANY_HIT;
    case ShaderStage::Intersection:  return SLANG_STAGE_INTERSECTION;
    default:                         return SLANG_STAGE_NONE;
  }
}

void AppendDiagnostics( std::string & ioOut, slang::IBlob * iBlob )
{
  if ( !iBlob || ( iBlob->getBufferSize() == 0 ) )
    return;

  const char * text = static_cast<const char *>(iBlob->getBufferPointer());
  if ( !text )
    return;

  if ( !ioOut.empty() && ( ioOut.back() != '\n' ) )
    ioOut.push_back('\n');

  ioOut.append(text, iBlob->getBufferSize());
  while ( !ioOut.empty() && ( ioOut.back() == '\0' ) )
    ioOut.pop_back();
}

std::string ResolveSlangPath( const std::string & iPath )
{
  if ( iPath.empty() )
    return iPath;

  std::error_code ec;
  if ( std::filesystem::exists(iPath, ec) )
    return iPath;

  if ( ( iPath.size() >= 8u ) &&
       ( ( iPath.compare(0u, 8u, "Shaders/") == 0 ) || ( iPath.compare(0u, 8u, "Shaders\\") == 0 ) ) )
  {
    const std::string resolved = PathUtils::GetShaderPath(iPath.substr(8u));
    if ( std::filesystem::exists(resolved, ec) )
      return resolved;
  }

  const std::string resolved = PathUtils::GetShaderPath(iPath);
  if ( std::filesystem::exists(resolved, ec) )
    return resolved;

  return iPath;
}

} // namespace

#endif

// ----------------------------------------------------------------------------
// SlangCompiler::Impl
// ----------------------------------------------------------------------------

struct SlangCompiler::Impl
{
#if defined(RTRT_HAS_SLANG) && RTRT_HAS_SLANG
  Slang::ComPtr<slang::IGlobalSession> _GlobalSession;
#endif
  std::shared_ptr<const ShaderPack> _ShaderPack;
  bool _AllowLiveCompile = true;
  bool _Initialized      = false;
};

namespace
{

std::mutex & GlobalShaderPackMutex()
{
  static std::mutex sMutex;
  return sMutex;
}

std::shared_ptr<const ShaderPack> & GlobalShaderPackSlot()
{
  static std::shared_ptr<const ShaderPack> sPack;
  return sPack;
}

} // namespace

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------

SlangCompiler::SlangCompiler()
  : _Impl(std::make_unique<Impl>())
{
}

SlangCompiler::~SlangCompiler()
{
  Shutdown();
}

SlangCompiler::SlangCompiler( SlangCompiler && iOther ) noexcept = default;
SlangCompiler & SlangCompiler::operator=( SlangCompiler && iOther ) noexcept = default;

bool SlangCompiler::IsAvailable()
{
#if defined(RTRT_HAS_SLANG) && RTRT_HAS_SLANG
  return true;
#else
  return false;
#endif
}

bool SlangCompiler::HasValidSpirvHeader( const std::vector<uint32_t> & iSpirv )
{
  return ( iSpirv.size() >= 5u ) && ( iSpirv[0] == kSpirvMagic );
}

bool SlangCompiler::Initialize( std::string * oError )
{
  if ( !_Impl )
    _Impl = std::make_unique<Impl>();

  if ( _Impl->_Initialized )
    return true;

  const bool hasPack = static_cast<bool>(_Impl->_ShaderPack) || static_cast<bool>(GetGlobalShaderPack());
  if ( !_Impl->_AllowLiveCompile )
  {
    if ( hasPack )
    {
      _Impl->_Initialized = true;
      return true;
    }
    if ( oError )
      *oError = "SlangCompiler::Initialize failed: live Slang compilation is disabled and no ShaderPack is loaded.";
    return false;
  }

#if defined(RTRT_HAS_SLANG) && RTRT_HAS_SLANG
  const SlangResult res = slang::createGlobalSession(_Impl->_GlobalSession.writeRef());
  if ( SLANG_FAILED(res) || !_Impl->_GlobalSession )
  {
    if ( hasPack )
    {
      _Impl->_Initialized = true;
      return true;
    }
    if ( oError )
      *oError = "SlangCompiler::Initialize failed: slang::createGlobalSession returned an error.";
    return false;
  }

  _Impl->_Initialized = true;
  return true;
#else
  if ( hasPack )
  {
    _Impl->_Initialized = true;
    return true;
  }
  if ( oError )
    *oError = "SlangCompiler::Initialize failed: RTRT was built without Slang support (RTRT_HAS_SLANG=0).";
  return false;
#endif
}

bool SlangCompiler::LoadShaderPack( const std::string & iFilePath, std::string * oError )
{
  if ( !_Impl )
    _Impl = std::make_unique<Impl>();

  auto pack = std::make_shared<ShaderPack>();
  if ( !pack->LoadFromFile(iFilePath, oError) )
    return false;

  _Impl->_ShaderPack = std::move(pack);
  return true;
}

void SlangCompiler::SetShaderPack( std::shared_ptr<const ShaderPack> iPack )
{
  if ( !_Impl )
    _Impl = std::make_unique<Impl>();
  _Impl->_ShaderPack = std::move(iPack);
}

void SlangCompiler::SetAllowLiveCompile( bool iAllow )
{
  if ( !_Impl )
    _Impl = std::make_unique<Impl>();
  _Impl->_AllowLiveCompile = iAllow;
}

bool SlangCompiler::GetAllowLiveCompile() const
{
  return !_Impl || _Impl->_AllowLiveCompile;
}

void SlangCompiler::SetGlobalShaderPack( std::shared_ptr<const ShaderPack> iPack )
{
  std::lock_guard<std::mutex> lock(GlobalShaderPackMutex());
  GlobalShaderPackSlot() = std::move(iPack);
}

std::shared_ptr<const ShaderPack> SlangCompiler::GetGlobalShaderPack()
{
  std::lock_guard<std::mutex> lock(GlobalShaderPackMutex());
  return GlobalShaderPackSlot();
}

void SlangCompiler::Shutdown()
{
  if ( !_Impl )
    return;

#if defined(RTRT_HAS_SLANG) && RTRT_HAS_SLANG
  _Impl->_GlobalSession.setNull();
#endif
  _Impl->_Initialized = false;
}

bool SlangCompiler::IsInitialized() const
{
  return _Impl && _Impl->_Initialized;
}

// ----------------------------------------------------------------------------
// Compilation
// ----------------------------------------------------------------------------

SlangCompileResult SlangCompiler::Compile( const SlangCompileRequest & iRequest ) const
{
  SlangCompileResult result;

  if ( !IsInitialized() )
  {
    result._Diagnostics = "SlangCompiler::Compile failed: compiler is not initialized.";
    return result;
  }

  // 1. Offline ShaderPack lookup (instance pack takes priority over global pack)
  const std::string canonicalKey = ShaderPack::BuildCanonicalKey(iRequest);
  {
    ShaderBlob cachedBlob;
    bool hit = false;
    if ( _Impl && _Impl->_ShaderPack )
      hit = _Impl->_ShaderPack->FindBlob(canonicalKey, cachedBlob);
    if ( !hit )
    {
      if ( const auto globalPack = GetGlobalShaderPack() )
        hit = globalPack->FindBlob(canonicalKey, cachedBlob);
    }
    if ( hit && cachedBlob.IsValid() )
    {
      result._Blob    = std::move(cachedBlob);
      result._Spirv   = result._Blob._Spirv;
      result._Success = true;
      return result;
    }
  }

  if ( _Impl && !_Impl->_AllowLiveCompile )
  {
    result._Diagnostics = "ShaderPack miss for key '" + canonicalKey + "' and live Slang compilation is disabled.";
    return result;
  }

#if defined(RTRT_HAS_SLANG) && RTRT_HAS_SLANG
  if ( !_Impl->_GlobalSession )
  {
    result._Diagnostics = "SlangCompiler::Compile failed: ShaderPack miss for key '" + canonicalKey + "' and Slang session is unavailable.";
    return result;
  }
  std::string sourceCode = iRequest._SourceCode;
  std::string virtualPath = iRequest._FilePath;
  std::string moduleName = iRequest._ModuleName;

  std::vector<std::string> searchPaths = iRequest._SearchPaths;

  if ( sourceCode.empty() )
  {
    if ( iRequest._FilePath.empty() )
    {
      result._Diagnostics = "SlangCompiler::Compile failed: neither _FilePath nor _SourceCode was provided.";
      return result;
    }

    const std::string resolvedFilePath = ResolveSlangPath(iRequest._FilePath);
    virtualPath = resolvedFilePath;

    std::ifstream file(resolvedFilePath, std::ios::in | std::ios::binary);
    if ( !file.is_open() )
    {
      result._Diagnostics = "SlangCompiler::Compile failed: unable to open shader file '" + iRequest._FilePath + "'.";
      return result;
    }

    std::ostringstream ss;
    ss << file.rdbuf();
    sourceCode = ss.str();

    const std::filesystem::path fsPath(resolvedFilePath);
    if ( moduleName.empty() )
      moduleName = fsPath.stem().string();
    if ( fsPath.has_parent_path() )
      searchPaths.push_back(fsPath.parent_path().string());
  }
  else
  {
    if ( moduleName.empty() )
      moduleName = "inline_module";
    if ( virtualPath.empty() )
      virtualPath = moduleName + ".slang";
  }

  for ( std::string & sp : searchPaths )
    sp = ResolveSlangPath(sp);

  const bool isMetalTarget = ( iRequest._TargetFormat == ShaderBinaryFormat::MetalSource );

  slang::TargetDesc targetDesc = {};
  std::vector<slang::CompilerOptionEntry> compilerOptions;

  if ( isMetalTarget )
  {
    targetDesc.format = SLANG_METAL;
  }
  else
  {
    targetDesc.format = SLANG_SPIRV;
    const std::string profileName = iRequest._Profile.empty() ? std::string("spirv_1_6") : iRequest._Profile;
    targetDesc.profile = _Impl->_GlobalSession->findProfile(profileName.c_str());

    slang::CompilerOptionEntry emitDirect = {};
    emitDirect.name = slang::CompilerOptionName::EmitSpirvDirectly;
    emitDirect.value.kind = slang::CompilerOptionValueKind::Int;
    emitDirect.value.intValue0 = iRequest._EmitSpirvDirectly ? 1 : 0;
    compilerOptions.push_back(emitDirect);
  }
  if ( iRequest._DebugInfo )
  {
    slang::CompilerOptionEntry dbg = {};
    dbg.name = slang::CompilerOptionName::DebugInformation;
    dbg.value.kind = slang::CompilerOptionValueKind::Int;
    dbg.value.intValue0 = SLANG_DEBUG_INFO_LEVEL_STANDARD;
    compilerOptions.push_back(dbg);
  }

  targetDesc.compilerOptionEntries = compilerOptions.empty() ? nullptr : compilerOptions.data();
  targetDesc.compilerOptionEntryCount = static_cast<uint32_t>(compilerOptions.size());

  std::vector<const char *> searchPathPtrs;
  searchPathPtrs.reserve(searchPaths.size());
  for ( const std::string & p : searchPaths )
    searchPathPtrs.push_back(p.c_str());

  std::vector<slang::PreprocessorMacroDesc> slangMacros;
  slangMacros.reserve(iRequest._Macros.size() + ( isMetalTarget ? 1u : 0u ));
  for ( const SlangMacro & m : iRequest._Macros )
  {
    slang::PreprocessorMacroDesc desc = {};
    desc.name = m._Name.c_str();
    desc.value = m._Value.c_str();
    slangMacros.push_back(desc);
  }
  if ( isMetalTarget )
  {
    slang::PreprocessorMacroDesc metalMacro = {};
    metalMacro.name  = "RTRT_BACKEND_METAL";
    metalMacro.value = "1";
    slangMacros.push_back(metalMacro);
  }

  slang::SessionDesc sessionDesc = {};
  sessionDesc.targets = &targetDesc;
  sessionDesc.targetCount = 1;
  sessionDesc.searchPaths = searchPathPtrs.empty() ? nullptr : searchPathPtrs.data();
  sessionDesc.searchPathCount = static_cast<SlangInt>(searchPathPtrs.size());
  sessionDesc.preprocessorMacros = slangMacros.empty() ? nullptr : slangMacros.data();
  sessionDesc.preprocessorMacroCount = static_cast<SlangInt>(slangMacros.size());
  sessionDesc.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_COLUMN_MAJOR;

  Slang::ComPtr<slang::ISession> session;
  if ( SLANG_FAILED(_Impl->_GlobalSession->createSession(sessionDesc, session.writeRef())) || !session )
  {
    result._Diagnostics = "SlangCompiler::Compile failed: unable to create Slang session.";
    return result;
  }

  Slang::ComPtr<slang::IBlob> diagnostics;
  Slang::ComPtr<slang::IModule> module;
  module = session->loadModuleFromSourceString(
    moduleName.c_str(),
    virtualPath.c_str(),
    sourceCode.c_str(),
    diagnostics.writeRef());
  AppendDiagnostics(result._Diagnostics, diagnostics.get());
  diagnostics.setNull();

  if ( !module )
    return result;

  Slang::ComPtr<slang::IEntryPoint> entryPoint;
  if ( SLANG_FAILED(module->findEntryPointByName(iRequest._EntryPoint.c_str(), entryPoint.writeRef())) || !entryPoint )
  {
    const SlangResult epRes = module->findAndCheckEntryPoint(
      iRequest._EntryPoint.c_str(),
      ToSlangStage(iRequest._Stage),
      entryPoint.writeRef(),
      diagnostics.writeRef());
    AppendDiagnostics(result._Diagnostics, diagnostics.get());
    diagnostics.setNull();
    if ( SLANG_FAILED(epRes) || !entryPoint )
    {
      if ( result._Diagnostics.empty() )
        result._Diagnostics = "SlangCompiler::Compile failed: entry point '" + iRequest._EntryPoint + "' not found.";
      return result;
    }
  }

  std::vector<Slang::ComPtr<slang::ITypeConformance>> conformances;
  std::vector<slang::IComponentType *> componentTypes;
  componentTypes.push_back(module.get());
  componentTypes.push_back(entryPoint.get());

  if ( !iRequest._TypeConformances.empty() )
  {
    slang::ProgramLayout * layout = module->getLayout();
    for ( const SlangTypeConformance & tc : iRequest._TypeConformances )
    {
      slang::TypeReflection * ifaceType = layout ? layout->findTypeByName(tc._InterfaceTypeName.c_str()) : nullptr;
      slang::TypeReflection * concreteType = layout ? layout->findTypeByName(tc._ConcreteTypeName.c_str()) : nullptr;
      if ( !ifaceType || !concreteType )
      {
        result._Diagnostics += "SlangCompiler::Compile failed: type conformance '" + tc._ConcreteTypeName
          + " : " + tc._InterfaceTypeName + "' could not be resolved.";
        return result;
      }

      Slang::ComPtr<slang::ITypeConformance> conformance;
      const SlangResult confRes = session->createTypeConformanceComponentType(
        concreteType,
        ifaceType,
        conformance.writeRef(),
        static_cast<SlangInt>(tc._ConformanceId),
        diagnostics.writeRef());
      AppendDiagnostics(result._Diagnostics, diagnostics.get());
      diagnostics.setNull();

      if ( SLANG_FAILED(confRes) || !conformance )
        return result;

      componentTypes.push_back(conformance.get());
      conformances.push_back(conformance);
    }
  }

  Slang::ComPtr<slang::IComponentType> composed;
  {
    const SlangResult compRes = session->createCompositeComponentType(
      componentTypes.data(),
      static_cast<SlangInt>(componentTypes.size()),
      composed.writeRef(),
      diagnostics.writeRef());
    AppendDiagnostics(result._Diagnostics, diagnostics.get());
    diagnostics.setNull();
    if ( SLANG_FAILED(compRes) || !composed )
      return result;
  }

  Slang::ComPtr<slang::IComponentType> linked;
  {
    const SlangResult linkRes = composed->link(linked.writeRef(), diagnostics.writeRef());
    AppendDiagnostics(result._Diagnostics, diagnostics.get());
    diagnostics.setNull();
    if ( SLANG_FAILED(linkRes) || !linked )
      return result;
  }

  Slang::ComPtr<slang::IBlob> codeBlob;
  {
    const SlangResult codeRes = linked->getEntryPointCode(0, 0, codeBlob.writeRef(), diagnostics.writeRef());
    AppendDiagnostics(result._Diagnostics, diagnostics.get());
    diagnostics.setNull();
    if ( SLANG_FAILED(codeRes) || !codeBlob || ( codeBlob->getBufferSize() == 0 ) )
      return result;
  }

  // Reflect entry point metadata (threadgroup size & Metal buffer indices)
  slang::ProgramLayout * progLayout = linked->getLayout(0);
  slang::EntryPointReflection * epLayout = progLayout ? progLayout->getEntryPointByIndex(0) : nullptr;
  if ( epLayout && ( iRequest._Stage == ShaderStage::Compute ) )
  {
    SlangUInt tg[3] = { 1u, 1u, 1u };
    epLayout->getComputeThreadGroupSize(3, tg);
    result._Blob._ThreadgroupSize[0] = ( tg[0] > 0u ) ? static_cast<uint32_t>(tg[0]) : 1u;
    result._Blob._ThreadgroupSize[1] = ( tg[1] > 0u ) ? static_cast<uint32_t>(tg[1]) : 1u;
    result._Blob._ThreadgroupSize[2] = ( tg[2] > 0u ) ? static_cast<uint32_t>(tg[2]) : 1u;
  }

  const size_t byteSize = codeBlob->getBufferSize();
  if ( isMetalTarget )
  {
    result._Blob._Format = ShaderBinaryFormat::MetalSource;
    result._Blob._MetalSource.assign(static_cast<const char *>(codeBlob->getBufferPointer()), byteSize);
    while ( !result._Blob._MetalSource.empty() && ( result._Blob._MetalSource.back() == '\0' ) )
      result._Blob._MetalSource.pop_back();

    result._Blob._EntryPoint = ( epLayout && epLayout->getName() && epLayout->getName()[0] )
      ? std::string(epLayout->getName())
      : ( iRequest._EntryPoint.empty() ? std::string("main") : iRequest._EntryPoint );

    if ( progLayout )
    {
      result._Blob._BindlessBufferIndex     = ShaderBlob::kInvalidBufferIndex;
      result._Blob._PushConstantBufferIndex = ShaderBlob::kInvalidBufferIndex;
      const unsigned paramCount = progLayout->getParameterCount();
      for ( unsigned p = 0u; p < paramCount; ++p )
      {
        slang::VariableLayoutReflection * param = progLayout->getParameterByIndex(p);
        if ( !param || !param->getName() )
          continue;
        const char * pName = param->getName();
        const uint32_t bufIdx = static_cast<uint32_t>(param->getOffset(static_cast<SlangParameterCategory>(slang::ParameterCategory::MetalBuffer)));
        if ( std::strcmp(pName, "gBindless") == 0 )
          result._Blob._BindlessBufferIndex = bufIdx;
        else if ( std::strcmp(pName, "gPush") == 0 )
          result._Blob._PushConstantBufferIndex = bufIdx;
      }
    }

    result._Success = !result._Blob._MetalSource.empty();
    return result;
  }

  if ( ( byteSize % sizeof(uint32_t) ) != 0 )
  {
    result._Diagnostics += "SlangCompiler::Compile failed: SPIR-V output byte size is not a multiple of 4.";
    return result;
  }

  result._Spirv.resize(byteSize / sizeof(uint32_t));
  std::memcpy(result._Spirv.data(), codeBlob->getBufferPointer(), byteSize);

  if ( !HasValidSpirvHeader(result._Spirv) )
  {
    result._Diagnostics += "SlangCompiler::Compile failed: generated binary lacks a valid SPIR-V magic header.";
    result._Spirv.clear();
    return result;
  }

  result._Blob._Format     = ShaderBinaryFormat::Spirv;
  result._Blob._Spirv      = result._Spirv;
  result._Blob._EntryPoint = "main";
  result._Success = true;
  return result;
#else
  (void)iRequest;
  result._Diagnostics = "SlangCompiler::Compile failed: RTRT was built without Slang support.";
  return result;
#endif
}

SlangCompileResult SlangCompiler::CompileFile(
  const std::string &              iFilePath,
  const std::string &              iEntryPoint,
  ShaderStage                      iStage,
  const std::vector<std::string> & iSearchPaths,
  const std::vector<SlangMacro> &  iMacros ) const
{
  SlangCompileRequest req;
  req._FilePath = iFilePath;
  req._EntryPoint = iEntryPoint;
  req._Stage = iStage;
  req._SearchPaths = iSearchPaths;
  req._Macros = iMacros;
  return Compile(req);
}

SlangCompileResult SlangCompiler::CompileSource(
  const std::string &              iModuleName,
  const std::string &              iSourceCode,
  const std::string &              iEntryPoint,
  ShaderStage                      iStage,
  const std::vector<std::string> & iSearchPaths,
  const std::vector<SlangMacro> &  iMacros ) const
{
  SlangCompileRequest req;
  req._ModuleName = iModuleName;
  req._SourceCode = iSourceCode;
  req._EntryPoint = iEntryPoint;
  req._Stage = iStage;
  req._SearchPaths = iSearchPaths;
  req._Macros = iMacros;
  return Compile(req);
}

} // namespace Gpu
} // namespace RTRT
